#pragma once

// 1.12.2 原版末地地形生成器（net.minecraft.world.gen.ChunkGeneratorEnd 逐行转写）
//
// 覆盖范围：构造器噪声初始化、setBlocksInChunk、buildSurfaces、getHeights、
// getIslandHeightValue（末地浮空岛核心）。end city / chorus / gateway 属于 decoration
// 阶段（populate），不在本类范围内。
//
// ChunkGeneratorEnd 的噪声构成（构造顺序即随机数顺序，勿改）：
//   lperlinNoise1 = new NoiseGeneratorOctaves(rand, 16)
//   lperlinNoise2 = new NoiseGeneratorOctaves(rand, 16)
//   perlinNoise1  = new NoiseGeneratorOctaves(rand,  8)
//   noiseGen5     = new NoiseGeneratorOctaves(rand, 10)   // 1.12.2 地形未使用，但会消费 rand
//   noiseGen6     = new NoiseGeneratorOctaves(rand, 16)   // 同上
//   islandNoise   = new NoiseGeneratorSimplex(rand)
// 其中只有 perlinNoise1 / lperlinNoise1 / lperlinNoise2 / islandNoise 参与地形；
// noiseGen5 / noiseGen6 仅为保持 rand 取数顺序而保留（原版也构造了它们）。

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// chunk.hpp 用到 Result/ErrorCode，但自身未包含 error.hpp，故此处先引入
#include "cyane/core/error.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen {

class EndTerrainGenerator {
public:
    explicit EndTerrainGenerator(std::int64_t seed)
        : rand_(static_cast<std::uint64_t>(seed))
        , lperlin_noise1_(rand_, 16)
        , lperlin_noise2_(rand_, 16)
        , perlin_noise1_(rand_, 8)
        , noise_gen5_(rand_, 10)
        , noise_gen6_(rand_, 16)
        , island_noise_(rand_) {}

    // 对应 ChunkGeneratorEnd.generateChunk 的地形部分。
    // 原版每次都新建 ChunkPrimer，故这里同样要求 chunk 是新建（全空气）的区块：
    // 生成器只写 end_stone（空气位无需写，等价于原版写 AIR）。
    // ChunkGeneratorEnd.isIslandChunk：远离中心 (4096 = 64²) 且该处岛高 >= 0
    [[nodiscard]] bool is_island_chunk(int cx, int cz) const {
        return static_cast<long long>(cx) * cx + static_cast<long long>(cz) * cz > 4096LL &&
               get_island_height_value(cx, cz, 1, 1) >= 0.0F;
    }

    void generate(int chunk_x, int chunk_z, Chunk& chunk) {
        // 原版 generateChunk 开头的 this.rand.setSeed(x * 341873128712L + z * 132897987541L)：
        // 地形本身不消费 rand，这条只是给后续 populate（end city / chorus / gateway）铺随机序列，
        // 照抄以保证同一实例的随机状态与原版一致。
        rand_ = JavaRandom(static_cast<std::uint64_t>(
            static_cast<std::int64_t>(chunk_x) * 341873128712LL +
            static_cast<std::int64_t>(chunk_z) * 132897987541LL));
        set_blocks_in_chunk(chunk_x, chunk_z, chunk);
        build_surfaces(chunk);
    }

private:
    // net.minecraft.world.gen.NoiseGeneratorSimplex 逐行复刻（noise.hpp 未提供该类）。
    // 只实现 getValue(x, z)；原版另有 add(...)，末地地形不使用。
    class SimplexNoise {
    public:
        explicit SimplexNoise(JavaRandom& rng)
            : xo_(rng.next_double() * 256.0)
            , yo_(rng.next_double() * 256.0)
            , zo_(rng.next_double() * 256.0) {
            for (int i = 0; i < 256; ++i) {
                p_[i] = i;
            }
            for (int l = 0; l < 256; ++l) {
                const int j = rng.next_int(256 - l) + l;
                const int k = p_[l];
                p_[l] = p_[j];
                p_[j] = k;
                p_[l + 256] = p_[l];
            }
        }

        [[nodiscard]] double get_value(double x, double z) const noexcept {
            const double d3 = 0.5 * (kSqrt3 - 1.0);
            const double d4 = (x + z) * d3;
            const int i = fast_floor(x + d4);
            const int j = fast_floor(z + d4);
            const double d5 = (3.0 - kSqrt3) / 6.0;
            const double d6 = static_cast<double>(i + j) * d5;
            const double d7 = static_cast<double>(i) - d6;
            const double d8 = static_cast<double>(j) - d6;
            const double d9 = x - d7;
            const double d10 = z - d8;
            int k;
            int l;
            if (d9 > d10) {
                k = 1;
                l = 0;
            } else {
                k = 0;
                l = 1;
            }
            const double d11 = d9 - static_cast<double>(k) + d5;
            const double d12 = d10 - static_cast<double>(l) + d5;
            const double d13 = d9 - 1.0 + 2.0 * d5;
            const double d14 = d10 - 1.0 + 2.0 * d5;
            const int i1 = i & 255;
            const int j1 = j & 255;
            const int k1 = p_[i1 + p_[j1]] % 12;
            const int l1 = p_[i1 + k + p_[j1 + l]] % 12;
            const int i2 = p_[i1 + 1 + p_[j1 + 1]] % 12;

            double d15 = 0.5 - d9 * d9 - d10 * d10;
            double d0;
            if (d15 < 0.0) {
                d0 = 0.0;
            } else {
                d15 *= d15;
                d0 = d15 * d15 * dot(kGrad3[k1], d9, d10);
            }

            double d16 = 0.5 - d11 * d11 - d12 * d12;
            double d1;
            if (d16 < 0.0) {
                d1 = 0.0;
            } else {
                d16 *= d16;
                d1 = d16 * d16 * dot(kGrad3[l1], d11, d12);
            }

            double d17 = 0.5 - d13 * d13 - d14 * d14;
            double d2;
            if (d17 < 0.0) {
                d2 = 0.0;
            } else {
                d17 *= d17;
                d2 = d17 * d17 * dot(kGrad3[i2], d13, d14);
            }

            return 70.0 * (d0 + d1 + d2);
        }

    private:
        // Math.sqrt(3.0D)：Java 在类初始化时求值，这里同样运行期求值（IEEE 正确舍入）
        inline static const double kSqrt3 = std::sqrt(3.0);

        inline static constexpr int kGrad3[12][3] = {
            {1, 1, 0},   {-1, 1, 0},  {1, -1, 0},  {-1, -1, 0},
            {1, 0, 1},   {-1, 0, 1},  {1, 0, -1},  {-1, 0, -1},
            {0, 1, 1},   {0, -1, 1},  {0, 1, -1},  {0, -1, -1},
        };

        [[nodiscard]] static int fast_floor(double value) noexcept {
            return value > 0.0 ? static_cast<int>(value) : static_cast<int>(value) - 1;
        }

        [[nodiscard]] static double dot(const int* grad, double x, double z) noexcept {
            return static_cast<double>(grad[0]) * x + static_cast<double>(grad[1]) * z;
        }

        int p_[512]{};
        // 原版只在未被使用的 add(...) 里读 xo/yo/zo；保留以保持构造时 nextDouble 调用次数
        [[maybe_unused]] double xo_{0.0};
        [[maybe_unused]] double yo_{0.0};
        [[maybe_unused]] double zo_{0.0};
    };

    // MathHelper.sqrt(float)：先升为 double 开方再收窄
    [[nodiscard]] static float math_sqrt(float value) noexcept {
        return static_cast<float>(std::sqrt(static_cast<double>(value)));
    }

    // MathHelper.abs(float)
    [[nodiscard]] static float math_abs(float value) noexcept {
        return value >= 0.0F ? value : -value;
    }

    // MathHelper.clamp(double, double, double)
    [[nodiscard]] static double clamp(double value, double min, double max) noexcept {
        if (value < min) {
            return min;
        }
        if (value > max) {
            return max;
        }
        return value;
    }

    // 高度场形状 (3, 33, 3)：索引 = (x * 3 + z) * 33 + y，对应原版
    // buffer[((i1 + 0) * 3 + j1 + 0) * 33 + k1 + 0]
    [[nodiscard]] static std::size_t height_index(int ix, int iz, int iy) noexcept {
        return static_cast<std::size_t>((ix * 3 + iz) * 33 + iy);
    }

    // ChunkGeneratorEnd.setBlocksInChunk
    void set_blocks_in_chunk(int x, int z, Chunk& chunk) {
        get_heights(buffer_, x * 2, 0, z * 2, 3, 33, 3);

        for (int i1 = 0; i1 < 2; ++i1) {
            for (int j1 = 0; j1 < 2; ++j1) {
                for (int k1 = 0; k1 < 32; ++k1) {
                    double d1 = buffer_[height_index(i1 + 0, j1 + 0, k1 + 0)];
                    double d2 = buffer_[height_index(i1 + 0, j1 + 1, k1 + 0)];
                    double d3 = buffer_[height_index(i1 + 1, j1 + 0, k1 + 0)];
                    double d4 = buffer_[height_index(i1 + 1, j1 + 1, k1 + 0)];
                    const double d5 = (buffer_[height_index(i1 + 0, j1 + 0, k1 + 1)] - d1) * 0.25;
                    const double d6 = (buffer_[height_index(i1 + 0, j1 + 1, k1 + 1)] - d2) * 0.25;
                    const double d7 = (buffer_[height_index(i1 + 1, j1 + 0, k1 + 1)] - d3) * 0.25;
                    const double d8 = (buffer_[height_index(i1 + 1, j1 + 1, k1 + 1)] - d4) * 0.25;

                    for (int l1 = 0; l1 < 4; ++l1) {
                        double d10 = d1;
                        double d11 = d2;
                        const double d12 = (d3 - d1) * 0.125;
                        const double d13 = (d4 - d2) * 0.125;

                        for (int i2 = 0; i2 < 8; ++i2) {
                            double d15 = d10;
                            const double d16 = (d11 - d10) * 0.125;

                            for (int j2 = 0; j2 < 8; ++j2) {
                                // 原版此处写入 END_STONE 或 AIR；Chunk 新建时全为空气，
                                // 因此只写 end_stone 得到的方块数据完全一致。
                                if (d15 > 0.0) {
                                    chunk.set_block(static_cast<std::size_t>(i2 + i1 * 8),
                                                    l1 + k1 * 4,
                                                    static_cast<std::size_t>(j2 + j1 * 8),
                                                    kStateEndStone);
                                }
                                d15 += d16;
                            }

                            d10 += d12;
                            d11 += d13;
                        }

                        d1 += d5;
                        d2 += d6;
                        d3 += d7;
                        d4 += d8;
                    }
                }
            }
        }
    }

    // ChunkGeneratorEnd.buildSurfaces：只把 STONE 换成 END_STONE（顶部 1 格 + 其下 3 格）。
    // 末地 primer 里只有 end_stone / air，而本函数读取的是同一份 primer，故恒不改动任何方块；
    // 仍逐行照抄，保持与原版一一对应（原版 i1 >= 0 恒成立，else 分支不可达）。
    void build_surfaces(Chunk& chunk) const {
        for (int i = 0; i < 16; ++i) {
            for (int j = 0; j < 16; ++j) {
                int l = -1;

                for (int i1 = 127; i1 >= 0; --i1) {
                    const auto state =
                        chunk.block_at(static_cast<std::size_t>(i), i1, static_cast<std::size_t>(j));

                    if (state == kStateAir) {
                        l = -1;
                    } else if (state == kStateStone) {
                        if (l == -1) {
                            l = 1;
                            chunk.set_block(static_cast<std::size_t>(i), i1,
                                            static_cast<std::size_t>(j), kStateEndStone);
                        } else if (l > 0) {
                            --l;
                            chunk.set_block(static_cast<std::size_t>(i), i1,
                                            static_cast<std::size_t>(j), kStateEndStone);
                        }
                    }
                }
            }
        }
    }

    // ChunkGeneratorEnd.getHeights
    void get_heights(std::vector<double>& heights, int x_off, int y_off, int z_off,
                     int x_size, int y_size, int z_size) {
        const auto total = static_cast<std::size_t>(x_size * y_size * z_size);
        if (heights.size() < total) {
            heights.assign(total, 0.0);
        }

        const double d0 = 684.412 * 2.0;
        pnr_ = perlin_noise1_.generate_noise_octaves(pnr_, x_off, y_off, z_off, x_size, y_size, z_size,
                                                     d0 / 80.0, 4.277575000000001, d0 / 80.0);
        ar_ = lperlin_noise1_.generate_noise_octaves(ar_, x_off, y_off, z_off, x_size, y_size, z_size,
                                                     d0, 684.412, d0);
        br_ = lperlin_noise2_.generate_noise_octaves(br_, x_off, y_off, z_off, x_size, y_size, z_size,
                                                     d0, 684.412, d0);

        const int i = x_off / 2;
        const int j = z_off / 2;
        std::size_t k = 0;

        for (int l = 0; l < x_size; ++l) {
            for (int i1 = 0; i1 < z_size; ++i1) {
                const float f = get_island_height_value(i, j, l, i1);

                for (int j1 = 0; j1 < y_size; ++j1) {
                    const double d2 = ar_[k] / 512.0;
                    const double d3 = br_[k] / 512.0;
                    const double d5 = (pnr_[k] / 10.0 + 1.0) / 2.0;
                    double d4;

                    if (d5 < 0.0) {
                        d4 = d2;
                    } else if (d5 > 1.0) {
                        d4 = d3;
                    } else {
                        d4 = d2 + (d3 - d2) * d5;
                    }

                    d4 = d4 - 8.0;
                    d4 = d4 + static_cast<double>(f);
                    int k1 = 2;

                    if (j1 > y_size / 2 - k1) {
                        double d6 = static_cast<double>(
                            static_cast<float>(j1 - (y_size / 2 - k1)) / 64.0F);
                        d6 = clamp(d6, 0.0, 1.0);
                        d4 = d4 * (1.0 - d6) + -3000.0 * d6;
                    }

                    k1 = 8;

                    if (j1 < k1) {
                        const double d7 = static_cast<double>(
                            static_cast<float>(k1 - j1) / (static_cast<float>(k1) - 1.0F));
                        d4 = d4 * (1.0 - d7) + -30.0 * d7;
                    }

                    heights[k] = d4;
                    ++k;
                }
            }
        }
    }

    // ChunkGeneratorEnd.getIslandHeightValue：末地浮空岛的核心
    [[nodiscard]] float get_island_height_value(int cx, int cz, int off_x, int off_z) const {
        float f = static_cast<float>(cx * 2 + off_x);
        float f1 = static_cast<float>(cz * 2 + off_z);
        float f2 = 100.0F - math_sqrt(f * f + f1 * f1) * 8.0F;

        if (f2 > 80.0F) {
            f2 = 80.0F;
        }

        if (f2 < -100.0F) {
            f2 = -100.0F;
        }

        for (int i = -12; i <= 12; ++i) {
            for (int j = -12; j <= 12; ++j) {
                const auto k = static_cast<std::int64_t>(cx + i);
                const auto l = static_cast<std::int64_t>(cz + j);

                if (k * k + l * l > 4096LL &&
                    island_noise_.get_value(static_cast<double>(k), static_cast<double>(l)) <
                        -0.8999999761581421) {
                    const float f3 = std::fmod(math_abs(static_cast<float>(k)) * 3439.0F +
                                                   math_abs(static_cast<float>(l)) * 147.0F,
                                               13.0F) +
                                     9.0F;
                    f = static_cast<float>(off_x - i * 2);
                    f1 = static_cast<float>(off_z - j * 2);
                    float f4 = 100.0F - math_sqrt(f * f + f1 * f1) * f3;

                    if (f4 > 80.0F) {
                        f4 = 80.0F;
                    }

                    if (f4 < -100.0F) {
                        f4 = -100.0F;
                    }

                    if (f4 > f2) {
                        f2 = f4;
                    }
                }
            }
        }

        return f2;
    }

    JavaRandom rand_;
    NoiseGeneratorOctaves lperlin_noise1_;
    NoiseGeneratorOctaves lperlin_noise2_;
    NoiseGeneratorOctaves perlin_noise1_;
    [[maybe_unused]] NoiseGeneratorOctaves noise_gen5_;  // 原版构造但 1.12.2 地形未使用
    [[maybe_unused]] NoiseGeneratorOctaves noise_gen6_;  // 同上
    SimplexNoise island_noise_;
    std::vector<double> pnr_;
    std::vector<double> ar_;
    std::vector<double> br_;
    std::vector<double> buffer_;
};

}  // namespace cyane::world::gen
