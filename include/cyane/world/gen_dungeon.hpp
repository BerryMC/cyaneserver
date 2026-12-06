#pragma once

#include <array>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/world.hpp"

namespace cyane::world::gen {

using DungeonTarget = BlockTarget;

namespace detail {
// EnumFacing.Plane.HORIZONTAL 的 (dx, dz) 顺序：NORTH、EAST、SOUTH、WEST
inline constexpr std::array<std::array<std::int32_t, 2>, 4> kHorizontal{{
    {0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
// 方块朝墙时箱子 meta：贴 NORTH 墙 → 3(south)，EAST → 4(west)，SOUTH → 2(north)，WEST → 5(east)
inline constexpr std::array<std::array<std::int32_t, 3>, 4> kChestFacing{{
    {0, -1, 3}, {1, 0, 4}, {0, 1, 2}, {-1, 0, 5}}};
}  // namespace detail

using detail::kChestFacing;
using detail::kHorizontal;

// WorldGenDungeons.generate 的前半段（预检 + 开凿 + 墙体）。
// 房间半径 j/k1 ∈ [2,3]，纵向 y ∈ [-1,4]，四壁/地板/天花板换成圆石，
// 地板有 3/4 概率换成苔石；内部清空成空气。
//
// 尚未实现：刷怪笼 TileEntity（方块本身可放，但缺生物 id 与生成逻辑）。
[[nodiscard]] inline bool generate_dungeon(DungeonTarget& target, gen::JavaRandom& rand,
                                           std::int32_t ox, std::int32_t oy, std::int32_t oz) {
    const std::int32_t j = rand.next_int(2) + 2;
    const std::int32_t k = -j - 1;
    const std::int32_t l = j + 1;
    const std::int32_t k1 = rand.next_int(2) + 2;
    const std::int32_t l1 = -k1 - 1;
    const std::int32_t i2 = k1 + 1;

    std::int32_t openings = 0;
    for (std::int32_t dx = k; dx <= l; ++dx) {
        for (std::int32_t dy = -1; dy <= 4; ++dy) {
            for (std::int32_t dz = l1; dz <= i2; ++dz) {
                const auto state = target.get(ox + dx, oy + dy, oz + dz);
                if ((dy == -1 || dy == 4) && !is_solid(state)) {
                    return false;
                }
                if ((dx == k || dx == l || dz == l1 || dz == i2) && dy == 0 &&
                    state == kStateAir &&
                    target.get(ox + dx, oy + dy + 1, oz + dz) == kStateAir) {
                    ++openings;
                }
            }
        }
    }
    if (openings < 1 || openings > 5) {
        return false;
    }

    for (std::int32_t dx = k; dx <= l; ++dx) {
        for (std::int32_t dy = 3; dy >= -1; --dy) {
            for (std::int32_t dz = l1; dz <= i2; ++dz) {
                const auto wx = ox + dx;
                const auto wy = oy + dy;
                const auto wz = oz + dz;
                const auto state = target.get(wx, wy, wz);
                const bool interior =
                    dx != k && dy != -1 && dz != l1 && dx != l && dy != 4 && dz != i2;
                if (interior) {
                    if (state != kStateChest) {
                        target.set(wx, wy, wz, kStateAir);
                    }
                } else if (wy >= 0 && !is_solid(target.get(wx, wy - 1, wz))) {
                    target.set(wx, wy, wz, kStateAir);
                } else if (is_solid(state) && state != kStateChest) {
                    if (dy == -1 && rand.next_int(4) != 0) {
                        target.set(wx, wy, wz, kStateMossyCobblestone);
                    } else {
                        target.set(wx, wy, wz, kStateCobblestone);
                    }
                }
            }
        }
    }

    // 箱子：2×3 次随机尝试，位置必须为空且水平四向中恰有一面是实心（贴墙），
    // 放好后挂 LootTableList.CHESTS_SIMPLE_DUNGEON
    for (std::int32_t attempt = 0; attempt < 2; ++attempt) {
        for (std::int32_t pick = 0; pick < 3; ++pick) {
            const auto l4 = ox + rand.next_int(j * 2 + 1) - j;
            const auto i5 = oy;
            const auto j5 = oz + rand.next_int(k1 * 2 + 1) - k1;
            if (target.get(l4, i5, j5) != kStateAir) {
                continue;
            }
            std::int32_t solid_faces = 0;
            for (const auto& [dx, dz] : kHorizontal) {
                if (is_solid(target.get(l4 + dx, i5, j5 + dz))) {
                    ++solid_faces;
                }
            }
            if (solid_faces == 1) {
                // BlockChest.correctFacing：朝向唯一贴墙的反方向
                auto meta = static_cast<std::int32_t>(2);  // north
                for (const auto& [dx, dz, m] : kChestFacing) {
                    if (is_solid(target.get(l4 + dx, i5, j5 + dz))) {
                        meta = m;
                        break;
                    }
                }
                target.set(l4, i5, j5,
                           static_cast<std::uint16_t>(kStateChest | meta));
                emit_loot_chest(l4, i5, j5, "minecraft:chests/simple_dungeon",
                                static_cast<std::int64_t>(rand.next_long()));
                break;
            }
        }
    }
    return true;
}

}  // namespace cyane::world::gen
