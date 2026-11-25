#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "cyane/world/biome.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen::select {

// 区域群系采样器：一次返回 (x..x+w-1, z..z+h-1) 的群系 id
using AreaSampler = std::function<std::vector<std::int32_t>(std::int32_t, std::int32_t,
                                                            std::int32_t, std::int32_t)>;

// World.setRandomSeed(x, y, z) 的二维形式
[[nodiscard]] constexpr std::uint64_t set_random_seed(std::int32_t x, std::int32_t z,
                                                      std::uint64_t world_seed,
                                                      std::int64_t salt) noexcept {
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(x) * 341873128712LL +
                                      static_cast<std::int64_t>(z) * 132897987541LL +
                                      static_cast<std::int64_t>(world_seed) + salt);
}

namespace detail {
inline void fill_area(const AreaSampler& sampler, std::int32_t x, std::int32_t z, std::int32_t w,
                      std::int32_t h, std::vector<std::int32_t>& out) {
    out = sampler(x, z, w, h);
}
}  // namespace detail

// BiomeProvider.areBiomesViable：以 4 格步长扫过 (x±radius, z±radius)，要求全部命中
template <class Pred>
[[nodiscard]] inline bool are_biomes_viable(std::int32_t x, std::int32_t z, std::int32_t radius,
                                            const AreaSampler& sampler, Pred&& allowed) {
    const std::int32_t span = radius * 2 + 4;
    std::vector<std::int32_t> ids;
    detail::fill_area(sampler, x - radius, z - radius, span, span, ids);
    const auto at = [&](std::int32_t wx, std::int32_t wz) {
        const auto ix = static_cast<std::size_t>(wx - (x - radius));
        const auto iz = static_cast<std::size_t>(wz - (z - radius));
        return ids[iz * static_cast<std::size_t>(span) + ix];
    };
    for (std::int32_t i = x - radius; i <= x + radius; i += 4) {
        for (std::int32_t j = z - radius; j <= z + radius; j += 4) {
            if (!allowed(at(i, j))) {
                return false;
            }
        }
    }
    return true;
}

// BiomeProvider.findBiomePosition：区域内 4 格步长扫描，收集命中点后随机取一个
template <class Pred>
[[nodiscard]] inline bool find_biome_position(std::int32_t x, std::int32_t z, std::int32_t range,
                                              JavaRandom& rand, const AreaSampler& sampler,
                                              Pred&& allowed,
                                              std::pair<std::int32_t, std::int32_t>& out) {
    const std::int32_t span = range * 2 + 4;
    std::vector<std::int32_t> ids;
    detail::fill_area(sampler, x - range, z - range, span, span, ids);
    std::vector<std::pair<std::int32_t, std::int32_t>> hits;
    for (std::int32_t i = x - range; i <= x + range; i += 4) {
        for (std::int32_t j = z - range; j <= z + range; j += 4) {
            const auto ix = static_cast<std::size_t>(i - (x - range));
            const auto iz = static_cast<std::size_t>(j - (z - range));
            if (allowed(ids[iz * static_cast<std::size_t>(span) + ix])) {
                hits.emplace_back(i, j);
            }
        }
    }
    if (hits.empty()) {
        return false;
    }
    out = hits[static_cast<std::size_t>(rand.next_int(static_cast<std::int32_t>(hits.size())))];
    return true;
}

// MapGenWoodlandMansion.canSpawnStructureAtCoords
template <class Pred>
[[nodiscard]] inline bool mansion_start_chunk(std::uint64_t seed, std::int32_t chunk_x,
                                              std::int32_t chunk_z, const AreaSampler& sampler,
                                              Pred&& allowed) {
    auto i = chunk_x;
    auto j = chunk_z;
    if (chunk_x < 0) {
        i = chunk_x - 79;
    }
    if (chunk_z < 0) {
        j = chunk_z - 79;
    }
    auto k = i / 80;
    auto l = j / 80;
    JavaRandom rand{set_random_seed(k, l, seed, 10387319LL)};
    k *= 80;
    l *= 80;
    k += (rand.next_int(60) + rand.next_int(60)) / 2;
    l += (rand.next_int(60) + rand.next_int(60)) / 2;
    if (chunk_x != k || chunk_z != l) {
        return false;
    }
    return are_biomes_viable(chunk_x * 16 + 8, chunk_z * 16 + 8, 32, sampler, allowed);
}

// MapGenStronghold.generatePositions：distance=32、spread=3，共 128 个环带位置
template <class Pred>
[[nodiscard]] inline std::vector<std::pair<std::int32_t, std::int32_t>> stronghold_positions(
    std::uint64_t seed, const AreaSampler& sampler, Pred&& allowed) {
    constexpr std::int32_t kCount = 128;
    constexpr double kDistance = 32.0;
    constexpr double kPi = 3.14159265358979323846;

    JavaRandom random{seed};
    double angle = random.next_double() * kPi * 2.0;
    std::int32_t ring = 0;
    std::int32_t step = 0;
    std::int32_t spread = 3;

    std::vector<std::pair<std::int32_t, std::int32_t>> out;
    out.reserve(kCount);

    for (std::int32_t i = 0; i < kCount; ++i) {
        const double radius = 4.0 * kDistance + kDistance * ring * 6.0 +
                              (random.next_double() - 0.5) * kDistance * 2.5;
        auto cx = static_cast<std::int32_t>(std::lround(std::cos(angle) * radius));
        auto cz = static_cast<std::int32_t>(std::lround(std::sin(angle) * radius));

        std::pair<std::int32_t, std::int32_t> found{};
        if (find_biome_position((cx << 4) + 8, (cz << 4) + 8, 112, random, sampler, allowed,
                                found)) {
            cx = found.first >> 4;
            cz = found.second >> 4;
        }
        out.emplace_back(cx, cz);

        angle += (kPi * 2.0) / static_cast<double>(spread);
        ++step;
        if (step == spread) {
            ++ring;
            step = 0;
            spread += 2 * spread / (ring + 1);
            spread = std::min(spread, kCount - i);
            angle += random.next_double() * kPi * 2.0;
        }
    }
    return out;
}

// 原版 MapGenStronghold 的 allowedBiomes：BaseHeight > 0 的陆地群系
[[nodiscard]] inline bool is_land_biome(std::int32_t id) noexcept {
    return biome::by_id(id).base_height > 0.0F;
}

// 原版 WoodlandMansion 的 ALLOWED_BIOMES：仅黑森林
[[nodiscard]] inline bool is_roofed_forest(std::int32_t id) noexcept {
    return id == 29;
}

}  // namespace cyane::world::gen::select
