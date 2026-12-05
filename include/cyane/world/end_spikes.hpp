#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen {

// WorldGenSpikes.EndSpike：末地黑曜石柱（龙战的水晶基座）
struct EndSpike {
    std::int32_t center_x{0};
    std::int32_t center_z{0};
    std::int32_t radius{2};
    std::int32_t height{76};
    bool guarded{false};

    // WorldGenSpikes.EndSpike.doesStartInChunk：柱子在哪个区块开始生成
    [[nodiscard]] constexpr bool starts_in_chunk(std::int32_t chunk_x,
                                                std::int32_t chunk_z) const noexcept {
        // (centerX - radius) & -16：按 16 向下取整到区块起点
        const std::int32_t i = (center_x - radius) & ~15;
        const std::int32_t j = (center_z - radius) & ~15;
        return chunk_x == i && chunk_z == j;
    }

    // 水晶实体的落点（generate 里 setLocationAndAngles 的参数）
    [[nodiscard]] constexpr double crystal_x() const noexcept {
        return static_cast<double>(center_x) + 0.5;
    }
    [[nodiscard]] constexpr double crystal_y() const noexcept {
        return static_cast<double>(height + 1);
    }
    [[nodiscard]] constexpr double crystal_z() const noexcept {
        return static_cast<double>(center_z) + 0.5;
    }
};

// BiomeEndDecorator.getSpikesForWorld：10 根柱子绕原点一圈，
// 半径 2+l/3、高度 76+l*3，l 是 [0,10) 的种子洗牌
[[nodiscard]] inline std::array<EndSpike, 10> end_spikes_for_world(std::int64_t seed) {
    constexpr double kPi = 3.14159265358979323846;
    gen::JavaRandom seed_rand{static_cast<std::uint64_t>(seed)};
    const auto shuffle_seed = static_cast<std::int64_t>(seed_rand.next_long()) & 65535LL;

    // Collections.shuffle(list, new Random(i))：i 从 size 递减到 2，swap(i-1, nextInt(i))
    std::vector<int> list(10);
    std::iota(list.begin(), list.end(), 0);
    gen::JavaRandom shuffle_rand{static_cast<std::uint64_t>(shuffle_seed)};
    for (int i = 10; i > 1; --i) {
        const int j = shuffle_rand.next_int(i);
        std::swap(list[static_cast<std::size_t>(i - 1)], list[static_cast<std::size_t>(j)]);
    }

    std::array<EndSpike, 10> spikes{};
    for (int i = 0; i < 10; ++i) {
        const double angle = 2.0 * (-kPi + (kPi / 10.0) * static_cast<double>(i));
        const auto cx = static_cast<std::int32_t>(42.0 * std::cos(angle));
        const auto cz = static_cast<std::int32_t>(42.0 * std::sin(angle));
        const int l = list[static_cast<std::size_t>(i)];
        spikes[static_cast<std::size_t>(i)] = EndSpike{
            cx, cz, 2 + l / 3, 76 + l * 3, l == 1 || l == 2};
    }
    return spikes;
}

// WorldGenSpikes.generate：黑曜石柱 + 铁栏杆笼（guarded）+ 柱顶基岩
// position = (centerX, 45, centerZ)；y 实际遍历 0..height+10，position.y 不参与
inline void generate_end_spike(BlockTarget& target, const EndSpike& spike) {
    const std::int32_t r = spike.radius;
    const std::int32_t top = spike.height + 10;
    for (std::int32_t y = 0; y <= top; ++y) {
        for (std::int32_t x = spike.center_x - r; x <= spike.center_x + r; ++x) {
            for (std::int32_t z = spike.center_z - r; z <= spike.center_z + r; ++z) {
                const double dx = static_cast<double>(x - spike.center_x);
                const double dz = static_cast<double>(z - spike.center_z);
                // distanceSq(x, y, z, px, y, pz)：y 相同，纯粹的水平距离
                if (dx * dx + dz * dz <= static_cast<double>(r * r + 1) && y < spike.height) {
                    target.set(x, y, z, kStateObsidian);
                } else if (y > 65) {
                    target.set(x, y, z, kStateAir);
                }
            }
        }
    }

    if (spike.guarded) {
        // 铁栏杆笼：四边两层 + 顶盖
        for (std::int32_t j = -2; j <= 2; ++j) {
            for (std::int32_t k = -2; k <= 2; ++k) {
                const bool edge = j == -2 || j == 2 || k == -2 || k == 2;
                if (edge) {
                    target.set(spike.center_x + j, spike.height, spike.center_z + k, kStateIronBars);
                    target.set(spike.center_x + j, spike.height + 1, spike.center_z + k,
                               kStateIronBars);
                    target.set(spike.center_x + j, spike.height + 2, spike.center_z + k,
                               kStateIronBars);
                }
                target.set(spike.center_x + j, spike.height + 3, spike.center_z + k,
                           kStateIronBars);
            }
        }
    }

    // 柱顶基岩（水晶脚下的方块）
    target.set(spike.center_x, spike.height, spike.center_z, kStateBedrock);
}

// WorldGenEndGateway.generate：3×5×3 的折跃门
// 中心是 end_gateway，y 同层清空，上下两格与四壁是基岩
inline void generate_end_gateway(BlockTarget& target, std::int32_t px, std::int32_t py,
                                 std::int32_t pz) {
    for (std::int32_t y = py - 2; y <= py + 2; ++y) {
        for (std::int32_t x = px - 1; x <= px + 1; ++x) {
            for (std::int32_t z = pz - 1; z <= pz + 1; ++z) {
                const bool flag = x == px;
                const bool flag1 = y == py;
                const bool flag2 = z == pz;
                const bool flag3 = std::abs(y - py) == 2;
                if (flag && flag1 && flag2) {
                    target.set(x, y, z, kStateEndGateway);
                } else if (flag1) {
                    target.set(x, y, z, kStateAir);
                } else if (flag3 && flag && flag2) {
                    target.set(x, y, z, kStateBedrock);
                } else if ((flag || flag2) && !flag3) {
                    target.set(x, y, z, kStateBedrock);
                } else {
                    target.set(x, y, z, kStateAir);
                }
            }
        }
    }
}

// DragonFightManager.spawnNewGateway：取列表末尾的网关序号，
// 按 96 格半径、2π/20 的步进算出位置
[[nodiscard]] constexpr std::pair<std::int32_t, std::int32_t> end_gateway_position(
    int index) noexcept {
    constexpr double kPi = 3.14159265358979323846;
    const double angle = 2.0 * (-kPi + 0.15707963267948966 * static_cast<double>(index));
    return {static_cast<std::int32_t>(96.0 * std::cos(angle)),
            static_cast<std::int32_t>(96.0 * std::sin(angle))};
}

}  // namespace cyane::world::gen
