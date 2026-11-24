#pragma once

#include <cstdint>

#include <array>

#include "cyane/world/blocks.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/structure_template.hpp"

namespace cyane::world::tpl {

// Rotation 枚举对应原版 util.Rotation（顺时针为正）
enum class Rotation : std::uint8_t { none, clockwise_90, clockwise_180, counterclockwise_90 };
// Mirror 对应原版 util.Mirror
enum class Mirror : std::uint8_t { none, left_right, front_back };

struct PlacementSettings {
    Mirror mirror{Mirror::none};
    Rotation rotation{Rotation::none};
    bool ignore_structure_block{true};
    // BlockRotationProcessor：0..1，< 1 时按概率丢弃方块（原版 fossil 用 0.9 / 0.1）
    float integrity{1.0f};
};

// Template.transformedBlockPos：先镜像再旋转，结果可能为负，调用方加原点
constexpr void transform_pos(std::int32_t& x, std::int32_t& y, std::int32_t& z,
                             Mirror mirror, Rotation rotation) noexcept {
    (void)y;  // 旋转/镜像只作用于水平面
    std::int32_t i = x;
    std::int32_t k = z;
    switch (mirror) {
        case Mirror::left_right:
            k = -k;
            break;
        case Mirror::front_back:
            i = -i;
            break;
        case Mirror::none:
            break;
    }
    switch (rotation) {
        case Rotation::counterclockwise_90:
            x = k;
            z = -i;
            break;
        case Rotation::clockwise_90:
            x = -k;
            z = i;
            break;
        case Rotation::clockwise_180:
            x = -i;
            z = -k;
            break;
        case Rotation::none:
            x = i;
            z = k;
            break;
    }
}

// Template.getZeroPositionWithTransform：把模板原点对齐到 (pos, mirror, rotation)。
// 尺寸先各减 1，再按镜像/旋转补偏移（原版逐分支照抄）。
[[nodiscard]] constexpr std::array<std::int32_t, 3> zero_position_with_transform(
    std::int32_t x, std::int32_t y, std::int32_t z, Mirror mirror, Rotation rotation,
    std::int32_t size_x, std::int32_t size_z) noexcept {
    const auto sx = size_x - 1;
    const auto sz = size_z - 1;
    const auto i = mirror == Mirror::front_back ? sx : 0;
    const auto j = mirror == Mirror::left_right ? sz : 0;
    switch (rotation) {
        case Rotation::counterclockwise_90:
            return {x + j, y, z + (sx - i)};
        case Rotation::clockwise_90:
            return {x + (sz - j), y, z + i};
        case Rotation::clockwise_180:
            return {x + (sx - i), y, z + (sz - j)};
        case Rotation::none:
        default:
            return {x + i, y, z + j};
    }
}

// Template.transformedSize：90/270 度交换 X 与 Z
constexpr void transformed_size(std::int32_t& size_x, std::int32_t& size_z,
                                Rotation rotation) noexcept {
    if (rotation == Rotation::clockwise_90 || rotation == Rotation::counterclockwise_90) {
        const auto tmp = size_x;
        size_x = size_z;
        size_z = tmp;
    }
}

// block_states 表里 structure_block 的 id（启动期常量，找不到为 -1）
inline const std::int16_t kStructureBlockId = [] {
    for (const auto& entry : block_states::kBlockNames) {
        if (entry.name == "structure_block") {
            return entry.id;
        }
    }
    return std::int16_t{-1};
}();

namespace detail {

[[nodiscard]] inline bool name_ends_with(std::int16_t id, std::string_view suffix) noexcept {
    for (const auto& entry : block_states::kBlockNames) {
        if (entry.id == id) {
            return entry.name.ends_with(suffix);
        }
    }
    return false;
}

[[nodiscard]] inline bool has_axis_meta(std::int16_t id) noexcept {
    // 原版带 EnumAxis 且进入 metadata 的方块：原木与各柱体
    switch (id) {
        case 17:   // log
        case 162:  // log2
        case 201:  // purpur_pillar
        case 216:  // bone_block
        case 155:  // quartz_block（pillar 变体）
            return true;
        default:
            return false;
    }
}

// 朝向编码（原版 EnumFacing 的 2D 顺序）：0=南方? 这里用 BlockStairs 的 metadata 反推
// meta 低两位 = 5 - facing 索引 → facing 索引 = 5 - (meta & 3)
// 索引：north=2 east=5 south=3 west=4
[[nodiscard]] inline std::int8_t facing_from_meta(std::int8_t meta) noexcept {
    return static_cast<std::int8_t>(5 - (meta & 3));
}

[[nodiscard]] inline std::int8_t meta_from_facing(std::int8_t facing_index) noexcept {
    return static_cast<std::int8_t>(5 - facing_index);
}

// 顺时针旋转一档：north(2)→east(5)→south(3)→west(4)→north
[[nodiscard]] constexpr std::int8_t rotate_facing_cw(std::int8_t f) noexcept {
    switch (f) {
        case 2: return 5;  // north -> east
        case 5: return 3;  // east -> south
        case 3: return 4;  // south -> west
        case 4: return 2;  // west -> north
        default: return f;
    }
}

[[nodiscard]] constexpr std::int8_t mirror_facing(Mirror mirror, std::int8_t f) noexcept {
    switch (mirror) {
        case Mirror::left_right:  // 沿 Z 轴镜像：南北互换
            if (f == 2) return 3;
            if (f == 3) return 2;
            return f;
        case Mirror::front_back:  // 沿 X 轴镜像：东西互换
            if (f == 5) return 4;
            if (f == 4) return 5;
            return f;
        case Mirror::none:
            return f;
    }
    return f;
}

[[nodiscard]] constexpr std::int8_t rotate_axis_bits(std::int8_t bits, Rotation rotation) noexcept {
    // bits: 0=Y, 4=X, 8=Z
    const bool is_x = (bits & 4) != 0;
    const bool is_z = (bits & 8) != 0;
    if (!is_x && !is_z) {
        return 0;  // Y 轴旋转后不变
    }
    switch (rotation) {
        case Rotation::clockwise_90:
        case Rotation::counterclockwise_90:
            return is_x ? 8 : 4;  // X <-> Z
        default:
            return bits;
    }
}

[[nodiscard]] constexpr std::int8_t mirror_axis_bits(std::int8_t bits, Mirror mirror) noexcept {
    if (mirror == Mirror::none) {
        return bits;
    }
    return bits;  // 轴与镜像：X/Z 互换由旋转处理，镜像本身不改变轴（轴是对称的）
}

}  // namespace detail

// BlockState.withMirror + withRotation 的可实现子集：
// 楼梯（朝向 + 上下半）、带 axis 的柱体；其余方块 meta 不变。
[[nodiscard]] inline std::uint16_t transform_state(std::uint16_t state, Mirror mirror,
                                                   Rotation rotation) noexcept {
    const auto id = static_cast<std::int16_t>(state >> 4);
    auto meta = static_cast<std::int8_t>(state & 0xF);

    if (detail::name_ends_with(id, "_stairs")) {
        auto facing = detail::facing_from_meta(meta);
        facing = detail::mirror_facing(mirror, facing);
        const int steps = rotation == Rotation::clockwise_90    ? 1
                          : rotation == Rotation::clockwise_180 ? 2
                          : rotation == Rotation::counterclockwise_90 ? 3
                                                                      : 0;
        for (int i = 0; i < steps; ++i) {
            facing = detail::rotate_facing_cw(facing);
        }
        meta = static_cast<std::int8_t>((meta & 4) | detail::meta_from_facing(facing));
        return static_cast<std::uint16_t>((state & 0xFFF0) | static_cast<std::uint16_t>(meta & 0xF));
    }

    if (detail::has_axis_meta(id)) {
        const auto bits = static_cast<std::int8_t>(meta & 0xC);
        const auto rotated = detail::rotate_axis_bits(bits, rotation);
        meta = static_cast<std::int8_t>((meta & 0x3) | rotated);
        return static_cast<std::uint16_t>((state & 0xFFF0) | static_cast<std::uint16_t>(meta & 0xF));
    }

    return state;
}

// Template.addBlocksToWorld 的核心：把模板方块按放置设置写进目标。
// 返回写入的方块数（忽略 structure_block 与越界）。
inline std::size_t place(const StructureTemplate& tpl, gen::BlockTarget& target,
                         std::int32_t origin_x, std::int32_t origin_y, std::int32_t origin_z,
                         const PlacementSettings& settings,
                         gen::JavaRandom* rand = nullptr) {
    std::size_t placed = 0;
    for (const auto& block : tpl.blocks) {
        auto x = block.x;
        auto y = block.y;
        auto z = block.z;
        transform_pos(x, y, z, settings.mirror, settings.rotation);

        // 原版默认 ignoreStructureBlock：模板里的 structure_block 不落地
        const auto id = static_cast<std::int16_t>(block.state >> 4);
        if (settings.ignore_structure_block && kStructureBlockId >= 0 && id == kStructureBlockId) {
            continue;
        }
        if (block.state == kStateAir) {
            continue;
        }
        // BlockRotationProcessor.processBlock：chance < 1 且 nextFloat() > chance 时跳过
        if (settings.integrity < 1.0f && rand != nullptr &&
            rand->next_float() > settings.integrity) {
            continue;
        }
        const auto state = transform_state(block.state, settings.mirror, settings.rotation);
        target.set(origin_x + x, origin_y + y, origin_z + z, state);
        ++placed;
    }
    return placed;
}

}  // namespace cyane::world::tpl
