#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "cyane/item/enchant_combat.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item {

inline constexpr std::int8_t kUnbreaking = 34;
inline constexpr std::int8_t kMending = 70;

// ItemStack.isItemStackDamageable：空堆叠或 maxDamage <= 0 不可损坏
[[nodiscard]] constexpr bool is_damageable(const ItemStack& stack) noexcept {
    return !stack.empty() && max_damage(stack.id) > 0;
}

// ItemStack.isItemDamaged（Item.isDamaged：itemDamage > 0）
[[nodiscard]] constexpr bool is_damaged(const ItemStack& stack) noexcept {
    return is_damageable(stack) && stack.damage > 0;
}

// Item.setDamage：负值钳到 0。1.12.2 的 itemDamage 是 int，这里只有 int16，
// 上限 32767 远超所有物品的 maxDamage（≤ 1561），不影响损坏判定
inline void set_damage(ItemStack& stack, int damage) noexcept {
    stack.damage = static_cast<std::int16_t>(std::clamp(damage, 0, 32767));
}

// ItemStack.attemptDamageItem 的返回条件：damage > maxDamage。
// 1.12.2 用的是严格大于——damage == maxDamage 时物品还能再用一次
[[nodiscard]] constexpr bool is_broken(const ItemStack& stack) noexcept {
    return is_damageable(stack) && stack.damage > max_damage(stack.id);
}

// EnchantmentDurability.negateDamage：盔甲先 60% 直通（不减免），
// 其余按 rand.nextInt(level + 1) > 0 判定（等级 L 的减免概率 = L / (L + 1)）
[[nodiscard]] inline bool negate_damage(const ItemStack& stack, int level,
                                        world::gen::JavaRandom& rand) {
    if (enchant::is_armor(stack.id) && rand.next_float() < 0.6f) {
        return false;
    }
    return rand.next_int(level + 1) > 0;
}

// ItemStack.attemptDamageItem：unbreaking 逐点抵消。返回是否真的掉了耐久
// （全部被抵消或不可损坏时为 false；物品是否已损坏用 is_broken 判断）
[[nodiscard]] inline bool attempt_damage(ItemStack& stack, int amount,
                                         world::gen::JavaRandom& rand) {
    if (!is_damageable(stack)) {
        return false;
    }
    if (amount > 0) {
        const int level = enchant::level_of(stack, kUnbreaking);
        int negated = 0;
        for (int k = 0; level > 0 && k < amount; ++k) {
            if (negate_damage(stack, level, rand)) {
                ++negated;
            }
        }
        amount -= negated;
        if (amount <= 0) {
            return false;
        }
    }
    set_damage(stack, static_cast<int>(stack.damage) + amount);
    return true;
}

// ItemStack.damageItem：创造模式不掉；损坏后 shrink(1) 并把 itemDamage 归零。
// 返回是否损坏（破损音效/粒子与统计由调用方处理）
[[nodiscard]] inline bool damage_item(ItemStack& stack, int amount, world::gen::JavaRandom& rand,
                                      bool creative) {
    if (creative || !attempt_damage(stack, amount, rand)) {
        return false;
    }
    if (!is_broken(stack)) {
        return false;
    }
    if (stack.count <= 1) {
        stack = ItemStack::air();
    } else {
        --stack.count;
        stack.damage = 0;
    }
    return true;
}

// Item.onBlockDestroyed：挖掉一个方块时主手物品的消耗量（1.12.2 不看工具是否对口）
//   ItemTool（镐/斧/锹）：服务端且方块硬度 != 0 → 1
//   ItemSword：硬度 != 0 → 2
//   ItemShears：服务端无条件 → 1
//   其余物品走 Item 基类（返回 false）→ 0
[[nodiscard]] inline int block_break_damage(std::int16_t item_id, float block_hardness) noexcept {
    const auto kind = tool_of(item_id).kind;
    if (kind == ToolKind::shears) {
        return 1;
    }
    if (block_hardness == 0.0f) {
        return 0;
    }
    if (kind == ToolKind::sword) {
        return 2;
    }
    return (kind == ToolKind::pickaxe || kind == ToolKind::axe || kind == ToolKind::shovel) ? 1 : 0;
}

// PlayerInteractionManager.tryHarvestBlock：非创造模式下对主手物品调用 onBlockDestroyed
[[nodiscard]] inline bool damage_on_block_broken(ItemStack& held, float block_hardness,
                                                 world::gen::JavaRandom& rand, bool creative) {
    return damage_item(held, block_break_damage(held.id, block_hardness), rand, creative);
}

// Item.hitEntity：ItemSword 1、ItemTool 2、ItemHoe 1，其余（Item 基类返回 false）0
[[nodiscard]] inline int hit_entity_damage(std::int16_t item_id) noexcept {
    switch (tool_of(item_id).kind) {
        case ToolKind::sword:
            return 1;
        case ToolKind::pickaxe:
        case ToolKind::axe:
        case ToolKind::shovel:
            return 2;
        default:
            return is_hoe(item_id) ? 1 : 0;
    }
}

// EntityPlayer.attackTargetEntityWithCurrentItem → ItemStack.hitEntity
[[nodiscard]] inline bool damage_on_hit_entity(ItemStack& held, world::gen::JavaRandom& rand,
                                               bool creative) {
    return damage_item(held, hit_entity_damage(held.id), rand, creative);
}

// InventoryPlayer.damageArmor：damage / 4，不足 1 按 1；每件 ItemArmor 扣 (int)damage
[[nodiscard]] constexpr int armor_damage_amount(float damage) noexcept {
    const float quarter = damage / 4.0f;
    return static_cast<int>(quarter < 1.0f ? 1.0f : quarter);
}

// EntityPlayer.damageArmor → InventoryPlayer.damageArmor：逐件扣（仅 ItemArmor 参与）。
// 返回损坏的件数
template <typename Armor>
[[nodiscard]] std::size_t damage_armor(Armor& armor, float damage, world::gen::JavaRandom& rand,
                                       bool creative) {
    const int amount = armor_damage_amount(damage);
    std::size_t broken = 0;
    for (auto& piece : armor) {
        if (enchant::is_armor(piece.id) && damage_item(piece, amount, rand, creative)) {
            ++broken;
        }
    }
    return broken;
}

// EntityPlayer.damageShield：damage >= 3 时盾牌扣 1 + floor(damage)
[[nodiscard]] inline int shield_damage_amount(float damage) noexcept {
    return damage >= 3.0f ? 1 + static_cast<int>(std::floor(damage)) : 0;
}

// EntityLivingBase.attackEntityFrom：铁砧/下落方块砸中时头盔扣
// (int)(amount * 4 + rand.nextFloat() * amount * 2)
[[nodiscard]] inline int falling_block_helmet_damage(float amount, world::gen::JavaRandom& rand) {
    return static_cast<int>(amount * 4.0f + rand.next_float() * amount * 2.0f);
}

// EntityXPOrb.onCollideWithPlayer 的经验修补：
//   i = min(xpValue * 2, itemDamage)；xpValue -= i / 2；itemDamage -= i
// 返回消耗的经验（i / 2），xp_value 就地扣减
[[nodiscard]] inline int apply_mending(ItemStack& stack, int& xp_value) noexcept {
    if (xp_value <= 0 || !is_damaged(stack) || enchant::level_of(stack, kMending) <= 0) {
        return 0;
    }
    const int repaired = std::min(xp_value * 2, static_cast<int>(stack.damage));
    set_damage(stack, static_cast<int>(stack.damage) - repaired);
    const int used = repaired / 2;
    xp_value -= used;
    return used;
}

// EnchantmentHelper.getEnchantedItem(MENDING, entity)：从装备里收集带 mending 的物品，
// 随机取一件（getRNG().nextInt(size)）。传入顺序 = Enchantment.getEntityEquipment：
// 主手、副手、头、胸、腿、脚
[[nodiscard]] inline ItemStack* pick_mending_item(std::initializer_list<ItemStack*> equipment,
                                                 world::gen::JavaRandom& rand) {
    std::array<ItemStack*, 6> found{};
    std::size_t count = 0;
    for (auto* stack : equipment) {
        if (stack != nullptr && !stack->empty() && enchant::level_of(*stack, kMending) > 0 &&
            count < found.size()) {
            found[count++] = stack;
        }
    }
    return count == 0 ? nullptr
                      : found[static_cast<std::size_t>(rand.next_int(static_cast<int>(count)))];
}

}  // namespace cyane::item
