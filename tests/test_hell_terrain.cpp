#include "cyane/core/error.hpp"
#include "cyane/world/dim_generators.hpp"
#include "test_framework.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

#include "cyane/world/gen_hell_terrain.hpp"

using cyane::world::Chunk;
using cyane::world::kStateAir;
using cyane::world::kStateBedrock;
using cyane::world::kStateGravel;
using cyane::world::kStateLava;
using cyane::world::kStateNetherrack;
using cyane::world::gen::HellTerrainGenerator;

namespace {

constexpr std::uint16_t kSoulSand = static_cast<std::uint16_t>(88 << 4);

struct Stats {
    int air{0};
    int bedrock{0};
    int netherrack{0};
    int lava{0};
    int soul_sand{0};
    int gravel{0};
    int other{0};
    int lava_top{-1};
};

[[nodiscard]] Stats scan_chunk(const Chunk& chunk) {
    Stats stats;
    for (int y = 0; y < 128; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            for (std::size_t z = 0; z < 16; ++z) {
                switch (chunk.block_at(x, y, z)) {
                    case kStateAir:
                        ++stats.air;
                        break;
                    case kStateBedrock:
                        ++stats.bedrock;
                        break;
                    case kStateNetherrack:
                        ++stats.netherrack;
                        break;
                    case kStateLava:
                        ++stats.lava;
                        if (y > stats.lava_top) {
                            stats.lava_top = y;
                        }
                        break;
                    case kSoulSand:
                        ++stats.soul_sand;
                        break;
                    case kStateGravel:
                        ++stats.gravel;
                        break;
                    default:
                        ++stats.other;
                        break;
                }
            }
        }
    }
    return stats;
}

// 每列自上而下第一个空气方块的 y（没有空气则为 -1）
[[nodiscard]] std::pair<int, int> topmost_air_range(const Chunk& chunk) {
    int lowest = 128;
    int highest = -1;
    for (std::size_t x = 0; x < 16; ++x) {
        for (std::size_t z = 0; z < 16; ++z) {
            for (int y = 127; y >= 0; --y) {
                if (chunk.block_at(x, y, z) == kStateAir) {
                    if (y < lowest) {
                        lowest = y;
                    }
                    if (y > highest) {
                        highest = y;
                    }
                    break;
                }
            }
        }
    }
    return {lowest, highest};
}

[[nodiscard]] bool chunk_equal(const Chunk& a, const Chunk& b) {
    for (int y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            for (std::size_t z = 0; z < 16; ++z) {
                if (a.block_at(x, y, z) != b.block_at(x, y, z)) {
                    return false;
                }
            }
        }
    }
    return true;
}

}  // namespace

// 基岩层：y=0 恒为基岩，顶部 y=127 恒为基岩，且基岩只可能出现在 0..4 与 123..127
CYANE_TEST(hell_bedrock_floor_and_ceiling) {
    HellTerrainGenerator generator(12345);
    Chunk chunk;
    generator.generate(0, 0, chunk);

    for (std::size_t x = 0; x < 16; ++x) {
        for (std::size_t z = 0; z < 16; ++z) {
            CYANE_CHECK_EQ(chunk.block_at(x, 0, z), kStateBedrock);
            CYANE_CHECK_EQ(chunk.block_at(x, 127, z), kStateBedrock);
            CYANE_CHECK_EQ(chunk.block_at(x, 5, z), kStateNetherrack);
            CYANE_CHECK_EQ(chunk.block_at(x, 122, z), kStateNetherrack);
        }
    }

    for (int y = 5; y <= 122; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            for (std::size_t z = 0; z < 16; ++z) {
                CYANE_CHECK(chunk.block_at(x, y, z) != kStateBedrock);
            }
        }
    }

    const Stats stats = scan_chunk(chunk);
    CYANE_CHECK_EQ(stats.bedrock, 1548);
    CYANE_CHECK_EQ(stats.other, 0);
}

// 地形剖面：下界岩厚度、顶部空腔高度、方块统计
CYANE_TEST(hell_terrain_profile) {
    HellTerrainGenerator generator(12345);
    Chunk chunk;
    generator.generate(0, 0, chunk);

    const auto [lowest_air, highest_air] = topmost_air_range(chunk);
    CYANE_CHECK(lowest_air >= 100);
    CYANE_CHECK(highest_air <= 115);
    CYANE_CHECK(lowest_air <= highest_air);

    const Stats stats = scan_chunk(chunk);
    CYANE_CHECK_EQ(stats.air, 8233);
    CYANE_CHECK_EQ(stats.netherrack, 22987);
    CYANE_CHECK_EQ(stats.lava, 0);
    CYANE_CHECK_EQ(stats.soul_sand, 0);
    CYANE_CHECK_EQ(stats.gravel, 0);
    CYANE_CHECK_EQ(stats.air + stats.netherrack + stats.bedrock, 16 * 16 * 128);
}

// 具体坐标的方块类型（chunk 0,0 / seed 12345）
CYANE_TEST(hell_specific_blocks) {
    HellTerrainGenerator generator(12345);
    Chunk chunk;
    generator.generate(0, 0, chunk);

    // 列 (0,0)：127..124 基岩 / 123..107 下界岩 / 106..77 空气 / 76..3 下界岩 / 2..0 基岩
    CYANE_CHECK_EQ(chunk.block_at(0, 127, 0), kStateBedrock);
    CYANE_CHECK_EQ(chunk.block_at(0, 124, 0), kStateBedrock);
    CYANE_CHECK_EQ(chunk.block_at(0, 123, 0), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(0, 107, 0), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(0, 106, 0), kStateAir);
    CYANE_CHECK_EQ(chunk.block_at(0, 90, 0), kStateAir);
    CYANE_CHECK_EQ(chunk.block_at(0, 77, 0), kStateAir);
    CYANE_CHECK_EQ(chunk.block_at(0, 76, 0), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(0, 3, 0), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(0, 2, 0), kStateBedrock);

    // 列 (8,8)：108 为空气，109 为下界岩
    CYANE_CHECK_EQ(chunk.block_at(8, 108, 8), kStateAir);
    CYANE_CHECK_EQ(chunk.block_at(8, 109, 8), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(8, 126, 8), kStateBedrock);

    // 世界高度 128：128..255 全部为空气
    for (int y = 128; y < 256; ++y) {
        for (std::size_t x = 0; x < 16; x += 5) {
            for (std::size_t z = 0; z < 16; z += 5) {
                CYANE_CHECK_EQ(chunk.block_at(x, y, z), kStateAir);
            }
        }
    }
}

// 岩浆海：只在 y<32 生成（ChunkGeneratorHell: l1*8 + i2 < seaLevel/2 + 1）
CYANE_TEST(hell_lava_sea) {
    HellTerrainGenerator generator(12345);
    Chunk chunk;
    generator.generate(0, 100, chunk);

    const Stats stats = scan_chunk(chunk);
    CYANE_CHECK_EQ(stats.lava, 2194);
    CYANE_CHECK_EQ(stats.lava_top, 31);

    for (int y = 32; y < 128; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            for (std::size_t z = 0; z < 16; ++z) {
                CYANE_CHECK(chunk.block_at(x, y, z) != kStateLava);
            }
        }
    }

    CYANE_CHECK_EQ(chunk.block_at(0, 31, 0), kStateLava);
    CYANE_CHECK_EQ(chunk.block_at(0, 30, 0), kStateLava);
    CYANE_CHECK_EQ(chunk.block_at(0, 26, 0), kStateLava);
    CYANE_CHECK_EQ(chunk.block_at(0, 25, 0), kStateNetherrack);
}

// 同 seed 两次生成完全一致；同一实例重复生成同一区块也一致（rand 每区块重新种）
CYANE_TEST(hell_deterministic_same_seed) {
    HellTerrainGenerator first(12345);
    HellTerrainGenerator second(12345);

    Chunk a;
    Chunk b;
    first.generate(-3, 7, a);
    second.generate(-3, 7, b);
    CYANE_CHECK(chunk_equal(a, b));

    Chunk c;
    Chunk d;
    first.generate(0, 0, c);
    first.generate(5, -2, d);
    first.generate(0, 0, d);
    CYANE_CHECK(chunk_equal(c, d));

    Chunk e;
    second.generate(0, 0, e);
    CYANE_CHECK(chunk_equal(c, e));
}

// 换 seed 结果不同
CYANE_TEST(hell_seed_changes_terrain) {
    HellTerrainGenerator generator_a(12345);
    HellTerrainGenerator generator_b(999);

    Chunk a;
    Chunk b;
    generator_a.generate(0, 0, a);
    generator_b.generate(0, 0, b);

    int differences = 0;
    for (int y = 0; y < 128; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            for (std::size_t z = 0; z < 16; ++z) {
                if (a.block_at(x, y, z) != b.block_at(x, y, z)) {
                    ++differences;
                }
            }
        }
    }
    CYANE_CHECK(differences > 4096);

    const Stats stats_b = scan_chunk(b);
    CYANE_CHECK_EQ(stats_b.other, 0);
    CYANE_CHECK(stats_b.lava > 0);
}

// 表层方块与“未知方块”检查：只允许 air / bedrock / netherrack / lava / soul sand / gravel
CYANE_TEST(hell_surface_blocks_and_state_set) {
    HellTerrainGenerator generator(12345);

    for (const auto& [chunk_x, chunk_z] : {std::pair{0, 0}, std::pair{0, 100}, std::pair{-20, -16},
                                           std::pair{37, -813}}) {
        Chunk chunk;
        generator.generate(chunk_x, chunk_z, chunk);
        const Stats stats = scan_chunk(chunk);
        CYANE_CHECK_EQ(stats.other, 0);
        CYANE_CHECK_EQ(stats.air + stats.bedrock + stats.netherrack + stats.lava + stats.soul_sand +
                           stats.gravel,
                       16 * 16 * 128);
    }

    // 阴魂沙/砂砾来自 slowsandGravelNoiseGen 的两个噪声场；
    // 该区块在 y=61 的表层为阴魂沙（flag 为真），y=58 之后回到下界岩。
    Chunk chunk;
    generator.generate(-20, -16, chunk);
    const Stats stats = scan_chunk(chunk);
    CYANE_CHECK(stats.soul_sand > 0);
    CYANE_CHECK_EQ(chunk.block_at(0, 61, 8), kSoulSand);
    CYANE_CHECK_EQ(chunk.block_at(0, 60, 8), kSoulSand);
    CYANE_CHECK_EQ(chunk.block_at(0, 57, 8), kStateNetherrack);
    CYANE_CHECK_EQ(chunk.block_at(0, 31, 8), kStateLava);
    // 原版 iblockstate/iblockstate1 在整列内不重置：下方新的下界岩顶面沿用上一次的阴魂沙
    CYANE_CHECK_EQ(chunk.block_at(0, 23, 8), kSoulSand);
}

// 下界要塞已接入：每个 16×16 区块单元只在其中一个特定区块生成
CYANE_TEST(nether_fortress_appears_in_hell_chunks) {
    constexpr std::uint64_t kSeed = 4242;
    // 先按 can_spawn_at_coords 定位（便宜），找到后再生成那一个区块
    std::optional<std::pair<int, int>> spot;
    for (int cell_x = 0; cell_x < 8 && !spot; ++cell_x) {
        for (int cell_z = 0; cell_z < 8 && !spot; ++cell_z) {
            for (int dx = 0; dx < 16 && !spot; ++dx) {
                for (int dz = 0; dz < 16; ++dz) {
                    const int cx = cell_x * 16 + dx;
                    const int cz = cell_z * 16 + dz;
                    cyane::world::gen::JavaRandom r{0};
                    if (cyane::world::gen::can_spawn_at_coords(r, kSeed, cx, cz)) {
                        spot = std::pair<int, int>{cx, cz};
                        break;
                    }
                }
            }
        }
    }
    CYANE_CHECK(spot.has_value());
    if (!spot) {
        return;
    }

    cyane::world::gen::ChunkGeneratorHell gen{static_cast<std::int64_t>(kSeed)};
    cyane::world::Chunk chunk{cyane::world::ChunkPos{spot->first, spot->second}};
    gen.generate(spot->first, spot->second, chunk);

    bool found = false;
    for (std::size_t x = 0; x < 16 && !found; ++x) {
        for (std::size_t z = 0; z < 16 && !found; ++z) {
            for (int y = 0; y < 128; ++y) {
                if ((chunk.block_at(x, y, z) >> 4) == 112) {  // nether_brick
                    found = true;
                    break;
                }
            }
        }
    }
    CYANE_CHECK(found);
}
