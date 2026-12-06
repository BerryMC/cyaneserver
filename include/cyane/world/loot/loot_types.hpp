#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::loot {

// 1.12.2 原版随机值区间（RandomValueRange 逐行转写）
// generate_int = MathHelper.getInt(rand, floor(min), floor(max))
// generate_float = MathHelper.nextFloat(rand, min, max)
struct RandomValueRange {
    float min{0.0f};
    float max{0.0f};

    constexpr RandomValueRange() noexcept = default;
    constexpr explicit RandomValueRange(float value) noexcept : min(value), max(value) {}
    constexpr RandomValueRange(float lo, float hi) noexcept : min(lo), max(hi) {}

    [[nodiscard]] int generate_int(gen::JavaRandom& rand) const noexcept {
        const int lo = static_cast<int>(std::floor(min));
        const int hi = static_cast<int>(std::floor(max));
        return lo >= hi ? lo : rand.next_int(hi - lo + 1) + lo;
    }

    [[nodiscard]] float generate_float(gen::JavaRandom& rand) const noexcept {
        return rand.next_float() * (max - min) + min;
    }

    [[nodiscard]] bool is_in_range(int value) const noexcept {
        return static_cast<float>(value) <= max && static_cast<float>(value) >= min;
    }
};

// 1.12.2 原版掉落上下文（LootContext 的服务端可用子集）
// 实体/世界对象在 C++ 侧按值语义传递，这里只保留掉落判定真正用到的字段。
struct LootContext {
    float luck{0.0f};
    int looting_modifier{0};   // EntityLivingBase.getLootingModifier
    bool killer_is_player{false};
    bool has_living_killer{false};
    // entity_properties 用：被掉落实体（"this"）的状态
    bool entity_on_fire{false};
};

// 1.12.2 原版掉落条件（LootCondition 的已实现子类，按 tag 分派）
class LootCondition {
public:
    enum class Kind : std::uint8_t {
        RandomChance,
        RandomChanceWithLooting,
        KilledByPlayer,
        EntityOnFire,
        // 未实现的 tag：一律判定失败，绝不当作"恒真"
        Unsupported,
    };

    Kind kind{Kind::RandomChance};
    float chance{0.0f};
    float looting_multiplier{0.0f};
    // KilledByPlayer.inverse：EntityHasProperty 同款取反语义
    bool inverse{false};

    [[nodiscard]] bool test(gen::JavaRandom& rand, const LootContext& ctx) const noexcept {
        switch (kind) {
            case Kind::RandomChance:
                return rand.next_float() < chance;
            case Kind::RandomChanceWithLooting:
                return rand.next_float() < chance + static_cast<float>(ctx.looting_modifier) * looting_multiplier;
            case Kind::KilledByPlayer:
                return ctx.killer_is_player != inverse;
            case Kind::EntityOnFire:
                return ctx.entity_on_fire != inverse;
            case Kind::Unsupported:
                return false;
        }
        return false;
    }
};

// ItemStack.addEnchantment：同 id 覆盖等级，否则追加。放在共享载荷里，写时复制。
inline void append_enchantment(item::ItemStack& stack, std::int8_t id, std::int8_t level) {
    auto payload = stack.extra != nullptr ? std::make_shared<item::ItemExtra>(*stack.extra)
                                          : std::make_shared<item::ItemExtra>();
    for (auto& entry : payload->enchants) {
        if (entry.id == id) {
            entry.level = level;
            stack.extra = std::move(payload);
            return;
        }
    }
    payload->enchants.push_back(item::EnchantedEntry{id, level});
    stack.extra = std::move(payload);
}

// 1.12.2 原版掉落函数（LootFunction 的已实现子类）
class LootFunction {
public:
    enum class Kind : std::uint8_t {
        SetCount,       // set_count
        SetData,        // set_data：直接写 metadata
        SetDamage,      // set_damage：按比例产生磨损（floor((1-x) * maxDamage)）
        LootingEnchant, // looting_enchant
        Smelt,          // furnace_smelt：掉落物替换为熔炼产物
        EnchantRandomly,    // enchant_randomly
        EnchantWithLevels,  // enchant_with_levels
        Noop,           // 已识别但依赖未实现的子系统（NBT/属性）
    };

    Kind kind{Kind::SetCount};
    RandomValueRange count{1.0f};
    int limit{0};
    std::int16_t smelt_result{-1};  // Smelt 用：加载期由熔炉配方解析出的产物 id
    std::vector<std::int8_t> enchantments;  // EnchantRandomly 的白名单（空 = 任意）
    std::vector<LootCondition> conditions;

    // apply：对齐 vanilla 各 LootFunction.apply
    void apply(item::ItemStack& stack, gen::JavaRandom& rand, const LootContext& ctx) const noexcept {
        switch (kind) {
            case Kind::SetCount: {
                // SetCount 不截断到 64；超过堆叠上限由调用方拆堆（LootEntryItem 同）
                const int value = count.generate_int(rand);
                stack.count = static_cast<std::uint8_t>(value < 0 ? 0 : (value > 255 ? 255 : value));
                break;
            }
            case Kind::SetData:
                stack.damage = static_cast<std::int16_t>(count.generate_int(rand));
                break;
            case Kind::SetDamage: {
                // SetDamage.apply：f = 1 - generateFloat；damage = floor(f * maxDamage)
                const int max = item::max_damage(stack.id);
                if (max <= 0) break;  // 不可损坏物品原样返回
                const float f = 1.0f - count.generate_float(rand);
                stack.damage = static_cast<std::int16_t>(std::floor(f * static_cast<float>(max)));
                break;
            }
            case Kind::EnchantRandomly: {
                // EnchantRandomly.apply：空书也吃任意附魔；选中后等级在
                // [minLevel, maxLevel] 里随机，书本转成附魔书(403)
                std::int32_t chosen = -1;
                if (!enchantments.empty()) {
                    chosen = enchantments[static_cast<std::size_t>(
                        rand.next_int(static_cast<int>(enchantments.size())))];
                } else {
                    std::vector<std::int8_t> candidates;
                    candidates.reserve(item::enchant::kEnchantments.size());
                    const bool book = item::enchant::is_book(stack.id);
                    for (const auto& def : item::enchant::kEnchantments) {
                        if (book || item::enchant::can_apply_at_table(def.id, stack.id)) {
                            candidates.push_back(def.id);
                        }
                    }
                    if (candidates.empty()) {
                        break;
                    }
                    chosen = candidates[static_cast<std::size_t>(
                        rand.next_int(static_cast<int>(candidates.size())))];
                }
                const auto* def = item::enchant::find_def(static_cast<std::int8_t>(chosen));
                if (def == nullptr) {
                    break;
                }
                const auto level = rand.next_int(def->max_level) + 1;
                if (item::enchant::is_book(stack.id)) {
                    stack.id = item::kEnchantedBookItem;
                }
                append_enchantment(stack, static_cast<std::int8_t>(chosen),
                                   static_cast<std::int8_t>(level));
                break;
            }
            case Kind::EnchantWithLevels: {
                // EnchantmentHelper.addRandomEnchantment(rand, stack, randomLevel.generateInt(rand), isTreasure)
                const auto list =
                    item::enchant::build_enchantment_list(rand, stack.id, count.generate_int(rand), limit != 0);
                for (const auto& data : list) {
                    append_enchantment(stack, data.id, data.level);
                }
                break;
            }
            case Kind::Noop:
                break;
            case Kind::Smelt: {
                // vanilla Smelt.apply：换成熔炼产物并保留数量；无配方则原样返回
                if (smelt_result >= 0) {
                    stack.id = smelt_result;
                    stack.damage = 0;
                }
                break;
            }
            case Kind::LootingEnchant: {
                if (!ctx.has_living_killer) break;
                if (ctx.looting_modifier == 0) break;
                const float amount = static_cast<float>(ctx.looting_modifier) * count.generate_float(rand);
                const int grown = static_cast<int>(stack.count) + static_cast<int>(std::lround(amount));
                stack.count = static_cast<std::uint8_t>(grown < 0 ? 0 : (grown > 255 ? 255 : grown));
                if (limit != 0 && stack.count > limit) {
                    stack.count = static_cast<std::uint8_t>(limit);
                }
                break;
            }
        }
    }
};

[[nodiscard]] inline bool test_all_conditions(const std::vector<LootCondition>& conditions,
                                              gen::JavaRandom& rand, const LootContext& ctx) noexcept {
    for (const auto& condition : conditions) {
        if (!condition.test(rand, ctx)) return false;
    }
    return true;
}

}  // namespace cyane::world::loot
