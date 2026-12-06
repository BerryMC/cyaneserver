#include <cmath>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "cyane/item/enchant_random.hpp"
#include "cyane/item/enchant_combat.hpp"
#include "cyane/item/enchant_table.hpp"
#include "cyane/item/enchantment.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/world/loot/loot_table.hpp"
#include "test_framework.hpp"

using namespace cyane;
namespace ench = cyane::item::enchant;

// 登记表：32 项、id 唯一、名字唯一、参数自洽
CYANE_TEST(enchantment_registry_shape) {
    CYANE_CHECK_EQ(ench::kEnchantments.size(), std::size_t{30});
    std::set<int> ids;
    std::set<std::string_view> names;
    for (const auto& def : ench::kEnchantments) {
        ids.insert(def.id);
        names.insert(def.name);
        CYANE_CHECK(def.max_level >= 1);
        CYANE_CHECK(def.weight >= 1 && def.weight <= 10);
        // min <= max：对每一级都必须成立
        for (int level = 1; level <= def.max_level; ++level) {
            CYANE_CHECK(ench::min_enchantability(def, level) <=
                        ench::max_enchantability(def, level));
        }
    }
    CYANE_CHECK_EQ(ids.size(), std::size_t{30});
    CYANE_CHECK_EQ(names.size(), std::size_t{30});
    // 原版 id 段
    CYANE_CHECK_EQ(ench::find_def(0)->name, "protection");
    CYANE_CHECK_EQ(ench::find_def(16)->name, "sharpness");
    CYANE_CHECK_EQ(ench::find_def(35)->name, "fortune");
    CYANE_CHECK_EQ(ench::find_def(70)->name, "mending");
    CYANE_CHECK(ench::find_def(15) == nullptr);  // 15 在原版是空位
}

// 名字解析同时接受裸名与 minecraft: 前缀
CYANE_TEST(enchantment_id_by_name_accepts_namespaced) {
    CYANE_CHECK_EQ(ench::enchantment_id_by_name("sharpness"), 16);
    CYANE_CHECK_EQ(ench::enchantment_id_by_name("minecraft:sharpness"), 16);
    CYANE_CHECK_EQ(ench::enchantment_id_by_name("minecraft:mending"), 70);
    CYANE_CHECK_EQ(ench::enchantment_id_by_name("nope"), -1);
}

// 附魔能力：工具/剑按材质，盔甲按 ArmorMaterial，弓/竿/书为 1
CYANE_TEST(enchantment_item_enchantability) {
    CYANE_CHECK_EQ(ench::item_enchantability(268), 15);   // 木剑
    CYANE_CHECK_EQ(ench::item_enchantability(272), 5);    // 石剑
    CYANE_CHECK_EQ(ench::item_enchantability(267), 14);   // 铁剑
    CYANE_CHECK_EQ(ench::item_enchantability(276), 10);   // 钻石剑
    CYANE_CHECK_EQ(ench::item_enchantability(283), 22);   // 金剑
    CYANE_CHECK_EQ(ench::item_enchantability(278), 10);   // 钻石镐
    CYANE_CHECK_EQ(ench::item_enchantability(298), 15);   // 皮革头盔
    CYANE_CHECK_EQ(ench::item_enchantability(306), 9);    // 铁头盔
    CYANE_CHECK_EQ(ench::item_enchantability(310), 10);   // 钻石头盔
    CYANE_CHECK_EQ(ench::item_enchantability(314), 25);   // 金头盔
    CYANE_CHECK_EQ(ench::item_enchantability(261), 1);    // 弓
    CYANE_CHECK_EQ(ench::item_enchantability(346), 1);    // 钓竿
    CYANE_CHECK_EQ(ench::item_enchantability(1), 0);      // 石头（不可附魔）
}

// EnumEnchantmentType 与子类 canApply 的覆盖（斧吃伤害类、剪刀吃效率、护甲吃荆棘）
CYANE_TEST(enchantment_can_apply_at_table) {
    // 剑吃伤害类、击退、火焰附加、抢夺、横扫
    CYANE_CHECK(ench::can_apply_at_table(16, 276));
    CYANE_CHECK(ench::can_apply_at_table(19, 276));
    CYANE_CHECK(!ench::can_apply_at_table(32, 276));  // 效率只给工具
    // 斧：既是 DIGGER 也额外吃伤害类
    CYANE_CHECK(ench::can_apply_at_table(32, 279));
    CYANE_CHECK(ench::can_apply_at_table(16, 279));
    // 剪刀吃效率（EnchantmentDigging.canApply 的 ItemShears 分支）
    CYANE_CHECK(ench::can_apply_at_table(32, 359));
    // 盔甲：保护类 + 荆棘 + 耐久
    CYANE_CHECK(ench::can_apply_at_table(0, 310));
    CYANE_CHECK(ench::can_apply_at_table(7, 310));
    CYANE_CHECK(ench::can_apply_at_table(34, 310));
    // 头盔专属：水下呼吸、水下速掘
    CYANE_CHECK(ench::can_apply_at_table(5, 310));
    CYANE_CHECK(!ench::can_apply_at_table(5, 311));  // 胸甲不行
    // 靴子专属：深海探索者、冰霜行者
    CYANE_CHECK(ench::can_apply_at_table(8, 313));
    CYANE_CHECK(!ench::can_apply_at_table(8, 310));
    // 弓
    CYANE_CHECK(ench::can_apply_at_table(48, 261));
    CYANE_CHECK(!ench::can_apply_at_table(48, 276));
    // 耐久：任何可损坏物品
    CYANE_CHECK(ench::can_apply_at_table(34, 276));
    CYANE_CHECK(!ench::can_apply_at_table(34, 1));
}

// 互斥规则
CYANE_TEST(enchantment_compatibility_rules) {
    // 三类伤害附魔互斥
    CYANE_CHECK(!ench::can_apply_together(16, 17));
    CYANE_CHECK(!ench::can_apply_together(17, 18));
    // 精准采集 ↔ 时运
    CYANE_CHECK(!ench::can_apply_together(33, 35));
    // 无限 ↔ 经验修补
    CYANE_CHECK(!ench::can_apply_together(51, 70));
    // 冰霜行者 ↔ 深海探索者
    CYANE_CHECK(!ench::can_apply_together(9, 8));
    // 同类保护互斥
    CYANE_CHECK(!ench::can_apply_together(0, 1));
    CYANE_CHECK(!ench::can_apply_together(3, 4));
    // 但摔落保护可以和其他保护共存
    CYANE_CHECK(ench::can_apply_together(2, 0));
    CYANE_CHECK(ench::can_apply_together(2, 1));
    // 不相关的两类可以共存
    CYANE_CHECK(ench::can_apply_together(16, 34));
    CYANE_CHECK(ench::can_apply_together(32, 34));
    // 自身不共存
    CYANE_CHECK(!ench::can_apply_together(16, 16));
}

// buildEnchantmentList：可复现、等级不超上限、结果内部互不冲突
CYANE_TEST(enchant_random_list_is_consistent) {
    constexpr std::int16_t kDiamondSword = 276;
    for (int seed = 0; seed < 30; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        const auto list = ench::build_enchantment_list(rand, kDiamondSword, 30, false);
        CYANE_CHECK(!list.empty());
        for (const auto& data : list) {
            const auto* def = ench::find_def(data.id);
            CYANE_CHECK(def != nullptr);
            if (def == nullptr) continue;
            CYANE_CHECK(data.level >= 1 && data.level <= def->max_level);
            CYANE_CHECK(!def->treasure);  // allow_treasure = false
        }
        // 互不冲突
        for (std::size_t i = 0; i < list.size(); ++i) {
            for (std::size_t j = i + 1; j < list.size(); ++j) {
                CYANE_CHECK(ench::can_apply_together(list[i].id, list[j].id));
            }
        }
    }

    // 同种子可复现
    world::gen::JavaRandom a{99};
    world::gen::JavaRandom b{99};
    const auto first = ench::build_enchantment_list(a, kDiamondSword, 20, true);
    const auto second = ench::build_enchantment_list(b, kDiamondSword, 20, true);
    CYANE_CHECK_EQ(first.size(), second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CYANE_CHECK_EQ(first[i].id, second[i].id);
        CYANE_CHECK_EQ(first[i].level, second[i].level);
    }
}

// 不可附魔的物品（附魔能力 0）返回空表；书可以吃任意附魔
CYANE_TEST(enchant_random_handles_unenchantable_and_book) {
    world::gen::JavaRandom rand{1};
    CYANE_CHECK(ench::build_enchantment_list(rand, 1, 30, false).empty());

    world::gen::JavaRandom book_rand{1};
    const auto book = ench::build_enchantment_list(book_rand, 340, 30, false);
    CYANE_CHECK(!book.empty());
}

// enchantment_datas：power 越高可选附魔越多；treasure 受 allow_treasure 控制
CYANE_TEST(enchantment_datas_power_and_treasure) {
    const auto low = ench::enchantment_datas(1, 276, false);
    const auto high = ench::enchantment_datas(60, 276, false);
    CYANE_CHECK(high.size() >= low.size());

    // 经验修补是宝藏附魔：不允许宝藏时不出现在候选里
    for (const auto& data : ench::enchantment_datas(60, 276, false)) {
        CYANE_CHECK(data.id != 70);
    }
    bool saw_treasure = false;
    for (const auto& data : ench::enchantment_datas(60, 276, true)) {
        if (data.id == 70) saw_treasure = true;
    }
    CYANE_CHECK(saw_treasure);
}

// 附魔台等级计算：0 < 1 < 2 三档递增；不可附魔物品为 0
CYANE_TEST(enchant_ability_calc_increases_by_slot) {
    for (int seed = 0; seed < 20; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        const auto low = ench::calc_item_stack_enchantability(rand, 276, 0, 30);
        const auto mid = ench::calc_item_stack_enchantability(rand, 276, 1, 30);
        const auto high = ench::calc_item_stack_enchantability(rand, 276, 2, 30);
        CYANE_CHECK(low >= 1);
        CYANE_CHECK(mid >= 1);
        CYANE_CHECK(high >= 1);
        CYANE_CHECK(low <= high);
        CYANE_CHECK(mid <= high);
    }
    world::gen::JavaRandom rand{5};
    CYANE_CHECK_EQ(ench::calc_item_stack_enchantability(rand, 1, 0, 30), 0);
}

// 战利品表 enchant_with_levels：真实资产 end_city_treasure 会产出附魔物品
CYANE_TEST(loot_enchant_with_levels_produces_enchanted_items) {
    world::loot::LootTableManager manager{
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        }};
    CYANE_CHECK_EQ(manager.load_directory("assets/minecraft/loot_tables"), std::size_t{82});

    bool saw_enchanted = false;
    for (int seed = 0; seed < 60 && !saw_enchanted; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        for (const auto& stack : manager.generate("minecraft:chests/end_city_treasure", rand,
                                                  world::loot::LootContext{})) {
            if (stack.extra != nullptr && !stack.extra->enchants.empty()) {
                saw_enchanted = true;
                for (const auto& entry : stack.extra->enchants) {
                    CYANE_CHECK(ench::find_def(entry.id) != nullptr);
                    CYANE_CHECK(entry.level >= 1);
                }
            }
        }
    }
    CYANE_CHECK(saw_enchanted);
}

// enchant_randomly：带白名单只出白名单附魔；书转成附魔书
CYANE_TEST(loot_enchant_randomly_respects_whitelist_and_book) {
    world::loot::LootTableManager manager{
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        }};
    CYANE_CHECK(manager.add_table_json("minecraft:test/enchanted_book", R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:book", "weight": 1,
             "functions": [{"function": "enchant_randomly"}]}
        ]}]
    })"));
    bool saw_book = false;
    for (int seed = 0; seed < 10; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        const auto items = manager.generate("minecraft:test/enchanted_book", rand,
                                            world::loot::LootContext{});
        CYANE_CHECK_EQ(items.size(), std::size_t{1});
        if (items.empty()) continue;
        CYANE_CHECK_EQ(items[0].id, item::kEnchantedBookItem);
        CYANE_CHECK(items[0].extra != nullptr && !items[0].extra->enchants.empty());
        saw_book = true;
    }
    CYANE_CHECK(saw_book);

    CYANE_CHECK(manager.add_table_json("minecraft:test/whitelist", R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:diamond_sword", "weight": 1,
             "functions": [{"function": "enchant_randomly",
                            "enchantments": ["minecraft:sharpness"]}]}
        ]}]
    })"));
    for (int seed = 0; seed < 10; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        const auto items = manager.generate("minecraft:test/whitelist", rand,
                                            world::loot::LootContext{});
        CYANE_CHECK_EQ(items.size(), std::size_t{1});
        if (items.empty()) continue;
        CYANE_CHECK(items[0].extra != nullptr);
        if (items[0].extra == nullptr) continue;
        CYANE_CHECK_EQ(items[0].extra->enchants.size(), std::size_t{1});
        CYANE_CHECK_EQ(items[0].extra->enchants[0].id, 16);  // 只有锐利
    }
}

// 附魔随 slot 网络往返（write_slot / read_slot 的 ench NBT）
CYANE_TEST(item_stack_enchants_survive_network_roundtrip) {
    auto payload = std::make_shared<item::ItemExtra>();
    payload->enchants.push_back(item::EnchantedEntry{16, 5});
    payload->enchants.push_back(item::EnchantedEntry{34, 3});
    const item::ItemStack original{276, 1, 0, payload};

    ByteWriter out;
    item::write_slot(out, original);
    ByteReader in{out.data()};
    const auto decoded = item::read_slot(in);
    CYANE_CHECK(decoded.has_value());
    if (!decoded) return;
    CYANE_CHECK_EQ(decoded->id, 276);
    CYANE_CHECK_EQ(decoded->count, 1);
    CYANE_CHECK(decoded->extra != nullptr);
    if (decoded->extra == nullptr) return;
    CYANE_CHECK_EQ(decoded->extra->enchants.size(), std::size_t{2});
    CYANE_CHECK_EQ(decoded->extra->enchants[0].id, 16);
    CYANE_CHECK_EQ(decoded->extra->enchants[0].level, 5);
    CYANE_CHECK_EQ(decoded->extra->enchants[1].id, 34);
    CYANE_CHECK_EQ(decoded->extra->enchants[1].level, 3);

    // 无附魔的物品仍是 TAG_End（不引入多余 NBT）
    ByteWriter plain;
    item::write_slot(plain, item::ItemStack{1, 1, 0});
    ByteReader plain_in{plain.data()};
    const auto plain_decoded = item::read_slot(plain_in);
    CYANE_CHECK(plain_decoded.has_value());
    if (plain_decoded) {
        CYANE_CHECK(plain_decoded->extra == nullptr);
    }
}

// 附魔物品不堆叠（同 id/damage 但附魔不同）
CYANE_TEST(item_stack_enchanted_items_do_not_stack) {
    auto a = std::make_shared<item::ItemExtra>();
    a->enchants.push_back(item::EnchantedEntry{16, 1});
    auto b = std::make_shared<item::ItemExtra>();
    b->enchants.push_back(item::EnchantedEntry{16, 2});

    const item::ItemStack plain{276, 1, 0};
    const item::ItemStack first{276, 1, 0, a};
    const item::ItemStack second{276, 1, 0, b};
    const item::ItemStack same{276, 1, 0, a};

    CYANE_CHECK(!first.stacks_with(second));  // 等级不同
    CYANE_CHECK(first.stacks_with(same));     // 完全相同
    CYANE_CHECK(!first.stacks_with(plain));   // 一个有附魔一个没有
    CYANE_CHECK(plain.stacks_with(item::ItemStack{276, 1, 0}));
}

// 书架加成采样：3×3 相邻列、跳过中心、每列两格都要是空气
CYANE_TEST(enchant_table_bookshelf_power) {
    // 空世界：无书架 → 0
    CYANE_CHECK_EQ(item::enchant::bookshelf_power(
                       [](std::int32_t, std::int32_t, std::int32_t) { return 0; }, 0, 64, 0),
                   0);

    // 全部是书架：4 个正方向各 2 个采样点、4 个对角方向各 6 个 → 4*2 + 4*6 = 32
    const auto power_all = item::enchant::bookshelf_power(
        [](std::int32_t x, std::int32_t /*y*/, std::int32_t z) {
            // 相邻列必须是空气，书架在 2 格外
            const bool near = std::abs(x) <= 1 && std::abs(z) <= 1;
            return near ? 0 : 47;
        },
        0, 64, 0);
    CYANE_CHECK_EQ(power_all, 32);

    // 一列被挡住（非空气）→ 该列不计
    const auto blocked = item::enchant::bookshelf_power(
        [](std::int32_t x, std::int32_t /*y*/, std::int32_t z) {
            if (x == 1 && (z == -1 || z == 0 || z == 1)) {
                return 1;  // 方块挡住这一列
            }
            const bool near = std::abs(x) <= 1 && std::abs(z) <= 1;
            return near ? 0 : 47;
        },
        0, 64, 0);
    CYANE_CHECK(blocked < power_all);

    // 上格被挡 → 整列不计（两格都要是空气）
    const auto top_blocked = item::enchant::bookshelf_power(
        [](std::int32_t x, std::int32_t y, std::int32_t z) {
            if (y == 65 && x == 1 && z == 0) {
                return 1;
            }
            const bool near = std::abs(x) <= 1 && std::abs(z) <= 1;
            return near ? 0 : 47;
        },
        0, 64, 0);
    CYANE_CHECK_EQ(top_blocked, power_all - 2);
}

// 三档等级：power 越大等级越高，且第 i 档至少 i+1 才保留
CYANE_TEST(enchant_table_levels_scale_with_power) {
    item::enchant::EnchantTableState low;
    low.item = item::ItemStack{276, 1, 0};  // 钻石剑
    low.xp_seed = 1234;
    item::enchant::refresh_table(low, 0);

    item::enchant::EnchantTableState high;
    high.item = item::ItemStack{276, 1, 0};
    high.xp_seed = 1234;
    item::enchant::refresh_table(high, 30);

    // 低 power 下第 3 档应当是 0（不足 3 级）
    CYANE_CHECK(low.levels[2] == 0 || low.levels[2] < high.levels[2]);
    CYANE_CHECK(high.levels[0] >= 1);
    CYANE_CHECK(high.levels[1] >= 2);
    CYANE_CHECK(high.levels[2] >= 3);
    // 递增
    CYANE_CHECK(high.levels[0] <= high.levels[1]);
    CYANE_CHECK(high.levels[1] <= high.levels[2]);

    // 不可附魔的物品三档全 0
    item::enchant::EnchantTableState stone;
    stone.item = item::ItemStack{1, 1, 0};
    stone.xp_seed = 1234;
    item::enchant::refresh_table(stone, 30);
    CYANE_CHECK_EQ(stone.levels[0], 0);
    CYANE_CHECK_EQ(stone.levels[1], 0);
    CYANE_CHECK_EQ(stone.levels[2], 0);
    CYANE_CHECK_EQ(stone.clue_id[0], -1);
}

// 受理条件：青金石数 >= button+1、等级 >= button+1 且 >= levels[button]
CYANE_TEST(enchant_table_can_enchant_gates) {
    item::enchant::EnchantTableState state;
    state.item = item::ItemStack{276, 1, 0};
    state.lapis = item::ItemStack{351, 3, 4};
    state.levels = {10, 20, 30};

    // 创造模式：只看 levels
    CYANE_CHECK(item::enchant::can_enchant(state, 0, 0, true));
    CYANE_CHECK(item::enchant::can_enchant(state, 2, 0, true));
    // 生存：第 1 档要 1 级 + 1 青金石
    CYANE_CHECK(item::enchant::can_enchant(state, 0, 10, false));
    CYANE_CHECK(!item::enchant::can_enchant(state, 0, 0, false));  // 等级不够
    // 第 3 档要 3 级等级、3 个青金石，且等级 >= 30
    CYANE_CHECK(!item::enchant::can_enchant(state, 2, 10, false));
    CYANE_CHECK(item::enchant::can_enchant(state, 2, 30, false));
    // 青金石不足
    state.lapis.count = 2;
    CYANE_CHECK(!item::enchant::can_enchant(state, 2, 30, false));
    CYANE_CHECK(item::enchant::can_enchant(state, 1, 30, false));
    // 无论文物品
    state.item = item::ItemStack::air();
    CYANE_CHECK(!item::enchant::can_enchant(state, 0, 30, false));
    // 越界 button
    CYANE_CHECK(!item::enchant::can_enchant(state, -1, 30, true));
    CYANE_CHECK(!item::enchant::can_enchant(state, 3, 30, true));
}

// 施法：产出带附魔的物品；书转成附魔书；创造模式不扣材料
CYANE_TEST(enchant_table_apply) {
    item::enchant::EnchantTableState state;
    state.item = item::ItemStack{276, 1, 0};
    state.lapis = item::ItemStack{351, 3, 4};
    state.xp_seed = 777;
    item::enchant::refresh_table(state, 30);

    const auto before = state.item;
    auto result = item::enchant::apply_enchant(state, 0, /*creative=*/false);
    CYANE_CHECK(result.applied);
    CYANE_CHECK_EQ(result.lapis_cost, 1);
    CYANE_CHECK_EQ(result.level_cost, 1);
    CYANE_CHECK(state.item.extra != nullptr && !state.item.extra->enchants.empty());
    CYANE_CHECK_EQ(state.item.id, 276);  // 剑还是剑
    CYANE_CHECK(state.item.extra != before.extra);

    // 创造模式：没有青金石也能施法，且不报消耗
    item::enchant::EnchantTableState creative;
    creative.item = item::ItemStack{276, 1, 0};
    creative.xp_seed = 777;
    item::enchant::refresh_table(creative, 30);
    const auto free = item::enchant::apply_enchant(creative, 0, /*creative=*/true);
    CYANE_CHECK(free.applied);
    CYANE_CHECK_EQ(free.lapis_cost, 0);
    CYANE_CHECK(!creative.item.extra->enchants.empty());

    // 空书 → 附魔书
    item::enchant::EnchantTableState book;
    book.item = item::ItemStack{340, 1, 0};
    book.xp_seed = 999;
    item::enchant::refresh_table(book, 30);
    const auto enchanted_book = item::enchant::apply_enchant(book, 1, /*creative=*/true);
    CYANE_CHECK(enchanted_book.applied);
    CYANE_CHECK_EQ(book.item.id, item::kEnchantedBookItem);
    CYANE_CHECK(book.item.extra != nullptr && book.item.extra->enchants.size() >= 1);
}

// getEnchantmentList：同 xpSeed + slot 可复现；书若多附魔会随机去掉一个
CYANE_TEST(enchant_table_list_deterministic_and_book_trims) {
    const item::ItemStack sword{276, 1, 0};
    const auto first = item::enchant::table_enchantment_list(4242, 0, sword, 40);
    const auto second = item::enchant::table_enchantment_list(4242, 0, sword, 40);
    CYANE_CHECK_EQ(first.size(), second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CYANE_CHECK_EQ(first[i].id, second[i].id);
        CYANE_CHECK_EQ(first[i].level, second[i].level);
    }
    // 不同 slot 走不同种子
    bool differs = false;
    for (int slot = 0; slot < 3 && !differs; ++slot) {
        const auto other = item::enchant::table_enchantment_list(4242, slot, sword, 40);
        if (other.size() != first.size()) {
            differs = true;
            break;
        }
        for (std::size_t i = 0; i < other.size(); ++i) {
            if (other[i].id != first[i].id) {
                differs = true;
                break;
            }
        }
    }
    CYANE_CHECK(differs);
}

// EnchantmentDamage.calcDamageByCreature：锋利/亡灵杀手/节肢杀手
CYANE_TEST(enchant_combat_damage_bonus) {
    // 锋利每级 +0.5，1 级 +1.0
    auto sharp1 = std::make_shared<item::ItemExtra>();
    sharp1->enchants.push_back(item::EnchantedEntry{16, 1});
    const item::ItemStack sword{276, 1, 0, sharp1};
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(sword, item::enchant::Creature::undefined),
                     1.0f, 1e-6);

    auto sharp5 = std::make_shared<item::ItemExtra>();
    sharp5->enchants.push_back(item::EnchantedEntry{16, 5});
    const item::ItemStack strong{276, 1, 0, sharp5};
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(strong, item::enchant::Creature::undefined),
                     3.0f, 1e-6);  // 1 + 4*0.5

    // 亡灵杀手：对亡灵 level*2.5，对其他为 0
    auto smite = std::make_shared<item::ItemExtra>();
    smite->enchants.push_back(item::EnchantedEntry{17, 3});
    const item::ItemStack smiter{276, 1, 0, smite};
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(smiter, item::enchant::Creature::undead),
                     7.5f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(smiter, item::enchant::Creature::undefined),
                     0.0f, 1e-6);

    // 节肢杀手：只对节肢
    auto bane = std::make_shared<item::ItemExtra>();
    bane->enchants.push_back(item::EnchantedEntry{18, 2});
    const item::ItemStack baner{276, 1, 0, bane};
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(baner, item::enchant::Creature::arthropod),
                     5.0f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(baner, item::enchant::Creature::undead),
                     0.0f, 1e-6);

    // 无附魔为 0
    CYANE_CHECK_NEAR(item::enchant::damage_bonus(item::ItemStack{276, 1, 0},
                                                 item::enchant::Creature::undead),
                     0.0f, 1e-6);
}

// 保护类：按来源给不同权重，封顶 20
CYANE_TEST(enchant_combat_protection_modifier) {
    auto make_armor = [](std::vector<item::EnchantedEntry> entries) {
        auto payload = std::make_shared<item::ItemExtra>();
        payload->enchants = std::move(entries);
        return item::ItemStack{310, 1, 0, payload};
    };

    const std::vector<item::ItemStack> plain{make_armor({{0, 4}})};
    item::enchant::DamageSource melee;
    CYANE_CHECK_EQ(item::enchant::protection_modifier(plain, melee), 4);

    // 火焰保护对火焰伤害翻倍，对其他为 0
    const std::vector<item::ItemStack> fired{make_armor({{1, 3}})};
    item::enchant::DamageSource fire;
    fire.fire = true;
    CYANE_CHECK_EQ(item::enchant::protection_modifier(fired, fire), 6);
    CYANE_CHECK_EQ(item::enchant::protection_modifier(fired, melee), 0);

    // 摔落保护 ×3
    const std::vector<item::ItemStack> fall{make_armor({{2, 4}})};
    item::enchant::DamageSource falling;
    falling.fall = true;
    CYANE_CHECK_EQ(item::enchant::protection_modifier(fall, falling), 12);

    // 爆炸/弹射 ×2
    const std::vector<item::ItemStack> blast{make_armor({{3, 2}})};
    item::enchant::DamageSource explosion;
    explosion.explosion = true;
    CYANE_CHECK_EQ(item::enchant::protection_modifier(blast, explosion), 4);

    // 四件装备叠加
    const std::vector<item::ItemStack> full{make_armor({{0, 2}}), make_armor({{0, 2}}),
                                            make_armor({{0, 2}}), make_armor({{0, 2}})};
    CYANE_CHECK_EQ(item::enchant::protection_modifier(full, melee), 8);

    // 魔法伤害（canHarmInCreative）不给减免
    item::enchant::DamageSource magic;
    magic.magic = true;
    CYANE_CHECK_EQ(item::enchant::protection_modifier(full, magic), 0);
}

// CombatRules 的两个减免公式
CYANE_TEST(enchant_combat_absorb_formulas) {
    // getDamageAfterMagicAbsorb：damage * (1 - clamp(m,0,20)/25)
    CYANE_CHECK_NEAR(item::enchant::damage_after_magic_absorb(20.0f, 0.0f), 20.0f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::damage_after_magic_absorb(20.0f, 5.0f), 16.0f, 1e-6);
    // modifier 被钳到 20 → 20 * (1 - 20/25) = 4
    CYANE_CHECK_NEAR(item::enchant::damage_after_magic_absorb(20.0f, 25.0f), 4.0f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::damage_after_magic_absorb(25.0f, 20.0f), 5.0f, 1e-6);

    // getDamageAfterAbsorb：护甲越高减免越多，且下限是 armor*0.2
    CYANE_CHECK_NEAR(item::enchant::damage_after_absorb(10.0f, 0.0f, 0.0f), 10.0f, 1e-6);
    const auto reduced = item::enchant::damage_after_absorb(10.0f, 20.0f, 0.0f);
    CYANE_CHECK(reduced < 10.0f);
    CYANE_CHECK(reduced > 0.0f);
    // 高伤害穿透护甲：f1 被钳到 armor*0.2
    const auto huge = item::enchant::damage_after_absorb(100.0f, 20.0f, 0.0f);
    CYANE_CHECK_NEAR(huge, 100.0f * (1.0f - 4.0f / 25.0f), 1e-4);
}

// 荆棘：等级 0 永不触发；伤害 1..4，超过 10 级为 level-10
CYANE_TEST(enchant_combat_thorns) {
    world::gen::JavaRandom rand{12345};
    CYANE_CHECK(!item::enchant::thorns_should_hit(0, rand));

    // 等级 3：期望触发率约 45%
    world::gen::JavaRandom hit_rand{99};
    int hits = 0;
    for (int i = 0; i < 2000; ++i) {
        if (item::enchant::thorns_should_hit(3, hit_rand)) {
            ++hits;
        }
    }
    CYANE_CHECK(hits > 700 && hits < 1100);  // 0.45 * 2000 = 900

    // 伤害公式
    world::gen::JavaRandom dmg_rand{7};
    for (int i = 0; i < 50; ++i) {
        const auto value = item::enchant::thorns_damage(2, dmg_rand);
        CYANE_CHECK(value >= 1 && value <= 4);
    }
    CYANE_CHECK_EQ(item::enchant::thorns_damage(15, dmg_rand), 5);  // 15-10
}

// 横扫比例：1 - 1/(level+1)
CYANE_TEST(enchant_combat_sweeping_ratio) {
    CYANE_CHECK_NEAR(item::enchant::sweeping_ratio(0), 0.0f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::sweeping_ratio(1), 0.5f, 1e-6);
    CYANE_CHECK_NEAR(item::enchant::sweeping_ratio(3), 0.75f, 1e-6);
}

// level_of / max_level_of
CYANE_TEST(enchant_combat_level_lookup) {
    auto payload = std::make_shared<item::ItemExtra>();
    payload->enchants.push_back(item::EnchantedEntry{16, 3});
    payload->enchants.push_back(item::EnchantedEntry{34, 2});
    const item::ItemStack stack{276, 1, 0, payload};
    CYANE_CHECK_EQ(item::enchant::level_of(stack, 16), 3);
    CYANE_CHECK_EQ(item::enchant::level_of(stack, 34), 2);
    CYANE_CHECK_EQ(item::enchant::level_of(stack, 35), 0);
    CYANE_CHECK_EQ(item::enchant::level_of(item::ItemStack{276, 1, 0}, 16), 0);

    auto other = std::make_shared<item::ItemExtra>();
    other->enchants.push_back(item::EnchantedEntry{16, 5});
    const std::vector<item::ItemStack> set{stack, item::ItemStack{311, 1, 0, other}};
    CYANE_CHECK_EQ(item::enchant::max_level_of(set, 16), 5);
    CYANE_CHECK_EQ(item::enchant::max_level_of(set, 34), 2);
}

// 效率附魔：只对有效工具加成，且是 speed += level^2+1 而不是乘法
CYANE_TEST(enchant_combat_efficiency) {
    constexpr std::uint16_t kStone = 1;          // 石头方块
    constexpr std::int16_t kDiamondPick = 278;   // 钻石镐

    const auto base = item::dig_duration_ms(kStone, kDiamondPick, true, 0);
    const auto eff1 = item::dig_duration_ms(kStone, kDiamondPick, true, 1);
    const auto eff3 = item::dig_duration_ms(kStone, kDiamondPick, true, 3);
    CYANE_CHECK(eff1 <= base);
    CYANE_CHECK(eff3 <= eff1);

    // 空手/无效工具：效率不起作用
    const auto hand_base = item::dig_duration_ms(kStone, 0, true, 0);
    const auto hand_eff = item::dig_duration_ms(kStone, 0, true, 5);
    CYANE_CHECK_NEAR(hand_eff, hand_base, 1e-3);

    // 加成公式本身
    CYANE_CHECK_NEAR(item::efficiency_bonus(0), 0.0f, 1e-6);
    CYANE_CHECK_NEAR(item::efficiency_bonus(1), 2.0f, 1e-6);  // 1*1+1
    CYANE_CHECK_NEAR(item::efficiency_bonus(3), 10.0f, 1e-6); // 3*3+1
}

// 生物掉落走 entities/*.json：真实资产里有对应的表，且 killed_by_player 门控生效
CYANE_TEST(enchant_combat_mob_loot_tables) {
    world::loot::LootTableManager manager{
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        }};
    CYANE_CHECK_EQ(manager.load_directory("assets/minecraft/loot_tables"), std::size_t{82});

    // 本项目建模的生物都应有掉落表
    for (const char* name : {"zombie", "skeleton", "spider", "creeper", "pig", "cow", "sheep",
                             "chicken"}) {
        std::string table{"minecraft:entities/"};
        table += name;
        CYANE_CHECK(manager.find(table) != nullptr);
    }

    // 僵尸：被玩家击杀时才有铁锭/装备（killed_by_player 池）
    std::size_t mob_kill_items = 0;
    std::size_t player_kill_items = 0;
    for (int seed = 0; seed < 80; ++seed) {
        world::gen::JavaRandom mob_rand{static_cast<std::uint64_t>(seed)};
        world::loot::LootContext mob_ctx;
        mob_kill_items +=
            manager.generate("minecraft:entities/zombie", mob_rand, mob_ctx).size();

        world::gen::JavaRandom player_rand{static_cast<std::uint64_t>(seed)};
        world::loot::LootContext player_ctx;
        player_ctx.killer_is_player = true;
        player_ctx.has_living_killer = true;
        player_kill_items +=
            manager.generate("minecraft:entities/zombie", player_rand, player_ctx).size();
    }
    CYANE_CHECK(player_kill_items > mob_kill_items);
}
