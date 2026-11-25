#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"

// 1.12.2 Teleporter.placeInExistingPortal / Teleporter.makePortal 的纯逻辑转写。
// 只依赖 BlockTarget + JavaRandom：不碰实体、封包、方块更新。
// Teleporter.destinationCoordinateCache 属于世界侧状态，留给维度层维护；这里
// 每次调用都做完整搜索（无缓存时 placeInExistingPortal 走的也是这条路径）。
//
// 坐标参数是 Entity.posX/posY/posZ（double），与原版同源：makePortal 的落点距离
// 直接用它算 +0.5 偏移，先 floor 再传会改变并列时的取舍。actual_height 是
// WorldProvider.getActualHeight()（主世界 256、下界 128），默认 256。
namespace cyane::world::gen::portal {

struct PortalTarget {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};

    friend constexpr bool operator==(const PortalTarget&, const PortalTarget&) noexcept = default;
};

inline constexpr std::int32_t kSearchRadius = 128;  // placeInExistingPortal: int i = 128
inline constexpr std::int32_t kSearchExtent = 16;   // makePortal: int i = 16
inline constexpr std::int32_t kChunkHeight = 256;  // Chunk.getBlockState 的有效 y 区间
inline constexpr std::int32_t kOverworldHeight = 256;  // 主世界 getActualHeight（下界 128）

// BlockPortal.getMetaForAxis：X 轴 meta=1，Z 轴 meta=2
inline constexpr std::uint16_t kStatePortalX = (90 << 4) | 1;
inline constexpr std::uint16_t kStatePortalZ = (90 << 4) | 2;

// World.isAirBlock → Block.isAir → material == Material.AIR，原版只有空气（id 0）
[[nodiscard]] constexpr bool is_air_state(std::uint16_t state) noexcept {
    return world::block_id(state) == 0;
}

[[nodiscard]] constexpr bool is_portal_state(std::uint16_t state) noexcept {
    return world::block_id(state) == 90;
}

// Material.isSolid()（Block.getMaterial().isSolid()）。原版大部分方块为 true，
// 这里只列 false 的 id：MaterialTransparent（空气/火/结构空位）、MaterialLiquid、
// MaterialLogic（植物/红石电路/雪层/地毯）、MaterialPortal。
// 注意它和 blocks.hpp 的 is_solid()（碰撞盒）不是一回事：告示牌/压力板/树叶等
// 碰撞盒为空但 material 仍是 solid；按钮/火把/拉杆反过来属于 Material.CIRCUITS。
[[nodiscard]] constexpr bool is_solid_material(std::uint16_t state) noexcept {
    switch (world::block_id(state)) {
        case 0:    // Material.AIR
        case 51:   // Material.FIRE
        case 217:  // Material.STRUCTURE_VOID
        case 8: case 9: case 10: case 11:                        // MaterialLiquid
        case 6: case 37: case 38: case 39: case 40: case 59:     // Material.PLANTS
        case 83: case 104: case 105: case 111: case 115:
        case 127: case 141: case 142: case 199: case 200: case 207:
        case 31: case 32: case 106: case 175:                    // Material.VINE
        case 27: case 28: case 50: case 55: case 65: case 66:    // Material.CIRCUITS
        case 69: case 75: case 76: case 77: case 93: case 94:
        case 131: case 132: case 140: case 143: case 144:
        case 149: case 150: case 157: case 198:
        case 78:                                // Material.SNOW（雪层）
        case 171:                               // Material.CARPET
        case 90: case 119: case 209:            // Material.PORTAL
            return false;
        default:
            return true;
    }
}

namespace detail {

// World.getBlockState → Chunk.getBlockState：y 越界读回空气
[[nodiscard]] inline std::uint16_t block_at(const BlockTarget& target, std::int32_t x,
                                            std::int32_t y, std::int32_t z) {
    if (y < 0 || y >= kChunkHeight) {
        return world::kStateAir;
    }
    return target.get(x, y, z);
}

// MathHelper.floor(double)
[[nodiscard]] inline std::int32_t floor_to_int(double value) noexcept {
    return static_cast<std::int32_t>(std::floor(value));
}

}  // namespace detail

// Teleporter.placeInExistingPortal 的搜索段：以实体为中心 ±128 的每一列都从
// actualHeight-1 向下扫到 y=0，每个传送门列只取最底部的传送门方块参与距离比较，
// 距离是 BlockPos.distanceSq（整数方块坐标，无 +0.5）。找不到返回 nullopt。
[[nodiscard]] inline std::optional<PortalTarget> find_existing_portal(
    const BlockTarget& target, double pos_x, double pos_y, double pos_z,
    std::int32_t actual_height = kOverworldHeight) {
    const std::int32_t origin_x = detail::floor_to_int(pos_x);
    const std::int32_t origin_y = detail::floor_to_int(pos_y);
    const std::int32_t origin_z = detail::floor_to_int(pos_z);

    double best_distance = -1.0;
    PortalTarget best{};

    for (std::int32_t dx = -kSearchRadius; dx <= kSearchRadius; ++dx) {
        for (std::int32_t dz = -kSearchRadius; dz <= kSearchRadius; ++dz) {
            const std::int32_t x = origin_x + dx;
            const std::int32_t z = origin_z + dz;
            std::int32_t y = actual_height - 1;
            while (y >= 0) {
                std::int32_t below = y - 1;
                if (is_portal_state(detail::block_at(target, x, y, z))) {
                    // 沿这一列下探到最底部的传送门方块（blockpos1 跟着 blockpos2 下移）
                    while (is_portal_state(detail::block_at(target, x, below, z))) {
                        y = below;
                        below = y - 1;
                    }
                    const double dy = static_cast<double>(y - origin_y);
                    const double distance = static_cast<double>(dx) * static_cast<double>(dx) +
                                            dy * dy +
                                            static_cast<double>(dz) * static_cast<double>(dz);
                    if (best_distance < 0.0 || distance < best_distance) {
                        best_distance = distance;
                        best = PortalTarget{x, y, z};
                    }
                }
                y = below;
            }
        }
    }

    if (best_distance < 0.0) {
        return std::nullopt;
    }
    return best;
}

// Teleporter.makePortal：随机朝向 nextInt(4) 一次，然后在 ±16 的每一列自上而下找
// 第一个空气柱底，用 3×4×5 体积做净空判定（l4<0 要求 material solid、l4>=0 要求空气），
// 取离实体最近的落点；全部不合格时再走 4×5×1 的补扫；仍不合格则 clamp 到 y∈[70,height-10]
// 直接开凿。最后写出 4×5 的黑曜石门框与 2×3 的传送门方块。
// 返回传送门内部左下角（一定是传送门方块）；与原版 makePortal 恒返回 true 一致，optional 恒有值。
[[nodiscard]] inline std::optional<PortalTarget> make_portal(
    BlockTarget& target, JavaRandom& random, double pos_x, double pos_y, double pos_z,
    std::int32_t actual_height = kOverworldHeight) {
    double best_distance = -1.0;
    const std::int32_t origin_x = detail::floor_to_int(pos_x);
    const std::int32_t origin_y = detail::floor_to_int(pos_y);
    const std::int32_t origin_z = detail::floor_to_int(pos_z);
    std::int32_t best_x = origin_x;
    std::int32_t best_y = origin_y;
    std::int32_t best_z = origin_z;
    std::int32_t rotation = 0;
    const std::int32_t start_rotation = random.next_int(4);

    // 第一轮：横向 3 × 轴向 4 × 竖直 5 的净空（j4 / k4 / l4）
    for (std::int32_t x = origin_x - kSearchExtent; x <= origin_x + kSearchExtent; ++x) {
        const double x_offset = static_cast<double>(x) + 0.5 - pos_x;
        for (std::int32_t z = origin_z - kSearchExtent; z <= origin_z + kSearchExtent; ++z) {
            const double z_offset = static_cast<double>(z) + 0.5 - pos_z;
            for (std::int32_t y = actual_height - 1; y >= 0; --y) {
                if (!is_air_state(detail::block_at(target, x, y, z))) {
                    continue;
                }
                while (y > 0 && is_air_state(detail::block_at(target, x, y - 1, z))) {
                    --y;
                }
                for (std::int32_t r = start_rotation; r < start_rotation + 4; ++r) {
                    std::int32_t axis_x = r % 2;
                    std::int32_t axis_z = 1 - axis_x;
                    if (r % 4 >= 2) {
                        axis_x = -axis_x;
                        axis_z = -axis_z;
                    }
                    bool fits = true;
                    for (std::int32_t a = 0; a < 3 && fits; ++a) {
                        for (std::int32_t b = 0; b < 4 && fits; ++b) {
                            for (std::int32_t c = -1; c < 4; ++c) {
                                const std::int32_t sx = x + (b - 1) * axis_x + a * axis_z;
                                const std::int32_t sy = y + c;
                                const std::int32_t sz = z + (b - 1) * axis_z - a * axis_x;
                                const auto state = detail::block_at(target, sx, sy, sz);
                                if ((c < 0 && !is_solid_material(state)) ||
                                    (c >= 0 && !is_air_state(state))) {
                                    fits = false;
                                    break;
                                }
                            }
                        }
                    }
                    if (!fits) {
                        // 原版 continue label293：放弃本列剩下的候选，沿 j3 继续向下扫
                        break;
                    }
                    const double y_offset = static_cast<double>(y) + 0.5 - pos_y;
                    const double distance =
                        x_offset * x_offset + y_offset * y_offset + z_offset * z_offset;
                    if (best_distance < 0.0 || distance < best_distance) {
                        best_distance = distance;
                        best_x = x;
                        best_y = y;
                        best_z = z;
                        rotation = r % 4;
                    }
                }
            }
        }
    }

    // 第二轮：轴向 4 × 竖直 5 × 单层 1 的净空（j10 / j11）
    if (best_distance < 0.0) {
        for (std::int32_t x = origin_x - kSearchExtent; x <= origin_x + kSearchExtent; ++x) {
            const double x_offset = static_cast<double>(x) + 0.5 - pos_x;
            for (std::int32_t z = origin_z - kSearchExtent; z <= origin_z + kSearchExtent; ++z) {
                const double z_offset = static_cast<double>(z) + 0.5 - pos_z;
                for (std::int32_t y = actual_height - 1; y >= 0; --y) {
                    if (!is_air_state(detail::block_at(target, x, y, z))) {
                        continue;
                    }
                    while (y > 0 && is_air_state(detail::block_at(target, x, y - 1, z))) {
                        --y;
                    }
                    for (std::int32_t r = start_rotation; r < start_rotation + 2; ++r) {
                        const std::int32_t axis_x = r % 2;
                        const std::int32_t axis_z = 1 - axis_x;
                        bool fits = true;
                        for (std::int32_t a = 0; a < 4 && fits; ++a) {
                            for (std::int32_t c = -1; c < 4; ++c) {
                                const std::int32_t sx = x + (a - 1) * axis_x;
                                const std::int32_t sy = y + c;
                                const std::int32_t sz = z + (a - 1) * axis_z;
                                const auto state = detail::block_at(target, sx, sy, sz);
                                if ((c < 0 && !is_solid_material(state)) ||
                                    (c >= 0 && !is_air_state(state))) {
                                    fits = false;
                                    break;
                                }
                            }
                        }
                        if (!fits) {
                            // 原版 continue label231：沿 i7 继续向下扫
                            break;
                        }
                        const double y_offset = static_cast<double>(y) + 0.5 - pos_y;
                        const double distance =
                            x_offset * x_offset + y_offset * y_offset + z_offset * z_offset;
                        if (best_distance < 0.0 || distance < best_distance) {
                            best_distance = distance;
                            best_x = x;
                            best_y = y;
                            best_z = z;
                            rotation = r % 2;
                        }
                    }
                }
            }
        }
    }

    const std::int32_t base_x = best_x;
    std::int32_t base_y = best_y;
    const std::int32_t base_z = best_z;
    std::int32_t axis_x = rotation % 2;
    std::int32_t axis_z = 1 - axis_x;
    if (rotation % 4 >= 2) {
        axis_x = -axis_x;
        axis_z = -axis_z;
    }

    // 两轮都没找到落点：MathHelper.clamp(j1, 70, actualHeight - 10) 后直接开凿
    if (best_distance < 0.0) {
        constexpr std::int32_t kMinPortalY = 70;
        const std::int32_t max_portal_y = actual_height - 10;
        base_y = best_y < kMinPortalY ? kMinPortalY
                                      : (best_y > max_portal_y ? max_portal_y : best_y);
        for (std::int32_t a = -1; a <= 1; ++a) {
            for (std::int32_t b = 1; b < 3; ++b) {
                for (std::int32_t c = -1; c < 3; ++c) {
                    const std::int32_t sx = base_x + (b - 1) * axis_x + a * axis_z;
                    const std::int32_t sy = base_y + c;
                    const std::int32_t sz = base_z + (b - 1) * axis_z - a * axis_x;
                    target.set(sx, sy, sz,
                               c < 0 ? world::kStateObsidian : world::kStateAir);
                }
            }
        }
    }

    const std::uint16_t portal_state = axis_x == 0 ? kStatePortalZ : kStatePortalX;

    // 原版把这段写在 for (i8=0..3) 里，重复 4 次是因为循环体末尾的
    // notifyNeighborsOfStateChange；BlockTarget 没有方块更新，写一遍即可。
    for (std::int32_t a = 0; a < 4; ++a) {
        for (std::int32_t b = -1; b < 4; ++b) {
            const std::int32_t sx = base_x + (a - 1) * axis_x;
            const std::int32_t sy = base_y + b;
            const std::int32_t sz = base_z + (a - 1) * axis_z;
            const bool frame = a == 0 || a == 3 || b == -1 || b == 3;
            target.set(sx, sy, sz, frame ? world::kStateObsidian : portal_state);
        }
    }

    return PortalTarget{base_x, base_y, base_z};
}

// Teleporter.placeInPortal（非末地维度）：先找已存在的传送门，找不到就造一个，
// 再找一次（造出来的门可能不是离实体最近的那个）。
[[nodiscard]] inline PortalTarget place_in_portal(BlockTarget& target, JavaRandom& random,
                                                  double pos_x, double pos_y, double pos_z,
                                                  std::int32_t actual_height = kOverworldHeight) {
    if (const auto existing = find_existing_portal(target, pos_x, pos_y, pos_z, actual_height)) {
        return *existing;
    }
    const std::optional<PortalTarget> created =
        make_portal(target, random, pos_x, pos_y, pos_z, actual_height);
    if (const auto existing = find_existing_portal(target, pos_x, pos_y, pos_z, actual_height)) {
        return *existing;
    }
    // 搜索从 actual_height-1 起步，兜底开凿却把 y 夹到 >=70；actual_height <= 70 时
    // 新门落在扫描范围之外，原版第二次 placeInExistingPortal 同样返回 false（实体留在原地）。
    return created.value();
}

}  // namespace cyane::world::gen::portal
