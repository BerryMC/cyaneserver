#include <array>
#include <cmath>
#include <vector>

#include "cyane/net/mob_manager.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/world.hpp"
#include "test_framework.hpp"

using namespace cyane;
using namespace cyane::world::dragon;

// PhaseList：静止阶段与各阶段的爬升上限
CYANE_TEST(dragon_phase_table_matches_vanilla) {
    CYANE_CHECK(!is_stationary(Phase::holding_pattern));
    CYANE_CHECK(!is_stationary(Phase::strafe_player));
    CYANE_CHECK(!is_stationary(Phase::landing));
    CYANE_CHECK(is_stationary(Phase::sitting_scanning));
    CYANE_CHECK(is_stationary(Phase::sitting_attacking));
    CYANE_CHECK(is_stationary(Phase::sitting_flaming));
    CYANE_CHECK(is_stationary(Phase::hover));

    CYANE_CHECK_NEAR(max_rise_or_fall(Phase::landing), 1.5f, 1e-6);
    CYANE_CHECK_NEAR(max_rise_or_fall(Phase::charging_player), 3.0f, 1e-6);
    CYANE_CHECK_NEAR(max_rise_or_fall(Phase::dying), 3.0f, 1e-6);
    CYANE_CHECK_NEAR(max_rise_or_fall(Phase::hover), 1.0f, 1e-6);
    CYANE_CHECK_NEAR(max_rise_or_fall(Phase::holding_pattern), 0.6f, 1e-6);
}

// initPathPoints：三圈 24 点，内外圈半径符合 60/40/20
CYANE_TEST(dragon_path_points_three_circles) {
    Dragon d;
    init_path_points(d, 64, [](std::int32_t, std::int32_t) { return 60; });
    CYANE_CHECK(d.path_points_ready);

    // 第一圈 12 点半径 60
    for (int i = 0; i < 12; ++i) {
        const auto& p = d.path_points[static_cast<std::size_t>(i)];
        const double r = std::sqrt(p.x * p.x + p.z * p.z);
        CYANE_CHECK_NEAR(r, 60.0, 1.5);
    }
    // 第二圈 8 点半径 40
    for (int i = 12; i < 20; ++i) {
        const auto& p = d.path_points[static_cast<std::size_t>(i)];
        const double r = std::sqrt(p.x * p.x + p.z * p.z);
        CYANE_CHECK_NEAR(r, 40.0, 1.5);
    }
    // 第三圈 4 点半径 20
    for (int i = 20; i < 24; ++i) {
        const auto& p = d.path_points[static_cast<std::size_t>(i)];
        const double r = std::sqrt(p.x * p.x + p.z * p.z);
        CYANE_CHECK_NEAR(r, 20.0, 1.5);
    }
    // 高度 = max(海平面+10, 地表+j)：内圈 j=5 → max(74, 65)=74；第二圈 j=15 → max(74, 75)=75
    CYANE_CHECK_EQ(static_cast<int>(d.path_points[0].y), 74);
    CYANE_CHECK_EQ(static_cast<int>(d.path_points[12].y), 75);
}

// getNearestPpIdx：水晶全灭时只在外圈（12..23）找
CYANE_TEST(dragon_nearest_path_point_respects_crystal_state) {
    Dragon d;
    init_path_points(d, 64, [](std::int32_t, std::int32_t) { return 60; });

    // 站在内圈某点上：有水晶时可选到内圈；水晶全灭时只能从 12..23 里挑
    const auto& inner = d.path_points[0];
    const int with_crystals = nearest_path_point_index(d, inner.x, inner.y, inner.z, 1);
    const int without = nearest_path_point_index(d, inner.x, inner.y, inner.z, 0);
    CYANE_CHECK(with_crystals < 12);
    CYANE_CHECK(without >= 12);
}

// findPath：相邻节点间能连通，返回的路径以起点开头
CYANE_TEST(dragon_find_path_connects_neighbours) {
    Dragon d;
    init_path_points(d, 64, [](std::int32_t, std::int32_t) { return 60; });

    const auto path = find_path(d, 0, 1, std::nullopt, 1);
    CYANE_CHECK(path.has_value());
    if (!path) {
        return;
    }
    CYANE_CHECK(!path->nodes.empty());
    CYANE_CHECK_EQ(path->nodes.front(), 0);
    CYANE_CHECK_EQ(path->nodes.back(), 1);

    // 内圈到外圈需要经过中间圈
    const auto far = find_path(d, 0, 20, std::nullopt, 1);
    CYANE_CHECK(far.has_value());
    if (far) {
        CYANE_CHECK(far->nodes.size() >= 2);
        CYANE_CHECK_EQ(far->nodes.front(), 0);
    }
}

// 伤害结算：非头部伤害 /4+min(d,1)；致死进 DYING 且锁 1 血
CYANE_TEST(dragon_part_damage_rules) {
    Dragon d;
    d.health = 200.0f;
    d.phase = Phase::holding_pattern;

    // 头部吃满伤害
    const auto head = apply_part_damage(d, true, false, true, 20.0f);
    CYANE_CHECK(head.accepted);
    CYANE_CHECK_NEAR(head.damage_applied, 20.0f, 1e-6);
    CYANE_CHECK_NEAR(d.health, 180.0f, 1e-6);

    // 身体：20/4 + min(20,1) = 6
    const auto body = apply_part_damage(d, false, false, true, 20.0f);
    CYANE_CHECK(body.accepted);
    CYANE_CHECK_NEAR(body.damage_applied, 6.0f, 1e-6);
    CYANE_CHECK_NEAR(d.health, 174.0f, 1e-6);

    // 非玩家来源不扣血
    const auto env = apply_part_damage(d, true, false, false, 50.0f);
    CYANE_CHECK(env.accepted);
    CYANE_CHECK_NEAR(d.health, 174.0f, 1e-6);

    // 致死：非静止阶段 → 锁 1 血并进 DYING
    d.health = 5.0f;
    const auto kill = apply_part_damage(d, true, false, true, 100.0f);
    CYANE_CHECK(kill.died);
    CYANE_CHECK_NEAR(d.health, 1.0f, 1e-6);
    CYANE_CHECK(d.phase == Phase::dying);
}

// 静止阶段：箭矢 0 伤害；累计受伤超过 25% 起飞
CYANE_TEST(dragon_sitting_phase_damage_rules) {
    Dragon d;
    d.health = 200.0f;
    set_phase(d, Phase::sitting_scanning);

    // 静止时被箭射中：0 伤害（PhaseSittingBase.getAdjustedDamage）
    const auto arrow = apply_part_damage(d, true, true, true, 30.0f);
    CYANE_CHECK(!arrow.accepted);
    CYANE_CHECK_NEAR(d.health, 200.0f, 1e-6);

    // 近战照常扣血并累计 sittingDamageReceived
    const auto melee = apply_part_damage(d, true, false, true, 30.0f);
    CYANE_CHECK(melee.accepted);
    CYANE_CHECK_NEAR(d.health, 170.0f, 1e-6);
    CYANE_CHECK_EQ(d.sitting_damage_received, 30);

    // 超过 25% 最大生命（50）→ 起飞
    (void)apply_part_damage(d, true, false, true, 30.0f);
    CYANE_CHECK(d.phase == Phase::takeoff);
    CYANE_CHECK_EQ(d.sitting_damage_received, 0);
}

// 死亡序列：200 tick，150 之后每 5 tick 掉一次经验，结束时掉 20%
CYANE_TEST(dragon_death_sequence_experience) {
    Dragon d;
    d.phase = Phase::dying;

    // 首次击杀：150 tick 之后每 5 tick 掉 0.08*12000=960，共 10 次；
    // 第 200 tick 额外再掉 0.2*12000=2400。总和必须恰好等于原版的 i=12000
    int drops = 0;
    int total = 0;
    for (int i = 0; i < kDeathTicks; ++i) {
        const int xp = update_death(d, true, false);
        if (xp > 0) {
            ++drops;
            total += xp;
        }
    }
    CYANE_CHECK_EQ(d.death_ticks, kDeathTicks);
    CYANE_CHECK_EQ(drops, 10);  // 155,160,...,200
    CYANE_CHECK_EQ(total, 12000);

    // 重复击杀：总和必须恰好等于 i=500
    Dragon again;
    again.phase = Phase::dying;
    int repeat_total = 0;
    for (int i = 0; i < kDeathTicks; ++i) {
        repeat_total += update_death(again, true, true);
    }
    CYANE_CHECK_EQ(repeat_total, 500);

    // doMobLoot=false 不掉经验
    Dragon no_loot;
    no_loot.phase = Phase::dying;
    int any = 0;
    for (int i = 0; i < kDeathTicks; ++i) {
        any += update_death(no_loot, false, false);
    }
    CYANE_CHECK_EQ(any, 0);
}

// MobManager：生成末影龙（部件 id 连续）、飞行、击杀后进入死亡序列
CYANE_TEST(mob_manager_dragon_lifecycle) {
    world::World world;
    world.set_end_generator(4242);
    net::MobManager mobs;
    const auto id = mobs.spawn_dragon(0.0, 128.0, 0.0, 0.0f);
    CYANE_CHECK(id != 0);
    CYANE_CHECK(mobs.has_dragon());
    CYANE_CHECK_EQ(mobs.dragon_id(), id);

    const std::vector<net::PlayerSnapshot> no_players;
    // 飞行若干 tick：位置应发生变化（盘旋），不落地
    const auto before = mobs.dragon_snapshot();
    CYANE_CHECK(before.has_value());
    for (int i = 0; i < 200; ++i) {
        (void)mobs.tick(world, no_players);
    }
    const auto after = mobs.dragon_snapshot();
    CYANE_CHECK(after.has_value());
    if (before && after) {
        const double moved = std::sqrt((after->x - before->x) * (after->x - before->x) +
                                       (after->z - before->z) * (after->z - before->z));
        CYANE_CHECK(moved > 1.0);
        // 飞行阶段不该掉到地面以下
        CYANE_CHECK(after->y > 60.0);
    }

    // 击杀：进入 DYING，200 tick 后移除并回报 dragon_died
    mobs.kill_dragon();
    bool died = false;
    for (int i = 0; i < kDeathTicks + 5 && !died; ++i) {
        const auto events = mobs.tick(world, no_players);
        died = events.dragon_died;
    }
    CYANE_CHECK(died);
    CYANE_CHECK(!mobs.has_dragon());
}
