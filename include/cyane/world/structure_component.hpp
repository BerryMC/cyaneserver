#pragma once

#include <cstdint>
#include <string_view>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/structure.hpp"

namespace cyane::world::comp {

// StructureComponent 的坐标语义：局部坐标加上组件原点（本项目取包围盒最小角）
struct ComponentBase {
    std::int32_t origin_x{0};
    std::int32_t origin_y{0};
    std::int32_t origin_z{0};
    structure::StructureBoundingBox box;

    [[nodiscard]] constexpr std::int32_t world_x(std::int32_t x) const noexcept {
        return origin_x + x;
    }
    [[nodiscard]] constexpr std::int32_t world_y(std::int32_t y) const noexcept {
        return origin_y + y;
    }
    [[nodiscard]] constexpr std::int32_t world_z(std::int32_t z) const noexcept {
        return origin_z + z;
    }
};

// StructureComponent.setBlockState：包围盒外不写
inline void set_block(gen::BlockTarget& target, const ComponentBase& base, std::uint16_t state,
                      std::int32_t x, std::int32_t y, std::int32_t z) {
    const auto wx = base.world_x(x);
    const auto wy = base.world_y(y);
    const auto wz = base.world_z(z);
    if (!base.box.contains(wx, wy, wz)) {
        return;
    }
    target.set(wx, wy, wz, state);
}

// 战利品箱：放置箱子方块并登记掉落表 + 种子
// （vanilla generateChest 里的 setBlockState(...) + setLootTable(table, rand.nextLong())）
inline void set_loot_chest(gen::BlockTarget& target, const ComponentBase& base, std::uint16_t state,
                           std::int32_t x, std::int32_t y, std::int32_t z,
                           std::string_view table, std::int64_t seed) {
    set_block(target, base, state, x, y, z);
    gen::emit_loot_chest(base.world_x(x), base.world_y(y), base.world_z(z), table, seed);
}

// StructureComponent.fillWithBlocks：六面用 boundary、内部用 inside
inline void fill_with_blocks(gen::BlockTarget& target, const ComponentBase& base,
                             std::int32_t x_min, std::int32_t y_min, std::int32_t z_min,
                             std::int32_t x_max, std::int32_t y_max, std::int32_t z_max,
                             std::uint16_t boundary, std::uint16_t inside,
                             bool existing_only = false) {
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                if (existing_only) {
                    const auto current =
                        target.get(base.world_x(x), base.world_y(y), base.world_z(z));
                    if (current == kStateAir) {
                        continue;
                    }
                }
                const bool boundary_cell = y == y_min || y == y_max || x == x_min ||
                                           x == x_max || z == z_min || z == z_max;
                set_block(target, base, boundary_cell ? boundary : inside, x, y, z);
            }
        }
    }
}

// StructureComponent.replaceAirAndLiquidDownwards：
// 从 (x,y,z) 向下把空气/液体换成 state，直到撞到固体或 y <= 1
inline void replace_air_and_liquid_downwards(gen::BlockTarget& target, const ComponentBase& base,
                                             std::uint16_t state, std::int32_t x,
                                             std::int32_t y, std::int32_t z) {
    const auto wx = base.world_x(x);
    const auto wz = base.world_z(z);
    auto wy = base.world_y(y);
    if (!base.box.contains(wx, wy, wz)) {
        return;
    }
    while (wy > 1) {
        const auto current = target.get(wx, wy, wz);
        const auto id = block_id(current);
        const bool liquid = id == 8 || id == 9 || id == 10 || id == 11;
        if (current != kStateAir && !liquid) {
            break;
        }
        target.set(wx, wy, wz, state);
        --wy;
    }
}

}  // namespace cyane::world::comp
