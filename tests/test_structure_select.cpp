#include "cyane/world/gen_structure_select.hpp"

#include <cmath>
#include <set>

#include "test_framework.hpp"

namespace {

// 全命中/全落选的采样器，用来单独验证网格与环带逻辑
cyane::world::gen::select::AreaSampler constant_sampler(std::int32_t id) {
    return [id](std::int32_t, std::int32_t, std::int32_t w, std::int32_t h) {
        return std::vector<std::int32_t>(static_cast<std::size_t>(w) *
                                             static_cast<std::size_t>(h),
                                         id);
    };
}

}  // namespace

// 林地府邸：80 区块网格内恰好一个起始点
CYANE_TEST(mansion_start_one_per_80x80_cell) {
    using cyane::world::gen::select::mansion_start_chunk;
    const auto sampler = constant_sampler(29);
    const auto allowed = cyane::world::gen::select::is_roofed_forest;

    for (std::int32_t cx = -1; cx <= 1; ++cx) {
        for (std::int32_t cz = -1; cz <= 1; ++cz) {
            int starts = 0;
            for (std::int32_t dx = 0; dx < 80; ++dx) {
                for (std::int32_t dz = 0; dz < 80; ++dz) {
                    if (mansion_start_chunk(4242, cx * 80 + dx, cz * 80 + dz, sampler, allowed)) {
                        ++starts;
                    }
                }
            }
            CYANE_CHECK_EQ(starts, 1);
        }
    }
}

// 群系不满足时（例如海洋）同一个位置不再算起始点
CYANE_TEST(mansion_start_requires_roofed_forest) {
    using cyane::world::gen::select::mansion_start_chunk;
    const auto allowed = cyane::world::gen::select::is_roofed_forest;
    const auto forest = constant_sampler(29);
    const auto ocean = constant_sampler(0);

    std::pair<std::int32_t, std::int32_t> found{0, 0};
    for (std::int32_t dx = 0; dx < 80 && found.first == 0 && found.second == 0; ++dx) {
        for (std::int32_t dz = 0; dz < 80; ++dz) {
            if (mansion_start_chunk(4242, dx, dz, forest, allowed)) {
                found = {dx, dz};
                break;
            }
        }
    }
    CYANE_CHECK(found.first != 0 || found.second != 0);
    CYANE_CHECK(mansion_start_chunk(4242, found.first, found.second, forest, allowed));
    CYANE_CHECK(!mansion_start_chunk(4242, found.first, found.second, ocean, allowed));
}

// 要塞：128 个位置、可复现、落在陆地上
CYANE_TEST(stronghold_positions_are_deterministic_and_land) {
    using cyane::world::gen::select::stronghold_positions;
    // 采样器返回平原(1)：base_height > 0，属于陆地
    const auto land = constant_sampler(1);
    const auto allowed = cyane::world::gen::select::is_land_biome;

    const auto first = stronghold_positions(987654321, land, allowed);
    CYANE_CHECK_EQ(first.size(), std::size_t{128});

    const auto second = stronghold_positions(987654321, land, allowed);
    CYANE_CHECK(first == second);

    // 环带：第一圈半径 4*distance = 128 区块（findBiomePosition 最多再偏 7 区块）
    // 环带起点 4*distance = 128 区块，findBiomePosition 的 ±112 格抖动会把位置拉近一些
    double min_dist = 1e9;
    for (const auto& [cx, cz] : first) {
        const auto dist = std::sqrt(static_cast<double>(cx) * cx + static_cast<double>(cz) * cz);
        min_dist = std::min(min_dist, dist);
    }
    CYANE_CHECK(min_dist >= 60.0);

    // 换种子应当得到不同布局
    const auto other = stronghold_positions(12345, land, allowed);
    CYANE_CHECK(other != first);
}

// 海洋群系（base_height < 0）不算陆地
CYANE_TEST(land_biome_predicate) {
    using cyane::world::gen::select::is_land_biome;
    CYANE_CHECK(is_land_biome(1));    // plains 0.125
    CYANE_CHECK(is_land_biome(2));    // desert 0.125
    CYANE_CHECK(!is_land_biome(0));   // ocean -1.0
    CYANE_CHECK(!is_land_biome(7));   // river -0.5
    CYANE_CHECK(!is_land_biome(6));   // swampland -0.2
}
