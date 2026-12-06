#pragma once

#include <cstdint>
#include <vector>

#include "cyane/item/enchantment.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item::enchant {

// EnchantmentData：附魔 + 等级
struct EnchantData {
    std::int8_t id{0};
    std::int8_t level{1};
};

// EnchantmentHelper.getEnchantmentDatas：
// 遍历登记表，取第一个满足 min <= level <= max 的等级（从 maxLevel 往下找）
[[nodiscard]] inline std::vector<EnchantData> enchantment_datas(std::int32_t power,
                                                                std::int16_t item_id,
                                                                bool allow_treasure) {
    std::vector<EnchantData> out;
    const bool book = is_book(item_id);
    for (const auto& def : kEnchantments) {
        if (def.treasure && !allow_treasure) {
            continue;
        }
        // canApplyAtEnchantingTable(stack) || (book && isAllowedOnBooks())
        // Forge 的 Item.isAllowedOnBooks 默认 true，故书能吃登记表里的任意附魔
        if (!can_apply_at_table(def.id, item_id) && !book) {
            continue;
        }
        for (std::int32_t level = def.max_level; level >= 1; --level) {
            if (power >= min_enchantability(def, level) &&
                power <= max_enchantability(def, level)) {
                out.push_back(EnchantData{def.id, static_cast<std::int8_t>(level)});
                break;
            }
        }
    }
    return out;
}

// EnchantmentHelper.removeIncompatible：踢掉与已选附魔互斥的候选
inline void remove_incompatible(std::vector<EnchantData>& candidates, std::int8_t chosen) {
    std::erase_if(candidates,
                  [chosen](const EnchantData& data) { return !can_apply_together(chosen, data.id); });
}

// EnchantmentHelper.buildEnchantmentList（= ItemStack.addEnchantment 的随机附魔，
// 也就是 enchant_randomly / enchant_with_levels / 附魔台三处的共同内核）
[[nodiscard]] inline std::vector<EnchantData> build_enchantment_list(world::gen::JavaRandom& rand,
                                                                     std::int16_t item_id,
                                                                     std::int32_t level,
                                                                     bool allow_treasure) {
    std::vector<EnchantData> out;
    const auto enchantability = item_enchantability(item_id);
    if (enchantability <= 0) {
        return out;
    }
    // level += 1 + nextInt(i/4+1) + nextInt(i/4+1)
    level += 1 + rand.next_int(static_cast<int>(enchantability / 4 + 1)) +
             rand.next_int(static_cast<int>(enchantability / 4 + 1));
    // f = (nextFloat() + nextFloat() - 1) * 0.15；level = round(level + level*f)，钳到 >= 1
    const float f = (rand.next_float() + rand.next_float() - 1.0F) * 0.15F;
    const auto adjusted = static_cast<std::int32_t>(
        std::lround(static_cast<float>(level) + static_cast<float>(level) * f));
    level = std::max(adjusted, 1);

    auto candidates = enchantment_datas(level, item_id, allow_treasure);
    if (candidates.empty()) {
        return out;
    }

    // 第一次挑选：按 weight 加权
    {
        std::vector<std::int32_t> weights;
        weights.reserve(candidates.size());
        for (const auto& data : candidates) {
            weights.push_back(weight_of(data.id));
        }
        out.push_back(weighted_pick(rand, candidates, weights));
    }

    // while (nextInt(50) <= level)：继续叠加，每次把 level 减半
    while (rand.next_int(50) <= level) {
        remove_incompatible(candidates, out.back().id);
        if (candidates.empty()) {
            break;
        }
        std::vector<std::int32_t> weights;
        weights.reserve(candidates.size());
        for (const auto& data : candidates) {
            weights.push_back(weight_of(data.id));
        }
        out.push_back(weighted_pick(rand, candidates, weights));
        level /= 2;
    }
    return out;
}

// EnchantmentHelper.calcItemStackEnchantability：附魔台三选一的书架等级
// enchant_num 0 = 最便宜的一格，1 = 中间，2 = 最贵
[[nodiscard]] inline std::int32_t calc_item_stack_enchantability(world::gen::JavaRandom& rand,
                                                                 std::int16_t item_id,
                                                                 std::int32_t enchant_num,
                                                                 std::int32_t power) {
    const auto enchantability = item_enchantability(item_id);
    if (enchantability <= 0) {
        return 0;
    }
    power = std::min(power, 15);
    const std::int32_t j = rand.next_int(8) + 1 + (power >> 1) + rand.next_int(power + 1);
    if (enchant_num == 0) {
        return std::max(j / 3, 1);
    }
    if (enchant_num == 1) {
        return j * 2 / 3 + 1;
    }
    return std::max(j, power * 2);
}

}  // namespace cyane::item::enchant
