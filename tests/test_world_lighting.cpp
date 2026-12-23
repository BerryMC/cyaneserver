#include <cstdint>
#include <utility>

#include "cyane/core/bytes.hpp"
#include "cyane/world/anvil.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/chunk.hpp"
#include "cyane/world/chunk_codec.hpp"
#include "cyane/world/light_tables.hpp"
#include "cyane/world/nbt.hpp"
#include "cyane/world/world.hpp"
#include "test_framework.hpp"

using namespace cyane;
using world::ChunkPos;

namespace {

[[nodiscard]] std::uint8_t chunk_light(const world::Chunk& chunk, bool sky, std::size_t lx,
                                       int wy, std::size_t lz) {
    const auto* section = chunk.section(static_cast<std::size_t>(wy) / 16);
    if (section == nullptr) {
        return 0;
    }
    const auto& bytes = sky ? section->sky_light : section->block_light;
    if (bytes.size() != world::kLightArrayBytes) {
        return 0;
    }
    return world::nibble_get(
        bytes, world::section_index(lx, static_cast<std::size_t>(wy % 16), lz));
}

[[nodiscard]] std::uint8_t byte_nibble(ByteSpan bytes, std::size_t index) {
    if ((index >> 1) >= bytes.size()) {
        return 0;
    }
    const auto byte = std::to_integer<std::uint8_t>(bytes[index >> 1]);
    return (index & 1u) == 0 ? static_cast<std::uint8_t>(byte & 0x0Fu)
                             : static_cast<std::uint8_t>((byte >> 4) & 0x0Fu);
}

void skip_section_block_data(ByteReader& reader) {
    (void)*reader.u8();
    const auto palette_count = *reader.varint();
    for (std::int32_t i = 0; i < palette_count; ++i) {
        (void)*reader.varint();
    }
    const auto long_count = *reader.varint();
    reader.skip(static_cast<std::size_t>(long_count) * sizeof(std::uint64_t));
}

}  // namespace

CYANE_TEST(chunk_height_map_uses_light_opacity_and_invalidates) {
    world::Chunk chunk{ChunkPos{0, 0}};
    chunk.set_block(1, 4, 1, world::kStateStone);
    chunk.set_block(2, 40, 2, world::kStateStone);
    chunk.set_block(3, 60, 3, world::kStateLava);
    chunk.set_block(4, 5, 4, static_cast<std::uint16_t>(20 << 4));  // glass
    chunk.set_block(5, 20, 5, world::kStateOakLeaves);

    CYANE_CHECK_EQ(chunk.height_at(1, 1), 5);
    CYANE_CHECK_EQ(chunk.height_at(2, 2), 41);
    CYANE_CHECK_EQ(chunk.height_at(3, 3), 0);  // lava 不阻挡天光
    CYANE_CHECK_EQ(chunk.height_at(4, 4), 0);  // glass 不阻挡天光
    CYANE_CHECK_EQ(chunk.height_at(5, 5), 21);
    CYANE_CHECK_EQ(chunk.height_at(6, 6), 0);

    chunk.set_block(1, 10, 1, world::kStateStone);
    CYANE_CHECK_EQ(chunk.height_at(1, 1), 11);
    chunk.set_block(1, 10, 1, world::kStateAir);
    CYANE_CHECK_EQ(chunk.height_at(1, 1), 5);

    const auto map = chunk.height_map();
    CYANE_CHECK_EQ(map[1 * 16 + 1], 5);
    CYANE_CHECK_EQ(map[2 * 16 + 2], 41);
}

CYANE_TEST(flat_world_lit_chunk_has_skylight_and_no_blocklight) {
    world::World world;
    const ChunkPos pos{0, 0};
    const auto chunk = world.chunk_at_lit(pos);
    CYANE_CHECK(chunk.light_populated());
    const auto* section = chunk.section(0);
    CYANE_CHECK(section != nullptr);
    CYANE_CHECK_EQ(section->block_light.size(), world::kLightArrayBytes);
    CYANE_CHECK_EQ(section->sky_light.size(), world::kLightArrayBytes);

    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 4, 8), 15);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 5, 8), 15);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 3, 8), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 4, 8), 0);
    CYANE_CHECK_EQ(chunk.height_at(8, 8), 4);
    CYANE_CHECK_EQ(world.light_at(8, 4, 8), std::uint8_t{15});
    CYANE_CHECK_EQ(world.light_at(8, 2, 8), std::uint8_t{0});
}

CYANE_TEST(world_runtime_block_updates_sky_heightmap_and_light) {
    world::World world;
    (void)world.chunk_at_lit(ChunkPos{0, 0});
    CYANE_CHECK_EQ(world.light_at(8, 9, 8), std::uint8_t{15});

    world.set_block(8, 10, 8, world::kStateStone);
    auto chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK(chunk.light_populated());
    CYANE_CHECK_EQ(chunk.height_at(8, 8), 11);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 9, 8), 14);
    CYANE_CHECK_EQ(world.light_at(8, 9, 8), std::uint8_t{14});

    world.set_block(8, 10, 8, world::kStateAir);
    chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK_EQ(chunk.height_at(8, 8), 4);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 9, 8), 15);

    world.set_block(4, 5, 4, world::kStateGlowstone);
    chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK_EQ(chunk_light(chunk, true, 4, 5, 4), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 4, 5, 4), 15);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 5, 5, 4), 14);
    world.set_block(4, 5, 4, world::kStateAir);
    chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK_EQ(chunk_light(chunk, true, 4, 5, 4), 15);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 4, 5, 4), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 5, 5, 4), 0);
}

CYANE_TEST(world_runtime_torch_propagates_and_removes_block_light) {
    world::World world;
    (void)world.chunk_at_lit(ChunkPos{0, 0});
    CYANE_CHECK_EQ(world.light_at(8, 4, 8), std::uint8_t{15});

    world.set_block(8, 4, 8, world::kStateTorch);
    auto chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 4, 8), 14);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 9, 4, 8), 13);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 5, 8), 13);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 6, 8), 12);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 3, 8), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 4, 8), 15);

    world.set_block(8, 4, 8, world::kStateAir);
    chunk = world.chunk_at(ChunkPos{0, 0});
    CYANE_CHECK_EQ(chunk_light(chunk, false, 8, 4, 8), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, false, 9, 4, 8), 0);
    CYANE_CHECK_EQ(chunk_light(chunk, true, 8, 4, 8), 15);
}

CYANE_TEST(world_no_skylight_dimension_uses_block_light_only) {
    world::World world;
    world.set_hell_generator(42);
    CYANE_CHECK(!world.has_skylight());

    const ChunkPos pos{0, 0};
    world::Chunk chunk{pos};
    for (std::int32_t x = 0; x < world::kChunkSizeX; ++x) {
        for (std::int32_t z = 0; z < world::kChunkSizeZ; ++z) {
            chunk.set_block(static_cast<std::size_t>(x), 3, static_cast<std::size_t>(z),
                            world::kStateStone);
        }
    }
    chunk.set_block(4, 4, 4, world::kStateTorch);
    world.load_chunk(pos, std::move(chunk));

    CYANE_CHECK_EQ(world.light_at(4, 4, 4), std::uint8_t{14});
    CYANE_CHECK_EQ(world.light_at(5, 4, 4), std::uint8_t{13});
    CYANE_CHECK_EQ(world.light_at(0, 20, 0), std::uint8_t{0});
    const auto loaded = world.chunk_at(pos);
    CYANE_CHECK(loaded.section(0) != nullptr);
    CYANE_CHECK(loaded.section(0)->sky_light.empty());
    CYANE_CHECK_EQ(chunk_light(loaded, false, 5, 4, 4), 13);
}

CYANE_TEST(anvil_round_trips_light_arrays_and_light_populated) {
    const ChunkPos pos{1, -2};
    world::Chunk chunk{pos};
    chunk.set_block_state(pos.world_x() + 3, 4, pos.world_z() + 5, world::kStateStone);
    auto* section = chunk.section(0);
    CYANE_CHECK(section != nullptr);
    section->block_light.assign(world::kLightArrayBytes, 0);
    section->sky_light.assign(world::kLightArrayBytes, 0);
    const auto index = world::section_index(3, 4, 5);
    world::nibble_set(section->block_light, index, 11);
    world::nibble_set(section->sky_light, index, 13);
    chunk.set_light_populated(true);

    const auto encoded = world::encode_chunk(pos, chunk, {});
    CYANE_CHECK(encoded.has_value());
    const auto parsed = world::nbt::parse(ByteSpan{*encoded});
    CYANE_CHECK(parsed.has_value());
    const auto* level = parsed->find("Level");
    CYANE_CHECK(level != nullptr);
    CYANE_CHECK_EQ(level->find("LightPopulated")->scalar(), std::int64_t{1});
    const auto* height = level->find("HeightMap")->get_if<std::vector<std::int32_t>>();
    CYANE_CHECK(height != nullptr);
    CYANE_CHECK_EQ((*height)[5 * 16 + 3], 5);

    const auto decoded = world::decode_chunk(ByteSpan{*encoded});
    CYANE_CHECK(decoded.has_value());
    CYANE_CHECK(decoded->chunk.light_populated());
    CYANE_CHECK_EQ(chunk_light(decoded->chunk, false, 3, 4, 5), 11);
    CYANE_CHECK_EQ(chunk_light(decoded->chunk, true, 3, 4, 5), 13);
    CYANE_CHECK_EQ(decoded->chunk.height_at(3, 5), 5);
}

CYANE_TEST(anvil_merged_save_writes_light_and_heightmap_when_lit) {
    const ChunkPos pos{2, 2};
    world::Chunk source{pos};
    source.set_block_state(pos.world_x() + 1, 2, pos.world_z() + 1, world::kStateStone);
    const auto source_nbt = world::encode_chunk(pos, source, {});
    CYANE_CHECK(source_nbt.has_value());

    world::Chunk updated{pos};
    updated.set_block_state(pos.world_x() + 2, 3, pos.world_z() + 2, world::kStateStone);
    auto* section = updated.section(0);
    CYANE_CHECK(section != nullptr);
    section->block_light.assign(world::kLightArrayBytes, 0);
    section->sky_light.assign(world::kLightArrayBytes, 0);
    const auto index = world::section_index(2, 3, 2);
    world::nibble_set(section->block_light, index, 9);
    world::nibble_set(section->sky_light, index, 15);
    updated.set_light_populated(true);

    const auto merged =
        world::encode_chunk_merged(pos, updated, {}, ByteSpan{*source_nbt});
    CYANE_CHECK(merged.has_value());
    const auto parsed = world::nbt::parse(ByteSpan{*merged});
    CYANE_CHECK(parsed.has_value());
    const auto* level = parsed->find("Level");
    CYANE_CHECK(level != nullptr);
    CYANE_CHECK_EQ(level->find("LightPopulated")->scalar(), std::int64_t{1});
    const auto* height = level->find("HeightMap")->get_if<std::vector<std::int32_t>>();
    CYANE_CHECK(height != nullptr);
    CYANE_CHECK_EQ((*height)[2 * 16 + 2], 4);
    CYANE_CHECK_EQ((*height)[1 * 16 + 1], 0);

    const auto decoded = world::decode_chunk(ByteSpan{*merged});
    CYANE_CHECK(decoded.has_value());
    CYANE_CHECK(decoded->chunk.light_populated());
    CYANE_CHECK_EQ(chunk_light(decoded->chunk, false, 2, 3, 2), 9);
    CYANE_CHECK_EQ(chunk_light(decoded->chunk, true, 2, 3, 2), 15);
}

CYANE_TEST(chunk_codec_emits_real_light_and_omits_nether_skylight) {
    world::Section section;
    section.states.assign(world::kSectionBlockCount, world::kStateAir);
    section.states[world::section_index(0, 0, 0)] = world::kStateStone;
    section.block_light.assign(world::kLightArrayBytes, 0);
    section.sky_light.assign(world::kLightArrayBytes, 0);
    const auto index = world::section_index(5, 6, 7);
    world::nibble_set(section.block_light, index, 11);
    world::nibble_set(section.sky_light, index, 9);

    ByteWriter with_sky;
    world::detail::write_section(with_sky, section, true);
    ByteReader reader{with_sky.data()};
    skip_section_block_data(reader);
    const auto block_light = reader.bytes(world::kLightArrayBytes);
    CYANE_CHECK(block_light.has_value());
    CYANE_CHECK_EQ(byte_nibble(*block_light, index), 11);
    const auto sky_light = reader.bytes(world::kLightArrayBytes);
    CYANE_CHECK(sky_light.has_value());
    CYANE_CHECK_EQ(byte_nibble(*sky_light, index), 9);
    CYANE_CHECK_EQ(reader.remaining(), std::size_t{0});

    ByteWriter without_sky;
    world::detail::write_section(without_sky, section, false);
    ByteReader nether_reader{without_sky.data()};
    skip_section_block_data(nether_reader);
    const auto nether_block = nether_reader.bytes(world::kLightArrayBytes);
    CYANE_CHECK(nether_block.has_value());
    CYANE_CHECK_EQ(byte_nibble(*nether_block, index), 11);
    CYANE_CHECK_EQ(nether_reader.remaining(), std::size_t{0});
}
