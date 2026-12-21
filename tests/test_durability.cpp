#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "cyane/item/anvil.hpp"
#include "cyane/item/durability.hpp"
#include "cyane/item/enchant_combat.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/noise.hpp"
#include "test_framework.hpp"

using namespace cyane;
using namespace cyane::item;

namespace {
constexpr std::int16_t kCobblestone = 4;
constexpr std::int16_t kPlanks = 5;
constexpr std::int16_t kIronIngot = 265;
constexpr std::int16_t kWoodSword = 268;
constexpr std::int16_t kStoneSword = 272;
constexpr std::int16_t kIronPickaxe = 257;
constexpr std::int16_t kIronSword = 267;
constexpr std::int16_t kIronHoe = 292;
constexpr std::int16_t kStick = 280;
constexpr std::int16_t kLeatherHelmet = 298;
constexpr std::int16_t kChainHelmet = 302;
constexpr std::int16_t kIronHelmet = 306;
constexpr std::int16_t kIronChestplate = 307;
constexpr std::int16_t kIronLeggings = 308;
constexpr std::int16_t kIronBoots = 309;
constexpr std::int16_t kLeather = 334;
constexpr std::int16_t kShears = 359;
constexpr std::int16_t kElytra = 443;
constexpr std::int16_t kEnchantedBook = 403;

constexpr std::int8_t kSharpness = 16;
constexpr std::int8_t kSmite = 17;
constexpr std::int8_t kLooting = 21;
constexpr std::int8_t kEfficiency = 32;
constexpr std::int8_t kUnbreakingId = 34;

[[nodiscard]] ItemStack single(std::int16_t id, std::int16_t damage = 0) {
    return ItemStack{id, 1, damage, nullptr};
}

[[nodiscard]] double lost_ratio(std::int16_t id, std::int8_t unbreaking_level, std::uint64_t seed) {
    world::gen::JavaRandom rand{seed};
    ItemStack stack = single(id);
    append_enchantment(stack, kUnbreakingId, unbreaking_level);
    constexpr int kTrials = 20000;
    int lost = 0;
    for (int trial = 0; trial < kTrials; ++trial) {
        stack.damage = 0;
        if (attempt_damage(stack, 1, rand)) {
            ++lost;
        }
    }
    return static_cast<double>(lost) / kTrials;
}

}  // namespace

// unbreaking：等级 L 的减免概率 L/(L+1) → 实际掉耐久的概率 1/(L+1)
CYANE_TEST(durability_unbreaking_probability) {
    CYANE_CHECK_NEAR(lost_ratio(kIronPickaxe, 1, 12345), 0.5, 0.02);
    CYANE_CHECK_NEAR(lost_ratio(kIronPickaxe, 3, 12345), 0.25, 0.02);
    // 盔甲先 60% 直通：0.6 + 0.4/(L+1)
    CYANE_CHECK_NEAR(lost_ratio(kIronHelmet, 3, 54321), 0.7, 0.02);
    // 没有 unbreaking：每次都掉
    world::gen::JavaRandom rand{1};
    ItemStack plain = single(kIronPickaxe);
    for (int trial = 0; trial < 16; ++trial) {
        CYANE_CHECK(attempt_damage(plain, 1, rand));
    }
    CYANE_CHECK_EQ(plain.damage, 16);
}

CYANE_TEST(durability_trigger_amounts) {
    // 挖方块（1.12.2 不看工具是否对口，只看硬度 != 0）
    CYANE_CHECK_EQ(block_break_damage(kIronPickaxe, 1.5f), 1);
    CYANE_CHECK_EQ(block_break_damage(kIronSword, 1.5f), 2);
    CYANE_CHECK_EQ(block_break_damage(kShears, 0.0f), 1);
    CYANE_CHECK_EQ(block_break_damage(kIronPickaxe, 0.0f), 0);
    CYANE_CHECK_EQ(block_break_damage(kIronSword, 0.0f), 0);
    CYANE_CHECK_EQ(block_break_damage(kStick, 1.5f), 0);
    CYANE_CHECK_EQ(block_break_damage(kIronHoe, 1.5f), 0);
    // 攻击实体
    CYANE_CHECK_EQ(hit_entity_damage(kIronSword), 1);
    CYANE_CHECK_EQ(hit_entity_damage(kIronPickaxe), 2);
    CYANE_CHECK_EQ(hit_entity_damage(kIronHoe), 1);
    CYANE_CHECK_EQ(hit_entity_damage(kShears), 0);
    CYANE_CHECK_EQ(hit_entity_damage(kStick), 0);
    // 护甲受击：damage/4，不足 1 按 1
    CYANE_CHECK_EQ(armor_damage_amount(1.0f), 1);
    CYANE_CHECK_EQ(armor_damage_amount(5.0f), 1);
    CYANE_CHECK_EQ(armor_damage_amount(8.0f), 2);
    CYANE_CHECK_EQ(armor_damage_amount(20.0f), 5);
    // 盾牌：damage >= 3 才扣 1 + floor(damage)
    CYANE_CHECK_EQ(shield_damage_amount(2.0f), 0);
    CYANE_CHECK_EQ(shield_damage_amount(3.0f), 4);
    CYANE_CHECK_EQ(shield_damage_amount(7.5f), 8);
}

CYANE_TEST(durability_block_break_and_hit) {
    world::gen::JavaRandom rand{7};
    ItemStack pick = single(kIronPickaxe);
    CYANE_CHECK(!damage_on_block_broken(pick, 1.5f, rand, true));  // 创造模式不掉
    CYANE_CHECK_EQ(pick.damage, 0);
    CYANE_CHECK(!damage_on_block_broken(pick, 1.5f, rand, false));
    CYANE_CHECK_EQ(pick.damage, 1);
    CYANE_CHECK(!damage_on_block_broken(pick, 0.0f, rand, false));  // 硬度 0 的方块
    CYANE_CHECK_EQ(pick.damage, 1);

    ItemStack sword = single(kIronSword);
    CYANE_CHECK(!damage_on_hit_entity(sword, rand, false));
    CYANE_CHECK_EQ(sword.damage, 1);
    ItemStack axe_like = single(kIronPickaxe);
    CYANE_CHECK(!damage_on_hit_entity(axe_like, rand, false));
    CYANE_CHECK_EQ(axe_like.damage, 2);
    ItemStack stick = single(kStick);
    CYANE_CHECK(!damage_on_hit_entity(stick, rand, false));
    CYANE_CHECK_EQ(stick.damage, 0);
}

CYANE_TEST(durability_armor_hit) {
    world::gen::JavaRandom rand{11};
    std::array<ItemStack, 4> armor{single(kIronHelmet), single(kIronChestplate),
                                   single(kIronLeggings), single(kIronBoots)};
    CYANE_CHECK_EQ(damage_armor(armor, 8.0f, rand, false), std::size_t{0});
    for (const auto& piece : armor) {
        CYANE_CHECK_EQ(piece.damage, 2);
    }
    CYANE_CHECK_EQ(damage_armor(armor, 8.0f, rand, true), std::size_t{0});
    for (const auto& piece : armor) {
        CYANE_CHECK_EQ(piece.damage, 2);
    }
    // 非 ItemArmor（鞘翅）不参与
    std::array<ItemStack, 1> elytra{single(kElytra)};
    CYANE_CHECK_EQ(damage_armor(elytra, 8.0f, rand, false), std::size_t{0});
    CYANE_CHECK_EQ(elytra[0].damage, 0);
}

// 1.12.2：damage == maxDamage 时还没坏（严格大于才损坏）
CYANE_TEST(durability_break_threshold) {
    world::gen::JavaRandom rand{3};
    ItemStack pick = single(kIronPickaxe, 250);
    CYANE_CHECK(!is_broken(pick));
    CYANE_CHECK(attempt_damage(pick, 1, rand));  // 251 > 250 → 已损坏
    CYANE_CHECK_EQ(pick.damage, 251);
    CYANE_CHECK(is_broken(pick));
    CYANE_CHECK(damage_item(pick, 1, rand, false));  // shrink(1) + damage 归零
    CYANE_CHECK(pick.empty());

    ItemStack stacked{std::int16_t{kIronPickaxe}, 2, std::int16_t{250}, nullptr};
    CYANE_CHECK(damage_item(stacked, 1, rand, false));
    CYANE_CHECK_EQ(stacked.count, 1);
    CYANE_CHECK_EQ(stacked.damage, 0);
}

CYANE_TEST(durability_indestructible_items) {
    world::gen::JavaRandom rand{5};
    ItemStack stick = single(kStick, 3);
    CYANE_CHECK(!is_damageable(stick));
    CYANE_CHECK(!is_damaged(stick));
    CYANE_CHECK(!attempt_damage(stick, 1, rand));
    CYANE_CHECK(!damage_item(stick, 1, rand, false));
    CYANE_CHECK(!damage_on_block_broken(stick, 1.5f, rand, false));
    CYANE_CHECK(!damage_on_hit_entity(stick, rand, false));
    CYANE_CHECK_EQ(stick.damage, 3);
    CYANE_CHECK(!is_broken(stick));
    ItemStack air = ItemStack::air();
    CYANE_CHECK(!attempt_damage(air, 1, rand));
    CYANE_CHECK(!damage_item(air, 1, rand, false));
}

// 经验修补：2 点耐久换 1 点经验
CYANE_TEST(durability_mending) {
    ItemStack pick = single(kIronPickaxe, 100);
    append_enchantment(pick, kMending, 1);
    int xp = 5;
    CYANE_CHECK_EQ(apply_mending(pick, xp), 5);
    CYANE_CHECK_EQ(pick.damage, 90);
    CYANE_CHECK_EQ(xp, 0);

    ItemStack sword = single(kIronSword, 10);
    append_enchantment(sword, kMending, 1);
    int xp_small = 3;
    CYANE_CHECK_EQ(apply_mending(sword, xp_small), 3);  // 只修 2*xp
    CYANE_CHECK_EQ(sword.damage, 4);
    CYANE_CHECK_EQ(xp_small, 0);

    ItemStack plain = single(kIronPickaxe, 100);
    int xp_plain = 5;
    CYANE_CHECK_EQ(apply_mending(plain, xp_plain), 0);
    CYANE_CHECK_EQ(plain.damage, 100);
    CYANE_CHECK_EQ(xp_plain, 5);

    ItemStack pristine = single(kIronPickaxe, 0);
    append_enchantment(pristine, kMending, 1);
    int xp_pristine = 5;
    CYANE_CHECK_EQ(apply_mending(pristine, xp_pristine), 0);
    CYANE_CHECK_EQ(xp_pristine, 5);

    world::gen::JavaRandom rand{9};
    std::array<ItemStack, 3> gear{single(kIronPickaxe), sword, single(kIronHelmet)};
    CYANE_CHECK(pick_mending_item({&gear[0], &gear[1], &gear[2]}, rand) == &gear[1]);
    CYANE_CHECK(pick_mending_item({&gear[0], &gear[2]}, rand) == nullptr);
}

CYANE_TEST(anvil_repair_materials) {
    CYANE_CHECK(anvil::is_repairable(kIronPickaxe, kIronIngot));
    CYANE_CHECK(!anvil::is_repairable(kIronPickaxe, kPlanks));
    CYANE_CHECK(anvil::is_repairable(kWoodSword, kPlanks));
    CYANE_CHECK(anvil::is_repairable(kStoneSword, kCobblestone));
    CYANE_CHECK(anvil::is_repairable(kLeatherHelmet, kLeather));
    CYANE_CHECK(anvil::is_repairable(kChainHelmet, kIronIngot));
    CYANE_CHECK(!anvil::is_repairable(kStick, kIronIngot));
    CYANE_CHECK_EQ(anvil::rarity_cost(kSharpness), 1);    // COMMON
    CYANE_CHECK_EQ(anvil::rarity_cost(kLooting), 4);      // RARE
    CYANE_CHECK_EQ(anvil::rarity_cost(kUnbreakingId), 2);  // UNCOMMON
    CYANE_CHECK_EQ(anvil::rarity_cost(kMending), 4);      // RARE
    CYANE_CHECK(anvil::is_blank(""));
    CYANE_CHECK(anvil::is_blank("  \t"));
    CYANE_CHECK(!anvil::is_blank("Bob"));
}

// 材料修复：每份材料回 maxDamage/4 点耐久，成本 = 消耗的材料数
CYANE_TEST(anvil_material_repair_cost) {
    anvil::State state;
    state.input.item = single(kIronPickaxe, 200);
    state.material.item = ItemStack{kIronIngot, 1, 0, nullptr};
    anvil::update_repair_output(state, false);
    CYANE_CHECK_EQ(state.maximum_cost, 1);
    CYANE_CHECK_EQ(state.material_cost, 1);
    CYANE_CHECK_EQ(state.output.item.damage, 138);
    CYANE_CHECK_EQ(state.output.repair_cost, 1);  // RepairCost = 0*2 + 1

    state.material.item.count = 3;  // 每份回 maxDamage/4 = 62：200 - 3*62 = 14
    anvil::update_repair_output(state, false);
    CYANE_CHECK_EQ(state.maximum_cost, 3);
    CYANE_CHECK_EQ(state.material_cost, 3);
    CYANE_CHECK_EQ(state.output.item.damage, 14);

    anvil::State full;
    full.input.item = single(kIronPickaxe, 0);
    full.material.item = ItemStack{kIronIngot, 1, 0, nullptr};
    anvil::update_repair_output(full, false);
    CYANE_CHECK(full.output.empty());
    CYANE_CHECK_EQ(full.maximum_cost, 0);

    anvil::State wrong;
    wrong.input.item = single(kIronPickaxe, 200);
    wrong.material.item = ItemStack{kPlanks, 1, 0, nullptr};
    anvil::update_repair_output(wrong, false);
    CYANE_CHECK(wrong.output.empty());
    CYANE_CHECK_EQ(wrong.maximum_cost, 0);
}

// 合并：耐久相加 + maxDamage 的 12%，附魔取并集，同附魔取高等级（同级相遇 +1）
CYANE_TEST(anvil_combine_items) {
    anvil::State state;
    state.input.item = single(kIronPickaxe, 200);  // 剩余 50
    append_enchantment(state.input.item, kEfficiency, 1);
    state.material.item = single(kIronPickaxe, 100);  // 剩余 150
    append_enchantment(state.material.item, kEfficiency, 1);
    append_enchantment(state.material.item, kUnbreakingId, 2);
    anvil::update_repair_output(state, false);
    // 250 - (50 + 150 + 250*12/100) = 20
    CYANE_CHECK_EQ(state.output.item.damage, 20);
    CYANE_CHECK_EQ(enchant::level_of(state.output.item, kEfficiency), 2);
    CYANE_CHECK_EQ(enchant::level_of(state.output.item, kUnbreakingId), 2);
    // 2（耐久合并）+ 1*2（efficiency）+ 2*2（unbreaking）= 8
    CYANE_CHECK_EQ(state.maximum_cost, 8);
    CYANE_CHECK_EQ(state.output.repair_cost, 1);

    anvil::State higher;
    higher.input.item = single(kIronSword);
    append_enchantment(higher.input.item, kSharpness, 3);
    higher.material.item = single(kIronSword);
    append_enchantment(higher.material.item, kSharpness, 2);
    anvil::update_repair_output(higher, false);
    CYANE_CHECK_EQ(enchant::level_of(higher.output.item, kSharpness), 3);
    CYANE_CHECK_EQ(higher.maximum_cost, 3);  // 1（COMMON）* 3（结果等级）
}

// 冲突附魔被拒（每冲突一次成本 +1）；全部被拒则没有输出
CYANE_TEST(anvil_enchant_conflicts) {
    anvil::State state;
    state.input.item = single(kIronSword);
    append_enchantment(state.input.item, kSharpness, 3);
    state.material.item = single(kIronSword);
    append_enchantment(state.material.item, kSmite, 2);
    anvil::update_repair_output(state, false);
    CYANE_CHECK(state.output.empty());
    CYANE_CHECK_EQ(state.maximum_cost, 0);
    // 创造模式同样过不了冲突判定
    anvil::update_repair_output(state, true);
    CYANE_CHECK(state.output.empty());

    // 一个被拒、一个被接受：保留被接受的，冲突仍计成本
    anvil::State mixed;
    mixed.input.item = single(kIronSword);
    append_enchantment(mixed.input.item, kSharpness, 3);
    mixed.material.item = single(kIronSword);
    append_enchantment(mixed.material.item, kSmite, 2);
    append_enchantment(mixed.material.item, kLooting, 1);
    anvil::update_repair_output(mixed, false);
    CYANE_CHECK_EQ(enchant::level_of(mixed.output.item, kLooting), 1);
    CYANE_CHECK_EQ(enchant::level_of(mixed.output.item, kSmite), 0);
    // 1（冲突）+ 4*1（looting，RARE）= 5
    CYANE_CHECK_EQ(mixed.maximum_cost, 5);
}

// 附魔书：附魔并入，rarity 成本减半（最低 1），材料消耗记在 materialCost=0（整本消耗）
CYANE_TEST(anvil_enchanted_book) {
    anvil::State state;
    state.input.item = single(kIronSword);
    state.material.item = ItemStack{kEnchantedBook, 1, 0, nullptr};
    append_enchantment(state.material.item, kSharpness, 2);
    append_enchantment(state.material.item, kLooting, 1);
    anvil::update_repair_output(state, false);
    CYANE_CHECK_EQ(enchant::level_of(state.output.item, kSharpness), 2);
    CYANE_CHECK_EQ(enchant::level_of(state.output.item, kLooting), 1);
    // max(1, 1/2)*2 + max(1, 4/2)*1 = 4
    CYANE_CHECK_EQ(state.maximum_cost, 4);
    CYANE_CHECK_EQ(state.material_cost, 0);
}

CYANE_TEST(anvil_rename) {
    anvil::State state;
    state.input.item = single(kIronPickaxe);
    anvil::update_item_name(state, "Bob", false);
    CYANE_CHECK_EQ(state.maximum_cost, 1);
    CYANE_CHECK_EQ(state.output.display_name, "Bob");
    CYANE_CHECK_EQ(state.output.repair_cost, 0);  // 仅重命名不累加 RepairCost

    anvil::State same;
    same.input.item = single(kIronPickaxe);
    same.input.display_name = "Bob";
    anvil::update_item_name(same, "Bob", false);  // 名字没变：成本 0，没有输出
    CYANE_CHECK(same.output.empty());
    CYANE_CHECK_EQ(same.maximum_cost, 0);

    anvil::update_item_name(same, "", false);  // 清空自定义名：成本 1
    CYANE_CHECK_EQ(same.maximum_cost, 1);
    CYANE_CHECK(same.output.display_name.empty());
}

// 经验不足时不能取走结果；取走时扣等级并清空两个输入槽
CYANE_TEST(anvil_take_requires_levels) {
    world::gen::JavaRandom rand{21};
    anvil::State state;
    state.input.item = single(kIronPickaxe, 200);
    state.material.item = ItemStack{kIronIngot, 1, 0, nullptr};
    anvil::update_repair_output(state, false);
    CYANE_CHECK(!anvil::can_take(state, 0, false));
    CYANE_CHECK(anvil::can_take(state, 1, false));
    CYANE_CHECK(anvil::can_take(state, 0, true));

    int level = 1;
    const auto result = state.output;
    const auto wear = anvil::take_result(state, level, false, rand);
    CYANE_CHECK_EQ(level, 0);
    CYANE_CHECK_EQ(result.item.damage, 138);
    CYANE_CHECK(state.input.empty());
    CYANE_CHECK(state.material.empty());
    CYANE_CHECK(state.output.empty());
    CYANE_CHECK_EQ(state.maximum_cost, 0);
    CYANE_CHECK(wear == anvil::Wear::degrade || wear == anvil::Wear::none);

    anvil::State empty;
    anvil::update_repair_output(empty, false);
    CYANE_CHECK(!anvil::can_take(empty, 100, false));
}

// Too Expensive：1.12.2 是 maximumCost >= 40 就拒绝（创造模式除外）；仅重命名时钳到 39
CYANE_TEST(anvil_too_expensive) {
    anvil::State state;
    state.input.item = single(kIronPickaxe, 200);
    state.input.repair_cost = 39;
    state.material.item = ItemStack{kIronIngot, 1, 0, nullptr};
    anvil::update_repair_output(state, false);
    CYANE_CHECK_EQ(state.maximum_cost, 40);
    CYANE_CHECK(state.output.empty());
    anvil::update_repair_output(state, true);
    CYANE_CHECK(!state.output.empty());

    anvil::State rename;
    rename.input.item = single(kIronPickaxe);
    rename.input.repair_cost = 39;
    anvil::update_item_name(rename, "Bob", false);
    CYANE_CHECK_EQ(rename.maximum_cost, 39);
    CYANE_CHECK(!rename.output.empty());

    anvil::State ok;
    ok.input.item = single(kIronPickaxe, 200);
    ok.input.repair_cost = 38;
    ok.material.item = ItemStack{kIronIngot, 1, 0, nullptr};
    anvil::update_repair_output(ok, false);
    CYANE_CHECK_EQ(ok.maximum_cost, 39);
    CYANE_CHECK(!ok.output.empty());
}
