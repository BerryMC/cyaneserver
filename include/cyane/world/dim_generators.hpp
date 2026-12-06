#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include "cyane/world/blocks.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/end_spikes.hpp"
#include "cyane/world/gen_end_podium.hpp"
#include "cyane/world/gen_end_placement.hpp"
#include "cyane/world/gen_end_terrain.hpp"
#include "cyane/world/gen_hell_terrain.hpp"
#include "cyane/world/gen_nether_fortress.hpp"
#include "cyane/world/flat_generator_info.hpp"
#include "cyane/world/map_gen.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::gen {

// 1.12.2 原版超平坦区块生成器（ChunkGeneratorFlat 逐行转写）
class ChunkGeneratorFlat {
public:
    explicit ChunkGeneratorFlat(const FlatGeneratorInfo& flat_info) : flat_info_(flat_info) {}

    void generate(int chunk_x, int chunk_z, Chunk& chunk) const {
        (void)chunk_x;
        (void)chunk_z;
        for (const auto& layer : flat_info_.get_flat_layers()) {
            const int start_y = layer.get_min_y();
            const int count = layer.get_layer_count();
            const auto state = layer.get_block_state();
            for (int y = start_y; y < start_y + count && y < 256; ++y) {
                for (std::size_t x = 0; x < 16; ++x) {
                    for (std::size_t z = 0; z < 16; ++z) {
                        chunk.set_block(x, y, z, state);
                    }
                }
            }
        }
    }

private:
    FlatGeneratorInfo flat_info_;
};

// 1.12.2 原版下界区块生成器（ChunkGeneratorHell 逐行转写）
class ChunkGeneratorHell {
public:
    explicit ChunkGeneratorHell(std::int64_t seed)
        : seed_(seed),
          terrain_(seed),
          caves_hell_(std::make_unique<MapGenCavesHell>()) {}

    void generate(int chunk_x, int chunk_z, Chunk& chunk) {
        // 原版顺序：prepareHeights → buildSurfaces → genNetherCaves → genNetherBridge
        terrain_.generate(chunk_x, chunk_z, chunk);
        caves_hell_->generate(static_cast<std::uint64_t>(seed_), chunk_x, chunk_z, chunk);

        // MapGenNetherBridge：每个区块独立判定（32 区块网格 + 群系恒为下界）
        JavaRandom rand{0};
        if (gen::can_spawn_at_coords(rand, static_cast<std::uint64_t>(seed_), chunk_x, chunk_z)) {
            gen::BlockTarget target{
                .get = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
                    if (wy < 0 || wy >= kChunkSizeY) return kStateAir;
                    const int lx = wx - chunk.pos().world_x();
                    const int lz = wz - chunk.pos().world_z();
                    if (lx < 0 || lx >= 16 || lz < 0 || lz >= 16) return kStateAir;
                    return chunk.block_at(static_cast<std::size_t>(lx), wy,
                                          static_cast<std::size_t>(lz));
                },
                .set = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                                std::uint16_t state) { chunk.set_block_state(wx, wy, wz, state); }};
            (void)gen::generate_nether_fortress(target, rand, chunk_x * 16 + 2, 64, chunk_z * 16 + 2);
        }
    }

private:
    std::int64_t seed_;
    HellTerrainGenerator terrain_;
    std::unique_ptr<MapGenCavesHell> caves_hell_;
};

// 1.12.2 原版末地浮空岛区块生成器（ChunkGeneratorEnd 逐行转写）
class ChunkGeneratorEnd {
public:
    explicit ChunkGeneratorEnd(std::int64_t seed, std::filesystem::path structure_dir = {})
        : seed_(seed), terrain_(seed), spikes_(gen::end_spikes_for_world(seed)) {
        if (!structure_dir.empty()) {
            templates_.set_root(std::move(structure_dir));
        }
    }

    // 本世界的 10 根黑曜石柱（Server 据此登记水晶实体）
    [[nodiscard]] const std::array<gen::EndSpike, 10>& spikes() const noexcept { return *spikes_; }

    void generate(int chunk_x, int chunk_z, Chunk& chunk) {
        terrain_.generate(chunk_x, chunk_z, chunk);

        // WorldGenSpikes：10 根黑曜石柱（BiomeEndDecorator.genDecorations）
        if (spikes_.has_value()) {
            for (const auto& spike : *spikes_) {
                if (!spike.starts_in_chunk(chunk_x, chunk_z)) {
                    continue;
                }
                gen::BlockTarget spike_target{
                    .get = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz)
                        -> std::uint16_t {
                        if (wy < 0 || wy >= kChunkSizeY) return kStateAir;
                        const int lx = wx - chunk.pos().world_x();
                        const int lz = wz - chunk.pos().world_z();
                        if (lx < 0 || lx >= 16 || lz < 0 || lz >= 16) return kStateAir;
                        return chunk.block_at(static_cast<std::size_t>(lx), wy,
                                              static_cast<std::size_t>(lz));
                    },
                    .set = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                                    std::uint16_t state) {
                        chunk.set_block_state(wx, wy, wz, state);
                    }};
                gen::generate_end_spike(spike_target, spike);
            }
        }

        // WorldGenEndPodium：末地中央基座（未击杀末影龙时不激活返回门）
        if (chunk_x >= -1 && chunk_x <= 0 && chunk_z >= -1 && chunk_z <= 0) {
            const auto origin_x = chunk.pos().world_x();
            const auto origin_z = chunk.pos().world_z();
            gen::BlockTarget podium_target{
                .get = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
                    if (wy < 0 || wy >= kChunkSizeY) return kStateAir;
                    const int lx = wx - chunk.pos().world_x();
                    const int lz = wz - chunk.pos().world_z();
                    if (lx < 0 || lx >= 16 || lz < 0 || lz >= 16) return kStateAir;
                    return chunk.block_at(static_cast<std::size_t>(lx), wy,
                                          static_cast<std::size_t>(lz));
                },
                .set = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                                std::uint16_t state) { chunk.set_block_state(wx, wy, wz, state); }};
            (void)origin_x;
            (void)origin_z;
            (void)gen::generate_end_podium(podium_target, 0, 64, 0, false);
        }

        // MapGenEndCity：20 区块网格 + 岛屿判定 + y >= 60
        const auto y = end_placement::city_start_y(
            terrain_, static_cast<std::uint64_t>(seed_), chunk_x, chunk_z);
        if (!y.has_value()) {
            return;
        }
        gen::BlockTarget target{
            .get = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
                if (wy < 0 || wy >= kChunkSizeY) return kStateAir;
                const int lx = wx - chunk.pos().world_x();
                const int lz = wz - chunk.pos().world_z();
                if (lx < 0 || lx >= 16 || lz < 0 || lz >= 16) return kStateAir;
                return chunk.block_at(static_cast<std::size_t>(lx), wy,
                                      static_cast<std::size_t>(lz));
            },
            .set = [&chunk](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
                chunk.set_block_state(wx, wy, wz, state);
            }};
        // MapGenStructure.generate：按区块坐标与世界种子重播种（否则所有末地城完全相同）
        JavaRandom rand{gen::structure_seed(static_cast<std::uint64_t>(seed_), chunk_x, chunk_z)};
        (void)generate_end_city(templates_, target, rand, chunk_x * 16, *y, chunk_z * 16);
    }

private:
    std::int64_t seed_;
    EndTerrainGenerator terrain_;
    TemplateStore templates_;
    std::optional<std::array<gen::EndSpike, 10>> spikes_;
};

}  // namespace cyane::world::gen
