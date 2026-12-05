#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "cyane/world/dragon.hpp"

namespace cyane::world::dragon {

// EntityEnderCrystal：末地水晶（龙战的治疗源）
struct EnderCrystal {
    std::uint32_t entity_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    bool invulnerable{false};
    bool dead{false};
    std::int32_t inner_rotation{0};
    // BEAM_TARGET（DataWatcher 索引 6，OPTIONAL_BLOCK_POS）：重生序列里的光束落点
    bool has_beam_target{false};
    std::int32_t beam_x{0};
    std::int32_t beam_y{0};
    std::int32_t beam_z{0};
};

// EntityAreaEffectCloud：龙息云（龙息弹/喷火落地后残留的伤害区）
struct AreaEffectCloud {
    std::uint32_t entity_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float radius{3.0f};
    float radius_per_tick{0.0f};
    std::int32_t duration{600};
    std::int32_t age{0};
    // 每 10 tick 对半径内的生物结算一次瞬间伤害（原版 tickInterval = 10）
    static constexpr std::int32_t kTickInterval = 10;
};

// EntityDragon.updateDragonEnderCrystal：
//   · 已有治疗水晶且存活 → 每 10 tick 回 1 血（上限 maxHealth）
//   · 每 tick 1/10 概率重选：自身 32 格范围内最近的水晶
//   · 水晶全灭时 healing_crystal 置空
inline void update_dragon_crystal(Dragon& d, const std::vector<EnderCrystal>& crystals,
                                  gen::JavaRandom& rand, int ticks_existed) {
    auto& healing = d.healing_crystal;
    if (healing != 0) {
        bool alive = false;
        for (const auto& c : crystals) {
            if (c.entity_id == healing && !c.dead) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            healing = 0;
        } else if (ticks_existed % 10 == 0 && d.health < kMaxHealth) {
            d.health = std::min(d.health + 1.0f, kMaxHealth);
        }
    }
    if (rand.next_int(10) == 0) {
        std::uint32_t best = 0;
        double best_sq = 1e18;
        for (const auto& c : crystals) {
            if (c.dead) {
                continue;
            }
            const double dx = c.x - d.x;
            const double dy = c.y - d.y;
            const double dz = c.z - d.z;
            const double dist = dx * dx + dy * dy + dz * dz;
            if (dist < best_sq && dist <= 32.0 * 32.0) {
                best_sq = dist;
                best = c.entity_id;
            }
        }
        healing = best;
    }
}

// EntityEnderCrystal.attackEntityFrom：
//   无敌（重生序列中）或来源是龙 → 不处理；否则死亡并引爆（半径 6，破坏地形）
struct CrystalHit {
    bool destroyed{false};
    bool explode{false};
};

[[nodiscard]] constexpr CrystalHit hit_crystal(EnderCrystal& crystal, bool from_dragon,
                                               bool from_explosion) noexcept {
    if (crystal.invulnerable || from_dragon || crystal.dead) {
        return {};
    }
    crystal.dead = true;
    // 原版：非爆炸来源才 createExplosion（爆炸来源已炸过，不重复）
    return CrystalHit{true, !from_explosion};
}

// EntityDragon.onCrystalDestroyed：被打掉的是当前治疗水晶 → 头部吃 10 点爆炸伤害
[[nodiscard]] inline DragonHurt on_crystal_destroyed(Dragon& d, std::uint32_t crystal_id,
                                                     bool from_player) {
    if (d.healing_crystal != crystal_id || crystal_id == 0) {
        return {};
    }
    return apply_part_damage(d, /*head_part=*/true, /*from_arrow=*/false, from_player, 10.0f);
}

// EntityAreaEffectCloud.onUpdate：半径随时间增长；每 10 tick 结算一次伤害
// 返回本 tick 是否应结算（由 Server 对半径内玩家落地伤害）
[[nodiscard]] constexpr bool update_area_cloud(AreaEffectCloud& cloud) noexcept {
    if (cloud.age >= cloud.duration) {
        return false;
    }
    ++cloud.age;
    cloud.radius += cloud.radius_per_tick;
    return cloud.age % AreaEffectCloud::kTickInterval == 0;
}

// EntityDragonFireball.onImpact：半径 3、持续 600 tick 的龙息云，
// 半径随时间从 3 涨到 7
[[nodiscard]] constexpr AreaEffectCloud make_fireball_cloud(double x, double y, double z) noexcept {
    AreaEffectCloud cloud;
    cloud.x = x;
    cloud.y = y;
    cloud.z = z;
    cloud.radius = 3.0f;
    cloud.duration = 600;
    // (7 - 3) / 600
    cloud.radius_per_tick = (7.0f - 3.0f) / 600.0f;
    return cloud;
}

// PhaseSittingFlaming 的龙息云：半径 5、持续 200 tick
[[nodiscard]] constexpr AreaEffectCloud make_flaming_cloud(double x, double y, double z) noexcept {
    AreaEffectCloud cloud;
    cloud.x = x;
    cloud.y = y;
    cloud.z = z;
    cloud.radius = 5.0f;
    cloud.duration = 200;
    cloud.radius_per_tick = 0.0f;
    return cloud;
}

// EntityFireball：龙息弹的飞行状态（acceleration = 归一化(目标方向) * 0.1）
struct DragonFireball {
    std::uint32_t entity_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    double motion_x{0.0};
    double motion_y{0.0};
    double motion_z{0.0};
    double accel_x{0.0};
    double accel_y{0.0};
    double accel_z{0.0};
    std::int32_t ticks_in_air{0};
    bool dead{false};

    // EntityFireball(World, shooter, accelX, accelY, accelZ)：
    // 各轴叠加 nextGaussian()*0.4 的散布后归一化 × 0.1
    static constexpr double kScatter = 0.4;
    static constexpr double kAccelScale = 0.1;
    // EntityFireball.getMotionFactor
    static constexpr double kMotionFactor = 0.95;
};

// EntityFireball 的构造：目标方向 + 高斯散布 → 加速度
[[nodiscard]] inline DragonFireball make_dragon_fireball(std::uint32_t entity_id, double x,
                                                          double y, double z, double dir_x,
                                                          double dir_y, double dir_z,
                                                          gen::JavaRandom& rand,
                                                          gen::GaussianCache& cache) {
    DragonFireball fb;
    fb.entity_id = entity_id;
    fb.x = x;
    fb.y = y;
    fb.z = z;
    const double ax = dir_x + next_gaussian(rand, cache) * DragonFireball::kScatter;
    const double ay = dir_y + next_gaussian(rand, cache) * DragonFireball::kScatter;
    const double az = dir_z + next_gaussian(rand, cache) * DragonFireball::kScatter;
    const double len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len > 1e-9) {
        fb.accel_x = ax / len * DragonFireball::kAccelScale;
        fb.accel_y = ay / len * DragonFireball::kAccelScale;
        fb.accel_z = az / len * DragonFireball::kAccelScale;
    }
    return fb;
}

// EntityFireball.onUpdate 的运动部分：pos += motion → motion += accel → motion *= factor
inline void advance_fireball(DragonFireball& fb) noexcept {
    ++fb.ticks_in_air;
    fb.x += fb.motion_x;
    fb.y += fb.motion_y;
    fb.z += fb.motion_z;
    fb.motion_x += fb.accel_x;
    fb.motion_y += fb.accel_y;
    fb.motion_z += fb.accel_z;
    fb.motion_x *= DragonFireball::kMotionFactor;
    fb.motion_y *= DragonFireball::kMotionFactor;
    fb.motion_z *= DragonFireball::kMotionFactor;
}

// DragonSpawnManager：龙的重生序列（4 个水晶摆在返回门四周时触发）
enum class RespawnState : std::uint8_t {
    none = 0,
    start,
    preparing_to_summon_pillars,
    summoning_pillars,
    summoning_dragon,
    end,
};

// 重生序列每 tick 产生的事件（由 Server 落地成封包/方块/爆炸）
struct RespawnEvents {
    bool play_event_3001{false};    // 龙吼（world.playEvent(3001, (0,128,0))）
    bool set_beam_to_dragon{false}; // 所有水晶光束指向 (0,128,0)
    std::int32_t beam_pillar{-1};   // 光束指向第 j 根柱子（-1 = 不改）
    std::int32_t rebuild_pillar{-1};// 重建第 j 根柱子（清空 21³ + 爆炸 5.0 + 重新生成）
    bool summon_dragon{false};      // 序列结束：生成末影龙
    bool destroy_crystals{false};   // 序列结束：引爆并移除参与的水晶
};

// DragonSpawnManager.process 的逐状态转写
// 返回下一个状态（可能与输入相同）；ticks 是本状态的已运行 tick
[[nodiscard]] inline RespawnState process_respawn(RespawnState state, std::int32_t ticks,
                                                  std::int32_t spike_count,
                                                  RespawnEvents& events) noexcept {
    switch (state) {
        case RespawnState::start:
            events.set_beam_to_dragon = true;
            return RespawnState::preparing_to_summon_pillars;
        case RespawnState::preparing_to_summon_pillars:
            if (ticks < 100) {
                if (ticks == 0 || ticks == 50 || ticks == 51 || ticks == 52 || ticks >= 95) {
                    events.play_event_3001 = true;
                }
                return state;
            }
            return RespawnState::summoning_pillars;
        case RespawnState::summoning_pillars: {
            const bool flag = ticks % 40 == 0;
            const bool flag1 = ticks % 40 == 39;
            if (!flag && !flag1) {
                return state;
            }
            const std::int32_t j = ticks / 40;
            if (j < spike_count) {
                if (flag) {
                    events.beam_pillar = j;
                } else {
                    events.rebuild_pillar = j;
                }
                return state;
            }
            if (flag) {
                return RespawnState::summoning_dragon;
            }
            return state;
        }
        case RespawnState::summoning_dragon:
            if (ticks >= 100) {
                events.summon_dragon = true;
                events.destroy_crystals = true;
                return RespawnState::end;
            }
            if (ticks >= 80) {
                events.play_event_3001 = true;
            } else if (ticks == 0) {
                events.set_beam_to_dragon = true;
            } else if (ticks < 5) {
                events.play_event_3001 = true;
            }
            return state;
        case RespawnState::end:
        case RespawnState::none:
        default:
            return state;
    }
}

// DragonFightManager.respawnDragon 的前置条件：返回门四周（±2 格的四个水平方向）
// 各有一个水晶才允许开始重生。返回参与的水晶 id（不足 4 个返回空）
[[nodiscard]] inline std::vector<std::uint32_t> respawn_crystals(
    const std::vector<EnderCrystal>& crystals, std::int32_t portal_x, std::int32_t portal_y,
    std::int32_t portal_z) {
    static constexpr std::array<std::array<std::int32_t, 2>, 4> kOffsets{{{2, 0}, {-2, 0}, {0, 2}, {0, -2}}};
    std::vector<std::uint32_t> picked;
    for (const auto& [ox, oz] : kOffsets) {
        const double cx = static_cast<double>(portal_x + ox);
        const double cy = static_cast<double>(portal_y + 1);
        const double cz = static_cast<double>(portal_z + oz);
        bool found = false;
        for (const auto& c : crystals) {
            if (c.dead) {
                continue;
            }
            const double dx = c.x - cx;
            const double dy = c.y - cy;
            const double dz = c.z - cz;
            if (dx * dx + dy * dy + dz * dz <= 1.5) {
                picked.push_back(c.entity_id);
                found = true;
                break;
            }
        }
        if (!found) {
            return {};
        }
    }
    return picked;
}

}  // namespace cyane::world::dragon

