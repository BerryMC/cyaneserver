#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"

namespace cyane::world::gen::portal {

// BlockPortal.Size / BlockPortal.trySpawnPortal 逐行转写（1.12.2）。
// 纯逻辑：只读写下界门方块，不涉及实体、封包与维度切换。

using cyane::world::block_id;

// Blocks.OBSIDIAN(49) / FIRE(51) / PORTAL(90)；Material.AIR 在 1.12.2 只对应空气(0)
inline constexpr std::uint16_t kObsidianId = 49;
inline constexpr std::uint16_t kFireId = 51;
inline constexpr std::uint16_t kPortalId = 90;
inline constexpr std::uint16_t kAirId = 0;

enum class Axis : std::uint8_t { x, z };

// BlockPortal.getMetaForAxis：X -> 1，Z -> 2（Axis 只建模 X/Z 两种）
[[nodiscard]] constexpr int meta_for_axis(Axis axis) noexcept {
    return axis == Axis::x ? 1 : 2;
}

// BlockPortal.getStateFromMeta：meta & 3 == 2 为 Z 轴，其余按 X
[[nodiscard]] constexpr Axis axis_from_meta(std::uint16_t meta) noexcept {
    return (meta & 3U) == 2U ? Axis::z : Axis::x;
}

// 点亮的传送门方块状态（getMetaFromState = getMetaForAxis）
inline constexpr std::uint16_t kNetherPortalX =
    static_cast<std::uint16_t>((kPortalId << 4) | static_cast<std::uint16_t>(meta_for_axis(Axis::x)));
inline constexpr std::uint16_t kNetherPortalZ =
    static_cast<std::uint16_t>((kPortalId << 4) | static_cast<std::uint16_t>(meta_for_axis(Axis::z)));

// EnumFacing 水平四向。原版 Size：X 轴 leftDir=EAST/rightDir=WEST，Z 轴 leftDir=NORTH/rightDir=SOUTH
enum class Dir : std::uint8_t { north, south, west, east };

struct BlockPos {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};

    [[nodiscard]] constexpr std::array<std::int32_t, 3> to_array() const noexcept {
        return {x, y, z};
    }
};

// BlockPos.offset
[[nodiscard]] constexpr BlockPos offset(BlockPos pos, Dir dir, std::int32_t distance) noexcept {
    switch (dir) {
        case Dir::north: pos.z -= distance; break;
        case Dir::south: pos.z += distance; break;
        case Dir::west: pos.x -= distance; break;
        case Dir::east: pos.x += distance; break;
    }
    return pos;
}

// BlockPortal.Size.isEmptyBlock：Material.AIR 或 Blocks.FIRE / Blocks.PORTAL
[[nodiscard]] constexpr bool is_empty_block(std::uint16_t state) noexcept {
    const std::uint16_t id = block_id(state);
    return id == kAirId || id == kFireId || id == kPortalId;
}

// BlockPortal.Size：从 (x,y,z) 出发沿 axis 向两侧扩张求宽高，并校验整圈黑曜石边框
class Size {
public:
    Size(BlockTarget& target, std::int32_t x, std::int32_t y, std::int32_t z, Axis axis)
        : target_(target)
        , axis_(axis)
        , left_dir_(axis == Axis::x ? Dir::east : Dir::north)
        , right_dir_(axis == Axis::x ? Dir::west : Dir::south) {
        // 沿 Y 最多下探 21 格，落到门内底面（下方为空则继续，遇非空或 y<=0 停）
        const std::int32_t start_y = y;
        BlockPos pos{x, y, z};
        while (pos.y > start_y - 21 && pos.y > 0 && is_empty_block(get(pos.x, pos.y - 1, pos.z))) {
            --pos.y;
        }

        const int distance = get_distance_until_edge(pos, left_dir_) - 1;
        if (distance >= 0) {
            bottom_left_ = offset(pos, left_dir_, distance);
            width_ = get_distance_until_edge(*bottom_left_, right_dir_);
            if (width_ < 2 || width_ > 21) {
                bottom_left_.reset();
                width_ = 0;
            }
        }
        if (bottom_left_) {
            height_ = calculate_portal_height();
        }
    }

    [[nodiscard]] bool is_valid() const noexcept {
        return bottom_left_.has_value() && width_ >= 2 && width_ <= 21 && height_ >= 3 &&
               height_ <= 21;
    }

    [[nodiscard]] Axis axis() const noexcept { return axis_; }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] int portal_block_count() const noexcept { return portal_block_count_; }

    // 仅 is_valid() 为真时有意义
    [[nodiscard]] BlockPos bottom_left() const noexcept { return bottom_left_.value_or(BlockPos{}); }

    // BlockPortal.Size.placePortalBlocks（原版在 bottomLeft == null 时抛 NPE，这里直接跳过）
    void place_portal_blocks() const {
        if (!bottom_left_) {
            return;
        }
        const std::uint16_t state = axis_ == Axis::x ? kNetherPortalX : kNetherPortalZ;
        for (int i = 0; i < width_; ++i) {
            const BlockPos column = offset(*bottom_left_, right_dir_, i);
            for (int j = 0; j < height_; ++j) {
                target_.set(column.x, column.y + j, column.z, state);
            }
        }
    }

private:
    [[nodiscard]] std::uint16_t get(std::int32_t x, std::int32_t y, std::int32_t z) const {
        return target_.get(x, y, z);
    }

    // BlockPortal.Size.getDistanceUntilEdge：最多数 22 格，返回碰到黑曜石时的距离
    [[nodiscard]] int get_distance_until_edge(BlockPos pos, Dir dir) const {
        int i = 0;
        for (; i < 22; ++i) {
            const BlockPos blockpos = offset(pos, dir, i);
            if (!is_empty_block(get(blockpos.x, blockpos.y, blockpos.z)) ||
                block_id(get(blockpos.x, blockpos.y - 1, blockpos.z)) != kObsidianId) {
                break;
            }
        }
        const BlockPos blockpos = offset(pos, dir, i);
        return block_id(get(blockpos.x, blockpos.y, blockpos.z)) == kObsidianId ? i : 0;
    }

    // BlockPortal.Size.calculatePortalHeight
    int calculate_portal_height() {
        auto scan = [this] {
            for (height_ = 0; height_ < 21; ++height_) {
                for (int i = 0; i < width_; ++i) {
                    const BlockPos column = offset(*bottom_left_, right_dir_, i);
                    const BlockPos blockpos{column.x, column.y + height_, column.z};
                    const std::uint16_t state = get(blockpos.x, blockpos.y, blockpos.z);
                    if (!is_empty_block(state)) {
                        return;  // break label56
                    }
                    if (block_id(state) == kPortalId) {
                        ++portal_block_count_;
                    }
                    if (i == 0) {
                        const BlockPos side = offset(blockpos, left_dir_, 1);
                        if (block_id(get(side.x, side.y, side.z)) != kObsidianId) {
                            return;
                        }
                    } else if (i == width_ - 1) {
                        const BlockPos side = offset(blockpos, right_dir_, 1);
                        if (block_id(get(side.x, side.y, side.z)) != kObsidianId) {
                            return;
                        }
                    }
                }
            }
        };
        scan();

        // 顶梁：bottomLeft 上方 height 处必须整排黑曜石
        for (int j = 0; j < width_; ++j) {
            const BlockPos column = offset(*bottom_left_, right_dir_, j);
            if (block_id(get(column.x, column.y + height_, column.z)) != kObsidianId) {
                height_ = 0;
                break;
            }
        }

        if (height_ >= 3 && height_ <= 21) {
            return height_;
        }
        bottom_left_.reset();
        width_ = 0;
        height_ = 0;
        return 0;
    }

    BlockTarget& target_;
    Axis axis_;
    Dir left_dir_;
    Dir right_dir_;
    std::optional<BlockPos> bottom_left_{};
    int width_{0};
    int height_{0};
    int portal_block_count_{0};
};

struct SizeResult {
    int width{0};
    int height{0};
    Axis axis{Axis::x};
    std::array<std::int32_t, 3> origin{};
    int portal_block_count{0};
};

// 形状识别：无效形状返回 nullopt
[[nodiscard]] inline std::optional<SizeResult> measure(BlockTarget& target, std::int32_t x,
                                                       std::int32_t y, std::int32_t z, Axis axis) {
    const Size size(target, x, y, z, axis);
    if (!size.is_valid()) {
        return std::nullopt;
    }
    return SizeResult{
        .width = size.width(),
        .height = size.height(),
        .axis = axis,
        .origin = size.bottom_left().to_array(),
        .portal_block_count = size.portal_block_count(),
    };
}

// BlockPortal.trySpawnPortal：先试 X 轴，失败（或内部已有传送门方块）再试 Z 轴
[[nodiscard]] inline bool try_spawn_portal(BlockTarget& target, std::int32_t x, std::int32_t y,
                                           std::int32_t z) {
    const Size x_size(target, x, y, z, Axis::x);
    if (x_size.is_valid() && x_size.portal_block_count() == 0) {
        x_size.place_portal_blocks();
        return true;
    }
    const Size z_size(target, x, y, z, Axis::z);
    if (z_size.is_valid() && z_size.portal_block_count() == 0) {
        z_size.place_portal_blocks();
        return true;
    }
    return false;
}

}  // namespace cyane::world::gen::portal
