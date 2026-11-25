#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "cyane/core/error.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen {

// 1.12.2 原版下界地形生成器（ChunkGeneratorHell 的 prepareHeights / getHeights / buildSurfaces
// 逐行转写）。洞穴（MapGenCavesHell）与装饰（populate）不在此文件内。
class HellTerrainGenerator {
public:
    explicit HellTerrainGenerator(std::int64_t seed)
        : rand_(static_cast<std::uint64_t>(seed)),
          lperlin_noise1_(rand_, 16),
          lperlin_noise2_(rand_, 16),
          perlin_noise1_(rand_, 8),
          slowsand_gravel_noise_gen_(rand_, 4),
          netherrack_exclusivity_noise_gen_(rand_, 4),
          scale_noise_(rand_, 10),
          depth_noise_(rand_, 16) {}

    void generate(int chunk_x, int chunk_z, Chunk& chunk) {
        // ChunkGeneratorHell.generateChunk: this.rand.setSeed(x * 341873128712L + z * 132897987541L)
        // JavaRandom 构造器与 setSeed 等价，均做 (seed ^ 0x5DEECE66D) & (2^48 - 1)。
        JavaRandom rand(static_cast<std::uint64_t>(chunk_x) * 341873128712ULL +
                        static_cast<std::uint64_t>(chunk_z) * 132897987541ULL);
        prepare_heights(chunk_x, chunk_z, chunk);
        build_surfaces(chunk_x, chunk_z, chunk, rand);
    }

private:
    // Blocks.SOUL_SAND（88）
    static constexpr std::uint16_t kSoulSand = static_cast<std::uint16_t>(88 << 4);
    // world.setSeaLevel(63)；下界只生成 y=0..127
    static constexpr int kSeaLevel = 63;
    static constexpr int kHeight = 128;
    // Math.PI
    static constexpr double kPi = 3.141592653589793;

    // ChunkGeneratorHell.prepareHeights
    void prepare_heights(int chunk_x, int chunk_z, Chunk& chunk) {
        const int j = kSeaLevel / 2 + 1;
        get_heights(chunk_x * 4, 0, chunk_z * 4, 5, 17, 5);

        // this.buffer[(px * 5 + pz) * 17 + py]
        const auto buf = [this](int px, int pz, int py) -> double& {
            return buffer_[static_cast<std::size_t>((px * 5 + pz) * 17 + py)];
        };

        for (int j1 = 0; j1 < 4; ++j1) {
            for (int k1 = 0; k1 < 4; ++k1) {
                for (int l1 = 0; l1 < 16; ++l1) {
                    double d1 = buf(j1, k1, l1);
                    double d2 = buf(j1, k1 + 1, l1);
                    double d3 = buf(j1 + 1, k1, l1);
                    double d4 = buf(j1 + 1, k1 + 1, l1);
                    const double d5 = (buf(j1, k1, l1 + 1) - d1) * 0.125;
                    const double d6 = (buf(j1, k1 + 1, l1 + 1) - d2) * 0.125;
                    const double d7 = (buf(j1 + 1, k1, l1 + 1) - d3) * 0.125;
                    const double d8 = (buf(j1 + 1, k1 + 1, l1 + 1) - d4) * 0.125;

                    for (int i2 = 0; i2 < 8; ++i2) {
                        double d10 = d1;
                        double d11 = d2;
                        const double d12 = (d3 - d1) * 0.25;
                        const double d13 = (d4 - d2) * 0.25;

                        for (int j2 = 0; j2 < 4; ++j2) {
                            double d15 = d10;
                            const double d16 = (d11 - d10) * 0.25;

                            for (int k2 = 0; k2 < 4; ++k2) {
                                std::uint16_t state = kStateAir;

                                if (l1 * 8 + i2 < j) {
                                    state = kStateLava;
                                }

                                if (d15 > 0.0) {
                                    state = kStateNetherrack;
                                }

                                chunk.set_block(static_cast<std::size_t>(j2 + j1 * 4),
                                                i2 + l1 * 8,
                                                static_cast<std::size_t>(k2 + k1 * 4), state);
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

    // ChunkGeneratorHell.buildSurfaces
    void build_surfaces(int chunk_x, int chunk_z, Chunk& chunk, JavaRandom& rand) {
        const int i = kSeaLevel + 1;
        slowsand_noise_ = slowsand_gravel_noise_gen_.generate_noise_octaves(
            slowsand_noise_, chunk_x * 16, chunk_z * 16, 0, 16, 16, 1, 0.03125, 0.03125, 1.0);
        gravel_noise_ = slowsand_gravel_noise_gen_.generate_noise_octaves(
            gravel_noise_, chunk_x * 16, 109, chunk_z * 16, 16, 1, 16, 0.03125, 1.0, 0.03125);
        depth_buffer_ = netherrack_exclusivity_noise_gen_.generate_noise_octaves(
            depth_buffer_, chunk_x * 16, chunk_z * 16, 0, 16, 16, 1, 0.0625, 0.0625, 0.0625);

        for (int j = 0; j < 16; ++j) {
            for (int k = 0; k < 16; ++k) {
                const auto nidx = static_cast<std::size_t>(j + k * 16);
                const bool flag = slowsand_noise_[nidx] + rand.next_double() * 0.2 > 0.0;
                const bool flag1 = gravel_noise_[nidx] + rand.next_double() * 0.2 > 0.0;
                int l = static_cast<int>(depth_buffer_[nidx] / 3.0 + 3.0 + rand.next_double() * 0.25);
                int i1 = -1;
                std::uint16_t primary = kStateNetherrack;
                std::uint16_t secondary = kStateNetherrack;
                const auto x = static_cast<std::size_t>(k);
                const auto z = static_cast<std::size_t>(j);

                for (int y = kHeight - 1; y >= 0; --y) {
                    // 原文: if (j1 < 127 - this.rand.nextInt(5) && j1 > this.rand.nextInt(5))
                    if (y < 127 - rand.next_int(5) && y > rand.next_int(5)) {
                        const std::uint16_t here = chunk.block_at(x, y, z);

                        if (here != kStateAir) {
                            if (here == kStateNetherrack) {
                                if (i1 == -1) {
                                    if (l <= 0) {
                                        primary = kStateAir;
                                        secondary = kStateNetherrack;
                                    } else if (y >= i - 4 && y <= i + 1) {
                                        primary = kStateNetherrack;
                                        secondary = kStateNetherrack;

                                        if (flag1) {
                                            primary = kStateGravel;
                                            secondary = kStateNetherrack;
                                        }

                                        if (flag) {
                                            primary = kSoulSand;
                                            secondary = kSoulSand;
                                        }
                                    }

                                    if (y < i && primary == kStateAir) {
                                        primary = kStateLava;
                                    }

                                    i1 = l;

                                    chunk.set_block(x, y, z, y >= i - 1 ? primary : secondary);
                                } else if (i1 > 0) {
                                    --i1;
                                    chunk.set_block(x, y, z, secondary);
                                }
                            }
                        } else {
                            i1 = -1;
                        }
                    } else {
                        chunk.set_block(x, y, z, kStateBedrock);
                    }
                }
            }
        }
    }

    // ChunkGeneratorHell.getHeights：5 x 17 x 5 的密度场
    void get_heights(int x_off, int y_off, int z_off, int x_size, int y_size, int z_size) {
        const auto total = static_cast<std::size_t>(x_size * y_size * z_size);
        if (buffer_.size() != total) {
            buffer_.assign(total, 0.0);
        }

        noise_data4_ = scale_noise_.generate_noise_octaves(
            noise_data4_, x_off, y_off, z_off, x_size, 1, z_size, 1.0, 0.0, 1.0);
        dr_ = depth_noise_.generate_noise_octaves(
            dr_, x_off, y_off, z_off, x_size, 1, z_size, 100.0, 0.0, 100.0);
        pnr_ = perlin_noise1_.generate_noise_octaves(
            pnr_, x_off, y_off, z_off, x_size, y_size, z_size, 8.555150000000001, 34.2206, 8.555150000000001);
        ar_ = lperlin_noise1_.generate_noise_octaves(
            ar_, x_off, y_off, z_off, x_size, y_size, z_size, 684.412, 2053.236, 684.412);
        br_ = lperlin_noise2_.generate_noise_octaves(
            br_, x_off, y_off, z_off, x_size, y_size, z_size, 684.412, 2053.236, 684.412);

        std::vector<double> adouble(static_cast<std::size_t>(y_size));

        for (int j = 0; j < y_size; ++j) {
            adouble[static_cast<std::size_t>(j)] =
                std::cos(static_cast<double>(j) * kPi * 6.0 / static_cast<double>(y_size)) * 2.0;
            double d2 = static_cast<double>(j);

            if (j > y_size / 2) {
                d2 = static_cast<double>(y_size - 1 - j);
            }

            if (d2 < 4.0) {
                d2 = 4.0 - d2;
                adouble[static_cast<std::size_t>(j)] -= d2 * d2 * d2 * 10.0;
            }
        }

        int i = 0;

        for (int l = 0; l < x_size; ++l) {
            for (int i1 = 0; i1 < z_size; ++i1) {
                for (int k = 0; k < y_size; ++k) {
                    const auto idx = static_cast<std::size_t>(i);
                    const double d4 = adouble[static_cast<std::size_t>(k)];
                    const double d5 = ar_[idx] / 512.0;
                    const double d6 = br_[idx] / 512.0;
                    const double d7 = (pnr_[idx] / 10.0 + 1.0) / 2.0;
                    double d8;

                    if (d7 < 0.0) {
                        d8 = d5;
                    } else if (d7 > 1.0) {
                        d8 = d6;
                    } else {
                        d8 = d5 + (d6 - d5) * d7;
                    }

                    d8 = d8 - d4;

                    if (k > y_size - 4) {
                        const double d9 = static_cast<double>(static_cast<float>(k - (y_size - 4)) / 3.0F);
                        d8 = d8 * (1.0 - d9) + -10.0 * d9;
                    }

                    if (k < 0) {
                        double d10 = (0.0 - static_cast<double>(k)) / 4.0;
                        d10 = std::clamp(d10, 0.0, 1.0);
                        d8 = d8 * (1.0 - d10) + -10.0 * d10;
                    }

                    buffer_[idx] = d8;
                    ++i;
                }
            }
        }
    }

    JavaRandom rand_;
    NoiseGeneratorOctaves lperlin_noise1_;
    NoiseGeneratorOctaves lperlin_noise2_;
    NoiseGeneratorOctaves perlin_noise1_;
    NoiseGeneratorOctaves slowsand_gravel_noise_gen_;
    NoiseGeneratorOctaves netherrack_exclusivity_noise_gen_;
    NoiseGeneratorOctaves scale_noise_;
    NoiseGeneratorOctaves depth_noise_;

    std::vector<double> slowsand_noise_;
    std::vector<double> gravel_noise_;
    std::vector<double> depth_buffer_;
    std::vector<double> buffer_;
    std::vector<double> noise_data4_;
    std::vector<double> dr_;
    std::vector<double> pnr_;
    std::vector<double> ar_;
    std::vector<double> br_;
};

}  // namespace cyane::world::gen
