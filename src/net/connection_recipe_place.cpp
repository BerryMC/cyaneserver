#include "cyane/net/connection.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include "cyane/net/recipe_placement.hpp"
#include "cyane/net/recipe_placement_packet.hpp"

namespace cyane::net {
namespace {

[[nodiscard]] bool same_result(const item::ItemStack& lhs, const item::ItemStack& rhs) noexcept {
    if (lhs.empty() || rhs.empty()) {
        return lhs.empty() && rhs.empty();
    }
    return lhs.id == rhs.id && lhs.count == rhs.count && lhs.damage == rhs.damage;
}

}  // namespace

// CraftRecipe (play_sb 0x12)：byte windowId | varint recipeId | bool makeAll
// 对应原版 CPacketPlaceRecipe / NetHandlerPlayServer.processPlaceRecipe。
bool Connection::handle_play_craft_recipe(ByteSpan payload) {
    ByteReader reader{payload};
    const auto window_id = reader.u8();
    const auto recipe_network_id = reader.varint();
    const auto make_all = reader.boolean();
    if (!window_id || !recipe_network_id || !make_all) {
        return false;
    }
    if (context_.crafting == nullptr || context_.game_mode == proto::game_mode::kSpectator) {
        return true;
    }

    // 当前打开的容器必须与包内 windowId 一致（openContainer.windowId == packet.windowId）。
    const auto open_window = [this]() noexcept -> std::uint8_t {
        if (chest_open_) return kChestWindowId;
        if (small_open_) return kSmallWindowId;
        if (furnace_open_) return kFurnaceWindowId;
        if (table_open_) return kCraftingTableWindowId;
        if (enchant_open_) return kEnchantWindowId;
        if (anvil_open_) return kAnvilWindowId;
        return 0;
    };
    if (*window_id != open_window() ||
        (*window_id != 0 && *window_id != kCraftingTableWindowId)) {
        return true;
    }

    // recipe id 即 CraftingManager 注册表 ID（与配方书网络 ID 相同）。
    const auto recipe_id = context_.crafting->recipe_id_for_network(*recipe_network_id);
    if (!recipe_id) {
        return true;
    }
    const auto* recipe = context_.crafting->find_by_id(*recipe_id);
    if (recipe == nullptr || recipe->id.empty()) {
        return true;
    }
    // ServerRecipeBookHelper：必须已解锁；doLimitedCrafting 下再经 recipe_allowed 结果门槛。
    if (!unlocked_recipes_.contains(recipe->id) || !recipe_allowed(*recipe)) {
        return true;
    }

    const bool table = *window_id == kCraftingTableWindowId;
    const std::uint8_t grid_size = table ? 3 : 2;
    if (!recipe_placement::recipe_fits(*recipe, grid_size)) {
        return true;
    }

    // vanilla mainInventory：0..8 热区、9..35 主背包；windowId=0 与工作台窗口的槽编号不同。
    const auto player_slot_of = [](std::size_t inventory_index) noexcept -> std::size_t {
        return inventory_index < 9 ? 36 + inventory_index : inventory_index;
    };

    recipe_placement::Input input;
    input.recipe = recipe;
    input.grid_size = grid_size;
    input.creative = context_.game_mode == proto::game_mode::kCreative;
    input.make_all = *make_all;
    input.selected_hotbar = static_cast<std::uint8_t>(selected_slot_ % 9);
    if (table) {
        input.grid = table_grid_;
    } else {
        for (std::size_t cell = 0; cell < 4; ++cell) {
            input.grid[cell] = inventory_.slot(1 + cell);
        }
    }
    for (std::size_t index = 0; index < recipe_placement::kInventorySlots; ++index) {
        input.inventory[index] = inventory_.slot(player_slot_of(index));
    }

    const auto result = recipe_placement::plan(input);
    if (result.outcome == recipe_placement::Outcome::unchanged ||
        result.outcome == recipe_placement::Outcome::blocked) {
        return true;
    }
    const bool ghost = result.outcome == recipe_placement::Outcome::ghost;
    const std::int8_t win = static_cast<std::int8_t>(*window_id);

    const item::ItemStack previous_result =
        table ? item::ItemStack::air() : inventory_.slot(0);

    for (const auto& change : result.changes) {
        if (change.area == recipe_placement::SlotChange::Area::grid) {
            if (table) {
                table_grid_[change.index] = change.stack;
                if (context_.crafting_tables != nullptr) {
                    context_.crafting_tables->set_cell(open_table_key_, change.index, change.stack);
                }
            } else {
                inventory_.set_slot(1 + static_cast<std::size_t>(change.index), change.stack);
            }
        } else {
            inventory_.set_slot(player_slot_of(change.index), change.stack);
        }
    }

    // 与 Container.slotChangedCraftingGrid 一致：网格变化后重算结果槽。
    item::ItemStack current_result;
    if (table) {
        table_result_ = compute_table_result();
    } else {
        std::array<item::ItemStack, 4> cells{};
        for (std::size_t cell = 0; cell < 4; ++cell) {
            cells[cell] = inventory_.slot(1 + cell);
        }
        if (const auto matched = context_.crafting->find_2x2(cells);
            matched && recipe_allowed(*matched)) {
            current_result = item::ItemStack{matched->result_id, matched->result_count, 0};
        }
        inventory_.set_slot(0, current_result);
    }

    // 1.12.2 ContainerWorkbench：0=结果、1..9=网格、10..36 主背包、37..45 热区栏。
    // 工作台摆放/幽灵时按原版布局全量同步结果与 9 格；玩家 2×2 窗口布局原本一致，
    // 只发变化槽位。
    if (table) {
        for (std::size_t cell = 0; cell < recipe_placement::kGridSlots; ++cell) {
            send_slot(win, static_cast<std::int16_t>(1 + cell), table_grid_[cell]);
        }
        send_slot(win, 0, table_result_);
        for (const auto& change : result.changes) {
            if (change.area == recipe_placement::SlotChange::Area::inventory) {
                send_slot(win, static_cast<std::int16_t>(player_slot_of(change.index) + 1),
                          change.stack);
            }
        }
    } else {
        for (const auto& change : result.changes) {
            if (change.area == recipe_placement::SlotChange::Area::grid) {
                send_slot(0, static_cast<std::int16_t>(1 + change.index), change.stack);
            } else {
                send_slot(0, static_cast<std::int16_t>(player_slot_of(change.index)), change.stack);
            }
        }
        if (!same_result(previous_result, current_result)) {
            send_slot(0, 0, current_result);
        }
    }

    // 创造模式清格时放不下的余量：原版会丢失，这里掉落在脚下。
    for (const auto& stack : result.overflow) {
        if (stack.empty()) {
            continue;
        }
        const auto [vx, vy, vz] = throw_velocity();
        drop_stack(player_pos_.x, player_pos_.y - 0.3 + 1.62, player_pos_.z, stack, vx, vy, vz, 40);
    }

    // 缺料：SPacketPlaceGhostRecipe (play_cb 0x2B)：byte windowId | varint recipeId。
    if (ghost) {
        ByteWriter ghost_payload;
        recipe_placement::write_ghost_recipe_payload(
            ghost_payload, *window_id, static_cast<std::int32_t>(recipe->network_id));
        send_packet(proto::play_cb::kCraftRecipeResponse, ghost_payload.data());
    }
    return true;
}

}  // namespace cyane::net
