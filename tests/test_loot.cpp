#include <array>
#include <map>
#include <tuple>
#include <string>
#include <vector>

#include <memory>

#include "cyane/item/item_names.hpp"
#include "cyane/net/container_store.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/loot/loot_table.hpp"
#include "test_framework.hpp"

using namespace cyane;

namespace {

world::loot::LootTableManager make_manager() {
    return world::loot::LootTableManager{
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        }};
}

}  // namespace

// item_id_by_name 必须同时接受裸名和 minecraft: 前缀（loot_tables 用带前缀写法）
CYANE_TEST(item_id_by_name_accepts_namespaced) {
    CYANE_CHECK_EQ(item::item_id_by_name("stone"), 1);
    CYANE_CHECK_EQ(item::item_id_by_name("minecraft:stone"), 1);
    CYANE_CHECK_EQ(item::item_id_by_name("minecraft:diamond"), 264);
    CYANE_CHECK_EQ(item::item_id_by_name("not_a_real_item"), -1);
}

// 真实资产：82 张表全部可加载（jar 里 entities/bat.json 等是 {}，应视为空表）
CYANE_TEST(loot_tables_load_from_vanilla_assets) {
    auto manager = make_manager();
    const auto loaded = manager.load_directory("assets/minecraft/loot_tables");
    CYANE_CHECK_EQ(loaded, std::size_t{82});
    CYANE_CHECK(manager.find("minecraft:chests/simple_dungeon") != nullptr);
    CYANE_CHECK(manager.find("minecraft:chests/end_city_treasure") != nullptr);
    CYANE_CHECK(manager.find("minecraft:chests/woodland_mansion") != nullptr);
    CYANE_CHECK(manager.find("minecraft:entities/zombie") != nullptr);
    // 空表存在但生成 0 件
    CYANE_CHECK(manager.find("minecraft:empty") != nullptr);
    world::gen::JavaRandom rand{99};
    CYANE_CHECK(manager.generate("minecraft:empty", rand, world::loot::LootContext{}).empty());
}

// 每张箱子表都能产出物品（掉落表内容完整、物品 id 全部可解析）
CYANE_TEST(loot_chest_tables_produce_items) {
    auto manager = make_manager();
    (void)manager.load_directory("assets/minecraft/loot_tables");
    for (const char* name : {"minecraft:chests/simple_dungeon",
                             "minecraft:chests/abandoned_mineshaft",
                             "minecraft:chests/desert_pyramid",
                             "minecraft:chests/jungle_temple",
                             "minecraft:chests/nether_bridge",
                             "minecraft:chests/stronghold_corridor",
                             "minecraft:chests/stronghold_crossing",
                             "minecraft:chests/stronghold_library",
                             "minecraft:chests/village_blacksmith",
                             "minecraft:chests/woodland_mansion",
                             "minecraft:chests/igloo_chest",
                             "minecraft:chests/end_city_treasure",
                             "minecraft:chests/spawn_bonus_chest"}) {
        world::gen::JavaRandom rand{4242};
        const auto items = manager.generate(name, rand, world::loot::LootContext{});
        CYANE_CHECK(!items.empty());
        for (const auto& stack : items) {
            CYANE_CHECK(stack.id >= 0);
            CYANE_CHECK(stack.count > 0);
        }
    }
}

// 同一名字的掉落表 + 同一随机种子必须可复现（存档一致性的前提）
CYANE_TEST(loot_generation_is_deterministic) {
    auto manager = make_manager();
    (void)manager.load_directory("assets/minecraft/loot_tables");
    const auto first = [&] {
        world::gen::JavaRandom rand{777};
        return manager.generate("minecraft:chests/simple_dungeon", rand,
                                world::loot::LootContext{});
    }();
    const auto second = [&] {
        world::gen::JavaRandom rand{777};
        return manager.generate("minecraft:chests/simple_dungeon", rand,
                                world::loot::LootContext{});
    }();
    CYANE_CHECK_EQ(first.size(), second.size());
    for (std::size_t i = 0; i < std::min(first.size(), second.size()); ++i) {
        CYANE_CHECK_EQ(first[i].id, second[i].id);
        CYANE_CHECK_EQ(first[i].count, second[i].count);
        CYANE_CHECK_EQ(first[i].damage, second[i].damage);
    }
}

// Collections.shuffle 语义：i 从 size 递减到 2，swap(i-1, nextInt(i))
CYANE_TEST(loot_shuffle_matches_collections) {
    std::vector<int> a{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    world::gen::JavaRandom rand{12345};
    world::loot::shuffle_with_java_random(a, rand);

    // 手工重放同一算法
    std::vector<int> b{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    world::gen::JavaRandom replay{12345};
    for (int i = 10; i > 1; --i) {
        std::swap(b[static_cast<std::size_t>(i - 1)],
                  b[static_cast<std::size_t>(replay.next_int(i))]);
    }
    CYANE_CHECK(a == b);
}

// fillInventory：内容只落在空槽位，件数不超过槽位数
CYANE_TEST(loot_fill_inventory_respects_empty_slots) {
    auto manager = make_manager();
    (void)manager.load_directory("assets/minecraft/loot_tables");
    const auto* table = manager.find("minecraft:chests/simple_dungeon");
    CYANE_CHECK(table != nullptr);
    if (table == nullptr) return;

    for (int seed = 0; seed < 40; ++seed) {
        // 前 20 格已有东西，只剩 7 个空位
        std::vector<item::ItemStack> slots(27, item::ItemStack::air());
        for (std::size_t i = 0; i < 20; ++i) {
            slots[i] = item::ItemStack{1, 1, 0};
        }
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        world::loot::fill_inventory(*table, slots, rand, world::loot::LootContext{}, manager);

        // 原有 20 格没被覆盖
        for (std::size_t i = 0; i < 20; ++i) {
            CYANE_CHECK_EQ(slots[i].id, 1);
        }
        std::size_t filled = 0;
        for (std::size_t i = 20; i < 27; ++i) {
            if (!slots[i].empty()) {
                ++filled;
            }
        }
        CYANE_CHECK(filled <= 7);
    }
}

// 加权选择：权重 0 的条目永远不会被选中
CYANE_TEST(loot_zero_weight_entries_never_selected) {
    world::loot::LootTableManager manager{[](std::string_view name) -> std::optional<std::int16_t> {
        if (name == "minecraft:stone") return 1;
        if (name == "minecraft:dirt") return 3;
        return std::nullopt;
    }};
    constexpr std::string_view kJson = R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:stone", "weight": 0},
            {"type": "item", "name": "minecraft:dirt", "weight": 5}
        ]}]
    })";
    CYANE_CHECK(manager.add_table_json("minecraft:test/weight", kJson));
    for (int seed = 0; seed < 30; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        const auto items = manager.generate("minecraft:test/weight", rand,
                                            world::loot::LootContext{});
        for (const auto& stack : items) {
            CYANE_CHECK_EQ(stack.id, 3);  // 只会是 dirt
        }
    }
}

// quality 按 luck 放大权重：luck 很大时低权重高质量的条目才会出现
CYANE_TEST(loot_quality_scales_with_luck) {
    world::loot::LootTableManager manager{[](std::string_view name) -> std::optional<std::int16_t> {
        if (name == "minecraft:stone") return 1;
        if (name == "minecraft:dirt") return 3;
        return std::nullopt;
    }};
    constexpr std::string_view kJson = R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:stone", "weight": 100},
            {"type": "item", "name": "minecraft:dirt", "weight": 1, "quality": 100}
        ]}]
    })";
    CYANE_CHECK(manager.add_table_json("minecraft:test/quality", kJson));

    world::loot::LootContext lucky;
    lucky.luck = 10.0f;
    bool saw_dirt = false;
    for (int seed = 0; seed < 200 && !saw_dirt; ++seed) {
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(seed)};
        for (const auto& stack : manager.generate("minecraft:test/quality", rand, lucky)) {
            if (stack.id == 3) {
                saw_dirt = true;
            }
        }
    }
    CYANE_CHECK(saw_dirt);
}

// looting_enchant：附魔抢夺提升数量
CYANE_TEST(loot_looting_enchant_increases_count) {
    world::loot::LootTableManager manager{[](std::string_view name) -> std::optional<std::int16_t> {
        if (name == "minecraft:rotten_flesh") return 367;
        return std::nullopt;
    }};
    constexpr std::string_view kJson = R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:rotten_flesh", "weight": 1,
             "functions": [{"function": "set_count", "count": {"min": 1, "max": 1}},
                           {"function": "looting_enchant", "count": {"min": 0, "max": 1}}]}
        ]}]
    })";
    CYANE_CHECK(manager.add_table_json("minecraft:test/looting", kJson));

    world::loot::LootContext plain;
    plain.has_living_killer = true;
    plain.looting_modifier = 0;
    world::gen::JavaRandom rand{5};
    const auto base = manager.generate("minecraft:test/looting", rand, plain);
    CYANE_CHECK_EQ(base.size(), std::size_t{1});
    if (!base.empty()) {
        CYANE_CHECK_EQ(base[0].count, 1);
    }

    world::loot::LootContext looting;
    looting.has_living_killer = true;
    looting.looting_modifier = 3;
    int grown_total = 0;
    for (int seed = 0; seed < 20; ++seed) {
        world::gen::JavaRandom r{static_cast<std::uint64_t>(seed)};
        const auto items = manager.generate("minecraft:test/looting", r, looting);
        if (!items.empty()) {
            grown_total += items[0].count - 1;
        }
    }
    CYANE_CHECK(grown_total > 0);
}

// killed_by_player 池条件：非玩家击杀时整池跳过
CYANE_TEST(loot_killed_by_player_gate) {
    world::loot::LootTableManager manager{[](std::string_view name) -> std::optional<std::int16_t> {
        if (name == "minecraft:stone") return 1;
        return std::nullopt;
    }};
    constexpr std::string_view kJson = R"({
        "pools": [{"rolls": 1,
                   "conditions": [{"condition": "killed_by_player"}],
                   "entries": [{"type": "item", "name": "minecraft:stone", "weight": 1}]}]
    })";
    CYANE_CHECK(manager.add_table_json("minecraft:test/killed", kJson));

    world::loot::LootContext mob_kill;
    world::gen::JavaRandom rand{1};
    CYANE_CHECK(manager.generate("minecraft:test/killed", rand, mob_kill).empty());

    world::loot::LootContext player_kill;
    player_kill.killer_is_player = true;
    world::gen::JavaRandom rand2{1};
    const auto items = manager.generate("minecraft:test/killed", rand2, player_kill);
    CYANE_CHECK_EQ(items.size(), std::size_t{1});
}

// ContainerStore：mark_loot 后首次访问生成内容，且只生成一次
CYANE_TEST(container_store_fills_loot_once) {
    auto manager = std::make_shared<world::loot::LootTableManager>(
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        });
    (void)manager->load_directory("assets/minecraft/loot_tables");

    net::ContainerStore store;
    store.set_loot_manager(manager);
    const auto key = net::block_key(10, 20, 30);
    store.mark_loot(key, "minecraft:chests/simple_dungeon", 123456789);
    CYANE_CHECK(store.has_loot(key));

    const auto first = store.snapshot(key);
    CYANE_CHECK(!store.has_loot(key));  // 标记已消耗
    std::size_t filled = 0;
    for (const auto& stack : first) {
        if (!stack.empty()) {
            ++filled;
        }
    }
    CYANE_CHECK(filled > 0);

    // 再次读取必须与第一次完全一致（不会重新随机）
    const auto second = store.snapshot(key);
    for (std::size_t i = 0; i < first.size(); ++i) {
        CYANE_CHECK_EQ(first[i].id, second[i].id);
        CYANE_CHECK_EQ(first[i].count, second[i].count);
    }
}

// 未标记掉落表的箱子保持空
CYANE_TEST(container_store_plain_chest_stays_empty) {
    auto manager = std::make_shared<world::loot::LootTableManager>(
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        });
    (void)manager->load_directory("assets/minecraft/loot_tables");
    net::ContainerStore store;
    store.set_loot_manager(manager);
    const auto contents = store.snapshot(net::block_key(1, 2, 3));
    for (const auto& stack : contents) {
        CYANE_CHECK(stack.empty());
    }
}

// 结构生成期通过 loot sink 登记箱子：作用域外不生效
CYANE_TEST(loot_sink_scoped_emission) {
    std::vector<std::tuple<std::int32_t, std::int32_t, std::int32_t, std::string, std::int64_t>>
        recorded;
    world::gen::LootChestFn sink =
        [&recorded](std::int32_t x, std::int32_t y, std::int32_t z, std::string_view table,
                    std::int64_t seed) {
            recorded.emplace_back(x, y, z, std::string{table}, seed);
        };
    {
        world::gen::LootSinkScope scope{&sink};
        world::gen::emit_loot_chest(1, 2, 3, "minecraft:chests/simple_dungeon", 42);
    }
    // 作用域结束后不再收到
    world::gen::emit_loot_chest(4, 5, 6, "minecraft:chests/simple_dungeon", 43);

    CYANE_CHECK_EQ(recorded.size(), std::size_t{1});
    if (!recorded.empty()) {
        CYANE_CHECK_EQ(std::get<0>(recorded[0]), 1);
        CYANE_CHECK_EQ(std::get<1>(recorded[0]), 2);
        CYANE_CHECK_EQ(std::get<2>(recorded[0]), 3);
        CYANE_CHECK_EQ(std::get<4>(recorded[0]), std::int64_t{42});
    }
}
