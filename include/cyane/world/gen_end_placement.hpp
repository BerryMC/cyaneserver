#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include "cyane/core/error.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/gen_end_city.hpp"
#include "cyane/world/gen_end_terrain.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen::end_placement {

// ChunkPrimer.findGroundBlockIdx：该列最高的非空气方块 y（空列为 0）
[[nodiscard]] inline std::int32_t ground_height(const Chunk& chunk, std::int32_t x,
                                                std::int32_t z) {
    for (std::int32_t y = kChunkSizeY - 1; y >= 0; --y) {
        if (chunk.block_at(static_cast<std::size_t>(x), y, static_cast<std::size_t>(z)) !=
            kStateAir) {
            return y;
        }
    }
    return 0;
}

// MapGenEndCity.getYPosForStructure：按朝向选四个角，取四者最小高度
[[nodiscard]] inline std::int32_t city_y_for_chunk(EndTerrainGenerator& terrain,
                                                   std::int32_t chunk_x, std::int32_t chunk_z) {
    JavaRandom rand{static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_x) +
                                               static_cast<std::int64_t>(chunk_z) * 10387313LL)};
    const auto rotation = static_cast<tpl::Rotation>(rand.next_int(4));

    Chunk primer{ChunkPos{chunk_x, chunk_z}};
    terrain.generate(chunk_x, chunk_z, primer);

    std::int32_t i = 5;
    std::int32_t j = 5;
    switch (rotation) {
        case tpl::Rotation::clockwise_90:
            i = -5;
            break;
        case tpl::Rotation::clockwise_180:
            i = -5;
            j = -5;
            break;
        case tpl::Rotation::counterclockwise_90:
            j = -5;
            break;
        case tpl::Rotation::none:
        default:
            break;
    }
    const auto k = ground_height(primer, 7, 7);
    const auto l = ground_height(primer, 7, 7 + j);
    const auto i1 = ground_height(primer, 7 + i, 7);
    const auto j1 = ground_height(primer, 7 + i, 7 + j);
    return std::min(std::min(k, l), std::min(i1, j1));
}

// MapGenEndCity.canSpawnStructureAtCoords 的完整判定（网格 + 岛屿 + y >= 60）
[[nodiscard]] inline std::optional<std::int32_t> city_start_y(EndTerrainGenerator& terrain,
                                                              std::uint64_t seed,
                                                              std::int32_t chunk_x,
                                                              std::int32_t chunk_z) {
    if (!end_city::is_start(seed, chunk_x, chunk_z)) {
        return std::nullopt;
    }
    if (!terrain.is_island_chunk(chunk_x, chunk_z)) {
        return std::nullopt;
    }
    const auto y = city_y_for_chunk(terrain, chunk_x, chunk_z);
    if (y < 60) {
        return std::nullopt;
    }
    return y;
}

}  // namespace cyane::world::gen::end_placement
