#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

#include "cyane/item/item_tools.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item::enchant {

// EnumEnchantmentType：决定哪些物品可以附上某个魔咒
enum class Type : std::uint8_t {
    all,
    armor,
    armor_feet,
    armor_legs,
    armor_chest,
    armor_head,
    weapon,       // ItemSword
    digger,       // ItemTool（镐/斧/锹）
    fishing_rod,
    breakable,    // isDamageable
    bow,
};

// 单个附魔的数据（对齐原版 Enchantment 子类的构造参数与方法体）
struct EnchantDef {
    std::int8_t id{0};
    std::string_view name;
    Type type{Type::all};
    std::int8_t weight{10};      // Enchantment.Rarity 的 weight：COMMON 10 / UNCOMMON 5 / RARE 2 / VERY_RARE 1
    std::int8_t max_level{1};
    // getMinEnchantability(l) = base + per * (l - 1)
    // getMaxEnchantability(l) = getMinEnchantability(l) + span
    std::int16_t base{0};
    std::int16_t per{0};
    std::int16_t span{0};
    bool treasure{false};
};

// Enchantment.REGISTRY 的 30 项（id 与原版一致：0..10 / 16..22 / 32..35 / 48..51 / 61..62 / 70..71）
inline constexpr std::array<EnchantDef, 30> kEnchantments{{
    {0, "protection", Type::armor, 10, 4, 1, 20, 20},
    {1, "fire_protection", Type::armor, 5, 4, 10, 12, 12},
    {2, "feather_falling", Type::armor, 5, 4, 5, 10, 10},
    {3, "blast_protection", Type::armor, 2, 4, 5, 12, 12},
    {4, "projectile_protection", Type::armor, 5, 4, 3, 15, 15},
    {5, "respiration", Type::armor_head, 2, 3, 10, 10, 30},
    {6, "aqua_affinity", Type::armor_head, 2, 1, 1, 0, 40},
    {7, "thorns", Type::armor_chest, 1, 3, 10, 20, 50},
    {8, "depth_strider", Type::armor_feet, 2, 3, 10, 10, 15},
    {9, "frost_walker", Type::armor_feet, 2, 2, 10, 10, 15, true},
    {10, "binding_curse", Type::all, 1, 1, 25, 0, 25, true},
    {16, "sharpness", Type::weapon, 10, 5, 1, 11, 20},
    {17, "smite", Type::weapon, 5, 5, 5, 8, 20},
    {18, "bane_of_arthropods", Type::weapon, 5, 5, 5, 8, 20},
    {19, "knockback", Type::weapon, 5, 2, 5, 20, 50},
    {20, "fire_aspect", Type::weapon, 2, 2, 10, 20, 50},
    {21, "looting", Type::weapon, 2, 3, 15, 9, 50},
    {22, "sweeping", Type::weapon, 2, 3, 5, 9, 15},
    {32, "efficiency", Type::digger, 10, 5, 1, 10, 50},
    {33, "silk_touch", Type::digger, 1, 1, 15, 0, 50},
    {34, "unbreaking", Type::breakable, 5, 3, 5, 8, 50},
    {35, "fortune", Type::digger, 2, 3, 15, 9, 50},
    {48, "power", Type::bow, 10, 5, 1, 10, 15},
    {49, "punch", Type::bow, 2, 2, 12, 20, 25},
    {50, "flame", Type::bow, 2, 1, 20, 0, 30},
    {51, "infinity", Type::bow, 1, 1, 20, 0, 30},
    {61, "luck_of_the_sea", Type::fishing_rod, 2, 3, 15, 9, 50},
    {62, "lure", Type::fishing_rod, 2, 3, 15, 9, 50},
    {70, "mending", Type::breakable, 2, 1, 25, 25, 50, true},
    {71, "vanishing_curse", Type::all, 1, 1, 25, 0, 25, true},
}};

[[nodiscard]] constexpr const EnchantDef* find_def(std::int8_t id) noexcept {
    for (const auto& def : kEnchantments) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

[[nodiscard]] constexpr std::int32_t min_enchantability(const EnchantDef& def,
                                                         std::int32_t level) noexcept {
    return static_cast<std::int32_t>(def.base) +
           static_cast<std::int32_t>(def.per) * (level - 1);
}

[[nodiscard]] constexpr std::int32_t max_enchantability(const EnchantDef& def,
                                                         std::int32_t level) noexcept {
    return min_enchantability(def, level) + static_cast<std::int32_t>(def.span);
}

// 物品分类：以原版 id 段判定（1.12.2 的 id 是稳定的）
//   盔甲 298..317：(id - 298) / 4 → LEATHER/CHAIN/IRON/DIAMOND/GOLD，(id - 298) % 4 → 头/胸/腿/靴
//   剑 267/268/272/276/283、工具见 item::tool_info
[[nodiscard]] constexpr bool is_armor(std::int16_t item_id) noexcept {
    return item_id >= 298 && item_id <= 317;
}

[[nodiscard]] constexpr int armor_slot(std::int16_t item_id) noexcept {
    // EntityEquipmentSlot 顺序：HEAD=0 CHEST=1 LEGS=2 FEET=3（原版 armorType 的 index）
    return (item_id - 298) % 4;
}

[[nodiscard]] inline bool is_sword(std::int16_t item_id) noexcept {
    const auto info = tool_of(item_id);
    return info.kind == ToolKind::sword;
}

// ItemTool = 镐/斧/锹（不含剑与剪刀）
[[nodiscard]] inline bool is_tool(std::int16_t item_id) noexcept {
    const auto info = tool_of(item_id);
    return info.kind == ToolKind::pickaxe || info.kind == ToolKind::axe ||
           info.kind == ToolKind::shovel;
}

[[nodiscard]] constexpr bool is_bow(std::int16_t item_id) noexcept { return item_id == 261; }
[[nodiscard]] constexpr bool is_fishing_rod(std::int16_t item_id) noexcept {
    return item_id == 346;
}
// Items.BOOK（附魔书为空书附魔的载体）
[[nodiscard]] constexpr bool is_book(std::int16_t item_id) noexcept { return item_id == 340; }
// WEARABLE：盔甲 / 鞘翅 / 头颅 / 南瓜
[[nodiscard]] constexpr bool is_wearable(std::int16_t item_id) noexcept {
    return is_armor(item_id) || item_id == 443 /*elytra*/ || item_id == 397 /*skull*/ ||
           item_id == 86 /*pumpkin*/;
}

// EnumEnchantmentType.canEnchantItem
[[nodiscard]] constexpr bool type_matches(Type type, std::int16_t item_id) noexcept {
    switch (type) {
        case Type::all:
            return true;
        case Type::armor:
            return is_armor(item_id);
        case Type::armor_feet:
            return is_armor(item_id) && armor_slot(item_id) == 3;
        case Type::armor_legs:
            return is_armor(item_id) && armor_slot(item_id) == 2;
        case Type::armor_chest:
            return is_armor(item_id) && armor_slot(item_id) == 1;
        case Type::armor_head:
            return is_armor(item_id) && armor_slot(item_id) == 0;
        case Type::weapon:
            return is_sword(item_id);
        case Type::digger:
            return is_tool(item_id);
        case Type::fishing_rod:
            return is_fishing_rod(item_id);
        case Type::breakable:
            return max_damage(item_id) > 0;
        case Type::bow:
            return is_bow(item_id);
    }
    return false;
}

// Enchantment.canApplyAtEnchantingTable：默认走 type 判定，
// 子类覆盖：斧可吃伤害类与效率，剪刀可吃效率，盔甲类无视 type（thorns/unbreaking）
[[nodiscard]] inline bool can_apply_at_table(std::int8_t enchant_id,
                                                 std::int16_t item_id) noexcept {
    const auto* def = find_def(enchant_id);
    if (def == nullptr) {
        return false;
    }
    if (type_matches(def->type, item_id)) {
        return true;
    }
    // EnchantmentDamage.canApply：ItemAxe 也吃伤害类
    if (enchant_id >= 16 && enchant_id <= 18) {
        return tool_of(item_id).kind == ToolKind::axe;
    }
    // EnchantmentDigging.canApply：剪刀也吃效率
    if (enchant_id == 32) {
        return tool_of(item_id).kind == ToolKind::shears;
    }
    // EnchantmentThorns.canApply：任意盔甲
    if (enchant_id == 7) {
        return is_armor(item_id);
    }
    // EnchantmentDurability.canApply：任何可损坏物品
    if (enchant_id == 34) {
        return max_damage(item_id) > 0;
    }
    return false;
}

// Enchantment.isCompatibleWith：两边的 canApplyTogether 都为真
[[nodiscard]] constexpr bool can_apply_together(std::int8_t a, std::int8_t b) noexcept {
    if (a == b) {
        return false;  // Enchantment.canApplyTogether 基类：this != ench
    }
    // EnchantmentDamage：同族互斥（三类伤害附魔不共存）
    const bool a_damage = a >= 16 && a <= 18;
    const bool b_damage = b >= 16 && b <= 18;
    if (a_damage && b_damage) {
        return false;
    }
    // EnchantmentUntouching ↔ EnchantmentLootBonus（精准采集与时运）
    if ((a == 33 && b == 35) || (a == 35 && b == 33)) {
        return false;
    }
    // EnchantmentArrowInfinite ↔ EnchantmentMending
    if ((a == 51 && b == 70) || (a == 70 && b == 51)) {
        return false;
    }
    // EnchantmentFrostWalker ↔ EnchantmentWaterWalker
    if ((a == 9 && b == 8) || (a == 8 && b == 9)) {
        return false;
    }
    // EnchantmentProtection：同 protectionType 互斥；不同时只有涉及 FALL 的可以共存
    const bool a_prot = a <= 4;
    const bool b_prot = b <= 4;
    if (a_prot && b_prot) {
        return a == 2 || b == 2;
    }
    return true;
}

// 名字（可带 minecraft: 前缀）-> 附魔 id；未知返回 -1
[[nodiscard]] constexpr std::int32_t enchantment_id_by_name(std::string_view name) noexcept {
    constexpr std::string_view kPrefix = "minecraft:";
    if (name.starts_with(kPrefix)) {
        name.remove_prefix(kPrefix.size());
    }
    for (const auto& def : kEnchantments) {
        if (def.name == name) {
            return def.id;
        }
    }
    return -1;
}

[[nodiscard]] constexpr bool is_treasure(std::int8_t enchant_id) noexcept {
    const auto* def = find_def(enchant_id);
    return def != nullptr && def->treasure;
}

[[nodiscard]] constexpr std::int32_t weight_of(std::int8_t enchant_id) noexcept {
    const auto* def = find_def(enchant_id);
    return def == nullptr ? 0 : static_cast<std::int32_t>(def->weight);
}

// Item.getItemEnchantability：工具/剑取材质，盔甲取 ArmorMaterial
[[nodiscard]] inline std::int32_t item_enchantability(std::int16_t item_id) noexcept {
    if (is_armor(item_id)) {
        // LEATHER 15 / CHAIN 12 / IRON 9 / DIAMOND 10 / GOLD 25
        constexpr std::array<std::int32_t, 5> kArmorEnchantability{15, 12, 9, 10, 25};
        return kArmorEnchantability[static_cast<std::size_t>((item_id - 298) / 4)];
    }
    if (is_sword(item_id) || is_tool(item_id)) {
        // ToolMaterial.getEnchantability：WOOD 15 / STONE 5 / IRON 14 / DIAMOND 10 / GOLD 22
        // 按原版 id 段判定（ToolTier 没有 gold 档，不能从中推材质）
        switch (item_id) {
            case 268: case 269: case 270: case 271: case 290: return 15;  // 木
            case 272: case 273: case 274: case 275: case 291: return 5;   // 石
            case 256: case 257: case 258: case 267: case 292: return 14;  // 铁
            case 276: case 277: case 278: case 279: case 293: return 10;  // 钻石
            case 283: case 284: case 285: case 286: case 294: return 22;  // 金
            default: return 0;
        }
    }
    if (is_bow(item_id) || is_fishing_rod(item_id) || is_book(item_id)) {
        return 1;
    }
    return 0;
}

// 加权随机（WeightedRandom.getRandomItem）：nextInt(totalWeight) 后逐个扣减
template <typename T>
[[nodiscard]] T weighted_pick(world::gen::JavaRandom& rand, const std::vector<T>& items,
                              const std::vector<std::int32_t>& weights) {
    std::int32_t total = 0;
    for (const auto weight : weights) {
        total += weight;
    }
    auto choice = rand.next_int(total);
    for (std::size_t i = 0; i < items.size(); ++i) {
        choice -= weights[i];
        if (choice < 0) {
            return items[i];
        }
    }
    return items.back();
}

}  // namespace cyane::item::enchant
