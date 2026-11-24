#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "cyane/world/gen_fossil.hpp"   // TemplateStore
#include "cyane/world/structure_seed.hpp"
#include "cyane/world/template_place.hpp"

namespace cyane::world::gen {

// MapGenScatteredFeature 的参数（1.12.2）
inline constexpr std::int32_t kScatteredSpacing = 32;
inline constexpr std::int32_t kScatteredSalt = 14357617;

// 该区块是否为散落结构的起始区块（每 32×32 一格，偏移由种子决定）
[[nodiscard]] inline bool scattered_start(std::uint64_t world_seed, std::int32_t chunk_x,
                                          std::int32_t chunk_z) noexcept {
    return structure::is_scattered_start(static_cast<std::int64_t>(world_seed), chunk_x,
                                         chunk_z, kScatteredSpacing, kScatteredSalt);
}

// Template.calculateConnectedPos：两个模板坐标在同一放置设置下的相对位移
[[nodiscard]] inline std::array<std::int32_t, 3> connected_pos(
    const tpl::PlacementSettings& a, std::array<std::int32_t, 3> pa,
    const tpl::PlacementSettings& b, std::array<std::int32_t, 3> pb) noexcept {
    std::int32_t ax = pa[0], ay = pa[1], az = pa[2];
    std::int32_t bx = pb[0], by = pb[1], bz = pb[2];
    tpl::transform_pos(ax, ay, az, a.mirror, a.rotation);
    tpl::transform_pos(bx, by, bz, b.mirror, b.rotation);
    return {ax - bx, ay - by, az - bz};
}

// ComponentScatteredFeaturePieces.Igloo.addComponentParts
// origin 为包围盒最小角（原版 blockpos = (minX, minY, minZ)）。
inline bool generate_igloo(TemplateStore& store, BlockTarget& target, JavaRandom& rand,
                           std::int32_t origin_x, std::int32_t origin_y,
                           std::int32_t origin_z) {
    const auto* top = store.get("igloo/igloo_top");
    if (top == nullptr) {
        return false;
    }
    constexpr std::array<tpl::Rotation, 4> kRotations{
        tpl::Rotation::none, tpl::Rotation::clockwise_90, tpl::Rotation::clockwise_180,
        tpl::Rotation::counterclockwise_90};
    tpl::PlacementSettings settings{
        .mirror = tpl::Mirror::none,
        .rotation = kRotations[static_cast<std::size_t>(rand.next_int(4))]};
    (void)tpl::place(*top, target, origin_x, origin_y, origin_z, settings, &rand);

    // 50% 概率带地下室：i 段 middle 纵向串联，最后接 bottom
    if (rand.next_double() < 0.5) {
        const auto* middle = store.get("igloo/igloo_middle");
        const auto* bottom = store.get("igloo/igloo_bottom");
        if (middle == nullptr || bottom == nullptr) {
            return true;
        }
        const auto depth = rand.next_int(8) + 4;
        for (std::int32_t j = 0; j < depth; ++j) {
            const auto offset = connected_pos(settings, {3, -1 - j * 3, 5}, settings, {1, 2, 1});
            (void)tpl::place(*middle, target, origin_x + offset[0], origin_y + offset[1],
                             origin_z + offset[2], settings, &rand);
        }
        const auto bottom_offset =
            connected_pos(settings, {3, -1 - depth * 3, 5}, settings, {3, 5, 7});
        (void)tpl::place(*bottom, target, origin_x + bottom_offset[0],
                         origin_y + bottom_offset[1], origin_z + bottom_offset[2], settings,
                         &rand);
    }
    return true;
}

}  // namespace cyane::world::gen
