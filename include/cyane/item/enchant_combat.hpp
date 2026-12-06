#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "cyane/item/enchantment.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item::enchant {

// 生物类别（EnumCreatureAttribute）：决定亡灵杀手 / 节肢杀手是否生效
enum class Creature : std::uint8_t { undefined, undead, arthropod, illager };

// 取某件物品上某个附魔的等级（没有则 0）——EnchantmentHelper.getEnchantmentLevel
[[nodiscard]] inline std::int32_t level_of(const ItemStack& stack, std::int8_t id) noexcept {
    if (stack.extra == nullptr) {
        return 0;
    }
    for (const auto& entry : stack.extra->enchants) {
        if (entry.id == id) {
            return entry.level;
        }
    }
    return 0;
}

// 从一组装备里取最高的某附魔等级（EnchantmentHelper.getMaxEnchantmentLevel）
[[nodiscard]] inline std::int32_t max_level_of(const std::vector<ItemStack>& stacks,
                                                std::int8_t id) noexcept {
    std::int32_t best = 0;
    for (const auto& stack : stacks) {
        best = std::max(best, level_of(stack, id));
    }
    return best;
}

// EnchantmentDamage.calcDamageByCreature：伤害类附魔的加成
//   锋利(16)：1.0 + max(0, level-1) * 0.5
//   亡灵杀手(17)：对 UNDEAD 为 level * 2.5
//   节肢杀手(18)：对 ARTHROPOD 为 level * 2.5
[[nodiscard]] inline float damage_bonus(const ItemStack& weapon, Creature creature) noexcept {
    const auto sharpness = level_of(weapon, 16);
    const auto smite = level_of(weapon, 17);
    const auto bane = level_of(weapon, 18);
    float bonus = 0.0f;
    if (sharpness > 0) {
        bonus += 1.0f + static_cast<float>(std::max(0, sharpness - 1)) * 0.5f;
    }
    if (smite > 0 && creature == Creature::undead) {
        bonus += static_cast<float>(smite) * 2.5f;
    }
    if (bane > 0 && creature == Creature::arthropod) {
        bonus += static_cast<float>(bane) * 2.5f;
    }
    return bonus;
}

// EnchantmentSweepingEdge.getSweepingDamageRatio：1 - 1/(level+1)
[[nodiscard]] constexpr float sweeping_ratio(std::int32_t level) noexcept {
    return level > 0 ? 1.0f - 1.0f / static_cast<float>(level + 1) : 0.0f;
}

// 伤害来源分类（DamageSource 的判定位）——保护类附魔按来源给不同权重
struct DamageSource {
    bool fire{false};
    bool fall{false};
    bool explosion{false};
    bool projectile{false};
    bool magic{false};    // canHarmInCreative：保护类不给减免
    bool unblockable{false};  // 无视护甲
};

// EnchantmentProtection.calcModifierDamage：按保护类型给附魔减免点数
[[nodiscard]] inline std::int32_t protection_modifier(const std::vector<ItemStack>& armor,
                                                       const DamageSource& source) noexcept {
    if (source.magic) {
        return 0;
    }
    // 0=all 1=fire 2=fall 3=explosion 4=projectile（与 kEnchantments 的前五项一致）
    std::int32_t total = 0;
    for (const auto& stack : armor) {
        if (stack.extra == nullptr) {
            continue;
        }
        for (const auto& entry : stack.extra->enchants) {
            const auto id = static_cast<std::int32_t>(entry.id);
            const auto level = static_cast<std::int32_t>(entry.level);
            if (id == 0) {
                total += level;
            } else if (id == 1 && source.fire) {
                total += level * 2;
            } else if (id == 2 && source.fall) {
                total += level * 3;
            } else if (id == 3 && source.explosion) {
                total += level * 2;
            } else if (id == 4 && source.projectile) {
                total += level * 2;
            }
        }
    }
    return total;
}

// CombatRules.getDamageAfterMagicAbsorb：damage * (1 - clamp(modifier, 0, 20) / 25)
[[nodiscard]] inline float damage_after_magic_absorb(float damage,
                                                      float modifier) noexcept {
    const float f = std::clamp(modifier, 0.0f, 20.0f);
    return damage * (1.0f - f / 25.0f);
}

// CombatRules.getDamageAfterAbsorb：护甲与韧性减免
//   f  = 2 + toughness/4
//   f1 = clamp(armor - damage/f, armor*0.2, 20)
//   damage * (1 - f1/25)
[[nodiscard]] inline float damage_after_absorb(float damage, float armor,
                                                float toughness) noexcept {
    const float f = 2.0f + toughness / 4.0f;
    const float f1 = std::clamp(armor - damage / f, armor * 0.2f, 20.0f);
    return damage * (1.0f - f1 / 25.0f);
}

// EnchantmentThorns.shouldHit / getDamage
[[nodiscard]] inline bool thorns_should_hit(std::int32_t level, world::gen::JavaRandom& rand) {
    if (level <= 0) {
        return false;
    }
    return rand.next_float() < 0.15f * static_cast<float>(level);
}

[[nodiscard]] inline std::int32_t thorns_damage(std::int32_t level, world::gen::JavaRandom& rand) {
    return level > 10 ? level - 10 : 1 + rand.next_int(4);
}

}  // namespace cyane::item::enchant