#include "cyane/item/item_names.hpp"
#include "cyane/item/potion.hpp"
#include "cyane/net/brewing_store.hpp"
#include "test_framework.hpp"

using namespace cyane::item::potion;
using cyane::item::ItemStack;
using cyane::net::BrewingState;
using cyane::net::BrewingStore;

namespace pot = cyane::item::potion;

namespace {

constexpr std::int16_t kStoneItem = 1;

[[nodiscard]] ItemStack potion(std::int16_t item_id, std::int32_t type_id) {
    return ItemStack{item_id, 1, static_cast<std::int16_t>(type_id)};
}

[[nodiscard]] ItemStack reagent(std::int16_t item_id, std::int16_t damage = 0) {
    return ItemStack{item_id, 1, damage};
}

}  // namespace

// Potion.registerPotions：id 1..27 连续（1.12.2 没有 28+ 的效果，也没有缺号）
CYANE_TEST(mob_effect_registry_ids_are_contiguous) {
    CYANE_CHECK_EQ(kMobEffects.size(), std::size_t{27});
    for (std::size_t i = 0; i < kMobEffects.size(); ++i) {
        CYANE_CHECK_EQ(kMobEffects[i].id, static_cast<std::int32_t>(i + 1));
        CYANE_CHECK(mob_effect_by_id(kMobEffects[i].id) == &kMobEffects[i]);
    }
    CYANE_CHECK(mob_effect_by_id(0) == nullptr);
    CYANE_CHECK(mob_effect_by_id(28) == nullptr);
    CYANE_CHECK(mob_effect_by_id(-1) == nullptr);

    CYANE_CHECK_EQ(mob_effect_by_name("speed")->id, 1);
    CYANE_CHECK_EQ(mob_effect_by_name("slowness")->id, 2);
    CYANE_CHECK_EQ(mob_effect_by_name("haste")->id, 3);
    CYANE_CHECK_EQ(mob_effect_by_name("mining_fatigue")->id, 4);
    CYANE_CHECK_EQ(mob_effect_by_name("strength")->id, 5);
    CYANE_CHECK_EQ(mob_effect_by_name("instant_health")->id, 6);
    CYANE_CHECK_EQ(mob_effect_by_name("instant_damage")->id, 7);
    CYANE_CHECK_EQ(mob_effect_by_name("jump_boost")->id, 8);
    CYANE_CHECK_EQ(mob_effect_by_name("nausea")->id, 9);
    CYANE_CHECK_EQ(mob_effect_by_name("regeneration")->id, 10);
    CYANE_CHECK_EQ(mob_effect_by_name("resistance")->id, 11);
    CYANE_CHECK_EQ(mob_effect_by_name("fire_resistance")->id, 12);
    CYANE_CHECK_EQ(mob_effect_by_name("water_breathing")->id, 13);
    CYANE_CHECK_EQ(mob_effect_by_name("invisibility")->id, 14);
    CYANE_CHECK_EQ(mob_effect_by_name("blindness")->id, 15);
    CYANE_CHECK_EQ(mob_effect_by_name("night_vision")->id, 16);
    CYANE_CHECK_EQ(mob_effect_by_name("hunger")->id, 17);
    CYANE_CHECK_EQ(mob_effect_by_name("weakness")->id, 18);
    CYANE_CHECK_EQ(mob_effect_by_name("poison")->id, 19);
    CYANE_CHECK_EQ(mob_effect_by_name("wither")->id, 20);
    CYANE_CHECK_EQ(mob_effect_by_name("health_boost")->id, 21);
    CYANE_CHECK_EQ(mob_effect_by_name("absorption")->id, 22);
    CYANE_CHECK_EQ(mob_effect_by_name("saturation")->id, 23);
    CYANE_CHECK_EQ(mob_effect_by_name("glowing")->id, 24);
    CYANE_CHECK_EQ(mob_effect_by_name("levitation")->id, 25);
    CYANE_CHECK_EQ(mob_effect_by_name("luck")->id, 26);
    CYANE_CHECK_EQ(mob_effect_by_name("unluck")->id, 27);
    CYANE_CHECK(mob_effect_by_name("slow_falling") == nullptr);  // 1.13+ 才有的效果
    CYANE_CHECK(mob_effect_by_name("conduit_power") == nullptr);
}

// Potion 构造参数：isBadEffect / liquidColor / setIconIndex / setEffectiveness / setBeneficial
CYANE_TEST(mob_effect_fields_match_vanilla) {
    const auto* speed = mob_effect_by_id(kSpeed);
    CYANE_CHECK_EQ(speed->unlocalized, std::string_view{"effect.moveSpeed"});
    CYANE_CHECK_EQ(speed->liquid_color, 8171462);
    CYANE_CHECK(!speed->bad);
    CYANE_CHECK(speed->beneficial);
    CYANE_CHECK(!speed->instant);
    CYANE_CHECK_EQ(speed->icon_index, 0);
    CYANE_CHECK(has_status_icon(*speed));
    CYANE_CHECK_EQ(gui_sort_color(*speed), 8171462);
    CYANE_CHECK(should_render(*speed));
    CYANE_CHECK(should_render_inv_text(*speed));
    CYANE_CHECK(should_render_hud(*speed));

    const auto* slowness = mob_effect_by_id(kSlowness);
    CYANE_CHECK(slowness->bad);
    CYANE_CHECK(!slowness->beneficial);
    CYANE_CHECK_EQ(slowness->liquid_color, 5926017);
    CYANE_CHECK_EQ(slowness->icon_index, 1);

    const auto* haste = mob_effect_by_id(kHaste);
    CYANE_CHECK_NEAR(haste->effectiveness, 1.5, 1e-9);

    const auto* harm = mob_effect_by_id(kInstantDamage);
    CYANE_CHECK(harm->bad);
    CYANE_CHECK(harm->beneficial);  // 原版 instant_damage 也调用了 setBeneficial()
    CYANE_CHECK(harm->instant);
    CYANE_CHECK(!has_status_icon(*harm));
    CYANE_CHECK_EQ(harm->liquid_color, 4393481);

    CYANE_CHECK(is_instant(kInstantHealth));
    CYANE_CHECK(is_instant(kInstantDamage));
    CYANE_CHECK(is_instant(kSaturation));
    CYANE_CHECK(!is_instant(kSpeed));
    CYANE_CHECK(!is_instant(0));

    // setIconIndex(x, y) = x + y * 8
    CYANE_CHECK_EQ(mob_effect_by_id(kJumpBoost)->icon_index, 2 + 1 * 8);
    CYANE_CHECK_EQ(mob_effect_by_id(kWaterBreathing)->icon_index, 0 + 2 * 8);
    CYANE_CHECK_EQ(mob_effect_by_id(kHealthBoost)->icon_index, 7 + 2 * 8);

    // 属性修饰：PotionAttackDamage 用 bonusPerLevel * (amplifier + 1)
    CYANE_CHECK_NEAR(attribute_modifier_amount(*mob_effect_by_id(kStrength), 0), 3.0, 1e-9);
    CYANE_CHECK_NEAR(attribute_modifier_amount(*mob_effect_by_id(kStrength), 1), 6.0, 1e-9);
    CYANE_CHECK_NEAR(attribute_modifier_amount(*mob_effect_by_id(kWeakness), 0), -4.0, 1e-9);
    CYANE_CHECK_NEAR(attribute_modifier_amount(*mob_effect_by_id(kSpeed), 0), 0.20000000298023224, 1e-9);
    CYANE_CHECK_NEAR(attribute_modifier_amount(*mob_effect_by_id(kSpeed), 1), 0.40000000596046448, 1e-9);
    CYANE_CHECK(mob_effect_by_id(kPoison)->modifier.attribute.empty());
}

// Potion.isReady（再生 50>>amp、剧毒 25>>amp、凋零 40>>amp、饥饿恒 true、PotionHealth >= 1）
CYANE_TEST(mob_effect_is_ready_matches_vanilla) {
    CYANE_CHECK(is_ready(kRegeneration, 50, 0));
    CYANE_CHECK(!is_ready(kRegeneration, 51, 0));
    CYANE_CHECK(is_ready(kRegeneration, 25, 1));
    CYANE_CHECK(is_ready(kRegeneration, 1, 5));  // 50 >> 5 = 1
    CYANE_CHECK(is_ready(kPoison, 25, 0));
    CYANE_CHECK(!is_ready(kPoison, 24, 0));
    CYANE_CHECK(is_ready(kWither, 40, 0));
    CYANE_CHECK(is_ready(kHunger, 7, 0));
    CYANE_CHECK(!is_ready(kSpeed, 7, 0));
    CYANE_CHECK(is_ready(kInstantHealth, 1, 0));
    CYANE_CHECK(!is_ready(kInstantHealth, 0, 0));
}

// PotionType.registerPotionTypes：empty 占 0，之后按调用顺序递增
CYANE_TEST(potion_type_registry_order_matches_vanilla) {
    constexpr std::array<std::string_view, 37> kNames{{
        "empty", "water", "mundane", "thick", "awkward", "night_vision", "long_night_vision",
        "invisibility", "long_invisibility", "leaping", "long_leaping", "strong_leaping",
        "fire_resistance", "long_fire_resistance", "swiftness", "long_swiftness", "strong_swiftness",
        "slowness", "long_slowness", "water_breathing", "long_water_breathing", "healing",
        "strong_healing", "harming", "strong_harming", "poison", "long_poison", "strong_poison",
        "regeneration", "long_regeneration", "strong_regeneration", "strength", "long_strength",
        "strong_strength", "weakness", "long_weakness", "luck",
    }};
    CYANE_CHECK_EQ(kPotionTypes.size(), kNames.size());
    for (std::size_t i = 0; i < kNames.size(); ++i) {
        const auto* type = potion_type_by_id(static_cast<std::int32_t>(i));
        CYANE_CHECK(type != nullptr);
        CYANE_CHECK_EQ(type->name, kNames[i]);
        const auto* by_name = find_potion_type(kNames[i]);
        CYANE_CHECK(by_name != nullptr);
        CYANE_CHECK_EQ(potion_type_id(*by_name), static_cast<std::int32_t>(i));
    }
    CYANE_CHECK_EQ(potion_type_id(*find_potion_type("minecraft:swiftness")), kTypeSwiftness);
    CYANE_CHECK(potion_type_by_id(37) == nullptr);
    CYANE_CHECK(find_potion_type("nonexistent") == nullptr);
}

// 每种药水的效果列表（含 _long / _strong 变体的时长与等级）
CYANE_TEST(potion_type_effects_match_vanilla) {
    const auto expect = [](std::int32_t type_id, std::int32_t effect_id, std::int32_t duration,
                           std::int32_t amplifier) {
        const auto* type = potion_type_by_id(type_id);
        CYANE_CHECK(type != nullptr);
        CYANE_CHECK_EQ(static_cast<int>(type->effect_count), 1);
        const auto effects = effects_of(*type);
        CYANE_CHECK_EQ(effects.size(), std::size_t{1});
        CYANE_CHECK_EQ(effects[0].id, effect_id);
        CYANE_CHECK_EQ(effects[0].duration, duration);
        CYANE_CHECK_EQ(effects[0].amplifier, amplifier);
        CYANE_CHECK(effects[0].show_particles);
        CYANE_CHECK(!effects[0].ambient);
    };
    for (const auto id : {kEmpty, kTypeWater, kTypeMundane, kTypeThick, kTypeAwkward}) {
        CYANE_CHECK_EQ(static_cast<int>(potion_type_by_id(id)->effect_count), 0);
    }
    expect(kTypeNightVision, kNightVision, 3600, 0);
    expect(kTypeLongNightVision, kNightVision, 9600, 0);
    expect(kTypeInvisibility, kInvisibility, 3600, 0);
    expect(kTypeLongInvisibility, kInvisibility, 9600, 0);
    expect(kTypeLeaping, kJumpBoost, 3600, 0);
    expect(kTypeLongLeaping, kJumpBoost, 9600, 0);
    expect(kTypeStrongLeaping, kJumpBoost, 1800, 1);
    expect(kTypeFireResistance, kFireResistance, 3600, 0);
    expect(kTypeLongFireResistance, kFireResistance, 9600, 0);
    expect(kTypeSwiftness, kSpeed, 3600, 0);
    expect(kTypeLongSwiftness, kSpeed, 9600, 0);
    expect(kTypeStrongSwiftness, kSpeed, 1800, 1);
    expect(kTypeSlowness, kSlowness, 1800, 0);
    expect(kTypeLongSlowness, kSlowness, 4800, 0);
    expect(kTypeWaterBreathing, kWaterBreathing, 3600, 0);
    expect(kTypeLongWaterBreathing, kWaterBreathing, 9600, 0);
    expect(kTypeHealing, kInstantHealth, 1, 0);
    expect(kTypeStrongHealing, kInstantHealth, 1, 1);
    expect(kTypeHarming, kInstantDamage, 1, 0);
    expect(kTypeStrongHarming, kInstantDamage, 1, 1);
    expect(kTypePoison, kPoison, 900, 0);
    expect(kTypeLongPoison, kPoison, 1800, 0);
    expect(kTypeStrongPoison, kPoison, 432, 1);
    expect(kTypeRegeneration, kRegeneration, 900, 0);
    expect(kTypeLongRegeneration, kRegeneration, 1800, 0);
    expect(kTypeStrongRegeneration, kRegeneration, 450, 1);
    expect(kTypeStrength, kStrength, 3600, 0);
    expect(kTypeLongStrength, kStrength, 9600, 0);
    expect(kTypeStrongStrength, kStrength, 1800, 1);
    expect(kTypeWeakness, kWeakness, 1800, 0);
    expect(kTypeLongWeakness, kWeakness, 4800, 0);
    expect(kTypeLuck, kLuck, 6000, 0);

    CYANE_CHECK(has_instant_effect(*potion_type_by_id(kTypeHealing)));
    CYANE_CHECK(has_instant_effect(*potion_type_by_id(kTypeStrongHarming)));
    CYANE_CHECK(!has_instant_effect(*potion_type_by_id(kTypeSwiftness)));
    CYANE_CHECK(!has_instant_effect(*potion_type_by_id(kTypeWater)));

    // PotionType.getNamePrefixed：_long/_strong 用 baseName
    CYANE_CHECK_EQ(name_prefixed(*find_potion_type("long_night_vision"), "potion.effect."),
                   std::string{"potion.effect.night_vision"});
    CYANE_CHECK_EQ(name_prefixed(*find_potion_type("strong_swiftness"), "potion.effect."),
                   std::string{"potion.effect.swiftness"});
    CYANE_CHECK_EQ(name_prefixed(*find_potion_type("swiftness"), "potion.effect."),
                   std::string{"potion.effect.swiftness"});
    CYANE_CHECK_EQ(name_prefixed(*find_potion_type("luck"), "potion.effect."),
                   std::string{"potion.effect.luck"});

    // PotionUtils.getPotionColor
    CYANE_CHECK_EQ(potion_color(kEmpty), 16253176);
    CYANE_CHECK_EQ(potion_color(kTypeWater), 3694022);
    CYANE_CHECK_EQ(potion_color(kTypeSwiftness), 8171462);  // 单一效果 = 效果液体色
    CYANE_CHECK_EQ(potion_color(kTypeLongStrength), 9643043);
    CYANE_CHECK_EQ(color_from_effects({}), 3694022);
}

// PotionUtils.getPotionFromItem：本项目用 damage 承载 PotionType 注册 id
CYANE_TEST(item_damage_maps_to_potion_type) {
    CYANE_CHECK_EQ(potion_type_from_item(potion(kPotionItem, kTypeSwiftness)), kTypeSwiftness);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kSplashPotionItem, kTypeLongStrength)), kTypeLongStrength);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kLingeringPotionItem, kTypeStrongPoison)), kTypeStrongPoison);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kPotionItem, kTypeWater)), kTypeWater);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kPotionItem, kEmpty)), kEmpty);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kPotionItem, 999)), kEmpty);  // 越界 → empty
    CYANE_CHECK_EQ(potion_type_from_item(potion(kPotionItem, -1)), kEmpty);
    CYANE_CHECK_EQ(potion_type_from_item(potion(kGlassBottleItem, kTypeSwiftness)), kEmpty);
    CYANE_CHECK_EQ(potion_type_from_item(ItemStack::air()), kEmpty);
    CYANE_CHECK_EQ(potion_type_id_from_damage(0), kEmpty);
    CYANE_CHECK_EQ(potion_type_id_from_damage(36), kTypeLuck);
    CYANE_CHECK_EQ(potion_type_id_from_damage(37), kEmpty);

    // 物品 id 与 item_names.hpp（由原版源码生成）一致
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("potion"), kPotionItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("splash_potion"), kSplashPotionItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("lingering_potion"), kLingeringPotionItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("glass_bottle"), kGlassBottleItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("blaze_powder"), kBlazePowderItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("nether_wart"), kNetherWartItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("sugar"), kSugarItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("golden_carrot"), kGoldenCarrotItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("ghast_tear"), kGhastTearItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("spider_eye"), kSpiderEyeItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("fermented_spider_eye"), kFermentedSpiderEyeItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("magma_cream"), kMagmaCreamItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("rabbit_foot"), kRabbitFootItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("speckled_melon"), kSpeckledMelonItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("glowstone_dust"), kGlowstoneDustItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("redstone"), kRedstoneItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("gunpowder"), kGunpowderItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("dragon_breath"), kDragonBreathItem);
    CYANE_CHECK_EQ(cyane::item::item_id_by_name("fish"), kFishItem);

    // ItemPotion.setMaxStackSize(1)
    CYANE_CHECK_EQ(max_stack_size(kPotionItem), std::uint8_t{1});
    CYANE_CHECK_EQ(max_stack_size(kSplashPotionItem), std::uint8_t{1});
    CYANE_CHECK_EQ(max_stack_size(kLingeringPotionItem), std::uint8_t{1});
    CYANE_CHECK_EQ(max_stack_size(kGlassBottleItem), cyane::item::kMaxStack);
}

// PotionItems（1.9 数据修复）：1.8 药水 damage → Potion 标签
CYANE_TEST(legacy_metadata_maps_to_potion_type) {
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(0), kTypeWater);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(1), kTypeRegeneration);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(2), kTypeSwiftness);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(3), kTypeFireResistance);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(4), kTypePoison);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(5), kTypeHealing);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(6), kTypeNightVision);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(7), kTypeWater);  // null → water
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(8), kTypeWeakness);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(9), kTypeStrength);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(10), kTypeSlowness);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(11), kTypeLeaping);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(12), kTypeHarming);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(13), kTypeWaterBreathing);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(14), kTypeInvisibility);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(16), kTypeAwkward);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(32), kTypeThick);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(33), kTypeStrongRegeneration);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(34), kTypeStrongSwiftness);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(36), kTypeStrongPoison);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(37), kTypeStrongHealing);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(41), kTypeStrongStrength);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(43), kTypeStrongLeaping);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(44), kTypeStrongHarming);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(64), kTypeMundane);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(65), kTypeLongRegeneration);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(73), kTypeLongStrength);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(127), kTypeWater);
    CYANE_CHECK_EQ(legacy_potion_type_from_meta(128), kTypeWater);  // & 127 折回 0
    CYANE_CHECK(legacy_meta_is_splash(16384));
    CYANE_CHECK(legacy_meta_is_splash(16384 | 16));
    CYANE_CHECK(!legacy_meta_is_splash(16));
}

// PotionHelper.init()：逐条验证
CYANE_TEST(brewing_recipes_match_vanilla) {
    const auto brew = [](std::int32_t type_id, std::int16_t reagent_id,
                         std::int16_t reagent_damage = 0) {
        return do_reaction(reagent(reagent_id, reagent_damage), potion(kPotionItem, type_id));
    };
    const auto expect = [](const ItemStack& out, std::int32_t type_id) {
        CYANE_CHECK_EQ(out.id, kPotionItem);
        CYANE_CHECK_EQ(out.count, std::uint8_t{1});
        CYANE_CHECK_EQ(out.damage, static_cast<std::int16_t>(type_id));
    };

    // 基础配方
    expect(brew(kTypeWater, kNetherWartItem), kTypeAwkward);
    expect(brew(kTypeAwkward, kBlazePowderItem), kTypeStrength);
    expect(brew(kTypeAwkward, kSugarItem), kTypeSwiftness);
    expect(brew(kTypeAwkward, kGoldenCarrotItem), kTypeNightVision);
    expect(brew(kTypeAwkward, kGhastTearItem), kTypeRegeneration);
    expect(brew(kTypeAwkward, kSpiderEyeItem), kTypePoison);
    expect(brew(kTypeAwkward, kMagmaCreamItem), kTypeFireResistance);
    expect(brew(kTypeAwkward, kRabbitFootItem), kTypeLeaping);
    expect(brew(kTypeAwkward, kSpeckledMelonItem), kTypeHealing);
    expect(brew(kTypeWater, kFermentedSpiderEyeItem), kTypeWeakness);
    expect(brew(kTypeAwkward, kFishItem, kPufferfishDamage), kTypeWaterBreathing);

    // 红石：延长
    expect(brew(kTypeNightVision, kRedstoneItem), kTypeLongNightVision);
    expect(brew(kTypeInvisibility, kRedstoneItem), kTypeLongInvisibility);
    expect(brew(kTypeFireResistance, kRedstoneItem), kTypeLongFireResistance);
    expect(brew(kTypeLeaping, kRedstoneItem), kTypeLongLeaping);
    expect(brew(kTypeSlowness, kRedstoneItem), kTypeLongSlowness);
    expect(brew(kTypeSwiftness, kRedstoneItem), kTypeLongSwiftness);
    expect(brew(kTypeWaterBreathing, kRedstoneItem), kTypeLongWaterBreathing);
    expect(brew(kTypePoison, kRedstoneItem), kTypeLongPoison);
    expect(brew(kTypeRegeneration, kRedstoneItem), kTypeLongRegeneration);
    expect(brew(kTypeStrength, kRedstoneItem), kTypeLongStrength);
    expect(brew(kTypeWeakness, kRedstoneItem), kTypeLongWeakness);

    // 荧石粉：强化
    expect(brew(kTypeLeaping, kGlowstoneDustItem), kTypeStrongLeaping);
    expect(brew(kTypeSwiftness, kGlowstoneDustItem), kTypeStrongSwiftness);
    expect(brew(kTypeHealing, kGlowstoneDustItem), kTypeStrongHealing);
    expect(brew(kTypeHarming, kGlowstoneDustItem), kTypeStrongHarming);
    expect(brew(kTypePoison, kGlowstoneDustItem), kTypeStrongPoison);
    expect(brew(kTypeRegeneration, kGlowstoneDustItem), kTypeStrongRegeneration);
    expect(brew(kTypeStrength, kGlowstoneDustItem), kTypeStrongStrength);

    // 发酵蛛眼：反转
    expect(brew(kTypeNightVision, kFermentedSpiderEyeItem), kTypeInvisibility);
    expect(brew(kTypeLongNightVision, kFermentedSpiderEyeItem), kTypeLongInvisibility);
    expect(brew(kTypeLeaping, kFermentedSpiderEyeItem), kTypeSlowness);
    expect(brew(kTypeLongLeaping, kFermentedSpiderEyeItem), kTypeLongSlowness);
    expect(brew(kTypeSwiftness, kFermentedSpiderEyeItem), kTypeSlowness);
    expect(brew(kTypeLongSwiftness, kFermentedSpiderEyeItem), kTypeLongSlowness);
    expect(brew(kTypeHealing, kFermentedSpiderEyeItem), kTypeHarming);
    expect(brew(kTypeStrongHealing, kFermentedSpiderEyeItem), kTypeStrongHarming);
    expect(brew(kTypePoison, kFermentedSpiderEyeItem), kTypeHarming);
    expect(brew(kTypeLongPoison, kFermentedSpiderEyeItem), kTypeHarming);
    expect(brew(kTypeStrongPoison, kFermentedSpiderEyeItem), kTypeStrongHarming);

    // 水瓶 + 杂项 → 平凡 / 浓稠
    expect(brew(kTypeWater, kSpeckledMelonItem), kTypeMundane);
    expect(brew(kTypeWater, kGhastTearItem), kTypeMundane);
    expect(brew(kTypeWater, kRabbitFootItem), kTypeMundane);
    expect(brew(kTypeWater, kBlazePowderItem), kTypeMundane);
    expect(brew(kTypeWater, kSpiderEyeItem), kTypeMundane);
    expect(brew(kTypeWater, kSugarItem), kTypeMundane);
    expect(brew(kTypeWater, kMagmaCreamItem), kTypeMundane);
    expect(brew(kTypeWater, kRedstoneItem), kTypeMundane);
    expect(brew(kTypeWater, kGlowstoneDustItem), kTypeThick);

    // 容器转换：火药 → 喷溅、龙息 → 滞留（药水类型保留）
    const auto splash = do_reaction(reagent(kGunpowderItem), potion(kPotionItem, kTypeSwiftness));
    CYANE_CHECK_EQ(splash.id, kSplashPotionItem);
    CYANE_CHECK_EQ(splash.damage, static_cast<std::int16_t>(kTypeSwiftness));
    const auto lingering =
        do_reaction(reagent(kDragonBreathItem), potion(kSplashPotionItem, kTypeSwiftness));
    CYANE_CHECK_EQ(lingering.id, kLingeringPotionItem);
    CYANE_CHECK_EQ(lingering.damage, static_cast<std::int16_t>(kTypeSwiftness));

    // 无配方：原样返回（含河豚以外的鱼、火药对喷溅药水）
    expect(brew(kTypeAwkward, kRedstoneItem), kTypeAwkward);
    expect(brew(kTypeAwkward, kFishItem, 0), kTypeAwkward);
    expect(brew(kTypeSwiftness, kNetherWartItem), kTypeSwiftness);
    CYANE_CHECK_EQ(do_reaction(reagent(kGunpowderItem), potion(kSplashPotionItem, kTypeSwiftness)).id,
                   kSplashPotionItem);
    CYANE_CHECK(do_reaction(reagent(kNetherWartItem), ItemStack::air()).empty());

    // 配方条数：2 条容器转换 + 49 条类型转换
    CYANE_CHECK_EQ(kContainerRecipes.size(), std::size_t{2});
    CYANE_CHECK_EQ(kTypeRecipes.size(), std::size_t{49});
}

CYANE_TEST(reagent_and_conversion_predicates) {
    CYANE_CHECK(is_reagent(reagent(kNetherWartItem)));
    CYANE_CHECK(is_reagent(reagent(kGunpowderItem)));
    CYANE_CHECK(is_reagent(reagent(kDragonBreathItem)));
    CYANE_CHECK(is_reagent(reagent(kFishItem, kPufferfishDamage)));
    CYANE_CHECK(!is_reagent(reagent(kFishItem, 0)));
    CYANE_CHECK(!is_reagent(reagent(kStoneItem)));
    CYANE_CHECK(!is_reagent(ItemStack::air()));

    CYANE_CHECK(has_conversions(potion(kPotionItem, kTypeWater), reagent(kNetherWartItem)));
    CYANE_CHECK(has_conversions(potion(kSplashPotionItem, kTypeAwkward), reagent(kSugarItem)));
    // 玻璃瓶不在 PotionHelper.addContainer 里：无转化
    CYANE_CHECK(!has_conversions(ItemStack{kGlassBottleItem, 1, 0}, reagent(kNetherWartItem)));
    CYANE_CHECK(!has_conversions(potion(kPotionItem, kTypeWater), reagent(kStoneItem)));
    CYANE_CHECK(!has_conversions(ItemStack::air(), reagent(kNetherWartItem)));

    CYANE_CHECK(can_hold_potion(kPotionItem));
    CYANE_CHECK(can_hold_potion(kSplashPotionItem));
    CYANE_CHECK(can_hold_potion(kLingeringPotionItem));
    CYANE_CHECK(can_hold_potion(kGlassBottleItem));
    CYANE_CHECK(!can_hold_potion(kNetherWartItem));
}

// TileEntityBrewingStand：燃料充能 20、每次酿造扣 1、400 tick 完成并按配方替换
CYANE_TEST(brewing_stand_brews_and_consumes_fuel) {
    BrewingStore store;
    const std::int64_t key = 1;
    store.ensure(key);
    for (std::size_t i = 0; i < BrewingState::kBottleSlots; ++i) {
        store.set_slot(key, i, potion(kPotionItem, kTypeWater));
    }
    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kNetherWartItem));
    store.set_slot(key, BrewingState::kFuelSlot, ItemStack{kBlazePowderItem, 2, 0});
    CYANE_CHECK(BrewingStore::can_brew(store.snapshot(key)));

    // 第 1 tick：烈焰粉充能 fuel = 20，随后开酿扣 1 → 19，brewTime = 400
    store.tick();
    auto state = store.snapshot(key);
    CYANE_CHECK_EQ(state.fuel, 19);
    CYANE_CHECK_EQ(state.brew_time, 400);
    CYANE_CHECK_EQ(state.slots[BrewingState::kFuelSlot].count, std::uint8_t{1});
    CYANE_CHECK_EQ(state.ingredient_id, kNetherWartItem);

    // 400 tick 后 brewTime 归零并完成酿造
    for (int i = 0; i < 400; ++i) {
        store.tick();
    }
    state = store.snapshot(key);
    CYANE_CHECK_EQ(state.brew_time, 0);
    for (std::size_t i = 0; i < BrewingState::kBottleSlots; ++i) {
        CYANE_CHECK_EQ(state.slots[i].id, kPotionItem);
        CYANE_CHECK_EQ(state.slots[i].damage, static_cast<std::int16_t>(kTypeAwkward));
    }
    CYANE_CHECK(state.slots[BrewingState::kIngredientSlot].empty());
    CYANE_CHECK_EQ(state.fuel, 19);  // 只有开酿时扣
    CYANE_CHECK_EQ(store.take_brew_events().size(), std::size_t{1});

    // 换材料再酿一次：燃料 19 → 18（不重新充能）
    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kSugarItem));
    store.tick();
    state = store.snapshot(key);
    CYANE_CHECK_EQ(state.fuel, 18);
    CYANE_CHECK_EQ(state.brew_time, 400);
    for (int i = 0; i < 400; ++i) {
        store.tick();
    }
    state = store.snapshot(key);
    CYANE_CHECK_EQ(state.slots[0].damage, static_cast<std::int16_t>(kTypeSwiftness));
    CYANE_CHECK_EQ(state.fuel, 18);
}

CYANE_TEST(brewing_stand_needs_fuel_and_recipe) {
    BrewingStore store;
    const std::int64_t key = 2;
    store.ensure(key);
    store.set_slot(key, 0, potion(kPotionItem, kTypeWater));
    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kNetherWartItem));
    // 有配方但没有烈焰粉：进度不启动
    for (int i = 0; i < 50; ++i) {
        store.tick();
    }
    auto state = store.snapshot(key);
    CYANE_CHECK_EQ(state.brew_time, 0);
    CYANE_CHECK_EQ(state.fuel, 0);
    CYANE_CHECK_EQ(state.slots[0].damage, static_cast<std::int16_t>(kTypeWater));

    // 有燃料但没有可转化的药水：燃料充能但不开酿
    store.set_slot(key, 0, ItemStack::air());
    store.set_slot(key, BrewingState::kFuelSlot, reagent(kBlazePowderItem));
    store.tick();
    state = store.snapshot(key);
    CYANE_CHECK_EQ(state.fuel, 20);
    CYANE_CHECK_EQ(state.brew_time, 0);
    CYANE_CHECK(state.slots[BrewingState::kFuelSlot].empty());
}

CYANE_TEST(can_brew_matches_vanilla) {
    BrewingState state;
    CYANE_CHECK(!BrewingStore::can_brew(state));
    state.slots[0] = potion(kPotionItem, kTypeWater);
    CYANE_CHECK(!BrewingStore::can_brew(state));  // 材料槽空
    state.slots[BrewingState::kIngredientSlot] = reagent(kNetherWartItem);
    CYANE_CHECK(BrewingStore::can_brew(state));
    state.slots[BrewingState::kIngredientSlot] = reagent(kStoneItem);
    CYANE_CHECK(!BrewingStore::can_brew(state));  // 不是试剂
    state.slots[BrewingState::kIngredientSlot] = reagent(kNetherWartItem);
    state.slots[0] = ItemStack{kGlassBottleItem, 1, 0};
    CYANE_CHECK(!BrewingStore::can_brew(state));  // 玻璃瓶不是药水容器
    state.slots[0] = potion(kPotionItem, kTypeAwkward);
    CYANE_CHECK(!BrewingStore::can_brew(state));  // 粗制 + 下界疣无配方
    state.slots[0] = potion(kPotionItem, kTypeWater);
    state.slots[1] = potion(kSplashPotionItem, kTypeWater);
    CYANE_CHECK(BrewingStore::can_brew(state));
}

// 酿造途中换材料：进度作废（ingredientID != itemstack.getItem()）
CYANE_TEST(brewing_resets_when_ingredient_changes) {
    BrewingStore store;
    const std::int64_t key = 3;
    store.ensure(key);
    store.set_slot(key, 0, potion(kPotionItem, kTypeWater));
    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kNetherWartItem));
    store.set_slot(key, BrewingState::kFuelSlot, reagent(kBlazePowderItem));
    for (int i = 0; i < 10; ++i) {
        store.tick();
    }
    // vanilla TileEntityBrewingStand.update：brewTime == 0 且 canBrew 的那一 tick
    // 只把 brewTime 置 400，不递减；之后 9 个 tick 各减 1 → 391
    CYANE_CHECK_EQ(store.snapshot(key).brew_time, 391);

    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kSugarItem));
    store.tick();
    const auto state = store.snapshot(key);
    CYANE_CHECK_EQ(state.brew_time, 0);
    CYANE_CHECK_EQ(state.slots[0].damage, static_cast<std::int16_t>(kTypeWater));
}

// 拿走全部药水：canBrew 变 false → brewTime 归零
CYANE_TEST(brewing_resets_when_bottles_removed) {
    BrewingStore store;
    const std::int64_t key = 4;
    store.ensure(key);
    store.set_slot(key, 0, potion(kPotionItem, kTypeWater));
    store.set_slot(key, BrewingState::kIngredientSlot, reagent(kNetherWartItem));
    store.set_slot(key, BrewingState::kFuelSlot, reagent(kBlazePowderItem));
    store.tick();
    CYANE_CHECK_EQ(store.snapshot(key).brew_time, 400);
    store.set_slot(key, 0, ItemStack::air());
    store.tick();
    CYANE_CHECK_EQ(store.snapshot(key).brew_time, 0);
}

// createFilledSlotsArray → 方块 has_bottle_0..2
CYANE_TEST(filled_slots_track_bottles) {
    BrewingStore store;
    const std::int64_t key = 5;
    store.ensure(key);
    store.set_slot(key, 1, potion(kPotionItem, kTypeWater));
    store.tick();
    auto changes = store.take_filled_changes();
    CYANE_CHECK_EQ(changes.size(), std::size_t{1});
    CYANE_CHECK_EQ(changes[0].first, key);
    CYANE_CHECK(!changes[0].second[0]);
    CYANE_CHECK(changes[0].second[1]);
    CYANE_CHECK(!changes[0].second[2]);
    store.tick();
    CYANE_CHECK(store.take_filled_changes().empty());  // 无变化不再上报
    store.set_slot(key, 2, potion(kPotionItem, kTypeWater));
    store.tick();
    changes = store.take_filled_changes();
    CYANE_CHECK_EQ(changes.size(), std::size_t{1});
    CYANE_CHECK(changes[0].second[2]);
}

// PotionEffect.write/readCustomPotionEffectToNBT 往返
CYANE_TEST(custom_potion_effects_nbt_round_trip) {
    const std::vector<PotionEffect> effects{
        PotionEffect{kSpeed, 3600, 1, false, true},
        PotionEffect{kPoison, 45, 0, true, false},
    };
    cyane::ByteWriter out;
    write_potion_nbt(out, kTypeSwiftness, effects);
    cyane::ByteReader in{out.data()};
    const auto parsed = cyane::world::nbt::parse_with_size(in.rest());
    CYANE_CHECK(parsed.has_value());
    if (!parsed) {
        return;
    }
    const auto& tag = parsed->first;
    CYANE_CHECK_EQ(potion_type_from_nbt(tag), kTypeSwiftness);
    const auto read_back = read_custom_effects(tag);
    CYANE_CHECK_EQ(read_back.size(), effects.size());
    for (std::size_t i = 0; i < effects.size() && i < read_back.size(); ++i) {
        CYANE_CHECK(read_back[i] == effects[i]);
    }
    // getEffectsFromTag：类型自带效果 + 自定义效果
    const auto all = effects_from_nbt(tag);
    CYANE_CHECK_EQ(all.size(), std::size_t{3});
    CYANE_CHECK_EQ(all[0].id, kSpeed);
    CYANE_CHECK_EQ(all[0].duration, 3600);
    CYANE_CHECK_EQ(all[1].amplifier, 1);
    CYANE_CHECK_EQ(all[2].id, kPoison);
    CYANE_CHECK(all[2].ambient);
    CYANE_CHECK(!all[2].show_particles);
    CYANE_CHECK(!in.empty());  // 只消费了 NBT 树
}

// readCustomPotionEffectFromNBT 的边界：Id 未注册 → 丢弃；Amplifier 负值 → 0；
// ShowParticles 缺失 → true；Potion 标签缺失/未知 → EMPTY
CYANE_TEST(custom_potion_effect_nbt_edge_cases) {
    using cyane::world::nbt::Compound;
    using cyane::world::nbt::List;
    using cyane::world::nbt::Tag;
    using cyane::world::nbt::Value;

    const auto compound = [](Compound fields) {
        return cyane::world::nbt::make_compound(std::move(fields));
    };
    const auto byte = [](std::int8_t value) { return cyane::world::nbt::make_i8(value); };

    CYANE_CHECK(!read_custom_effect(compound({{"Id", byte(99)}})).has_value());
    CYANE_CHECK(!read_custom_effect(compound({})).has_value());

    const auto negative = read_custom_effect(compound({
        {"Id", byte(kPoison)},
        {"Amplifier", byte(-3)},
        {"Duration", cyane::world::nbt::make_i32(60)},
    }));
    CYANE_CHECK(negative.has_value());
    CYANE_CHECK_EQ(negative->amplifier, 0);
    CYANE_CHECK_EQ(negative->duration, 60);
    CYANE_CHECK(negative->show_particles);  // 缺省 true
    CYANE_CHECK(!negative->ambient);

    const auto hidden = read_custom_effect(compound({
        {"Id", byte(kSpeed)},
        {"Amplifier", byte(2)},
        {"Duration", cyane::world::nbt::make_i32(20)},
        {"Ambient", byte(1)},
        {"ShowParticles", byte(0)},
    }));
    CYANE_CHECK(hidden.has_value());
    CYANE_CHECK_EQ(hidden->amplifier, 2);
    CYANE_CHECK(hidden->ambient);
    CYANE_CHECK(!hidden->show_particles);

    const auto list_tag = compound({
        {"CustomPotionEffects",
         cyane::world::nbt::make_list(List{compound({{"Id", byte(kSpeed)},
                                                   {"Duration", cyane::world::nbt::make_i32(10)}}),
                                       compound({{"Id", byte(120)}})})},
    });
    const auto effects = read_custom_effects(list_tag);
    CYANE_CHECK_EQ(effects.size(), std::size_t{1});  // 未注册 Id 的条目被丢弃
    CYANE_CHECK_EQ(effects[0].id, kSpeed);
    CYANE_CHECK(read_custom_effects(compound({})).empty());

    CYANE_CHECK_EQ(potion_type_from_nbt(compound({})), kEmpty);
    CYANE_CHECK_EQ(
        potion_type_from_nbt(compound({{"Potion", cyane::world::nbt::make_string("minecraft:luck")}})),
        kTypeLuck);
    CYANE_CHECK_EQ(
        potion_type_from_nbt(compound({{"Potion", cyane::world::nbt::make_string("minecraft:nope")}})),
        kEmpty);
    CYANE_CHECK_EQ(potion_type_from_nbt(compound({{"Potion", Value{Tag::i32, 5}}})), kEmpty);
    CYANE_CHECK_EQ(color_from_nbt(compound({})), 16253176);
    CYANE_CHECK_EQ(
        color_from_nbt(compound({{"CustomPotionColor", cyane::world::nbt::make_i32(0x123456)}})),
        0x123456);
}

// 线路槽位：药水类型写进 Potion 标签、damage 归零；非药水物品原样委托 item::write_slot
CYANE_TEST(potion_slot_wire_round_trip) {
    const auto round_trip = [](const ItemStack& stack) {
        cyane::ByteWriter out;
        pot::write_slot(out, stack);
        cyane::ByteReader in{out.data()};
        const auto read_back = pot::read_slot(in);
        CYANE_CHECK(read_back.has_value());
        CYANE_CHECK(in.empty());
        return read_back.value_or(ItemStack::air());
    };

    const auto splash = round_trip(potion(kSplashPotionItem, kTypeLongStrength));
    CYANE_CHECK_EQ(splash.id, kSplashPotionItem);
    CYANE_CHECK_EQ(splash.count, std::uint8_t{1});
    CYANE_CHECK_EQ(splash.damage, static_cast<std::int16_t>(kTypeLongStrength));

    const auto lingering = round_trip(potion(kLingeringPotionItem, kTypeStrongPoison));
    CYANE_CHECK_EQ(lingering.id, kLingeringPotionItem);
    CYANE_CHECK_EQ(lingering.damage, static_cast<std::int16_t>(kTypeStrongPoison));

    const auto water = round_trip(potion(kPotionItem, kTypeWater));
    CYANE_CHECK_EQ(water.damage, static_cast<std::int16_t>(kTypeWater));

    const auto empty = round_trip(potion(kPotionItem, kEmpty));
    CYANE_CHECK_EQ(empty.damage, static_cast<std::int16_t>(kEmpty));

    // 写出时 damage 归零（PotionItems 的 1.9 修复同样清零），类型只在 NBT 里
    cyane::ByteWriter out;
    pot::write_slot(out, potion(kPotionItem, kTypeSwiftness));
    const auto& bytes = out.data();
    CYANE_CHECK_EQ(std::to_integer<std::uint8_t>(bytes[3]), std::uint8_t{0});
    CYANE_CHECK_EQ(std::to_integer<std::uint8_t>(bytes[4]), std::uint8_t{0});

    // 非药水物品：与 item::write_slot 逐字节一致
    cyane::ByteWriter mine;
    cyane::ByteWriter vanilla;
    const ItemStack stone{kStoneItem, 5, 0};
    pot::write_slot(mine, stone);
    cyane::item::write_slot(vanilla, stone);
    CYANE_CHECK(mine.data() == vanilla.data());
    const auto stone_back = round_trip(stone);
    CYANE_CHECK_EQ(stone_back.id, kStoneItem);
    CYANE_CHECK_EQ(stone_back.count, std::uint8_t{5});

    // 空堆叠
    cyane::ByteWriter air_out;
    pot::write_slot(air_out, ItemStack::air());
    CYANE_CHECK_EQ(air_out.data().size(), std::size_t{2});
    cyane::ByteReader air_in{air_out.data()};
    const auto air_back = pot::read_slot(air_in);
    CYANE_CHECK(air_back.has_value());
    CYANE_CHECK(air_back->empty());
}
