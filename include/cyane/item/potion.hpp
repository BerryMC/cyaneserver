#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/core/bytes.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/world/nbt.hpp"

// 原版来源（1.12.2，逐条转写）：
//   potion/Potion.java          registerPotions / isReady / getLiquidColor / isBadEffect / shouldRender
//   init/MobEffects.java        静态字段顺序 = 注册顺序
//   potion/PotionType.java      registerPotionTypes（nextPotionTypeId 从 0 递增，empty 占 0）
//   potion/PotionUtils.java     getPotionFromItem / getPotionTypeFromNBT / getColor / CustomPotionEffects
//   potion/PotionEffect.java    read/writeCustomPotionEffectToNBT
//   potion/PotionHelper.java    init()：酿造转化表 + isReagent / hasConversions / doReaction
//   util/datafix/fixes/PotionItems.java  1.8 旧 damage → Potion 标签
namespace cyane::item::potion {

// ---------------------------------------------------------------- MobEffect

struct AttributeModifier {
    std::string_view attribute{};  // SharedMonsterAttributes 名；空 = 该效果无属性修饰
    std::string_view uuid{};
    double amount{0.0};
    std::int32_t operation{0};     // 0 = 加算、1 = 基础倍率、2 = 总倍率
    double bonus_per_level{0.0};   // PotionAttackDamage 覆盖 amount（力量 3.0 / 虚弱 -4.0）
};

struct MobEffect {
    std::int32_t id{0};
    std::string_view name{};         // 注册名
    std::string_view unlocalized{};  // setPotionName
    bool bad{false};                 // isBadEffect
    std::int32_t liquid_color{0};    // getLiquidColor
    std::int32_t icon_index{-1};     // statusIconIndex = x + y * 8；-1 = hasStatusIcon() 为 false
    double effectiveness{1.0};
    bool beneficial{false};
    bool instant{false};             // PotionHealth 子类（瞬间治疗/伤害/饱食）
    AttributeModifier modifier{};
};

// Potion.registerPotions 的注册 id（1..27 连续，无跳号）
inline constexpr std::int32_t kSpeed = 1;
inline constexpr std::int32_t kSlowness = 2;
inline constexpr std::int32_t kHaste = 3;
inline constexpr std::int32_t kMiningFatigue = 4;
inline constexpr std::int32_t kStrength = 5;
inline constexpr std::int32_t kInstantHealth = 6;
inline constexpr std::int32_t kInstantDamage = 7;
inline constexpr std::int32_t kJumpBoost = 8;
inline constexpr std::int32_t kNausea = 9;
inline constexpr std::int32_t kRegeneration = 10;
inline constexpr std::int32_t kResistance = 11;
inline constexpr std::int32_t kFireResistance = 12;
inline constexpr std::int32_t kWaterBreathing = 13;
inline constexpr std::int32_t kInvisibility = 14;
inline constexpr std::int32_t kBlindness = 15;
inline constexpr std::int32_t kNightVision = 16;
inline constexpr std::int32_t kHunger = 17;
inline constexpr std::int32_t kWeakness = 18;
inline constexpr std::int32_t kPoison = 19;
inline constexpr std::int32_t kWither = 20;
inline constexpr std::int32_t kHealthBoost = 21;
inline constexpr std::int32_t kAbsorption = 22;
inline constexpr std::int32_t kSaturation = 23;
inline constexpr std::int32_t kGlowing = 24;
inline constexpr std::int32_t kLevitation = 25;
inline constexpr std::int32_t kLuck = 26;
inline constexpr std::int32_t kUnluck = 27;

[[nodiscard]] constexpr MobEffect make_effect(std::int32_t id, std::string_view name,
                                             std::string_view unlocalized, bool bad, std::int32_t color,
                                             std::int32_t icon_x, std::int32_t icon_y,
                                             double effectiveness, bool beneficial, bool instant,
                                             AttributeModifier modifier = {}) noexcept {
    return MobEffect{id,
                     name,
                     unlocalized,
                     bad,
                     color,
                     icon_x < 0 ? -1 : icon_x + icon_y * 8,
                     effectiveness,
                     beneficial,
                     instant,
                     modifier};
}

inline constexpr std::string_view kAttrMovementSpeed = "generic.movementSpeed";
inline constexpr std::string_view kAttrAttackSpeed = "generic.attackSpeed";
inline constexpr std::string_view kAttrAttackDamage = "generic.attackDamage";
inline constexpr std::string_view kAttrMaxHealth = "generic.maxHealth";
inline constexpr std::string_view kAttrLuck = "generic.luck";

// 顺序 = Potion.registerPotions 的 REGISTRY.register 调用顺序（id 1..27）
inline constexpr std::array<MobEffect, 27> kMobEffects{{
    make_effect(kSpeed, "speed", "effect.moveSpeed", false, 8171462, 0, 0, 1.0, true, false,
                {kAttrMovementSpeed, "91AEAA56-376B-4498-935B-2F7F68070635", 0.20000000298023224, 2, 0.0}),
    make_effect(kSlowness, "slowness", "effect.moveSlowdown", true, 5926017, 1, 0, 0.5, false, false,
                {kAttrMovementSpeed, "7107DE5E-7CE8-4030-940E-514C1F160890", -0.15000000596046448, 2, 0.0}),
    make_effect(kHaste, "haste", "effect.digSpeed", false, 14270531, 2, 0, 1.5, true, false,
                {kAttrAttackSpeed, "AF8B6E3F-3328-4C0A-AA36-5BA2BB9DBEF3", 0.10000000149011612, 2, 0.0}),
    make_effect(kMiningFatigue, "mining_fatigue", "effect.digSlowDown", true, 4866583, 3, 0, 0.5, false,
                false,
                {kAttrAttackSpeed, "55FCED67-E92A-486E-9800-B47F202C4386", -0.10000000149011612, 2, 0.0}),
    make_effect(kStrength, "strength", "effect.damageBoost", false, 9643043, 4, 0, 1.0, true, false,
                {kAttrAttackDamage, "648D7064-6A60-4F59-8ABE-C2C23A6DD7A9", 0.0, 0, 3.0}),
    make_effect(kInstantHealth, "instant_health", "effect.heal", false, 16262179, -1, 0, 1.0, true, true),
    make_effect(kInstantDamage, "instant_damage", "effect.harm", true, 4393481, -1, 0, 0.5, true, true),
    make_effect(kJumpBoost, "jump_boost", "effect.jump", false, 2293580, 2, 1, 1.0, true, false),
    make_effect(kNausea, "nausea", "effect.confusion", true, 5578058, 3, 1, 0.25, false, false),
    make_effect(kRegeneration, "regeneration", "effect.regeneration", false, 13458603, 7, 0, 0.25, true,
                false),
    make_effect(kResistance, "resistance", "effect.resistance", false, 10044730, 6, 1, 1.0, true, false),
    make_effect(kFireResistance, "fire_resistance", "effect.fireResistance", false, 14981690, 7, 1, 1.0,
                true, false),
    make_effect(kWaterBreathing, "water_breathing", "effect.waterBreathing", false, 3035801, 0, 2, 1.0,
                true, false),
    make_effect(kInvisibility, "invisibility", "effect.invisibility", false, 8356754, 0, 1, 1.0, true,
                false),
    make_effect(kBlindness, "blindness", "effect.blindness", true, 2039587, 5, 1, 0.25, false, false),
    make_effect(kNightVision, "night_vision", "effect.nightVision", false, 2039713, 4, 1, 1.0, true, false),
    make_effect(kHunger, "hunger", "effect.hunger", true, 5797459, 1, 1, 0.5, false, false),
    make_effect(kWeakness, "weakness", "effect.weakness", true, 4738376, 5, 0, 0.5, false, false,
                {kAttrAttackDamage, "22653B89-116E-49DC-9B6B-9971489B5BE5", 0.0, 0, -4.0}),
    make_effect(kPoison, "poison", "effect.poison", true, 5149489, 6, 0, 0.25, false, false),
    make_effect(kWither, "wither", "effect.wither", true, 3484199, 1, 2, 0.25, false, false),
    make_effect(kHealthBoost, "health_boost", "effect.healthBoost", false, 16284963, 7, 2, 1.0, true, false,
                {kAttrMaxHealth, "5D6F0BA2-1186-46AC-B896-C61C5CEE99CC", 4.0, 0, 0.0}),
    make_effect(kAbsorption, "absorption", "effect.absorption", false, 2445989, 2, 2, 1.0, true, false),
    make_effect(kSaturation, "saturation", "effect.saturation", false, 16262179, -1, 0, 1.0, false, true),
    make_effect(kGlowing, "glowing", "effect.glowing", false, 9740385, 4, 2, 1.0, false, false),
    make_effect(kLevitation, "levitation", "effect.levitation", true, 13565951, 3, 2, 0.5, false, false),
    make_effect(kLuck, "luck", "effect.luck", false, 3381504, 5, 2, 1.0, true, false,
                {kAttrLuck, "03C3C89D-7037-4B42-869F-B146BCB64D2E", 1.0, 0, 0.0}),
    make_effect(kUnluck, "unluck", "effect.unluck", true, 12624973, 6, 2, 0.5, false, false,
                {kAttrLuck, "CC5AF142-2BD2-4215-B636-2605AED11727", -1.0, 0, 0.0}),
}};

// Potion.getPotionById：未注册 id 返回 null
[[nodiscard]] constexpr const MobEffect* mob_effect_by_id(std::int32_t id) noexcept {
    if (id < 1 || id > static_cast<std::int32_t>(kMobEffects.size())) {
        return nullptr;
    }
    return &kMobEffects[static_cast<std::size_t>(id - 1)];
}

[[nodiscard]] constexpr const MobEffect* mob_effect_by_name(std::string_view name) noexcept {
    const auto found = std::ranges::find(kMobEffects, name, &MobEffect::name);
    return found != kMobEffects.end() ? &*found : nullptr;
}

[[nodiscard]] constexpr bool is_instant(std::int32_t effect_id) noexcept {
    const auto* effect = mob_effect_by_id(effect_id);
    return effect != nullptr && effect->instant;
}

// Potion.getAttributeModifierAmount：amount * (amplifier + 1)；
// PotionAttackDamage（力量/虚弱）改用 bonusPerLevel * (amplifier + 1)
[[nodiscard]] constexpr double attribute_modifier_amount(const MobEffect& effect,
                                                        std::int32_t amplifier) noexcept {
    const double levels = static_cast<double>(amplifier + 1);
    return effect.modifier.bonus_per_level != 0.0 ? effect.modifier.bonus_per_level * levels
                                                  : effect.modifier.amount * levels;
}

// Potion.isReady（+ PotionHealth.isReady：duration >= 1）
[[nodiscard]] constexpr bool is_ready(std::int32_t effect_id, std::int32_t duration,
                                      std::int32_t amplifier) noexcept {
    const auto every = [&](std::int32_t base) {
        const std::int32_t interval = base >> (amplifier & 31);  // Java 的 int 移位按 &31
        return interval > 0 ? duration % interval == 0 : true;
    };
    switch (effect_id) {
        case kRegeneration: return every(50);
        case kPoison: return every(25);
        case kWither: return every(40);
        case kHunger: return true;
        case kInstantHealth:
        case kInstantDamage:
        case kSaturation: return duration >= 1;
        default: return false;
    }
}

// Potion.shouldRender / shouldRenderInvText / shouldRenderHUD：基类恒 true，1.12.2 无子类覆盖
[[nodiscard]] constexpr bool should_render(const MobEffect&) noexcept { return true; }
[[nodiscard]] constexpr bool should_render_inv_text(const MobEffect&) noexcept { return true; }
[[nodiscard]] constexpr bool should_render_hud(const MobEffect&) noexcept { return true; }
[[nodiscard]] constexpr bool has_status_icon(const MobEffect& effect) noexcept {
    return effect.icon_index >= 0;
}
// Potion.getGuiSortColor
[[nodiscard]] constexpr std::int32_t gui_sort_color(const MobEffect& effect) noexcept {
    return effect.liquid_color;
}

// -------------------------------------------------------------- PotionEffect

struct PotionEffect {
    std::int32_t id{0};  // MobEffect id
    std::int32_t duration{0};
    std::int32_t amplifier{0};
    bool ambient{false};
    bool show_particles{true};

    friend constexpr bool operator==(const PotionEffect&, const PotionEffect&) = default;
};

// PotionEffect.readCustomPotionEffectFromNBT：Id 无效则整条丢弃（返回 nullopt）
[[nodiscard]] inline std::optional<PotionEffect> read_custom_effect(const world::nbt::Value& tag) noexcept {
    const auto scalar_of = [&tag](std::string_view key) -> std::int64_t {
        const auto* value = tag.find(key);
        return value == nullptr ? 0 : value->scalar().value_or(0);
    };
    const auto id = static_cast<std::int32_t>(scalar_of("Id") & 0xFF);
    if (mob_effect_by_id(id) == nullptr) {
        return std::nullopt;
    }
    const auto amplifier = static_cast<std::int32_t>(scalar_of("Amplifier"));
    const auto* particles = tag.find("ShowParticles");
    return PotionEffect{
        id,
        static_cast<std::int32_t>(scalar_of("Duration")),
        amplifier < 0 ? 0 : amplifier,
        scalar_of("Ambient") != 0,
        // hasKey("ShowParticles", 1)：只有 TAG_Byte 存在时才读，否则默认 true
        particles == nullptr || !particles->is(world::nbt::Tag::i8) ? true : particles->scalar().value_or(0) != 0,
    };
}

// PotionEffect.writeCustomPotionEffectToNBT（1.12.2 没有 ShowIcon 字段）
[[nodiscard]] inline world::nbt::Value make_custom_effect_nbt(const PotionEffect& effect) {
    world::nbt::Compound fields;
    fields.emplace_back("Id", world::nbt::make_i8(static_cast<std::int8_t>(effect.id)));
    fields.emplace_back("Amplifier", world::nbt::make_i8(static_cast<std::int8_t>(effect.amplifier)));
    fields.emplace_back("Duration", world::nbt::make_i32(effect.duration));
    fields.emplace_back("Ambient", world::nbt::make_i8(effect.ambient ? 1 : 0));
    fields.emplace_back("ShowParticles", world::nbt::make_i8(effect.show_particles ? 1 : 0));
    return world::nbt::make_compound(std::move(fields));
}

// PotionUtils.addCustomPotionEffectToList
[[nodiscard]] inline std::vector<PotionEffect> read_custom_effects(const world::nbt::Value& tag) {
    std::vector<PotionEffect> effects;
    const auto* list_value = tag.find("CustomPotionEffects");
    if (list_value == nullptr || !list_value->is(world::nbt::Tag::list)) {
        return effects;
    }
    const auto* list = list_value->get_if<world::nbt::List>();
    if (list == nullptr) {
        return effects;
    }
    for (const auto& element : *list) {
        if (!element.is(world::nbt::Tag::compound)) {
            continue;
        }
        if (auto effect = read_custom_effect(element)) {
            effects.push_back(*effect);
        }
    }
    return effects;
}

// ---------------------------------------------------------------- PotionType

struct PotionType {
    std::string_view name{};       // 注册名
    std::string_view base_name{};  // getNamePrefixed 用；空 = 用注册名（vanilla 的 null）
    std::array<PotionEffect, 1> effects{};
    std::uint8_t effect_count{0};
};

// PotionType.registerPotionTypes 的注册 id（nextPotionTypeId 从 0 起，empty = 0）。
// 与 MobEffect 同名的 id 加 kType 前缀区分（如 kNightVision 效果 / kTypeNightVision 药水）。
inline constexpr std::int32_t kEmpty = 0;
inline constexpr std::int32_t kTypeWater = 1;
inline constexpr std::int32_t kTypeMundane = 2;
inline constexpr std::int32_t kTypeThick = 3;
inline constexpr std::int32_t kTypeAwkward = 4;
inline constexpr std::int32_t kTypeNightVision = 5;
inline constexpr std::int32_t kTypeLongNightVision = 6;
inline constexpr std::int32_t kTypeInvisibility = 7;
inline constexpr std::int32_t kTypeLongInvisibility = 8;
inline constexpr std::int32_t kTypeLeaping = 9;
inline constexpr std::int32_t kTypeLongLeaping = 10;
inline constexpr std::int32_t kTypeStrongLeaping = 11;
inline constexpr std::int32_t kTypeFireResistance = 12;
inline constexpr std::int32_t kTypeLongFireResistance = 13;
inline constexpr std::int32_t kTypeSwiftness = 14;
inline constexpr std::int32_t kTypeLongSwiftness = 15;
inline constexpr std::int32_t kTypeStrongSwiftness = 16;
inline constexpr std::int32_t kTypeSlowness = 17;
inline constexpr std::int32_t kTypeLongSlowness = 18;
inline constexpr std::int32_t kTypeWaterBreathing = 19;
inline constexpr std::int32_t kTypeLongWaterBreathing = 20;
inline constexpr std::int32_t kTypeHealing = 21;
inline constexpr std::int32_t kTypeStrongHealing = 22;
inline constexpr std::int32_t kTypeHarming = 23;
inline constexpr std::int32_t kTypeStrongHarming = 24;
inline constexpr std::int32_t kTypePoison = 25;
inline constexpr std::int32_t kTypeLongPoison = 26;
inline constexpr std::int32_t kTypeStrongPoison = 27;
inline constexpr std::int32_t kTypeRegeneration = 28;
inline constexpr std::int32_t kTypeLongRegeneration = 29;
inline constexpr std::int32_t kTypeStrongRegeneration = 30;
inline constexpr std::int32_t kTypeStrength = 31;
inline constexpr std::int32_t kTypeLongStrength = 32;
inline constexpr std::int32_t kTypeStrongStrength = 33;
inline constexpr std::int32_t kTypeWeakness = 34;
inline constexpr std::int32_t kTypeLongWeakness = 35;
inline constexpr std::int32_t kTypeLuck = 36;

[[nodiscard]] constexpr PotionType make_type(std::string_view name, std::string_view base_name) noexcept {
    return PotionType{name, base_name, {}, 0};
}

[[nodiscard]] constexpr PotionType make_type(std::string_view name, std::string_view base_name,
                                            PotionEffect effect) noexcept {
    return PotionType{name, base_name, {effect}, 1};
}

// 顺序 = registerPotionType 调用顺序（下标即注册 id）；1.12.2 每种药水最多 1 个效果
inline constexpr std::array<PotionType, 37> kPotionTypes{{
    make_type("empty", {}),
    make_type("water", {}),
    make_type("mundane", {}),
    make_type("thick", {}),
    make_type("awkward", {}),
    make_type("night_vision", {}, PotionEffect{kNightVision, 3600, 0, false, true}),
    make_type("long_night_vision", "night_vision", PotionEffect{kNightVision, 9600, 0, false, true}),
    make_type("invisibility", {}, PotionEffect{kInvisibility, 3600, 0, false, true}),
    make_type("long_invisibility", "invisibility", PotionEffect{kInvisibility, 9600, 0, false, true}),
    make_type("leaping", {}, PotionEffect{kJumpBoost, 3600, 0, false, true}),
    make_type("long_leaping", "leaping", PotionEffect{kJumpBoost, 9600, 0, false, true}),
    make_type("strong_leaping", "leaping", PotionEffect{kJumpBoost, 1800, 1, false, true}),
    make_type("fire_resistance", {}, PotionEffect{kFireResistance, 3600, 0, false, true}),
    make_type("long_fire_resistance", "fire_resistance", PotionEffect{kFireResistance, 9600, 0, false, true}),
    make_type("swiftness", {}, PotionEffect{kSpeed, 3600, 0, false, true}),
    make_type("long_swiftness", "swiftness", PotionEffect{kSpeed, 9600, 0, false, true}),
    make_type("strong_swiftness", "swiftness", PotionEffect{kSpeed, 1800, 1, false, true}),
    make_type("slowness", {}, PotionEffect{kSlowness, 1800, 0, false, true}),
    make_type("long_slowness", "slowness", PotionEffect{kSlowness, 4800, 0, false, true}),
    make_type("water_breathing", {}, PotionEffect{kWaterBreathing, 3600, 0, false, true}),
    make_type("long_water_breathing", "water_breathing", PotionEffect{kWaterBreathing, 9600, 0, false, true}),
    make_type("healing", {}, PotionEffect{kInstantHealth, 1, 0, false, true}),
    make_type("strong_healing", "healing", PotionEffect{kInstantHealth, 1, 1, false, true}),
    make_type("harming", {}, PotionEffect{kInstantDamage, 1, 0, false, true}),
    make_type("strong_harming", "harming", PotionEffect{kInstantDamage, 1, 1, false, true}),
    make_type("poison", {}, PotionEffect{kPoison, 900, 0, false, true}),
    make_type("long_poison", "poison", PotionEffect{kPoison, 1800, 0, false, true}),
    make_type("strong_poison", "poison", PotionEffect{kPoison, 432, 1, false, true}),
    make_type("regeneration", {}, PotionEffect{kRegeneration, 900, 0, false, true}),
    make_type("long_regeneration", "regeneration", PotionEffect{kRegeneration, 1800, 0, false, true}),
    make_type("strong_regeneration", "regeneration", PotionEffect{kRegeneration, 450, 1, false, true}),
    make_type("strength", {}, PotionEffect{kStrength, 3600, 0, false, true}),
    make_type("long_strength", "strength", PotionEffect{kStrength, 9600, 0, false, true}),
    make_type("strong_strength", "strength", PotionEffect{kStrength, 1800, 1, false, true}),
    make_type("weakness", {}, PotionEffect{kWeakness, 1800, 0, false, true}),
    make_type("long_weakness", "weakness", PotionEffect{kWeakness, 4800, 0, false, true}),
    make_type("luck", "luck", PotionEffect{kLuck, 6000, 0, false, true}),
}};

[[nodiscard]] constexpr const PotionType* potion_type_by_id(std::int32_t id) noexcept {
    if (id < 0 || id >= static_cast<std::int32_t>(kPotionTypes.size())) {
        return nullptr;
    }
    return &kPotionTypes[static_cast<std::size_t>(id)];
}

// 接受裸名与 "minecraft:xxx"（ResourceLocation 默认域）
[[nodiscard]] constexpr const PotionType* find_potion_type(std::string_view name) noexcept {
    constexpr std::string_view kPrefix = "minecraft:";
    if (name.starts_with(kPrefix)) {
        name.remove_prefix(kPrefix.size());
    }
    const auto found = std::ranges::find(kPotionTypes, name, &PotionType::name);
    return found != kPotionTypes.end() ? &*found : nullptr;
}

[[nodiscard]] constexpr std::int32_t potion_type_id(const PotionType& type) noexcept {
    return static_cast<std::int32_t>(&type - kPotionTypes.data());
}

[[nodiscard]] constexpr std::span<const PotionEffect> effects_of(const PotionType& type) noexcept {
    return {type.effects.data(), type.effect_count};
}

// PotionType.getNamePrefixed
[[nodiscard]] inline std::string name_prefixed(const PotionType& type, std::string_view prefix) {
    return std::string{prefix} +
           std::string{type.base_name.empty() ? type.name : type.base_name};
}

// PotionType.hasInstantEffect
[[nodiscard]] constexpr bool has_instant_effect(const PotionType& type) noexcept {
    for (const auto& effect : effects_of(type)) {
        if (is_instant(effect.id)) {
            return true;
        }
    }
    return false;
}

// PotionUtils.getPotionColorFromEffectList 的默认色 / PotionTypes.EMPTY 的色
inline constexpr std::int32_t kDefaultEffectColor = 3694022;
inline constexpr std::int32_t kEmptyPotionColor = 16253176;

// PotionUtils.getPotionColorFromEffectList
[[nodiscard]] inline std::int32_t color_from_effects(std::span<const PotionEffect> effects) noexcept {
    if (effects.empty()) {
        return kDefaultEffectColor;
    }
    float red = 0.0F;
    float green = 0.0F;
    float blue = 0.0F;
    std::int32_t total = 0;
    for (const auto& effect : effects) {
        const auto* mob_effect = mob_effect_by_id(effect.id);
        if (!effect.show_particles || mob_effect == nullptr) {
            continue;
        }
        const std::int32_t color = mob_effect->liquid_color;
        const std::int32_t weight = effect.amplifier + 1;
        red += static_cast<float>(weight * ((color >> 16) & 255)) / 255.0F;
        green += static_cast<float>(weight * ((color >> 8) & 255)) / 255.0F;
        blue += static_cast<float>(weight * (color & 255)) / 255.0F;
        total += weight;
    }
    if (total == 0) {
        return 0;
    }
    const auto scale = static_cast<float>(total);
    const auto red_byte = static_cast<std::int32_t>(red / scale * 255.0F);
    const auto green_byte = static_cast<std::int32_t>(green / scale * 255.0F);
    const auto blue_byte = static_cast<std::int32_t>(blue / scale * 255.0F);
    return red_byte << 16 | green_byte << 8 | blue_byte;
}

// PotionUtils.getPotionColor
[[nodiscard]] constexpr std::int32_t potion_color(std::int32_t type_id) noexcept {
    const auto* type = potion_type_by_id(type_id);
    if (type == nullptr || type_id == kEmpty) {
        return kEmptyPotionColor;
    }
    return color_from_effects(effects_of(*type));
}

// ------------------------------------------------------------------ 物品 id

inline constexpr std::int16_t kGunpowderItem = 289;
inline constexpr std::int16_t kRedstoneItem = 331;
inline constexpr std::int16_t kGlowstoneDustItem = 348;
inline constexpr std::int16_t kFishItem = 349;
inline constexpr std::int16_t kSugarItem = 353;
inline constexpr std::int16_t kGhastTearItem = 370;
inline constexpr std::int16_t kNetherWartItem = 372;
inline constexpr std::int16_t kPotionItem = 373;
inline constexpr std::int16_t kGlassBottleItem = 374;
inline constexpr std::int16_t kSpiderEyeItem = 375;
inline constexpr std::int16_t kFermentedSpiderEyeItem = 376;
inline constexpr std::int16_t kBlazePowderItem = 377;
inline constexpr std::int16_t kMagmaCreamItem = 378;
inline constexpr std::int16_t kSpeckledMelonItem = 382;
inline constexpr std::int16_t kGoldenCarrotItem = 396;
inline constexpr std::int16_t kRabbitFootItem = 414;
inline constexpr std::int16_t kDragonBreathItem = 437;
inline constexpr std::int16_t kSplashPotionItem = 438;
inline constexpr std::int16_t kLingeringPotionItem = 441;
inline constexpr std::int16_t kPufferfishDamage = 3;  // ItemFishFood.FishType.PUFFERFISH

// PotionHelper.addContainer 的三个药水容器物品
[[nodiscard]] constexpr bool is_potion_container(std::int16_t item_id) noexcept {
    return item_id == kPotionItem || item_id == kSplashPotionItem || item_id == kLingeringPotionItem;
}

// ContainerBrewingStand.Potion.canHoldPotion / VanillaBrewingRecipe.isInput
[[nodiscard]] constexpr bool can_hold_potion(std::int16_t item_id) noexcept {
    return is_potion_container(item_id) || item_id == kGlassBottleItem;
}

// ItemPotion.setMaxStackSize(1)；其余物品沿用项目统一的 64
[[nodiscard]] constexpr std::uint8_t max_stack_size(std::int16_t item_id) noexcept {
    return is_potion_container(item_id) ? 1 : item::kMaxStack;
}

// ItemStack 没有 NBT 槽：药水类型用 damage 承载，取值 = PotionType 注册 id（0 = empty）。
// 线路层由 write_slot/read_slot 翻译成 NBT 的 Potion 标签（1.12.2 客户端只认 NBT）。
[[nodiscard]] constexpr std::int32_t potion_type_id_from_damage(std::int16_t damage) noexcept {
    return damage >= 0 && damage < static_cast<std::int16_t>(kPotionTypes.size()) ? damage : kEmpty;
}

// PotionUtils.getPotionFromItem（无 Potion 标签 / 非药水物品 → EMPTY）
[[nodiscard]] constexpr std::int32_t potion_type_from_item(const ItemStack& stack) noexcept {
    if (stack.empty() || !is_potion_container(stack.id)) {
        return kEmpty;
    }
    return potion_type_id_from_damage(stack.damage);
}

// PotionUtils.getPotionTypeFromNBT：标签缺失 → EMPTY；未知名字 → 注册表默认键 EMPTY
[[nodiscard]] inline std::int32_t potion_type_from_nbt(const world::nbt::Value& tag) noexcept {
    const auto* potion = tag.find("Potion");
    if (potion == nullptr) {
        return kEmpty;
    }
    const auto name = potion->text();
    if (!name) {
        return kEmpty;
    }
    const auto* type = find_potion_type(*name);
    return type == nullptr ? kEmpty : potion_type_id(*type);
}

// PotionUtils.getEffectsFromTag：药水类型自带效果 + CustomPotionEffects
[[nodiscard]] inline std::vector<PotionEffect> effects_from_nbt(const world::nbt::Value& tag) {
    std::vector<PotionEffect> effects;
    if (const auto* type = potion_type_by_id(potion_type_from_nbt(tag)); type != nullptr) {
        for (const auto& effect : effects_of(*type)) {
            effects.push_back(effect);
        }
    }
    for (auto& effect : read_custom_effects(tag)) {
        effects.push_back(effect);
    }
    return effects;
}

// PotionUtils.getColor：CustomPotionColor 优先
[[nodiscard]] inline std::int32_t color_from_nbt(const world::nbt::Value& tag) {
    if (const auto* custom = tag.find("CustomPotionColor"); custom != nullptr) {
        return static_cast<std::int32_t>(custom->scalar().value_or(0));
    }
    const auto type_id = potion_type_from_nbt(tag);
    return type_id == kEmpty ? kEmptyPotionColor : color_from_effects(effects_from_nbt(tag));
}

// ------------------------------------------------- 1.8 旧 damage（datafix）

// PotionItems.POTION_IDS：空串 = vanilla 的 null（该 meta 无对应药水）
inline constexpr std::array<std::string_view, 128> kLegacyPotionIds{{
    "water", "regeneration", "swiftness", "fire_resistance", "poison", "healing", "night_vision", "",
    "weakness", "strength", "slowness", "leaping", "harming", "water_breathing", "invisibility", "",
    "awkward", "regeneration", "swiftness", "fire_resistance", "poison", "healing", "night_vision", "",
    "weakness", "strength", "slowness", "leaping", "harming", "water_breathing", "invisibility", "",
    "thick", "strong_regeneration", "strong_swiftness", "fire_resistance", "strong_poison",
    "strong_healing", "night_vision", "", "weakness", "strong_strength", "slowness", "strong_leaping",
    "strong_harming", "water_breathing", "invisibility", "", "", "strong_regeneration",
    "strong_swiftness", "fire_resistance", "strong_poison", "strong_healing", "night_vision", "",
    "weakness", "strong_strength", "slowness", "strong_leaping", "strong_harming", "water_breathing",
    "invisibility", "", "mundane", "long_regeneration", "long_swiftness", "long_fire_resistance",
    "long_poison", "healing", "long_night_vision", "", "long_weakness", "long_strength", "long_slowness",
    "long_leaping", "harming", "long_water_breathing", "long_invisibility", "", "awkward",
    "long_regeneration", "long_swiftness", "long_fire_resistance", "long_poison", "healing",
    "long_night_vision", "", "long_weakness", "long_strength", "long_slowness", "long_leaping",
    "harming", "long_water_breathing", "long_invisibility", "", "thick", "regeneration", "swiftness",
    "long_fire_resistance", "poison", "strong_healing", "long_night_vision", "", "long_weakness",
    "strength", "long_slowness", "leaping", "strong_harming", "long_water_breathing",
    "long_invisibility", "", "", "regeneration", "swiftness", "long_fire_resistance", "poison",
    "strong_healing", "long_night_vision", "", "long_weakness", "strength", "long_slowness", "leaping",
    "strong_harming", "long_water_breathing", "long_invisibility", "",
}};

// PotionItems.fixTagCompound：POTION_IDS[damage & 127]；null 视作 "minecraft:water"
[[nodiscard]] constexpr std::int32_t legacy_potion_type_from_meta(std::int32_t meta) noexcept {
    const auto name = kLegacyPotionIds[static_cast<std::size_t>(meta & 127)];
    const auto* type = find_potion_type(name.empty() ? std::string_view{"water"} : name);
    return type == nullptr ? kEmpty : potion_type_id(*type);
}

// PotionItems：bit 16384 = 喷溅药水（旧 meta 的高标志位）
[[nodiscard]] constexpr bool legacy_meta_is_splash(std::int32_t meta) noexcept {
    return (meta & 16384) == 16384;
}

// ------------------------------------------------------------- PotionHelper

struct ContainerRecipe {
    std::int16_t input_item;
    std::int16_t reagent_item;
    std::int16_t reagent_damage;
    std::int16_t output_item;
};

struct TypeRecipe {
    std::int32_t input_type;
    std::int16_t reagent_item;
    std::int16_t reagent_damage;
    std::int32_t output_type;
};

// PotionHelper.addContainerRecipe（容器转换）
inline constexpr std::array<ContainerRecipe, 2> kContainerRecipes{{
    {kPotionItem, kGunpowderItem, 0, kSplashPotionItem},
    {kSplashPotionItem, kDragonBreathItem, 0, kLingeringPotionItem},
}};

// PotionHelper.init() 的 addMix 调用顺序
inline constexpr std::array<TypeRecipe, 49> kTypeRecipes{{
    {kTypeWater, kSpeckledMelonItem, 0, kTypeMundane},
    {kTypeWater, kGhastTearItem, 0, kTypeMundane},
    {kTypeWater, kRabbitFootItem, 0, kTypeMundane},
    {kTypeWater, kBlazePowderItem, 0, kTypeMundane},
    {kTypeWater, kSpiderEyeItem, 0, kTypeMundane},
    {kTypeWater, kSugarItem, 0, kTypeMundane},
    {kTypeWater, kMagmaCreamItem, 0, kTypeMundane},
    {kTypeWater, kGlowstoneDustItem, 0, kTypeThick},
    {kTypeWater, kRedstoneItem, 0, kTypeMundane},
    {kTypeWater, kNetherWartItem, 0, kTypeAwkward},
    {kTypeAwkward, kGoldenCarrotItem, 0, kTypeNightVision},
    {kTypeNightVision, kRedstoneItem, 0, kTypeLongNightVision},
    {kTypeNightVision, kFermentedSpiderEyeItem, 0, kTypeInvisibility},
    {kTypeLongNightVision, kFermentedSpiderEyeItem, 0, kTypeLongInvisibility},
    {kTypeInvisibility, kRedstoneItem, 0, kTypeLongInvisibility},
    {kTypeAwkward, kMagmaCreamItem, 0, kTypeFireResistance},
    {kTypeFireResistance, kRedstoneItem, 0, kTypeLongFireResistance},
    {kTypeAwkward, kRabbitFootItem, 0, kTypeLeaping},
    {kTypeLeaping, kRedstoneItem, 0, kTypeLongLeaping},
    {kTypeLeaping, kGlowstoneDustItem, 0, kTypeStrongLeaping},
    {kTypeLeaping, kFermentedSpiderEyeItem, 0, kTypeSlowness},
    {kTypeLongLeaping, kFermentedSpiderEyeItem, 0, kTypeLongSlowness},
    {kTypeSlowness, kRedstoneItem, 0, kTypeLongSlowness},
    {kTypeSwiftness, kFermentedSpiderEyeItem, 0, kTypeSlowness},
    {kTypeLongSwiftness, kFermentedSpiderEyeItem, 0, kTypeLongSlowness},
    {kTypeAwkward, kSugarItem, 0, kTypeSwiftness},
    {kTypeSwiftness, kRedstoneItem, 0, kTypeLongSwiftness},
    {kTypeSwiftness, kGlowstoneDustItem, 0, kTypeStrongSwiftness},
    {kTypeAwkward, kFishItem, kPufferfishDamage, kTypeWaterBreathing},
    {kTypeWaterBreathing, kRedstoneItem, 0, kTypeLongWaterBreathing},
    {kTypeAwkward, kSpeckledMelonItem, 0, kTypeHealing},
    {kTypeHealing, kGlowstoneDustItem, 0, kTypeStrongHealing},
    {kTypeHealing, kFermentedSpiderEyeItem, 0, kTypeHarming},
    {kTypeStrongHealing, kFermentedSpiderEyeItem, 0, kTypeStrongHarming},
    {kTypeHarming, kGlowstoneDustItem, 0, kTypeStrongHarming},
    {kTypePoison, kFermentedSpiderEyeItem, 0, kTypeHarming},
    {kTypeLongPoison, kFermentedSpiderEyeItem, 0, kTypeHarming},
    {kTypeStrongPoison, kFermentedSpiderEyeItem, 0, kTypeStrongHarming},
    {kTypeAwkward, kSpiderEyeItem, 0, kTypePoison},
    {kTypePoison, kRedstoneItem, 0, kTypeLongPoison},
    {kTypePoison, kGlowstoneDustItem, 0, kTypeStrongPoison},
    {kTypeAwkward, kGhastTearItem, 0, kTypeRegeneration},
    {kTypeRegeneration, kRedstoneItem, 0, kTypeLongRegeneration},
    {kTypeRegeneration, kGlowstoneDustItem, 0, kTypeStrongRegeneration},
    {kTypeAwkward, kBlazePowderItem, 0, kTypeStrength},
    {kTypeStrength, kRedstoneItem, 0, kTypeLongStrength},
    {kTypeStrength, kGlowstoneDustItem, 0, kTypeStrongStrength},
    {kTypeWater, kFermentedSpiderEyeItem, 0, kTypeWeakness},
    {kTypeWeakness, kRedstoneItem, 0, kTypeLongWeakness},
}};

// Ingredient.apply：同物品且 metadata 相同（fromItems 用 metadata 0）
[[nodiscard]] constexpr bool reagent_matches(std::int16_t reagent_item, std::int16_t reagent_damage,
                                            const ItemStack& stack) noexcept {
    return !stack.empty() && stack.id == reagent_item && stack.damage == reagent_damage;
}

// PotionHelper.isReagent
[[nodiscard]] constexpr bool is_reagent(const ItemStack& stack) noexcept {
    if (stack.empty()) {
        return false;
    }
    for (const auto& recipe : kContainerRecipes) {
        if (reagent_matches(recipe.reagent_item, recipe.reagent_damage, stack)) {
            return true;
        }
    }
    for (const auto& recipe : kTypeRecipes) {
        if (reagent_matches(recipe.reagent_item, recipe.reagent_damage, stack)) {
            return true;
        }
    }
    return false;
}

// PotionHelper.hasConversions：先要求输入是药水容器物品（玻璃瓶不算）
[[nodiscard]] constexpr bool has_conversions(const ItemStack& input, const ItemStack& reagent) noexcept {
    if (input.empty() || !is_potion_container(input.id)) {
        return false;
    }
    for (const auto& recipe : kContainerRecipes) {
        if (recipe.input_item == input.id &&
            reagent_matches(recipe.reagent_item, recipe.reagent_damage, reagent)) {
            return true;
        }
    }
    const auto type_id = potion_type_id_from_damage(input.damage);
    for (const auto& recipe : kTypeRecipes) {
        if (recipe.input_type == type_id &&
            reagent_matches(recipe.reagent_item, recipe.reagent_damage, reagent)) {
            return true;
        }
    }
    return false;
}

// PotionHelper.doReaction + PotionUtils.addPotionToItemStack（产物恒为 1 个的新堆叠）
[[nodiscard]] constexpr ItemStack do_reaction(const ItemStack& reagent, const ItemStack& potion_in) noexcept {
    if (potion_in.empty()) {
        return potion_in;
    }
    const auto type_id = potion_type_id_from_damage(potion_in.damage);
    for (const auto& recipe : kContainerRecipes) {
        if (recipe.input_item == potion_in.id &&
            reagent_matches(recipe.reagent_item, recipe.reagent_damage, reagent)) {
            return ItemStack{recipe.output_item, 1, static_cast<std::int16_t>(type_id)};
        }
    }
    for (const auto& recipe : kTypeRecipes) {
        if (recipe.input_type == type_id &&
            reagent_matches(recipe.reagent_item, recipe.reagent_damage, reagent)) {
            return ItemStack{potion_in.id, 1, static_cast<std::int16_t>(recipe.output_type)};
        }
    }
    return potion_in;
}

// ------------------------------------------------------------------ 线路 NBT

namespace detail {

inline void put_nbt_string(ByteWriter& out, std::string_view text) {
    out.u16(static_cast<std::uint16_t>(text.size()));
    out.bytes(ByteSpan{reinterpret_cast<const std::byte*>(text.data()), text.size()});
}

inline void put_nbt_name(ByteWriter& out, std::string_view name) {
    out.u8(static_cast<std::uint8_t>(world::nbt::Tag::string));
    put_nbt_string(out, name);
}

}  // namespace detail

// 槽位 NBT：TAG_Compound(""){ Potion: String, CustomPotionEffects: List<Compound> }；
// 两者都缺省时写 TAG_End（无标签）
inline void write_potion_nbt(ByteWriter& out, std::int32_t type_id,
                             std::span<const PotionEffect> custom_effects) {
    const auto* type = potion_type_by_id(type_id);
    if ((type == nullptr || type_id == kEmpty) && custom_effects.empty()) {
        out.u8(0);
        return;
    }
    out.u8(static_cast<std::uint8_t>(world::nbt::Tag::compound));
    detail::put_nbt_string(out, "");
    if (type != nullptr && type_id != kEmpty) {
        detail::put_nbt_name(out, "Potion");
        detail::put_nbt_string(out, std::string{"minecraft:"} + std::string{type->name});
    }
    if (!custom_effects.empty()) {
        out.u8(static_cast<std::uint8_t>(world::nbt::Tag::list));
        detail::put_nbt_string(out, "CustomPotionEffects");
        out.u8(static_cast<std::uint8_t>(world::nbt::Tag::compound));
        out.i32(static_cast<std::int32_t>(custom_effects.size()));
        for (const auto& effect : custom_effects) {
            // NBTTagList 的 compound 元素只写载荷（entries + 结束 0），
            // 不带自身的 tag 字节与名字
            out.u8(static_cast<std::uint8_t>(world::nbt::Tag::i8));
            detail::put_nbt_string(out, "Id");
            out.u8(static_cast<std::uint8_t>(effect.id));
            out.u8(static_cast<std::uint8_t>(world::nbt::Tag::i8));
            detail::put_nbt_string(out, "Amplifier");
            out.u8(static_cast<std::uint8_t>(effect.amplifier));
            out.u8(static_cast<std::uint8_t>(world::nbt::Tag::i32));
            detail::put_nbt_string(out, "Duration");
            out.i32(effect.duration);
            out.u8(static_cast<std::uint8_t>(world::nbt::Tag::i8));
            detail::put_nbt_string(out, "Ambient");
            out.u8(effect.ambient ? 1 : 0);
            out.u8(static_cast<std::uint8_t>(world::nbt::Tag::i8));
            detail::put_nbt_string(out, "ShowParticles");
            out.u8(effect.show_particles ? 1 : 0);
            out.u8(0);
        }
    }
    out.u8(0);
}

// item::write_slot 的药水感知版本：药水容器物品把类型写进 Potion 标签、damage 归零
// （PotionItems 的 1.9 修复同样把 Damage 清零）；其余物品原样委托
inline void write_slot(ByteWriter& out, const ItemStack& stack) {
    if (stack.empty()) {
        out.i16(-1);
        return;
    }
    if (!is_potion_container(stack.id) || stack.extra != nullptr) {
        item::write_slot(out, stack);
        return;
    }
    out.i16(stack.id);
    out.u8(stack.count);
    out.i16(0);
    write_potion_nbt(out, potion_type_id_from_damage(stack.damage), {});
}

// item::read_slot 的药水感知版本：Potion 标签翻译回 damage（CustomPotionEffects 因
// ItemStack 无处存放而丢弃，见报告）
[[nodiscard]] inline std::optional<ItemStack> read_slot(ByteReader& in) {
    const auto rest = in.rest();
    if (rest.size() < 2) {
        return item::read_slot(in);
    }
    const auto peeked_id = static_cast<std::int16_t>(
        static_cast<std::uint16_t>((std::to_integer<std::uint16_t>(rest[0]) << 8) |
                                   std::to_integer<std::uint16_t>(rest[1])));
    if (!is_potion_container(peeked_id)) {
        return item::read_slot(in);
    }
    const auto id = in.i16();
    const auto count = in.u8();
    const auto damage = in.i16();
    if (!id || !count || !damage || in.remaining() < 1) {
        return std::nullopt;
    }
    std::int32_t type_id = kEmpty;
    if (std::to_integer<std::uint8_t>(in.rest().front()) == 0) {
        in.skip(1);
    } else {
        const auto parsed = world::nbt::parse_with_size(in.rest());
        if (!parsed) {
            return std::nullopt;
        }
        in.skip(parsed->second);
        type_id = potion_type_from_nbt(parsed->first);
    }
    return ItemStack{*id, *count, static_cast<std::int16_t>(type_id)};
}

}  // namespace cyane::item::potion
