#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "cyane/item/enchant_random.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item::enchant {

// ContainerEnchantment 的三格状态（tableInventory 只有 2 格：
// 0 = 待附魔物品，1 = 青金石）+ 客户端的 3 个等级位
inline constexpr std::int32_t kEnchantSlots = 2;
inline constexpr std::int32_t kEnchantButtons = 3;

struct EnchantTableState {
    ItemStack item{};    // 槽 0
    ItemStack lapis{};   // 槽 1
    // 服务端算出的三档等级（container.enchantLevels[]）
    std::array<std::int32_t, kEnchantButtons> levels{};
    // 客户端提示（enchantClue = 附魔 id，worldClue = 等级）
    std::array<std::int32_t, kEnchantButtons> clue_id{};
    std::array<std::int32_t, kEnchantButtons> clue_level{};
    std::int32_t xp_seed{0};  // container.xpSeed
};

// ItemStack.isItemEnchantable（ContainerEnchantment.onCraftMatrixChanged 的门槛）
[[nodiscard]] inline bool is_item_enchantable(const ItemStack& stack) {
    return !stack.empty() && item_enchantability(stack.id) > 0;
}

// 书架加成：BlockBookshelf.getEnchantPowerBonus 为 1，其余为 0。
// ContainerEnchantment 的采样：对 3×3 的相邻列（跳过中心），空格才计入；
// 每个方向取样 position+(k*2, y, j*2)，斜向再加 4 个 half-step 采样点。
inline int bookshelf_power(const std::function<int(std::int32_t, std::int32_t, std::int32_t)>&
                               block_id_at,
                           std::int32_t px, std::int32_t py, std::int32_t pz) {
    auto power = 0;
    for (std::int32_t j = -1; j <= 1; ++j) {
        for (std::int32_t k = -1; k <= 1; ++k) {
            if (j == 0 && k == 0) {
                continue;
            }
            // world.isAirBlock(position.add(k, 0/1, j))：两格都必须是空气才计这一列
            const bool air_col = block_id_at(px + k, py, pz + j) == 0 &&
                                 block_id_at(px + k, py + 1, pz + j) == 0;
            if (!air_col) {
                continue;
            }
            const auto shelf = [&](std::int32_t x, std::int32_t y, std::int32_t z) {
                return block_id_at(x, y, z) == 47 ? 1 : 0;  // 47 = bookshelf
            };
            power += shelf(px + k * 2, py, pz + j * 2);
            power += shelf(px + k * 2, py + 1, pz + j * 2);
            if (k != 0 && j != 0) {
                power += shelf(px + k * 2, py, pz + j);
                power += shelf(px + k * 2, py + 1, pz + j);
                power += shelf(px + k, py, pz + j * 2);
                power += shelf(px + k, py + 1, pz + j * 2);
            }
        }
    }
    return power;
}

// ContainerEnchantment.getEnchantmentList：
//   rand.setSeed(xpSeed + enchantSlot) → buildEnchantmentList(level, allowTreasure=false)
//   书若得到多个附魔，随机去掉一个
[[nodiscard]] inline std::vector<EnchantData> table_enchantment_list(std::int32_t xp_seed,
                                                                     std::int32_t slot,
                                                                     const ItemStack& stack,
                                                                     std::int32_t level) {
    world::gen::JavaRandom rand{
        static_cast<std::uint64_t>(static_cast<std::int64_t>(xp_seed + slot))};
    auto list = build_enchantment_list(rand, stack.id, level, false);
    if (is_book(stack.id) && list.size() > 1) {
        list.erase(list.begin() + rand.next_int(static_cast<int>(list.size())));
    }
    return list;
}

// ContainerEnchantment.onCraftMatrixChanged：算出三档等级 + 每档的提示附魔
inline void refresh_table(EnchantTableState& state, int power) {
    state.levels = {};
    state.clue_id = {-1, -1, -1};
    state.clue_level = {-1, -1, -1};
    if (!is_item_enchantable(state.item)) {
        return;
    }
    world::gen::JavaRandom rand{
        static_cast<std::uint64_t>(static_cast<std::int64_t>(state.xp_seed))};
    for (std::int32_t slot = 0; slot < kEnchantButtons; ++slot) {
        auto level = calc_item_stack_enchantability(rand, state.item.id, slot, power);
        if (level < slot + 1) {
            level = 0;
        }
        state.levels[static_cast<std::size_t>(slot)] = level;
    }
    for (std::int32_t slot = 0; slot < kEnchantButtons; ++slot) {
        const auto level = state.levels[static_cast<std::size_t>(slot)];
        if (level <= 0) {
            continue;
        }
        const auto list = table_enchantment_list(state.xp_seed, slot, state.item, level);
        if (list.empty()) {
            continue;
        }
        const auto pick =
            list[static_cast<std::size_t>(rand.next_int(static_cast<int>(list.size())))];
        state.clue_id[static_cast<std::size_t>(slot)] = pick.id;
        state.clue_level[static_cast<std::size_t>(slot)] = pick.level;
    }
}

// ContainerEnchantment.enchantItem 的受理条件：
//   1) 青金石足够（数量 >= id+1），创造模式免
//   2) levels[id] > 0、物品非空
//   3) 玩家等级 >= id+1 且 >= levels[id]，创造模式免
[[nodiscard]] constexpr bool can_enchant(const EnchantTableState& state, std::int32_t button,
                                          std::int32_t player_level, bool creative) {
    if (button < 0 || button >= kEnchantButtons) {
        return false;
    }
    const std::int32_t cost = button + 1;
    if (!creative) {
        if (state.lapis.empty() || static_cast<std::int32_t>(state.lapis.count) < cost) {
            return false;
        }
        if (player_level < cost ||
            player_level < state.levels[static_cast<std::size_t>(button)]) {
            return false;
        }
    }
    return state.levels[static_cast<std::size_t>(button)] > 0 && !state.item.empty();
}

// 施法结果：附魔后的物品、要消耗的青金石数、要扣的等级、是否为附魔书
struct EnchantResult {
    bool applied{false};
    ItemStack item{};
    std::int32_t lapis_cost{0};
    std::int32_t level_cost{0};
};

// ContainerEnchantment.enchantItem 的实际生效部分（创造模式不扣材料与等级）
[[nodiscard]] inline EnchantResult apply_enchant(EnchantTableState& state, std::int32_t button,
                                                  bool creative) {
    EnchantResult result;
    const auto level = state.levels[static_cast<std::size_t>(button)];
    const auto cost = button + 1;
    auto list = table_enchantment_list(state.xp_seed, button, state.item, level);
    if (list.empty()) {
        return result;
    }
    auto stack = state.item;
    const bool book = is_book(stack.id);
    if (book) {
        stack.id = kEnchantedBookItem;
        stack.damage = 0;
    }
    for (const auto& data : list) {
        append_enchantment(stack, data.id, data.level);
    }
    state.item = stack;
    if (!creative) {
        result.lapis_cost = cost;
        result.level_cost = cost;
    }
    result.applied = true;
    result.item = stack;
    return result;
}

// onEnchant 之后的 xpSeed 重掷：xpSeed = rand.nextInt()
inline void reroll_xp_seed(EnchantTableState& state, world::gen::JavaRandom& rand) {
    state.xp_seed = rand.next_int(0x7FFFFFFF);
}

}  // namespace cyane::item::enchant