#include <vector>

#include "cyane/world/spawner.hpp"
#include "test_framework.hpp"

using namespace cyane;

// isActivated：中心 (x+0.5, y+0.5, z+0.5) 的 range 内严格小于才有玩家
CYANE_TEST(spawner_activation_range) {
    namespace sp = world::spawner;
    const std::vector<std::array<double, 3>> near{{0.5, 64.5, 0.5}};
    CYANE_CHECK(sp::is_activated(0.0, 64.0, 0.0, 16, near));

    const std::vector<std::array<double, 3>> far{{100.0, 64.5, 100.0}};
    CYANE_CHECK(!sp::is_activated(0.0, 64.0, 0.0, 16, far));

    // 边界：恰好在 range 上不算（原版是严格不等式）
    const std::vector<std::array<double, 3>> edge{{16.5, 64.5, 0.5}};
    CYANE_CHECK(!sp::is_activated(0.0, 64.0, 0.0, 16, edge));

    // range <= 0 恒不激活
    CYANE_CHECK(!sp::is_activated(0.0, 64.0, 0.0, 0, near));

    // 三个轴都要在范围内
    const std::vector<std::array<double, 3>> high{{0.5, 100.0, 0.5}};
    CYANE_CHECK(!sp::is_activated(0.0, 64.0, 0.0, 16, high));
}

// resetTimer：max <= min 时取 min；否则 [min, max) 区间
CYANE_TEST(spawner_reset_timer_range) {
    namespace sp = world::spawner;
    sp::State state;
    state.min_spawn_delay = 200;
    state.max_spawn_delay = 800;

    world::gen::JavaRandom rand{4242};
    for (int i = 0; i < 200; ++i) {
        const auto value = sp::reset_timer(state, rand);
        CYANE_CHECK(value >= 200);
        CYANE_CHECK(value < 800);  // nextInt(max-min) 是右开
    }

    // max == min：直接取 min
    sp::State equal;
    equal.min_spawn_delay = 300;
    equal.max_spawn_delay = 300;
    CYANE_CHECK_EQ(sp::reset_timer(equal, rand), 300);

    // max < min：同样取 min（原版 if (max <= min)）
    sp::State inverted;
    inverted.min_spawn_delay = 300;
    inverted.max_spawn_delay = 100;
    CYANE_CHECK_EQ(sp::reset_timer(inverted, rand), 300);
}

// tick：spawnDelay 递减，归零后按 spawnCount 生成并重置
CYANE_TEST(spawner_tick_progression) {
    namespace sp = world::spawner;
    sp::State state;
    state.spawn_delay = 3;
    state.spawn_count = 4;
    state.spawn_range = 4;
    state.max_nearby_entities = 6;

    world::gen::JavaRandom rand{7};
    // 前 3 tick 只递减，不生成
    for (int i = 0; i < 3; ++i) {
        const auto result = sp::tick(state, 0.0, 64.0, 0.0, rand, 0);
        CYANE_CHECK(result.spawns.empty());
        CYANE_CHECK(!result.reset);
    }
    CYANE_CHECK_EQ(state.spawn_delay, 0);

    // 第 4 tick：生成 spawnCount 个并重置
    const auto result = sp::tick(state, 0.0, 64.0, 0.0, rand, 0);
    CYANE_CHECK_EQ(result.spawns.size(), std::size_t{4});
    CYANE_CHECK(result.reset);
    for (const auto& spawn : result.spawns) {
        CYANE_CHECK(spawn.ok);
        // x/z 在 ±spawnRange 内（(rand-rand) 落在 (-1, 1)）
        CYANE_CHECK(spawn.x >= 0.5 - 4.0 && spawn.x <= 0.5 + 4.0);
        CYANE_CHECK(spawn.z >= 0.5 - 4.0 && spawn.z <= 0.5 + 4.0);
        // y = by + nextInt(3) - 1 ∈ {63, 64, 65}
        CYANE_CHECK(spawn.y >= 63.0 && spawn.y <= 65.0);
        // yaw = nextFloat() * 360
        CYANE_CHECK(spawn.yaw >= 0.0f && spawn.yaw < 360.0f);
    }
}

// 同类数量达到 maxNearbyEntities：重置计时器且不生成
CYANE_TEST(spawner_respects_max_nearby_entities) {
    namespace sp = world::spawner;
    sp::State state;
    state.spawn_delay = 0;
    state.spawn_count = 4;
    state.max_nearby_entities = 6;

    world::gen::JavaRandom rand{11};
    const auto blocked = sp::tick(state, 0.0, 64.0, 0.0, rand, 6);
    CYANE_CHECK(blocked.spawns.empty());
    CYANE_CHECK(blocked.reset);

    // 差一个就还能生成
    sp::State ok_state;
    ok_state.spawn_delay = 0;
    ok_state.spawn_count = 1;
    ok_state.max_nearby_entities = 6;
    world::gen::JavaRandom rand2{11};
    const auto allowed = sp::tick(ok_state, 0.0, 64.0, 0.0, rand2, 5);
    CYANE_CHECK_EQ(allowed.spawns.size(), std::size_t{1});
}

// spawnDelay == -1：视为需要重置
CYANE_TEST(spawner_negative_delay_resets) {
    namespace sp = world::spawner;
    sp::State state;
    state.spawn_delay = -1;
    world::gen::JavaRandom rand{1};
    const auto result = sp::tick(state, 0.0, 64.0, 0.0, rand, 0);
    CYANE_CHECK(result.reset);
    CYANE_CHECK(result.spawns.empty());
}

// NBT 往返：字段名与默认值
CYANE_TEST(spawner_nbt_round_trip) {
    namespace sp = world::spawner;
    sp::State state;
    state.mob_id = "minecraft:zombie";
    state.spawn_delay = 123;
    state.min_spawn_delay = 100;
    state.max_spawn_delay = 400;
    state.spawn_count = 2;
    state.max_nearby_entities = 10;
    state.required_player_range = 8;
    state.spawn_range = 6;

    cyane::world::nbt::Compound compound;
    sp::write_to_nbt(compound, state);
    const auto root = cyane::world::nbt::make_compound(compound);

    sp::State parsed;
    CYANE_CHECK(sp::read_from_nbt(root, parsed));
    CYANE_CHECK_EQ(parsed.mob_id, std::string{"minecraft:zombie"});
    CYANE_CHECK_EQ(parsed.spawn_delay, 123);
    CYANE_CHECK_EQ(parsed.min_spawn_delay, 100);
    CYANE_CHECK_EQ(parsed.max_spawn_delay, 400);
    CYANE_CHECK_EQ(parsed.spawn_count, 2);
    CYANE_CHECK_EQ(parsed.max_nearby_entities, 10);
    CYANE_CHECK_EQ(parsed.required_player_range, 8);
    CYANE_CHECK_EQ(parsed.spawn_range, 6);
}

// 空 NBT：沿用原版默认值
CYANE_TEST(spawner_defaults_match_vanilla) {
    namespace sp = world::spawner;
    sp::State state;
    CYANE_CHECK_EQ(state.spawn_delay, 20);
    CYANE_CHECK_EQ(state.min_spawn_delay, 200);
    CYANE_CHECK_EQ(state.max_spawn_delay, 800);
    CYANE_CHECK_EQ(state.spawn_count, 4);
    CYANE_CHECK_EQ(state.max_nearby_entities, 6);
    CYANE_CHECK_EQ(state.required_player_range, 16);
    CYANE_CHECK_EQ(state.spawn_range, 4);

    // 空 compound 读取后仍是默认值
    const auto empty = cyane::world::nbt::make_compound({});
    sp::State parsed;
    CYANE_CHECK(sp::read_from_nbt(empty, parsed));
    CYANE_CHECK_EQ(parsed.spawn_delay, 20);
    CYANE_CHECK_EQ(parsed.min_spawn_delay, 200);
}
