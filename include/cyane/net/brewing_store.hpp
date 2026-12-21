#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cyane/item/item_stack.hpp"
#include "cyane/item/player_inventory.hpp"
#include "cyane/item/potion.hpp"
#include "cyane/net/slot_click.hpp"

// 原版来源（1.12.2）：
//   tileentity/TileEntityBrewingStand.java  update / canBrew / brewPotions / createFilledSlotsArray
//                                            getField(0)=brewTime getField(1)=fuel / read+writeToNBT
//   inventory/ContainerBrewingStand.java    槽位布局与 shift 转移规则
//   potion/PotionHelper.java                酿造转化（见 item/potion.hpp）
namespace cyane::net {

class Connection;

// 酿造台 TileEntity：0..2 = 药水槽，3 = 材料槽，4 = 燃料槽（烈焰粉）
struct BrewingState {
    static constexpr std::size_t kBottleSlots = 3;
    static constexpr std::size_t kIngredientSlot = 3;
    static constexpr std::size_t kFuelSlot = 4;
    static constexpr std::size_t kSlots = 5;

    std::array<item::ItemStack, kSlots> slots{};
    std::int32_t brew_time{0};         // BrewTime：400 → 0 递减
    std::int32_t fuel{0};              // Fuel：0..20
    std::int16_t ingredient_id{-1};    // ingredientID；vanilla 的 null 用 -1（读档后不持久化）
    std::array<bool, kBottleSlots> filled{};  // createFilledSlotsArray → 方块 has_bottle_0..2
    bool filled_synced{false};
};

// 世界酿造台存储：线程安全。Server::tick 驱动 update()，连接线程读写槽位。
class BrewingStore {
public:
    static constexpr std::int32_t kBrewTicks = 400;    // update()：brewTime = 400
    static constexpr std::int32_t kFuelPerBrew = 20;   // update()：烈焰粉充能 fuel = 20

    void ensure(std::int64_t pos_key) {
        std::lock_guard<std::mutex> lock(mutex_);
        stands_.try_emplace(pos_key);
    }

    void remove(std::int64_t pos_key) {
        std::lock_guard<std::mutex> lock(mutex_);
        stands_.erase(pos_key);
    }

    [[nodiscard]] bool exists(std::int64_t pos_key) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return stands_.contains(pos_key);
    }

    [[nodiscard]] BrewingState snapshot(std::int64_t pos_key) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = stands_.find(pos_key); it != stands_.end()) {
            return it->second;
        }
        return {};
    }

    void set_slot(std::int64_t pos_key, std::size_t index, item::ItemStack item) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = stands_.find(pos_key);
        if (it == stands_.end() || index >= BrewingState::kSlots) {
            return;
        }
        it->second.slots[index] = std::move(item);
    }

    [[nodiscard]] item::ItemStack slot(std::int64_t pos_key, std::size_t index) const {
        const auto state = snapshot(pos_key);
        return index < BrewingState::kSlots ? state.slots[index] : item::ItemStack::air();
    }

    // 恢复存档状态（ingredientID 不持久化；方块 has_bottle 位由 tick 重新同步）
    void restore(std::int64_t pos_key, BrewingState state) {
        std::lock_guard<std::mutex> lock(mutex_);
        state.ingredient_id = -1;
        state.filled_synced = false;
        stands_[pos_key] = std::move(state);
    }

    [[nodiscard]] std::vector<std::pair<std::int64_t, BrewingState>> all() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return {stands_.begin(), stands_.end()};
    }

    // 推进所有酿造台一个 tick（20Hz 调用）；返回 true 表示本 tick 完成了酿造
    void tick() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [key, state] : stands_) {
            if (tick_one(state)) {
                brew_events_.push_back(key);
            }
            const auto filled = create_filled_slots(state);
            if (!state.filled_synced || filled != state.filled) {
                state.filled = filled;
                state.filled_synced = true;
                filled_changes_.emplace_back(key, filled);
            }
        }
    }

    // 取走自上次调用以来变化的 has_bottle 位（方块状态同步用）
    [[nodiscard]] std::vector<std::pair<std::int64_t, std::array<bool, BrewingState::kBottleSlots>>>
    take_filled_changes() {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::exchange(filled_changes_, {});
    }

    // 取走自上次调用以来完成酿造的酿造台（world.playEvent(1035) 用）
    [[nodiscard]] std::vector<std::int64_t> take_brew_events() {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::exchange(brew_events_, {});
    }

    // TileEntityBrewingStand.canBrew：材料槽非空且是试剂，且 0..2 中至少一瓶可转化
    [[nodiscard]] static bool can_brew(const BrewingState& state) {
        const auto& ingredient = state.slots[BrewingState::kIngredientSlot];
        if (ingredient.empty() || !item::potion::is_reagent(ingredient)) {
            return false;
        }
        for (std::size_t i = 0; i < BrewingState::kBottleSlots; ++i) {
            const auto& bottle = state.slots[i];
            if (!bottle.empty() && item::potion::has_conversions(bottle, ingredient)) {
                return true;
            }
        }
        return false;
    }

    // TileEntityBrewingStand.brewPotions：三个药水槽按配方替换，材料消耗 1
    // （材料带容器物品时原版会退回/掉落；1.12.2 的酿造材料都没有容器物品）
    static void brew_potions(BrewingState& state) {
        const auto ingredient = state.slots[BrewingState::kIngredientSlot];
        for (std::size_t i = 0; i < BrewingState::kBottleSlots; ++i) {
            state.slots[i] = item::potion::do_reaction(ingredient, state.slots[i]);
        }
        shrink(state.slots[BrewingState::kIngredientSlot], 1);
    }

    // TileEntityBrewingStand.update；返回本 tick 是否完成了一次酿造
    [[nodiscard]] static bool tick_one(BrewingState& state) {
        auto& fuel_slot = state.slots[BrewingState::kFuelSlot];
        if (state.fuel <= 0 && !fuel_slot.empty() &&
            fuel_slot.id == item::potion::kBlazePowderItem) {
            state.fuel = kFuelPerBrew;
            shrink(fuel_slot, 1);
        }

        const bool brewable = can_brew(state);
        const bool brewing = state.brew_time > 0;
        bool brewed = false;
        if (brewing) {
            --state.brew_time;
            const bool finished = state.brew_time == 0;
            if (finished && brewable) {
                brew_potions(state);
                brewed = true;
            } else if (!brewable) {
                state.brew_time = 0;
            } else if (state.ingredient_id != ingredient_item(state)) {
                state.brew_time = 0;  // 酿造途中换了材料：进度作废
            }
        } else if (brewable && state.fuel > 0) {
            --state.fuel;
            state.brew_time = kBrewTicks;
            state.ingredient_id = ingredient_item(state);
        }
        return brewed;
    }

    // TileEntityBrewingStand.createFilledSlotsArray
    [[nodiscard]] static std::array<bool, BrewingState::kBottleSlots> create_filled_slots(
        const BrewingState& state) noexcept {
        std::array<bool, BrewingState::kBottleSlots> filled{};
        for (std::size_t i = 0; i < BrewingState::kBottleSlots; ++i) {
            filled[i] = !state.slots[i].empty();
        }
        return filled;
    }

private:
    static void shrink(item::ItemStack& stack, std::uint8_t amount) noexcept {
        if (stack.empty()) {
            return;
        }
        stack.count = static_cast<std::uint8_t>(stack.count > amount ? stack.count - amount : 0);
        if (stack.count == 0) {
            stack = item::ItemStack::air();
        }
    }

    // ItemStack.getItem()：空堆叠是 AIR（0），与 ingredientID 的 null（-1）区分
    [[nodiscard]] static std::int16_t ingredient_item(const BrewingState& state) noexcept {
        const auto& ingredient = state.slots[BrewingState::kIngredientSlot];
        return ingredient.empty() ? std::int16_t{0} : ingredient.id;
    }

    mutable std::mutex mutex_;
    std::unordered_map<std::int64_t, BrewingState> stands_;
    std::vector<std::pair<std::int64_t, std::array<bool, BrewingState::kBottleSlots>>> filled_changes_;
    std::vector<std::int64_t> brew_events_;
};

// ---------------------------------------------------------------- 窗口会话
// 实现在 src/net/connection_brewing.cpp。Connection 的成员在 connection.hpp 里声明，
// 本头只前向声明 Connection，由根 agent 在 Connection 中持有一个 Session 并调用下列函数。
namespace brewing {

inline constexpr std::uint8_t kWindowId = 7;
inline constexpr std::int16_t kStandSlots = static_cast<std::int16_t>(BrewingState::kSlots);
inline constexpr std::int16_t kPlayerSlots = 36;
inline constexpr std::int16_t kWindowSlots = kStandSlots + kPlayerSlots;  // 41
inline constexpr std::int16_t kPropBrewTime = 0;  // getField(0)
inline constexpr std::int16_t kPropFuel = 1;      // getField(1)
inline constexpr std::string_view kWindowType = "minecraft:brewing_stand";

// 每个连接一份：当前打开的酿造台 + 已同步给客户端的进度/槽位快照
struct Session {
    std::int64_t key{0};
    bool open{false};
    std::int32_t last_brew_time{-1};
    std::int32_t last_fuel{-1};
    std::array<item::ItemStack, BrewingState::kSlots> last_slots{};
    DragState drag{};
};

// Connection 侧注入的依赖（避免本层反向依赖 Connection 的私有成员）
struct Host {
    Connection& conn;
    BrewingStore* store{nullptr};
    item::PlayerInventory& inventory;
    item::ItemStack& cursor;
    bool creative{false};
    std::function<void(const item::ItemStack&)> drop;      // 丢进世界（-999 / THROW / 溢出）
    std::function<item::ItemStack(item::ItemStack)> give;  // 塞进背包，返回放不下的余量
};

// 右键酿造台：OpenWindow + WindowItems + 两个进度属性
void open(Session& session, const Host& host, std::int64_t key);
// 全量重同步（WindowItems + 属性 + 游标）
void send_all(Session& session, const Host& host);
// tick 驱动：进度属性变化补发 + 酿造改写的槽位补发 SetSlot
void sync_progress(Session& session, const Host& host);
// ClickWindow：返回原版 Container.slotClick 的返回栈（游标在 host.cursor 原地更新）
[[nodiscard]] item::ItemStack apply_click(Session& session, const Host& host, std::int16_t slot,
                                         std::uint8_t button, std::int32_t mode,
                                         const item::ItemStack& clicked);
// 关窗：游标物品退回背包，放不下的丢到世界（台内物品本就留在 TileEntity 里）
void close(Session& session, const Host& host);

}  // namespace brewing

}  // namespace cyane::net
