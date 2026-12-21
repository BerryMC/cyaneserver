#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/world/nbt.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::spawner {

// TileEntityMobSpawner 的 MobSpawnerBaseLogic 默认值（readFromNBT 缺字段时沿用）
inline constexpr std::int32_t kDefaultSpawnDelay = 20;
inline constexpr std::int32_t kDefaultMinSpawnDelay = 200;
inline constexpr std::int32_t kDefaultMaxSpawnDelay = 800;
inline constexpr std::int32_t kDefaultSpawnCount = 4;
inline constexpr std::int32_t kDefaultMaxNearbyEntities = 6;
inline constexpr std::int32_t kDefaultRequiredPlayerRange = 16;
inline constexpr std::int32_t kDefaultSpawnRange = 4;

// MobSpawnerBaseLogic.SpawnerLogic 的状态（只保留服务端逻辑用到的字段）
struct State {
    std::string mob_id;              // SpawnData 的 id（如 "minecraft:zombie"）
    std::int32_t spawn_delay{kDefaultSpawnDelay};
    std::int32_t min_spawn_delay{kDefaultMinSpawnDelay};
    std::int32_t max_spawn_delay{kDefaultMaxSpawnDelay};
    std::int32_t spawn_count{kDefaultSpawnCount};
    std::int32_t max_nearby_entities{kDefaultMaxNearbyEntities};
    std::int32_t required_player_range{kDefaultRequiredPlayerRange};
    std::int32_t spawn_range{kDefaultSpawnRange};
    bool activated{false};  // 上一 tick 是否有玩家在范围内（客户端旋转动画用，服务端仅记账）
};

// MobSpawnerBaseLogic.isActivated：中心 (x+0.5, y+0.5, z+0.5) 的 range 内有任意玩家
[[nodiscard]] inline bool is_activated(double x, double y, double z,
                                       std::int32_t required_player_range,
                                       const std::vector<std::array<double, 3>>& players) {
    if (required_player_range <= 0) {
        return false;
    }
    const double cx = x + 0.5;
    const double cy = y + 0.5;
    const double cz = z + 0.5;
    const double limit = static_cast<double>(required_player_range);
    for (const auto& pos : players) {
        if (pos[0] <= cx - limit || pos[0] >= cx + limit) {
            continue;
        }
        if (pos[1] <= cy - limit || pos[1] >= cy + limit) {
            continue;
        }
        if (pos[2] <= cz - limit || pos[2] >= cz + limit) {
            continue;
        }
        return true;
    }
    return false;
}

// MobSpawnerBaseLogic.resetTimer：spawnDelay = [min, max) 区间随机
// （max <= min 时取 min；注意原版用的是 nextInt(max - min)，右开）
[[nodiscard]] inline std::int32_t reset_timer(const State& state, gen::JavaRandom& rand) {
    if (state.max_spawn_delay <= state.min_spawn_delay) {
        return state.min_spawn_delay;
    }
    const std::int32_t span = state.max_spawn_delay - state.min_spawn_delay;
    return state.min_spawn_delay + rand.next_int(span);
}

// 单次生成尝试的结果：某个实体的落点（entity_id 由调用方分配）
struct SpawnAttempt {
    bool ok{false};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float yaw{0.0f};
};

// updateSpawner 的服务端分支（逐行转写）：
//   · spawnDelay == -1 → 重置
//   · spawnDelay 递减，未到 0 直接返回
//   · 归零后尝试 spawnCount 次，每次落点：
//       x = bx + (rand.nextDouble() - rand.nextDouble()) * spawnRange + 0.5
//       y = by + rand.nextInt(3) - 1
//       z = bz + (rand.nextDouble() - rand.nextDouble()) * spawnRange + 0.5
//       yaw = rand.nextFloat() * 360
//   · 若 (方块盒 grow(spawnRange)) 内同类数量 >= maxNearbyEntities → resetTimer 并中止
//   · 任一次成功 → resetTimer
// nearby_count 由调用方给出（本项目按"该 spawner 周围同类生物数"统计）。
// 返回值：本 tick 决定重置计时器时为 true，调用方据此把 state.spawn_delay 更新。
struct TickResult {
    bool reset{false};                 // 需要 resetTimer
    std::vector<SpawnAttempt> spawns;  // 本 tick 要生成的实体
};

[[nodiscard]] inline TickResult tick(State& state, double bx, double by, double bz,
                                     gen::JavaRandom& rand, std::int32_t nearby_count) {
    TickResult out;
    if (state.spawn_delay == -1) {
        out.reset = true;
        return out;
    }
    if (state.spawn_delay > 0) {
        --state.spawn_delay;
        return out;
    }
    // 数量已达上限：直接重置计时器，不再尝试
    if (nearby_count >= state.max_nearby_entities) {
        out.reset = true;
        return out;
    }
    bool any = false;
    for (std::int32_t i = 0; i < state.spawn_count; ++i) {
        SpawnAttempt attempt;
        attempt.ok = true;
        attempt.x = bx + (rand.next_double() - rand.next_double()) *
                             static_cast<double>(state.spawn_range) +
                     0.5;
        attempt.y = by + static_cast<double>(rand.next_int(3) - 1);
        attempt.z = bz + (rand.next_double() - rand.next_double()) *
                             static_cast<double>(state.spawn_range) +
                     0.5;
        attempt.yaw = rand.next_float() * 360.0f;
        out.spawns.push_back(attempt);
        any = true;
    }
    if (any) {
        out.reset = true;
    }
    return out;
}

// MobSpawnerBaseLogic.readFromNBT：字段名逐字照抄
[[nodiscard]] inline bool read_from_nbt(const nbt::Value& root, State& state) {
    const auto* delay = root.find("Delay");
    if (delay != nullptr) {
        if (const auto* value = delay->get_if<std::int16_t>(); value != nullptr) {
            state.spawn_delay = *value;
        }
    }
    // SpawnData 是 compound，取其 id 字符串
    if (const auto* spawn_data = root.find("SpawnData"); spawn_data != nullptr) {
        if (const auto* id = spawn_data->find("id"); id != nullptr) {
            if (const auto* text = id->get_if<std::string>(); text != nullptr) {
                state.mob_id = *text;
            }
        }
    }
    const auto read_short = [&root](std::string_view key, std::int32_t& field) {
        const auto* value = root.find(key);
        if (value == nullptr) {
            return;
        }
        if (const auto* number = value->get_if<std::int16_t>(); number != nullptr) {
            field = *number;
        }
    };
    // 原版这三组是"存在才整组读"的条件读法，逐字对齐
    if (root.find("MinSpawnDelay") != nullptr) {
        read_short("MinSpawnDelay", state.min_spawn_delay);
        read_short("MaxSpawnDelay", state.max_spawn_delay);
        read_short("SpawnCount", state.spawn_count);
    }
    if (root.find("MaxNearbyEntities") != nullptr) {
        read_short("MaxNearbyEntities", state.max_nearby_entities);
        read_short("RequiredPlayerRange", state.required_player_range);
    }
    if (root.find("SpawnRange") != nullptr) {
        read_short("SpawnRange", state.spawn_range);
    }
    return true;
}

// MobSpawnerBaseLogic.writeToNBT：只写服务端参数与 SpawnData 的 id
inline void write_to_nbt(nbt::Compound& out, const State& state) {
    out.emplace_back("Delay", nbt::make_i16(static_cast<std::int16_t>(state.spawn_delay)));
    out.emplace_back("MinSpawnDelay",
                     nbt::make_i16(static_cast<std::int16_t>(state.min_spawn_delay)));
    out.emplace_back("MaxSpawnDelay",
                     nbt::make_i16(static_cast<std::int16_t>(state.max_spawn_delay)));
    out.emplace_back("SpawnCount", nbt::make_i16(static_cast<std::int16_t>(state.spawn_count)));
    out.emplace_back("MaxNearbyEntities",
                     nbt::make_i16(static_cast<std::int16_t>(state.max_nearby_entities)));
    out.emplace_back(
        "RequiredPlayerRange",
        nbt::make_i16(static_cast<std::int16_t>(state.required_player_range)));
    out.emplace_back("SpawnRange", nbt::make_i16(static_cast<std::int16_t>(state.spawn_range)));
    if (!state.mob_id.empty()) {
        out.emplace_back("SpawnData",
                         nbt::make_compound(nbt::Compound{
                             {"id", nbt::make_string(state.mob_id)}}));
    }
}

}  // namespace cyane::world::spawner
