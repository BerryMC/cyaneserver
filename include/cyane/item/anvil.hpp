#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/item/durability.hpp"
#include "cyane/item/enchant_combat.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::item::anvil {

// 铁砧里的一个物品堆：ItemStack + 1.12.2 随物品走的两个 NBT 标签
// （RepairCost = ItemStack.getRepairCost；display.Name = ItemStack.setStackDisplayName）
struct Stack {
    ItemStack item{};
    std::int32_t repair_cost{0};
    std::string display_name{};

    [[nodiscard]] bool empty() const noexcept { return item.empty(); }
};

// ContainerRepair 的字段：槽 0 = 待修复物品、槽 1 = 材料/牺牲品、槽 2 = 结果
struct State {
    Stack input{};
    Stack material{};
    Stack output{};
    std::int32_t maximum_cost{0};
    std::int32_t material_cost{0};
    std::string repaired_name{};
};

// 取走结果时铁砧方块的磨损（BlockAnvil.DAMAGE 递增；> 2 方块消失）
enum class Wear : std::uint8_t { none, degrade, destroy };
// StringUtils.isBlank
[[nodiscard]] constexpr bool is_blank(std::string_view text) noexcept {
    return std::ranges::all_of(text, [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
    });
}

// Enchantment.Rarity → 铁砧附魔成本：COMMON 1 / UNCOMMON 2 / RARE 4 / VERY_RARE 8
// （EnchantDef::weight 即 Rarity 的权重 10/5/2/1）
[[nodiscard]] constexpr std::int32_t rarity_cost(std::int8_t enchant_id) noexcept {
    switch (enchant::weight_of(enchant_id)) {
        case 10: return 1;
        case 5: return 2;
        case 2: return 4;
        case 1: return 8;
        default: return 0;
    }
}

// ToolMaterial.getRepairItemStack / ArmorMaterial.getRepairItem（0 = 该物品没有修复材料）
[[nodiscard]] constexpr std::int16_t repair_material(std::int16_t item_id) noexcept {
    switch (item_id) {
        // 木：木板；石：圆石
        case 268: case 269: case 270: case 271: case 290: return 5;
        case 272: case 273: case 274: case 275: case 291: return 4;
        // 铁 / 钻石 / 金
        case 256: case 257: case 258: case 267: case 292: return 265;
        case 276: case 277: case 278: case 279: case 293: return 264;
        case 283: case 284: case 285: case 286: case 294: return 266;
        // 皮革 / 锁链 / 铁 / 钻石 / 金
        case 298: case 299: case 300: case 301: return 334;
        case 302: case 303: case 304: case 305: return 265;
        case 306: case 307: case 308: case 309: return 265;
        case 310: case 311: case 312: case 313: return 264;
        case 314: case 315: case 316: case 317: return 266;
        default: return 0;
    }
}

// Item.getIsRepairable：材料槽物品 == 该物品的修复材料（Item 基类返回 false）
[[nodiscard]] constexpr bool is_repairable(std::int16_t to_repair, std::int16_t repair) noexcept {
    const auto material = repair_material(to_repair);
    return material != 0 && material == repair;
}

// EnchantmentHelper.getEnchantments：附魔书读 StoredEnchantments，其余读 ench。
// 这里的 ItemExtra 两者共用一个列表，语义等价
[[nodiscard]] inline std::vector<EnchantedEntry> enchantments_of(const ItemStack& stack) {
    return stack.extra != nullptr ? stack.extra->enchants : std::vector<EnchantedEntry>{};
}

// EnchantmentHelper.setEnchantments：按 map 顺序重写 ench（未知 id 丢弃，空则清掉标签）
inline void set_enchantments(const std::vector<EnchantedEntry>& map, ItemStack& stack) {
    auto payload = std::make_shared<ItemExtra>();
    for (const auto& entry : map) {
        if (enchant::find_def(entry.id) != nullptr) {
            payload->enchants.push_back(entry);
        }
    }
    if (payload->enchants.empty()) {
        stack.extra.reset();
    } else {
        stack.extra = std::move(payload);
    }
}

// ContainerRepair.updateRepairOutput：槽 0/1 变化后重算结果槽与 maximumCost。
// 1.12.2 的成本 = RepairCost(槽0) + RepairCost(槽1) + i，其中 i = 材料数 + 耐久合并 2
// + 冲突附魔各 1 + 接受的附魔 (rarityCost * level) + 重命名 1
inline void update_repair_output(State& state, bool creative) {
    const Stack& left = state.input;
    state.maximum_cost = 1;
    std::int32_t i = 0;
    std::int32_t j = 0;
    std::int32_t k = 0;

    if (left.empty()) {
        state.output = Stack{};
        state.maximum_cost = 0;
        return;
    }

    Stack result = left;
    const Stack& right = state.material;
    std::vector<EnchantedEntry> map = enchantments_of(left.item);
    j += left.repair_cost + (right.empty() ? 0 : right.repair_cost);
    state.material_cost = 0;
    bool book = false;

    if (!right.empty()) {
        book = right.item.id == kEnchantedBookItem && !enchantments_of(right.item).empty();

        if (is_damageable(result.item) && is_repairable(left.item.id, right.item.id)) {
            // 材料修复：每份材料回 maxDamage/4 点耐久
            std::int32_t chunk = std::min(static_cast<std::int32_t>(result.item.damage),
                                          max_damage(result.item.id) / 4);
            if (chunk <= 0) {
                state.output = Stack{};
                state.maximum_cost = 0;
                return;
            }
            std::int32_t used = 0;
            for (; chunk > 0 && used < static_cast<std::int32_t>(right.item.count); ++used) {
                set_damage(result.item, static_cast<std::int32_t>(result.item.damage) - chunk);
                ++i;
                chunk = std::min(static_cast<std::int32_t>(result.item.damage),
                                 max_damage(result.item.id) / 4);
            }
            state.material_cost = used;
        } else {
            if (!book && (left.item.id != right.item.id || !is_damageable(result.item))) {
                state.output = Stack{};
                state.maximum_cost = 0;
                return;
            }

            if (is_damageable(result.item) && !book) {
                // 合并两件同类可损坏物品：剩余耐久相加，再补 maxDamage 的 12%
                const std::int32_t left_left = max_damage(left.item.id) - left.item.damage;
                const std::int32_t right_left = max_damage(right.item.id) - right.item.damage;
                const std::int32_t bonus = right_left + max_damage(result.item.id) * 12 / 100;
                std::int32_t merged = max_damage(result.item.id) - (left_left + bonus);
                merged = std::max(merged, 0);
                if (merged < result.item.damage) {
                    set_damage(result.item, merged);
                    i += 2;
                }
            }

            bool any_accepted = false;
            bool any_rejected = false;
            for (const auto& entry : enchantments_of(right.item)) {
                const auto id = entry.id;
                if (enchant::find_def(id) == nullptr) {
                    continue;  // enchantment1 != null
                }
                const auto existing = std::ranges::find_if(
                    map, [id](const EnchantedEntry& e) { return e.id == id; });
                const std::int32_t cur = existing != map.end() ? existing->level : 0;
                std::int32_t level = entry.level;
                level = cur == level ? level + 1 : std::max(level, cur);
                bool applicable = enchant::can_apply_at_table(id, left.item.id);
                if (creative || left.item.id == kEnchantedBookItem) {
                    applicable = true;
                }
                for (const auto& other : map) {
                    if (other.id != id && !enchant::can_apply_together(id, other.id)) {
                        applicable = false;
                        ++i;
                    }
                }
                if (!applicable) {
                    any_rejected = true;
                    continue;
                }
                any_accepted = true;
                level = std::min(level, static_cast<std::int32_t>(enchant::find_def(id)->max_level));
                if (existing != map.end()) {
                    existing->level = static_cast<std::int8_t>(level);  // LinkedHashMap.put 原地改
                } else {
                    map.push_back(EnchantedEntry{id, static_cast<std::int8_t>(level)});
                }
                std::int32_t cost = rarity_cost(id);
                if (book) {
                    cost = std::max(1, cost / 2);
                }
                i += cost * level;
                if (left.item.count > 1) {
                    i = 40;
                }
            }
            if (any_rejected && !any_accepted) {
                state.output = Stack{};
                state.maximum_cost = 0;
                return;
            }
        }
    }

    if (is_blank(state.repaired_name)) {
        if (!left.display_name.empty()) {
            k = 1;
            i += k;
            result.display_name.clear();
        }
    } else if (state.repaired_name != left.display_name) {
        k = 1;
        i += k;
        result.display_name = state.repaired_name;
    }

    state.maximum_cost = j + i;
    if (i <= 0) {
        result = Stack{};
    }
    if (k == i && k > 0 && state.maximum_cost >= 40) {
        state.maximum_cost = 39;
    }
    if (state.maximum_cost >= 40 && !creative) {
        result = Stack{};
    }

    if (!result.empty()) {
        std::int32_t cost = result.repair_cost;
        if (!right.empty() && cost < right.repair_cost) {
            cost = right.repair_cost;
        }
        if (k != i || k == 0) {
            cost = cost * 2 + 1;
        }
        result.repair_cost = cost;
        set_enchantments(map, result.item);
    }
    state.output = result;
}

// 结果槽 Slot.canTakeStack
[[nodiscard]] constexpr bool can_take(const State& state, int experience_level,
                                      bool creative) noexcept {
    return (creative || experience_level >= state.maximum_cost) && state.maximum_cost > 0 &&
           !state.output.empty();
}

// 结果槽 Slot.onTake：扣等级、清槽 0、按 materialCost 扣槽 1、maximumCost 归零，
// 并掷铁砧磨损（0.12）。调用方须先取走 state.output（这里会清空它），并负责方块磨损的落地：
// Wear::degrade 时把 BlockAnvil.DAMAGE + 1，超过 2 则方块消失（Wear::destroy）
[[nodiscard]] inline Wear take_result(State& state, int& experience_level, bool creative,
                                      world::gen::JavaRandom& rand) {
    if (!creative) {
        experience_level -= state.maximum_cost;
    }
    state.input = Stack{};
    if (state.material_cost > 0) {
        auto& material = state.material;
        if (!material.empty() && material.item.count > state.material_cost) {
            material.item.count =
                static_cast<std::uint8_t>(material.item.count - state.material_cost);
        } else {
            material = Stack{};
        }
    } else {
        state.material = Stack{};
    }
    state.maximum_cost = 0;
    state.output = Stack{};
    return (!creative && rand.next_float() < 0.12f) ? Wear::degrade : Wear::none;
}

// ContainerRepair.updateItemName：改名后重算
inline void update_item_name(State& state, std::string_view name, bool creative) {
    state.repaired_name = std::string{name};
    if (!state.output.empty()) {
        if (is_blank(name)) {
            state.output.display_name.clear();
        } else {
            state.output.display_name = state.repaired_name;
        }
    }
    update_repair_output(state, creative);
}

}  // namespace cyane::item::anvil
