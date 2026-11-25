// EndTerrainGenerator（1.12.2 原版 ChunkGeneratorEnd 地形部分）的回归测试。
// 期望值取自 java.util.Random + 原版 NoiseGeneratorImproved / NoiseGeneratorOctaves /
// NoiseGeneratorSimplex 的参考实现（同一 seed 下逐方块哈希一致），断言的是"原版数值"，
// 不是"当前实现恰好算出来的数"。

#include "cyane/world/gen_end_placement.hpp"
#include "cyane/world/dim_generators.hpp"
#include "test_framework.hpp"

#include <cstdint>
#include <utility>

#include "cyane/core/error.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/gen_end_terrain.hpp"

namespace {

using cyane::world::Chunk;
using cyane::world::gen::EndTerrainGenerator;

[[nodiscard]] std::uint16_t at(const Chunk& chunk, int x, int y, int z) {
    return chunk.block_at(static_cast<std::size_t>(x), y, static_cast<std::size_t>(z));
}

// 整块区块里指定状态的方块数量
[[nodiscard]] int count_of(const Chunk& chunk, std::uint16_t state) {
    int count = 0;
    for (int y = 0; y < 256; ++y) {
        for (int z = 0; z < 16; ++z) {
            for (int x = 0; x < 16; ++x) {
                if (at(chunk, x, y, z) == state) {
                    ++count;
                }
            }
        }
    }
    return count;
}

// 单个 y 切片上的非空气方块数量（16x16 = 256 列）
[[nodiscard]] int layer_count(const Chunk& chunk, int y) {
    int count = 0;
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            if (at(chunk, x, y, z) != cyane::world::kStateAir) {
                ++count;
            }
        }
    }
    return count;
}

// 该列最高非空气方块的 y；整列空则 -1
[[nodiscard]] int top_y(const Chunk& chunk, int x, int z) {
    for (int y = 255; y >= 0; --y) {
        if (at(chunk, x, y, z) != cyane::world::kStateAir) {
            return y;
        }
    }
    return -1;
}

[[nodiscard]] int lowest_y(const Chunk& chunk) {
    for (int y = 0; y < 256; ++y) {
        for (int z = 0; z < 16; ++z) {
            for (int x = 0; x < 16; ++x) {
                if (at(chunk, x, y, z) != cyane::world::kStateAir) {
                    return y;
                }
            }
        }
    }
    return -1;
}

[[nodiscard]] bool same_blocks(const Chunk& lhs, const Chunk& rhs) {
    for (int y = 0; y < 256; ++y) {
        for (int z = 0; z < 16; ++z) {
            for (int x = 0; x < 16; ++x) {
                if (at(lhs, x, y, z) != at(rhs, x, y, z)) {
                    return false;
                }
            }
        }
    }
    return true;
}

}  // namespace

// 原版末地没有基岩层（也没有 y=0 基岩壳），且只用 end_stone 一种方块，最高到 y=127
CYANE_TEST(end_has_no_bedrock_layer) {
    constexpr std::pair<int, int> kChunks[] = {{0, 0}, {3, -7}, {100, 100}, {200, 200}};

    for (const auto& [cx, cz] : kChunks) {
        Chunk chunk{};
        EndTerrainGenerator generator{0};
        generator.generate(cx, cz, chunk);

        CYANE_CHECK_EQ(count_of(chunk, cyane::world::kStateBedrock), 0);
        // 除了空气只有 end_stone
        CYANE_CHECK_EQ(count_of(chunk, cyane::world::kStateEndStone) + count_of(chunk, cyane::world::kStateAir),
                       256 * 256);
        for (int y = 128; y < 256; ++y) {
            CYANE_CHECK_EQ(layer_count(chunk, y), 0);
        }
    }
}

// 中心岛（chunk 0,0）：未受扰动的地形高度场，逐层方块数与顶面高度
CYANE_TEST(end_center_island_height_range) {
    Chunk chunk{};
    EndTerrainGenerator generator{0};
    generator.generate(0, 0, chunk);

    // 中心岛共 13549 个 end_stone（原版 Java 同 seed 结果）
    CYANE_CHECK_EQ(count_of(chunk, cyane::world::kStateEndStone), 13549);

    // 所有列的顶面都落在 62..64，底面统一在 y=11
    int top_min = 999;
    int top_max = -1;
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            const int top = top_y(chunk, x, z);
            CYANE_CHECK(top >= 0);
            if (top < top_min) {
                top_min = top;
            }
            if (top > top_max) {
                top_max = top;
            }
        }
    }
    CYANE_CHECK_EQ(top_min, 62);
    CYANE_CHECK_EQ(top_max, 64);
    CYANE_CHECK_EQ(lowest_y(chunk), 11);

    // 逐层固体量：y=10 全空，y=11 起 16x16 全实心，y=63 只余 218 列，y=64 只余 19 列，y=65 全空
    CYANE_CHECK_EQ(layer_count(chunk, 10), 0);
    CYANE_CHECK_EQ(layer_count(chunk, 11), 256);
    CYANE_CHECK_EQ(layer_count(chunk, 62), 256);
    CYANE_CHECK_EQ(layer_count(chunk, 63), 218);
    CYANE_CHECK_EQ(layer_count(chunk, 64), 19);
    CYANE_CHECK_EQ(layer_count(chunk, 65), 0);
}

// 若干具体坐标的方块类型（chunk 0,0 / seed 0）
CYANE_TEST(end_center_island_specific_blocks) {
    using cyane::world::kStateAir;
    using cyane::world::kStateEndStone;

    Chunk chunk{};
    EndTerrainGenerator generator{0};
    generator.generate(0, 0, chunk);

    CYANE_CHECK_EQ(at(chunk, 0, 0, 0), kStateAir);         // 岛底之下是空的
    CYANE_CHECK_EQ(at(chunk, 0, 11, 0), kStateEndStone);   // 底面
    CYANE_CHECK_EQ(at(chunk, 0, 62, 0), kStateEndStone);   // 该列顶面
    CYANE_CHECK_EQ(at(chunk, 0, 63, 0), kStateAir);        // 顶面之上
    CYANE_CHECK_EQ(at(chunk, 8, 63, 8), kStateEndStone);
    CYANE_CHECK_EQ(at(chunk, 8, 64, 8), kStateAir);
    CYANE_CHECK_EQ(at(chunk, 15, 64, 15), kStateEndStone); // 该列是全块最高点
    CYANE_CHECK_EQ(at(chunk, 15, 65, 15), kStateAir);
    CYANE_CHECK_EQ(at(chunk, 8, 128, 8), kStateAir);
    CYANE_CHECK_EQ(at(chunk, 8, 255, 8), kStateAir);
}

// 外围小岛（chunk 3,-7 / seed 0）：更矮的浮空岛，高度范围与中心岛明显不同
CYANE_TEST(end_small_island_chunk) {
    Chunk chunk{};
    EndTerrainGenerator generator{0};
    generator.generate(3, -7, chunk);

    CYANE_CHECK_EQ(count_of(chunk, cyane::world::kStateEndStone), 6676);
    CYANE_CHECK_EQ(lowest_y(chunk), 22);

    int top_min = 999;
    int top_max = -1;
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            const int top = top_y(chunk, x, z);
            CYANE_CHECK(top >= 0);
            if (top < top_min) {
                top_min = top;
            }
            if (top > top_max) {
                top_max = top;
            }
        }
    }
    CYANE_CHECK_EQ(top_min, 44);
    CYANE_CHECK_EQ(top_max, 57);

    // 该列起点更低（y=26），但仍在 end_stone 层内
    CYANE_CHECK_EQ(at(chunk, 8, 26, 8), cyane::world::kStateEndStone);
    CYANE_CHECK_EQ(at(chunk, 8, 54, 8), cyane::world::kStateEndStone);
    CYANE_CHECK_EQ(at(chunk, 8, 55, 8), cyane::world::kStateAir);
}

// 远离中心、且没有任何浮空岛命中的区块是完全空的
CYANE_TEST(end_void_chunk) {
    Chunk chunk{};
    EndTerrainGenerator generator{0};
    generator.generate(100, 100, chunk);

    CYANE_CHECK_EQ(count_of(chunk, cyane::world::kStateEndStone), 0);
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            CYANE_CHECK_EQ(top_y(chunk, x, z), -1);
        }
    }
}

// 同 seed 两次生成逐方块一致，且与生成顺序无关（缓冲区不跨区块泄漏状态）
CYANE_TEST(end_same_seed_is_deterministic) {
    Chunk first{};
    EndTerrainGenerator generator_a{42};
    generator_a.generate(-1, 2, first);

    Chunk second{};
    EndTerrainGenerator generator_b{42};
    generator_b.generate(-1, 2, second);

    CYANE_CHECK(same_blocks(first, second));
    CYANE_CHECK_EQ(count_of(first, cyane::world::kStateEndStone), count_of(second, cyane::world::kStateEndStone));

    // 同一个生成器先算别的区块，再算目标区块，结果必须一样（内部噪声缓冲不残留）
    Chunk scratch{};
    EndTerrainGenerator generator_c{42};
    generator_c.generate(0, 0, scratch);

    Chunk third{};
    generator_c.generate(-1, 2, third);

    CYANE_CHECK(same_blocks(first, third));

    // 同一个生成器重复生成同一区块也一样
    Chunk fourth{};
    generator_c.generate(-1, 2, fourth);
    CYANE_CHECK(same_blocks(first, fourth));
}

// 换 seed 地形不同
CYANE_TEST(end_different_seed_differs) {
    Chunk a{};
    EndTerrainGenerator generator_a{42};
    generator_a.generate(0, 0, a);

    Chunk b{};
    EndTerrainGenerator generator_b{43};
    generator_b.generate(0, 0, b);

    CYANE_CHECK(!same_blocks(a, b));
    CYANE_CHECK(count_of(a, cyane::world::kStateEndStone) != count_of(b, cyane::world::kStateEndStone));

    // 同 seed 但不同区块也不同
    Chunk c{};
    EndTerrainGenerator generator_c{42};
    generator_c.generate(1, 2, c);
    CYANE_CHECK(!same_blocks(a, c));
}

// 末地城已接入：20 区块网格中命中且满足岛屿/高度条件时应生成末地城
CYANE_TEST(end_city_appears_in_end_chunks) {
    constexpr std::uint64_t kSeed = 4242;
    cyane::world::gen::EndTerrainGenerator terrain{static_cast<std::int64_t>(kSeed)};

    // 先定位（网格 + 岛屿 + y>=60 都是纯计算），再生成那一个区块
    std::optional<std::int32_t> y;
    int found_cx = 0;
    int found_cz = 0;
    for (int cx = -200; cx <= 200 && !y; ++cx) {
        for (int cz = -200; cz <= 200; ++cz) {
            if (auto v = cyane::world::gen::end_placement::city_start_y(terrain, kSeed, cx, cz)) {
                y = v;
                found_cx = cx;
                found_cz = cz;
                break;
            }
        }
    }
    CYANE_CHECK(y.has_value());
    if (!y) {
        return;
    }
    CYANE_CHECK(*y >= 60);

    cyane::world::gen::ChunkGeneratorEnd gen{static_cast<std::int64_t>(kSeed),
                                             "assets/minecraft/structures"};
    cyane::world::Chunk chunk{cyane::world::ChunkPos{found_cx, found_cz}};
    gen.generate(found_cx, found_cz, chunk);

    // 末地城由紫珀块(201)构成
    bool has_purpur = false;
    for (std::size_t x = 0; x < 16 && !has_purpur; ++x) {
        for (std::size_t z = 0; z < 16 && !has_purpur; ++z) {
            for (int yy = 0; yy < cyane::world::kChunkSizeY; ++yy) {
                if ((chunk.block_at(x, yy, z) >> 4) == 201) {
                    has_purpur = true;
                    break;
                }
            }
        }
    }
    CYANE_CHECK(has_purpur);
}
