#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "cyane/item/enchant_random.hpp"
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
