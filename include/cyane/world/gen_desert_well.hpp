#pragma once

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"

namespace cyane::world::gen {

// WorldGenDesertWells.generate 逐行转写。
// 4×4 砂岩池 + 水面 + 一圈砂岩墙 + 四角柱 + 顶盖（中心砂岩、其余砂岩半砖）。
inline bool generate_desert_well(BlockTarget& target, std::int32_t ox, std::int32_t oy,
                                 std::int32_t oz) {
    // Blocks.STONE_SLAB 的 SANDSTONE 变体（meta 1）
    constexpr std::uint16_t kSandSlab = static_cast<std::uint16_t>((44 << 4) | 1);

    // 先向下找到第一个非空气方块（原版 while 循环）
    while (target.get(ox, oy, oz) == kStateAir && oy > 2) {
        --oy;
    }
    // IS_SAND：沙子（12）或红沙（179）都不算，原版只认 sand
    if (block_id(target.get(ox, oy, oz)) != 12) {
        return false;
    }
    // 池底两格内不能有空气
    for (int i = -2; i <= 2; ++i) {
        for (int j = -2; j <= 2; ++j) {
            if (target.get(ox + i, oy - 1, oz + j) == kStateAir &&
                target.get(ox + i, oy - 2, oz + j) == kStateAir) {
                return false;
            }
        }
    }

    // y-1、y 两层铺砂岩
    for (int dy = -1; dy <= 0; ++dy) {
        for (int dz = -2; dz <= 2; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                target.set(ox + dx, oy + dy, oz + dz, kStateSandstone);
            }
        }
    }
    // 中心与四邻放水
    target.set(ox, oy, oz, kStateWater);
    target.set(ox + 1, oy, oz, kStateWater);
    target.set(ox - 1, oy, oz, kStateWater);
    target.set(ox, oy, oz + 1, kStateWater);
    target.set(ox, oy, oz - 1, kStateWater);

    // y+1 的一圈墙
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            if (dx == -2 || dx == 2 || dz == -2 || dz == 2) {
                target.set(ox + dx, oy + 1, oz + dz, kStateSandstone);
            }
        }
    }
    // 四个边中点的半砖
    target.set(ox + 2, oy + 1, oz, kSandSlab);
    target.set(ox - 2, oy + 1, oz, kSandSlab);
    target.set(ox, oy + 1, oz + 2, kSandSlab);
    target.set(ox, oy + 1, oz - 2, kSandSlab);

    // y+4 顶盖：中心砂岩，其余半砖
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dz = -1; dz <= 1; ++dz) {
            target.set(ox + dx, oy + 4, oz + dz,
                       (dx == 0 && dz == 0) ? kStateSandstone : kSandSlab);
        }
    }
    // 四角柱 y+1..y+3
    for (int dy = 1; dy <= 3; ++dy) {
        target.set(ox - 1, oy + dy, oz - 1, kStateSandstone);
        target.set(ox - 1, oy + dy, oz + 1, kStateSandstone);
        target.set(ox + 1, oy + dy, oz - 1, kStateSandstone);
        target.set(ox + 1, oy + dy, oz + 1, kStateSandstone);
    }
    return true;
}

}  // namespace cyane::world::gen
