#include <array>
#include <map>
#include <cmath>
#include <vector>

#include "cyane/net/mob_manager.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/end_crystal.hpp"
#include "cyane/world/end_spikes.hpp"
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

// WorldGenSpikes：10 根黑曜石柱绕原点一圈，半径 2+l/3、高度 76+l*3
CYANE_TEST(end_spikes_positions_match_vanilla) {
    const auto spikes = world::gen::end_spikes_for_world(4242);
    CYANE_CHECK_EQ(spikes.size(), std::size_t{10});

    // 柱子都落在半径 42 的圆上（±1 的取整误差）
    for (const auto& s : spikes) {
        const double r = std::sqrt(static_cast<double>(s.center_x) * s.center_x +
                                   static_cast<double>(s.center_z) * s.center_z);
        CYANE_CHECK_NEAR(r, 42.0, 1.5);
        // 半径 2..5（l=0..9 → 2+l/3）
        CYANE_CHECK(s.radius >= 2 && s.radius <= 5);
        // 高度 76..103（76+l*3）
        CYANE_CHECK(s.height >= 76 && s.height <= 103);
    }

    // 同一 seed 必须可复现
    const auto again = world::gen::end_spikes_for_world(4242);
    for (std::size_t i = 0; i < spikes.size(); ++i) {
        CYANE_CHECK_EQ(spikes[i].center_x, again[i].center_x);
        CYANE_CHECK_EQ(spikes[i].height, again[i].height);
        CYANE_CHECK_EQ(spikes[i].radius, again[i].radius);
    }
    // 换 seed 应当不同
    const auto other = world::gen::end_spikes_for_world(777);
    bool differs = false;
    for (std::size_t i = 0; i < spikes.size(); ++i) {
        if (spikes[i].height != other[i].height) {
            differs = true;
            break;
        }
    }
    CYANE_CHECK(differs);
}

// 黑曜石柱：柱体是黑曜石、柱顶是基岩、水晶落在 height+1
CYANE_TEST(end_spike_generation_shape) {
    world::gen::EndSpike spike{0, 0, 2, 76, false};
    std::map<std::array<int, 3>, std::uint16_t> blocks;
    world::gen::BlockTarget target{
        .get = [&blocks](int x, int y, int z) -> std::uint16_t {
            const auto it = blocks.find({x, y, z});
            return it == blocks.end() ? world::kStateAir : it->second;
        },
        .set = [&blocks](int x, int y, int z, std::uint16_t s) { blocks[{x, y, z}] = s; }};

    world::gen::generate_end_spike(target, spike);

    // 柱心是黑曜石，柱顶（height）是基岩
    CYANE_CHECK_EQ(target.get(0, 0, 0), world::kStateObsidian);
    CYANE_CHECK_EQ(target.get(0, 75, 0), world::kStateObsidian);
    CYANE_CHECK_EQ(target.get(0, 76, 0), world::kStateBedrock);
    // 柱顶之上是空气
    CYANE_CHECK_EQ(target.get(0, 77, 0), world::kStateAir);
    // 半径 2：水平距离 <= r²+1=5 的是黑曜石，(2,0) 距离²=4 在内，(3,0)=9 在外
    CYANE_CHECK_EQ(target.get(2, 10, 0), world::kStateObsidian);
    CYANE_CHECK_EQ(target.get(3, 10, 0), world::kStateAir);

    // guarded 的柱子带铁栏杆笼
    world::gen::EndSpike guarded{0, 0, 2, 76, true};
    blocks.clear();
    world::gen::generate_end_spike(target, guarded);
    CYANE_CHECK_EQ(target.get(-2, 76, 0), world::kStateIronBars);
    CYANE_CHECK_EQ(target.get(0, 79, 0), world::kStateIronBars);
    CYANE_CHECK_EQ(target.get(0, 78, 0), world::kStateAir);  // 笼内是空的
}

// 末地折跃门：中心 end_gateway，四壁与上下是基岩
CYANE_TEST(end_gateway_shape) {
    std::map<std::array<int, 3>, std::uint16_t> blocks;
    world::gen::BlockTarget target{
        .get = [&blocks](int x, int y, int z) -> std::uint16_t {
            const auto it = blocks.find({x, y, z});
            return it == blocks.end() ? world::kStateAir : it->second;
        },
        .set = [&blocks](int x, int y, int z, std::uint16_t s) { blocks[{x, y, z}] = s; }};

    world::gen::generate_end_gateway(target, 0, 75, 0);
    CYANE_CHECK_EQ(target.get(0, 75, 0), world::kStateEndGateway);
    CYANE_CHECK_EQ(target.get(1, 75, 0), world::kStateAir);    // 同层清空
    CYANE_CHECK_EQ(target.get(1, 74, 0), world::kStateBedrock); // 上下四壁
    CYANE_CHECK_EQ(target.get(0, 73, 0), world::kStateBedrock);
    CYANE_CHECK_EQ(target.get(0, 77, 0), world::kStateBedrock);

    // 序号 0 的网关在半径 96 处
    const auto [gx, gz] = world::gen::end_gateway_position(0);
    const double r = std::sqrt(static_cast<double>(gx) * gx + static_cast<double>(gz) * gz);
    CYANE_CHECK_NEAR(r, 96.0, 1.5);
}

// 水晶：龙受伤时每 10 tick 回 1 血；治疗水晶被毁 → 头部吃 10 点爆炸伤害
CYANE_TEST(crystal_heals_dragon_and_breaks) {
    Dragon d;
    d.x = 0.0;
    d.y = 100.0;
    d.z = 0.0;
    d.health = 100.0f;
    d.healing_crystal = 7;

    std::vector<EnderCrystal> crystals;
    EnderCrystal c;
    c.entity_id = 7;
    c.x = 10.0;
    c.y = 100.0;
    c.z = 0.0;
    crystals.push_back(c);

    world::gen::JavaRandom rand{1234};
    // 第 10 tick：回 1 血（ticksExisted % 10 == 0）
    update_dragon_crystal(d, crystals, rand, 10);
    CYANE_CHECK_NEAR(d.health, 101.0f, 1e-6);
    // 非 10 的倍数：不回血
    update_dragon_crystal(d, crystals, rand, 11);
    CYANE_CHECK_NEAR(d.health, 101.0f, 1e-6);

    // 水晶被毁：头部吃 10 点爆炸伤害（from_player 才能真正扣血）
    const auto hurt = on_crystal_destroyed(d, 7, true);
    CYANE_CHECK(hurt.accepted);
    CYANE_CHECK_NEAR(hurt.damage_applied, 10.0f, 1e-6);
    CYANE_CHECK_NEAR(d.health, 91.0f, 1e-6);

    // 非治疗水晶被毁：不触发
    const auto none = on_crystal_destroyed(d, 99, true);
    CYANE_CHECK(!none.accepted);
}

// 水晶受击规则：无敌/来自龙 → 不处理；否则摧毁并引爆（非爆炸来源）
CYANE_TEST(crystal_hit_rules) {
    EnderCrystal c;
    c.entity_id = 1;
    // 来自龙：不处理（龙不会打掉自己的水晶）
    CYANE_CHECK(!hit_crystal(c, /*from_dragon=*/true, /*from_explosion=*/false).destroyed);
    CYANE_CHECK(!c.dead);

    EnderCrystal inv;
    inv.entity_id = 2;
    inv.invulnerable = true;
    CYANE_CHECK(!hit_crystal(inv, false, false).destroyed);

    EnderCrystal ok;
    ok.entity_id = 3;
    const auto hit = hit_crystal(ok, false, /*from_explosion=*/false);
    CYANE_CHECK(hit.destroyed);
    CYANE_CHECK(hit.explode);  // 非爆炸来源要引爆
    CYANE_CHECK(ok.dead);

    // 已死的不会再处理
    CYANE_CHECK(!hit_crystal(ok, false, false).destroyed);

    // 爆炸来源摧毁：不再重复引爆
    EnderCrystal boom;
    boom.entity_id = 4;
    const auto boom_hit = hit_crystal(boom, false, /*from_explosion=*/true);
    CYANE_CHECK(boom_hit.destroyed);
    CYANE_CHECK(!boom_hit.explode);
}

// 龙息云：半径随时间增长，每 10 tick 结算一次
CYANE_TEST(area_effect_cloud_growth_and_tick) {
    auto cloud = make_fireball_cloud(0.0, 64.0, 0.0);
    CYANE_CHECK_NEAR(cloud.radius, 3.0f, 1e-6);
    CYANE_CHECK_EQ(cloud.duration, 600);

    int ticks = 0;
    for (int i = 0; i < 600; ++i) {
        if (update_area_cloud(cloud)) {
            ++ticks;
        }
    }
    CYANE_CHECK_EQ(ticks, 60);               // 600 / 10
    CYANE_CHECK_NEAR(cloud.radius, 7.0f, 0.05);  // 3 → 7
    CYANE_CHECK(!update_area_cloud(cloud));  // 到期后不再结算

    // 喷火云：半径固定 5、持续 200
    const auto flame = make_flaming_cloud(1.0, 2.0, 3.0);
    CYANE_CHECK_NEAR(flame.radius, 5.0f, 1e-6);
    CYANE_CHECK_EQ(flame.duration, 200);
}

// EntityFireball：加速度 = 归一化(目标方向 + 高斯散布) * 0.1，运动逐 tick 推进
CYANE_TEST(dragon_fireball_physics) {
    world::gen::JavaRandom rand{4242};
    world::gen::GaussianCache cache;
    auto fb = make_dragon_fireball(1, 0.0, 100.0, 0.0, 0.0, 0.0, 10.0, rand, cache);
    // 目标方向 +Z：加速度各轴量级 0.1
    const double accel_len =
        std::sqrt(fb.accel_x * fb.accel_x + fb.accel_y * fb.accel_y + fb.accel_z * fb.accel_z);
    CYANE_CHECK_NEAR(accel_len, 0.1, 1e-9);
    CYANE_CHECK(fb.accel_z > 0.0);  // 主方向朝 +Z

    // 初始速度为 0：第一个 tick 位置不变，速度 = 加速度 × 0.95
    advance_fireball(fb);
    CYANE_CHECK_EQ(fb.ticks_in_air, 1);
    CYANE_CHECK_NEAR(fb.z, 0.0, 1e-12);
    CYANE_CHECK_NEAR(fb.motion_z, fb.accel_z * 0.95, 1e-9);
    CYANE_CHECK_NEAR(fb.motion_x, fb.accel_x * 0.95, 1e-9);
    // 第二个 tick 才真正位移
    const double prev_z = fb.z;
    advance_fireball(fb);
    CYANE_CHECK_NEAR(fb.z, prev_z + fb.accel_z * 0.95, 1e-9);
}

// 重生序列状态机：START → PREPARING → SUMMONING_PILLARS → SUMMONING_DRAGON → END
CYANE_TEST(dragon_respawn_state_machine) {
    using world::dragon::RespawnState;

    // START：光束指向龙，下一 tick 转入 PREPARING
    world::dragon::RespawnEvents ev;
    CYANE_CHECK(process_respawn(RespawnState::start, 0, 10, ev) ==
                RespawnState::preparing_to_summon_pillars);
    CYANE_CHECK(ev.set_beam_to_dragon);

    // PREPARING：ticks 0/50/51/52/>=95 播龙吼，100 之后转入 SUMMONING_PILLARS
    for (const int t : {0, 50, 51, 52, 95, 99}) {
        world::dragon::RespawnEvents e;
        CYANE_CHECK(process_respawn(RespawnState::preparing_to_summon_pillars, t, 10, e) ==
                    RespawnState::preparing_to_summon_pillars);
        CYANE_CHECK(e.play_event_3001);
    }
    world::dragon::RespawnEvents quiet;
    (void)process_respawn(RespawnState::preparing_to_summon_pillars, 10, 10, quiet);
    CYANE_CHECK(!quiet.play_event_3001);
    world::dragon::RespawnEvents next;
    CYANE_CHECK(process_respawn(RespawnState::preparing_to_summon_pillars, 100, 10, next) ==
                RespawnState::summoning_pillars);

    // SUMMONING_PILLARS：每 40 tick 一根柱子（0 改光束、39 重建）
    world::dragon::RespawnEvents beam;
    CYANE_CHECK(process_respawn(RespawnState::summoning_pillars, 0, 10, beam) ==
                RespawnState::summoning_pillars);
    CYANE_CHECK_EQ(beam.beam_pillar, 0);
    world::dragon::RespawnEvents rebuild;
    CYANE_CHECK(process_respawn(RespawnState::summoning_pillars, 39, 10, rebuild) ==
                RespawnState::summoning_pillars);
    CYANE_CHECK_EQ(rebuild.rebuild_pillar, 0);
    // 第 10 根柱子之后（ticks=400）转入 SUMMONING_DRAGON
    world::dragon::RespawnEvents to_dragon;
    CYANE_CHECK(process_respawn(RespawnState::summoning_pillars, 400, 10, to_dragon) ==
                RespawnState::summoning_dragon);

    // SUMMONING_DRAGON：100 tick 后召唤并摧毁水晶
    world::dragon::RespawnEvents done;
    CYANE_CHECK(process_respawn(RespawnState::summoning_dragon, 100, 10, done) ==
                RespawnState::end);
    CYANE_CHECK(done.summon_dragon);
    CYANE_CHECK(done.destroy_crystals);
}

// respawn_crystals：返回门四周（±2 格的四个水平方向）各要有一个水晶
CYANE_TEST(dragon_respawn_requires_four_crystals) {
    std::vector<EnderCrystal> crystals;
    const auto place = [&](double x, double z) {
        EnderCrystal c;
        c.entity_id = static_cast<std::uint32_t>(crystals.size() + 1);
        c.x = x;
        c.y = 65.0;
        c.z = z;
        crystals.push_back(c);
    };
    // 只放三个：不足
    place(2.0, 0.0);
    place(-2.0, 0.0);
    place(0.0, 2.0);
    CYANE_CHECK(respawn_crystals(crystals, 0, 64, 0).empty());

    // 补上第四个：四个都选中
    place(0.0, -2.0);
    const auto picked = respawn_crystals(crystals, 0, 64, 0);
    CYANE_CHECK_EQ(picked.size(), std::size_t{4});
}

// MobManager：龙息弹飞行、命中、生成龙息云
CYANE_TEST(mob_manager_fireball_lifecycle) {
    world::World world;
    net::MobManager mobs;
    world::gen::JavaRandom rand{7};
    world::gen::GaussianCache cache;
    mobs.spawn_fireball(make_dragon_fireball(42, 0.0, 100.0, 0.0, 0.0, -1.0, 0.0, rand, cache));
    CYANE_CHECK_EQ(mobs.fireballs().size(), std::size_t{1});

    // 朝下飞：最终命中地面
    const std::vector<net::PlayerSnapshot> no_players;
    bool impacted = false;
    for (int i = 0; i < 300 && !impacted; ++i) {
        const auto events = mobs.tick(world, no_players);
        impacted = !events.fireball_impacts.empty();
    }
    CYANE_CHECK(impacted);
    CYANE_CHECK(mobs.fireballs().empty());
}
