#include "cyane/world/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include "cyane/world/light_engine.hpp"

namespace cyane::world {

namespace {

constexpr std::size_t kDrainStep = 1u << 20;

}  // namespace

LightEngine& World::light_engine_locked() {
    if (light_engine_ == nullptr) {
        LightAccess access{
            .block_state =
                [this](LightPos pos) { return light_block_state_locked(pos); },
            .get_light =
                [this](LightType type, LightPos pos) { return light_get_locked(type, pos); },
            .set_light =
                [this](LightType type, LightPos pos, std::uint8_t value) {
                    return light_set_locked(type, pos, value);
                },
            .can_see_sky = [this](LightPos pos) { return can_see_sky_locked(pos); },
        };
        light_engine_ = std::make_unique<LightEngine>(std::move(access), has_skylight_);
    }
    return *light_engine_;
}

std::uint16_t World::light_block_state_locked(LightPos pos) const {
    if (pos.y < 0 || pos.y >= kChunkSizeY) {
        return kStateAir;
    }
    const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
    if (!chunk_pos) {
        return kStateAir;
    }
    const auto* stored = find_locked(*chunk_pos);
    if (stored == nullptr) {
        return kStateAir;
    }
    return stored->chunk.block_at(static_cast<std::size_t>(pos.x - chunk_pos->world_x()),
                                  pos.y,
                                  static_cast<std::size_t>(pos.z - chunk_pos->world_z()));
}

std::uint8_t World::light_get_locked(LightType type, LightPos pos) const {
    if (pos.y < 0 || pos.y >= kChunkSizeY || (type == LightType::Sky && !has_skylight_)) {
        return 0;
    }
    const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
    if (!chunk_pos) {
        return 0;
    }
    const auto* stored = find_locked(*chunk_pos);
    if (stored == nullptr) {
        return 0;
    }
    const auto* section = stored->chunk.section(static_cast<std::size_t>(pos.y) / 16);
    if (section == nullptr || section->empty()) {
        return type == LightType::Sky && can_see_sky_locked(pos) ? 15 : 0;
    }
    const auto index = section_index(static_cast<std::size_t>(pos.x - chunk_pos->world_x()),
                                     static_cast<std::size_t>(pos.y % 16),
                                     static_cast<std::size_t>(pos.z - chunk_pos->world_z()));
    if (type == LightType::Sky) {
        return section->sky_light.size() == kLightArrayBytes ? section->sky_light_value(index)
                                                             : 0;
    }
    return section->block_light.size() == kLightArrayBytes ? section->block_light_value(index)
                                                           : 0;
}

bool World::light_set_locked(LightType type, LightPos pos, std::uint8_t value) {
    if (pos.y < 0 || pos.y >= kChunkSizeY || (type == LightType::Sky && !has_skylight_)) {
        return false;
    }
    const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
    if (!chunk_pos) {
        return false;
    }
    auto* stored = find_locked(*chunk_pos);
    if (stored == nullptr) {
        return false;
    }
    auto& chunk = stored->chunk;
    const std::size_t section_y = static_cast<std::size_t>(pos.y) / 16;
    Section* section = chunk.section(section_y);
    const std::uint8_t default_value =
        type == LightType::Sky && can_see_sky_locked(pos) ? 15 : 0;
    if ((section == nullptr || section->empty()) && value == default_value) {
        return false;
    }
    if (section == nullptr || section->empty()) {
        const bool was_light_populated = chunk.light_populated();
        Section fresh;
        fresh.states.assign(kSectionBlockCount, kStateAir);
        chunk.set_section(section_y, std::move(fresh));
        chunk.set_light_populated(was_light_populated);
        section = chunk.section(section_y);
    }
    auto& light = type == LightType::Sky ? section->sky_light : section->block_light;
    if (light.size() != kLightArrayBytes) {
        light.assign(kLightArrayBytes, std::uint8_t{0});
    }
    const auto index = section_index(static_cast<std::size_t>(pos.x - chunk_pos->world_x()),
                                     static_cast<std::size_t>(pos.y % 16),
                                     static_cast<std::size_t>(pos.z - chunk_pos->world_z()));
    if (nibble_get(light, index) == value) {
        return false;
    }
    nibble_set(light, index, value);
    stored->dirty = true;
    return true;
}

bool World::can_see_sky_locked(LightPos pos) const {
    if (pos.y < 0 || pos.y >= kChunkSizeY) {
        return false;
    }
    const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
    if (!chunk_pos) {
        return false;
    }
    const auto* stored = find_locked(*chunk_pos);
    if (stored == nullptr) {
        return false;
    }
    return pos.y >= stored->chunk.height_at(
                        static_cast<std::size_t>(pos.x - chunk_pos->world_x()),
                        static_cast<std::size_t>(pos.z - chunk_pos->world_z()));
}

void World::process_light_locked(std::size_t budget) {
    if (light_engine_ == nullptr || budget == 0) {
        return;
    }
    while (budget > 0 && light_engine_->has_pending_work()) {
        const auto steps = light_engine_->process(budget);
        if (steps == 0) {
            break;
        }
        budget -= std::min(budget, steps);
    }
}

void World::drain_light_locked() {
    if (light_engine_ == nullptr) {
        return;
    }
    while (light_engine_->has_pending_work()) {
        if (light_engine_->process(kDrainStep) == 0) {
            break;
        }
    }
}

void World::relight_block_locked(LightPos pos) {
    light_engine_locked().relight_block(pos);
}

void World::initialize_chunk_light_locked(ChunkPos pos) {
    auto* stored = find_locked(pos);
    if (stored == nullptr || stored->light_ready) {
        return;
    }
    auto& chunk = stored->chunk;
    for (std::size_t sy = 0; sy < kSectionCount; ++sy) {
        auto* section = chunk.section(sy);
        if (section == nullptr) {
            continue;
        }
        if (section->empty()) {
            section->block_light.clear();
            section->sky_light.clear();
            continue;
        }
        section->block_light.assign(kLightArrayBytes, std::uint8_t{0});
        if (has_skylight_) {
            section->sky_light.assign(kLightArrayBytes, std::uint8_t{0});
        } else {
            section->sky_light.clear();
        }
    }
    chunk.set_light_populated(false);

    auto& engine = light_engine_locked();
    const std::int32_t world_x = pos.world_x();
    const std::int32_t world_z = pos.world_z();
    if (has_skylight_) {
        for (std::int32_t z = 0; z < kChunkSizeZ; ++z) {
            for (std::int32_t x = 0; x < kChunkSizeX; ++x) {
                engine.generate_skylight_column(world_x + x, world_z + z);
            }
        }
        // 空 section 的露天格默认 sky=15，不会因列生成而入队；把阴影区里紧邻
        // 露天格的透明格入队，光才能从洞口/屋檐水平渗入。
        constexpr std::array<std::array<std::int32_t, 3>, 6> kNeighborOffsets{{
            {{-1, 0, 0}}, {{1, 0, 0}}, {{0, -1, 0}},
            {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}},
        }};
        for (std::int32_t z = 0; z < kChunkSizeZ; ++z) {
            for (std::int32_t x = 0; x < kChunkSizeX; ++x) {
                const auto height = chunk.height_at(static_cast<std::size_t>(x),
                                                    static_cast<std::size_t>(z));
                for (std::int32_t y = 0; y < height; ++y) {
                    if (light_opacity(chunk.block_at(static_cast<std::size_t>(x), y,
                                                     static_cast<std::size_t>(z))) >= 15) {
                        continue;
                    }
                    const LightPos cell{world_x + x, y, world_z + z};
                    bool touches_open_sky = false;
                    for (const auto& delta : kNeighborOffsets) {
                        const LightPos neighbor{cell.x + delta[0], cell.y + delta[1],
                                                cell.z + delta[2]};
                        if (can_see_sky_locked(neighbor)) {
                            touches_open_sky = true;
                            break;
                        }
                    }
                    if (touches_open_sky) {
                        engine.queue_light_bulk(LightType::Sky, cell);
                    }
                }
            }
        }
    }

    for (std::size_t sy = 0; sy < kSectionCount; ++sy) {
        const auto* section = chunk.section(sy);
        if (section == nullptr || section->empty()) {
            continue;
        }
        for (std::size_t index = 0; index < kSectionBlockCount; ++index) {
            const auto state = section->states[index];
            if (light_emission(state) == 0) {
                continue;
            }
            engine.queue_light_bulk(
                LightType::Block,
                {world_x + static_cast<std::int32_t>(index & 15u),
                 static_cast<std::int32_t>(sy * 16 + (index >> 8)),
                 world_z + static_cast<std::int32_t>((index >> 4) & 15u)});
        }
    }

    const auto import_from_neighbor = [&](LightPos target, LightPos neighbor) {
        const auto neighbor_pos = ChunkPos::from_world(neighbor.x, neighbor.z);
        if (!neighbor_pos) {
            return;
        }
        const auto* neighbor_stored = find_locked(*neighbor_pos);
        if (neighbor_stored == nullptr || !neighbor_stored->light_ready) {
            return;
        }
        if (light_get_locked(LightType::Block, neighbor) > 1) {
            engine.queue_light_bulk(LightType::Block, target);
        }
        if (has_skylight_ && light_get_locked(LightType::Sky, neighbor) > 1) {
            engine.queue_light_bulk(LightType::Sky, target);
        }
    };
    for (std::int32_t y = 0; y < kChunkSizeY; ++y) {
        for (std::int32_t i = 0; i < kChunkSizeX; ++i) {
            import_from_neighbor({world_x + i, y, world_z}, {world_x + i, y, world_z - 1});
            import_from_neighbor({world_x + i, y, world_z + 15},
                                 {world_x + i, y, world_z + 16});
        }
        for (std::int32_t i = 0; i < kChunkSizeZ; ++i) {
            import_from_neighbor({world_x, y, world_z + i}, {world_x - 1, y, world_z + i});
            import_from_neighbor({world_x + 15, y, world_z + i},
                                 {world_x + 16, y, world_z + i});
        }
    }

    drain_light_locked();

    // 新区块的露天光也要反向推入已照亮的邻区块，避免加载顺序决定边界亮度。
    const auto push_to_neighbor = [&](LightPos own, LightPos neighbor) {
        const auto neighbor_pos = ChunkPos::from_world(neighbor.x, neighbor.z);
        if (!neighbor_pos) {
            return;
        }
        const auto* neighbor_stored = find_locked(*neighbor_pos);
        if (neighbor_stored == nullptr || !neighbor_stored->light_ready) {
            return;
        }
        if (has_skylight_ && light_get_locked(LightType::Sky, own) > 1) {
            engine.queue_light_bulk(LightType::Sky, neighbor);
        }
        if (light_get_locked(LightType::Block, own) > 1) {
            engine.queue_light_bulk(LightType::Block, neighbor);
        }
    };
    for (std::int32_t y = 0; y < kChunkSizeY; ++y) {
        for (std::int32_t i = 0; i < kChunkSizeX; ++i) {
            push_to_neighbor({world_x + i, y, world_z}, {world_x + i, y, world_z - 1});
            push_to_neighbor({world_x + i, y, world_z + 15},
                             {world_x + i, y, world_z + 16});
        }
        for (std::int32_t i = 0; i < kChunkSizeZ; ++i) {
            push_to_neighbor({world_x, y, world_z + i}, {world_x - 1, y, world_z + i});
            push_to_neighbor({world_x + 15, y, world_z + i},
                             {world_x + 16, y, world_z + i});
        }
    }
    drain_light_locked();

    stored->light_ready = true;
    chunk.set_light_populated(true);
    stored->dirty = true;
}

void World::ensure_chunk_light_locked(ChunkPos pos, bool ensure_neighbors) {
    if (find_locked(pos) == nullptr) {
        return;
    }
    if (ensure_neighbors) {
        for (std::int32_t dz = -1; dz <= 1; ++dz) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) {
                    continue;
                }
                const ChunkPos neighbor{pos.x + dx, pos.z + dz};
                const auto* stored = find_locked(neighbor);
                if (stored != nullptr && !stored->light_ready) {
                    initialize_chunk_light_locked(neighbor);
                }
            }
        }
    }
    auto* stored = find_locked(pos);
    if (stored != nullptr && !stored->light_ready) {
        initialize_chunk_light_locked(pos);
    }
    drain_light_locked();
}

void World::tick_light(std::size_t budget) {
    std::lock_guard<std::mutex> lock{mutex_};
    process_light_locked(budget);
}

std::uint8_t World::sky_light_at(std::int32_t wx, std::int32_t wy, std::int32_t wz) {
    if (wy < 0 || wy >= kChunkSizeY || !has_skylight_) {
        return 0;
    }
    const auto pos = ChunkPos::from_world(wx, wz);
    if (!pos) {
        return 0;
    }
    std::lock_guard<std::mutex> lock{mutex_};
    if (find_locked(*pos) == nullptr) {
        return 0;
    }
    // 与 light_at 一致：未照亮区块先按原版算法补齐天空光（不连带邻区块、不物化区块）。
    ensure_chunk_light_locked(*pos, false);
    return light_get_locked(LightType::Sky, LightPos{wx, wy, wz});
}

std::vector<ChunkPos> World::loaded_chunk_positions() const {
    std::lock_guard<std::mutex> lock{mutex_};
    std::vector<ChunkPos> out;
    out.reserve(chunks_.size());
    for (const auto& [key, stored] : chunks_) {
        (void)stored;
        out.push_back(ChunkPos{static_cast<std::int32_t>(key >> 32),
                               static_cast<std::int32_t>(key & 0xFFFFFFFFll)});
    }
    return out;
}

void World::flush_light() {
    std::lock_guard<std::mutex> lock{mutex_};
    drain_light_locked();
}

void World::reset_light_state_locked() {
    light_engine_.reset();
    for (auto& [key, stored] : chunks_) {
        (void)key;
        stored->light_ready = false;
        stored->chunk.set_light_populated(false);
    }
}

}  // namespace cyane::world
