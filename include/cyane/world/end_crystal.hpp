#pragma once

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

}  // namespace cyane::world::dragon
