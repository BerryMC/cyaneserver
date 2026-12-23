#include "cyane/world/world.hpp"

#include <memory>
#include <utility>

#include "cyane/world/chunk_generator.hpp"
#include "cyane/world/dim_generators.hpp"
#include "cyane/world/gen_end_podium.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/light_engine.hpp"

namespace cyane::world {

World::World() = default;
World::~World() = default;

std::size_t World::dungeon_success() const {
    return generator_ ? generator_->dungeon_success() : 0;
}

void World::set_generator(std::uint64_t seed, std::filesystem::path structure_dir) {
    std::lock_guard<std::mutex> lock{mutex_};
    generator_ = std::make_unique<gen::ChunkGeneratorOverworld>(seed);
    if (!structure_dir.empty()) {
        generator_->set_structure_dir(std::move(structure_dir));
    }
    has_skylight_ = true;
    reset_light_state_locked();
}

void World::set_hell_generator(std::uint64_t seed) {
    std::lock_guard<std::mutex> lock{mutex_};
    hell_generator_ = std::make_unique<gen::ChunkGeneratorHell>(seed);
    generator_.reset();
    has_skylight_ = false;
    reset_light_state_locked();
}

void World::set_end_generator(std::uint64_t seed) {
    std::lock_guard<std::mutex> lock{mutex_};
    end_generator_ = std::make_unique<gen::ChunkGeneratorEnd>(
        static_cast<std::int64_t>(seed), end_structure_dir_);
    generator_.reset();
    has_skylight_ = false;
    reset_light_state_locked();
}

void World::activate_end_exit_portal() {
    gen::BlockTarget target{
        .get = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
            return block_at(wx, wy, wz);
        },
        .set = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
            set_block(wx, wy, wz, state);
        }};
    (void)gen::generate_end_podium(target, 0, 64, 0, true);
}

void World::populate_one_locked(World::StoredChunk& stored) {
    if (!generator_ || hell_generator_ != nullptr || end_generator_ != nullptr ||
        stored.chunk.terrain_populated()) {
        return;
    }
    stored.chunk.set_terrain_populated(true);
    auto* self = &stored;
    stored.chunk.set_spill_writer(
        [this, self](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
            const auto pos = ChunkPos::from_world(wx, wz);
            if (!pos) {
                return;
            }
            auto* target = find_locked(*pos);
            if (target == nullptr) {
                ++spill_dropped_;
                return;
            }
            target->chunk.set_block_state(wx, wy, wz, state);
            target->chunk.set_light_populated(false);
            target->light_ready = false;
            target->dirty = true;
            ++spill_written_;
            (void)self;
        });
    gen::LootChestFn* loot_sink = loot_chest_fn_ ? &loot_chest_fn_ : nullptr;
    gen::LootSinkScope loot_scope{loot_sink};
    gen::DungeonTarget dungeon_target{
        .get = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
            if (wy < 0 || wy >= kChunkSizeY) {
                return kStateAir;
            }
            const auto pos = ChunkPos::from_world(wx, wz);
            if (!pos) {
                return kStateAir;
            }
            auto* sc = find_locked(*pos);
            if (sc == nullptr) {
                return kStateAir;
            }
            return sc->chunk.block_at(static_cast<std::size_t>(wx - pos->world_x()), wy,
                                      static_cast<std::size_t>(wz - pos->world_z()));
        },
        .set = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
            const auto pos = ChunkPos::from_world(wx, wz);
            if (!pos) {
                return;
            }
            auto* sc = find_locked(*pos);
            if (sc == nullptr) {
                return;
            }
            sc->chunk.set_block_state(wx, wy, wz, state);
            sc->chunk.set_light_populated(false);
            sc->light_ready = false;
            sc->dirty = true;
        }};
    generator_->populate(stored.chunk.pos().x, stored.chunk.pos().z, stored.chunk,
                         &dungeon_target);
    stored.chunk.clear_spill_writer();
    stored.dirty = true;
}

void World::populate_cascade_locked(ChunkPos pos) {
    auto* north = find_locked(ChunkPos{pos.x, pos.z - 1});
    auto* east = find_locked(ChunkPos{pos.x + 1, pos.z});
    auto* south = find_locked(ChunkPos{pos.x, pos.z + 1});
    auto* west = find_locked(ChunkPos{pos.x - 1, pos.z});
    if (east != nullptr && south != nullptr &&
        find_locked(ChunkPos{pos.x + 1, pos.z + 1}) != nullptr) {
        if (auto* self = find_locked(pos); self != nullptr) {
            populate_one_locked(*self);
        }
    }
    if (west != nullptr && south != nullptr &&
        find_locked(ChunkPos{pos.x - 1, pos.z + 1}) != nullptr) {
        populate_one_locked(*west);
    }
    if (north != nullptr && east != nullptr &&
        find_locked(ChunkPos{pos.x + 1, pos.z - 1}) != nullptr) {
        populate_one_locked(*north);
    }
    if (north != nullptr && west != nullptr) {
        if (auto* north_west = find_locked(ChunkPos{pos.x - 1, pos.z - 1});
            north_west != nullptr) {
            populate_one_locked(*north_west);
        }
    }
}

World::StoredChunk& World::ensure_terrain_locked(ChunkPos pos) {
    const auto key = chunk_key(pos);
    if (auto it = chunks_.find(key); it != chunks_.end()) {
        return *it->second;
    }
    if (loader_) {
        Chunk loaded{pos};
        Bytes source;
        if (loader_(pos, loaded, source)) {
            auto sc = std::make_shared<StoredChunk>();
            sc->chunk = std::move(loaded);
            sc->chunk.set_terrain_populated(true);
            sc->source_nbt = std::move(source);
            sc->dirty = false;
            sc->light_ready = sc->chunk.light_populated();
            return *chunks_.emplace(key, std::move(sc)).first->second;
        }
    }
    if (generator_ || hell_generator_ || end_generator_) {
        auto sc = std::make_shared<StoredChunk>();
        if (hell_generator_) {
            world::Chunk chunk{pos};
            gen::LootChestFn* sink = loot_chest_fn_ ? &loot_chest_fn_ : nullptr;
            gen::LootSinkScope loot_scope{sink};
            hell_generator_->generate(pos.x, pos.z, chunk);
            sc->chunk = std::move(chunk);
        } else if (end_generator_) {
            world::Chunk chunk{pos};
            gen::LootChestFn* sink = loot_chest_fn_ ? &loot_chest_fn_ : nullptr;
            gen::LootSinkScope loot_scope{sink};
            end_generator_->generate(pos.x, pos.z, chunk);
            sc->chunk = std::move(chunk);
        } else {
            sc->chunk = generator_->generate(pos.x, pos.z);
        }
        sc->dirty = true;
        return *chunks_.emplace(key, std::move(sc)).first->second;
    }
    auto sc = std::make_shared<StoredChunk>();
    sc->chunk = materialize_flat(pos);
    return *chunks_.emplace(key, std::move(sc)).first->second;
}

}  // namespace cyane::world
