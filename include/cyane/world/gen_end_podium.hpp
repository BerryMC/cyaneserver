#pragma once

#include <cmath>
#include <cstdint>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"

namespace cyane::world::gen {

// WorldGenEndPodium：末地中央的基座（黑曜石/末地石台阶 + 四根火把，
// active 时中心 2.5 格半径内填末地传送门方块）
// 对应 Java 的 generate(World, Random, BlockPos)：position 是基座顶面中心 (0, 64, 0)
inline bool generate_end_podium(BlockTarget& target, std::int32_t px, std::int32_t py,
                                std::int32_t pz, bool active_portal) {
    // 遍历 (px-4, py-1, pz-4) .. (px+4, py+32, pz+4)
    for (std::int32_t y = py - 1; y <= py + 32; ++y) {
        for (std::int32_t x = px - 4; x <= px + 4; ++x) {
            for (std::int32_t z = pz - 4; z <= pz + 4; ++z) {
                const double dx = static_cast<double>(x - px);
                const double dy = static_cast<double>(y - py);
                const double dz = static_cast<double>(z - pz);
                const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist > 3.5) {
                    continue;
                }
                if (y < py) {
                    if (dist <= 2.5) {
                        target.set(x, y, z, kStateBedrock);
                    } else if (y < py) {
                        target.set(x, y, z, kStateEndStone);
                    }
                } else if (y > py) {
                    target.set(x, y, z, kStateAir);
                } else if (dist > 2.5) {
                    target.set(x, y, z, kStateBedrock);
                } else if (active_portal) {
                    target.set(x, y, z, kStateEndPortal);
                } else {
                    target.set(x, y, z, kStateAir);
                }
            }
        }
    }

    // 中心四格黑曜石柱（position.up(0..3)）
    for (std::int32_t i = 0; i < 4; ++i) {
        target.set(px, py + i, pz, kStateBedrock);
    }

    // position.up(2) 四周插火把（朝向由 meta 表示：east=1/west=2/south=3/north=4）
    const std::int32_t torch_y = py + 2;
    // 原版 BlockTorch.FACING：east=1 / west=2 / south=3 / north=4
    const auto torch = [](std::uint8_t meta) {
        return static_cast<std::uint16_t>(kStateTorch | meta);
    };
    target.set(px + 1, torch_y, pz, torch(1));
    target.set(px - 1, torch_y, pz, torch(2));
    target.set(px, torch_y, pz + 1, torch(3));
    target.set(px, torch_y, pz - 1, torch(4));
    return true;
}

}  // namespace cyane::world::gen
