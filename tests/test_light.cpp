#include "test_framework.hpp"

#include <array>
#include <cstdint>
#include <unordered_map>

#include "cyane/world/light_engine.hpp"

namespace {

using cyane::world::LightAccess;
using cyane::world::LightArray;
using cyane::world::LightEngine;
using cyane::world::LightPos;
using cyane::world::LightType;

struct FakeWorld {
    std::unordered_map<std::int64_t, std::uint16_t> blocks;
    std::unordered_map<std::int64_t, std::uint8_t> sky;
    std::unordered_map<std::int64_t, std::uint8_t> block_light;
    std::int32_t min_y{};
    std::int32_t max_y{32};
    std::uint32_t sky_queries{};

    [[nodiscard]] static std::int64_t key(LightPos pos) noexcept {
        return cyane::world::pack_block_pos(pos.x, pos.y, pos.z);
    }

    [[nodiscard]] std::uint16_t block(LightPos pos) const noexcept {
        const auto iter = blocks.find(key(pos));
        return iter == blocks.end() ? cyane::world::kStateAir : iter->second;
    }

    [[nodiscard]] std::uint8_t light(LightType type, LightPos pos) const noexcept {
        const auto& values = type == LightType::Sky ? sky : block_light;
        const auto iter = values.find(key(pos));
        return iter == values.end() ? 0 : iter->second;
    }

    bool set_light(LightType type, LightPos pos, std::uint8_t value) {
        auto& values = type == LightType::Sky ? sky : block_light;
        const auto k = key(pos);
        if (value == 0) {
            values.erase(k);
        } else {
            values[k] = value;
        }
        return true;
    }

    [[nodiscard]] bool can_see_sky(LightPos pos) {
        ++sky_queries;
        for (std::int32_t y = max_y; y-- > min_y;) {
            if (cyane::world::light_opacity(block({pos.x, y, pos.z})) > 0) {
                return pos.y > y;
            }
        }
        return true;
    }

    [[nodiscard]] LightAccess access() {
        return {
            .block_state = [this](LightPos pos) { return block(pos); },
            .get_light = [this](LightType type, LightPos pos) { return light(type, pos); },
            .set_light = [this](LightType type, LightPos pos, std::uint8_t value) {
                return set_light(type, pos, value);
            },
            .can_see_sky = [this](LightPos pos) { return can_see_sky(pos); },
        };
    }

    void set_block(LightPos pos, std::uint16_t state) {
        blocks[key(pos)] = state;
    }
};

void process_all(LightEngine& engine) {
    std::size_t rounds = 0;
    while (engine.has_pending_work() && rounds++ < 100) {
        (void)engine.process(100000);
    }
}

}  // namespace

CYANE_TEST(light_array_matches_vanilla_nibble_layout) {
    LightArray array;
    CYANE_CHECK_EQ(array.data().size(), std::size_t{2048});
    CYANE_CHECK_EQ(LightArray::index(3, 2, 1), std::size_t{0x213});
    CYANE_CHECK_EQ(LightArray::index(15, 15, 15), std::size_t{4095});

    array.set(0, 0, 0, 0x0B);
    array.set(1, 0, 0, 0x04);
    CYANE_CHECK_EQ(array.data()[0], std::uint8_t{0x4B});
    CYANE_CHECK_EQ(array.get(0, 0, 0), std::uint8_t{0x0B});
    CYANE_CHECK_EQ(array.get(1, 0, 0), std::uint8_t{0x04});

    array.set(15, 15, 15, 0x1F);
    CYANE_CHECK_EQ(array.get_index(4095), std::uint8_t{0x0F});
    array.fill(0x1A);
    CYANE_CHECK_EQ(array.data()[0], std::uint8_t{0xAA});
    CYANE_CHECK_EQ(array.data()[2047], std::uint8_t{0xAA});
    CYANE_CHECK_EQ(array.get(0, 0, 0), std::uint8_t{0x0A});
    array.set(16, 0, 0, 7);
    CYANE_CHECK_EQ(array.get(16, 0, 0), std::uint8_t{0});
}

CYANE_TEST(light_tables_cover_vanilla_transparency_and_emitters) {
    using cyane::world::kLightOpacityByBlock;
    using cyane::world::light_emission;
    using cyane::world::light_opacity;

    CYANE_CHECK_EQ(kLightOpacityByBlock.size(), std::size_t{256});
    for (const std::uint8_t value : kLightOpacityByBlock) {
        CYANE_CHECK(value <= 15);
    }

    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateAir), std::uint8_t{0});
    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateWater), std::uint8_t{3});
    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateLava), std::uint8_t{0});
    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateOakLeaves), std::uint8_t{1});
    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateIce), std::uint8_t{3});
    CYANE_CHECK_EQ(light_opacity(95 << 4), std::uint8_t{0});
    CYANE_CHECK_EQ(light_opacity(160 << 4), std::uint8_t{0});
    CYANE_CHECK_EQ(light_opacity(cyane::world::kStateStone), std::uint8_t{15});
    CYANE_CHECK_EQ(light_opacity(78 << 4), std::uint8_t{0});
    CYANE_CHECK_EQ(light_opacity(44 << 4), std::uint8_t{15});
    CYANE_CHECK_EQ(light_opacity(212 << 4), std::uint8_t{3});
    CYANE_CHECK_EQ(light_opacity(65535), std::uint8_t{15});

    CYANE_CHECK_EQ(light_emission(cyane::world::kStateTorch), std::uint8_t{14});
    CYANE_CHECK_EQ(light_emission(cyane::world::kStateGlowstone), std::uint8_t{15});
    CYANE_CHECK_EQ(light_emission(cyane::world::kStateLava), std::uint8_t{15});
    CYANE_CHECK_EQ(light_emission(198 << 4), std::uint8_t{14});
    CYANE_CHECK_EQ(light_emission(213 << 4), std::uint8_t{3});
    CYANE_CHECK_EQ(light_emission(138 << 4), std::uint8_t{15});
    CYANE_CHECK_EQ(light_emission(cyane::world::kStateStone), std::uint8_t{0});
}

CYANE_TEST(skylight_column_applies_vanilla_opacity_and_transmission) {
    FakeWorld world;
    world.min_y = 0;
    world.max_y = 8;
    world.set_block({4, 4, 4}, cyane::world::kStateWater);
    LightEngine engine{world.access(), true, 0, 8};

    engine.generate_skylight_column(4, 4);
    CYANE_CHECK_EQ(world.light(LightType::Sky, {4, 7, 4}), std::uint8_t{15});
    CYANE_CHECK_EQ(world.light(LightType::Sky, {4, 5, 4}), std::uint8_t{15});
    CYANE_CHECK_EQ(world.light(LightType::Sky, {4, 4, 4}), std::uint8_t{12});
    CYANE_CHECK_EQ(world.light(LightType::Sky, {4, 3, 4}), std::uint8_t{11});
    CYANE_CHECK_EQ(world.light(LightType::Sky, {4, 0, 4}), std::uint8_t{8});
    process_all(engine);

    FakeWorld enclosed;
    enclosed.min_y = 0;
    enclosed.max_y = 8;
    for (int x = -12; x <= 20; ++x) {
        for (int z = -12; z <= 20; ++z) {
            enclosed.set_block({x, 4, z}, cyane::world::kStateStone);
        }
    }
    LightEngine enclosed_engine{enclosed.access(), true, 0, 8};
    enclosed_engine.generate_skylight_column(4, 4);
    process_all(enclosed_engine);
    CYANE_CHECK_EQ(enclosed.light(LightType::Sky, {4, 4, 4}), std::uint8_t{0});
    CYANE_CHECK_EQ(enclosed.light(LightType::Sky, {4, 0, 4}), std::uint8_t{0});
}

CYANE_TEST(block_light_propagates_with_unit_air_attenuation_and_stops_at_opaque_blocks) {
    FakeWorld world;
    world.min_y = -8;
    world.max_y = 9;
    const LightPos source{15, 0, 8};
    world.set_block(source, cyane::world::kStateTorch);
    world.set_block({16, 0, 8}, cyane::world::kStateStone);
    LightEngine engine{world.access(), false, -8, 9};

    engine.relight_block(source);
    process_all(engine);
    CYANE_CHECK_EQ(world.light(LightType::Block, source), std::uint8_t{14});
    CYANE_CHECK_EQ(world.light(LightType::Block, {16, 0, 8}), std::uint8_t{0});
    CYANE_CHECK_EQ(world.light(LightType::Block, {15, 0, 9}), std::uint8_t{13});
    CYANE_CHECK_EQ(world.light(LightType::Sky, source), std::uint8_t{0});
}

CYANE_TEST(removing_a_point_source_recomputes_and_keeps_queue_work) {
    FakeWorld world;
    world.set_block({4, 4, 4}, cyane::world::kStateTorch);
    world.set_block({8, 4, 4}, cyane::world::kStateGlowstone);
    LightEngine engine{world.access(), false, 0, 32};

    engine.relight_block({4, 4, 4});
    process_all(engine);
    CYANE_CHECK_EQ(world.light(LightType::Block, {5, 4, 4}), std::uint8_t{13});
    CYANE_CHECK_EQ(world.light(LightType::Block, {7, 4, 4}), std::uint8_t{14});

    world.set_block({4, 4, 4}, cyane::world::kStateAir);
    engine.relight_block({4, 4, 4});
    CYANE_CHECK(engine.has_pending_work());
    CYANE_CHECK_EQ(engine.process(0), std::size_t{0});
    CYANE_CHECK(engine.has_pending_work());
    (void)engine.process(1);
    CYANE_CHECK(engine.has_pending_work());
    process_all(engine);
    CYANE_CHECK_EQ(world.light(LightType::Block, {5, 4, 4}), std::uint8_t{12});
    CYANE_CHECK_EQ(world.light(LightType::Block, {4, 4, 4}), std::uint8_t{11});
}

CYANE_TEST(light_callbacks_cross_chunk_boundaries_in_world_coordinates) {
    FakeWorld world;
    world.set_block({15, 4, 0}, cyane::world::kStateTorch);
    LightEngine engine{world.access(), false, 0, 32};

    engine.relight_block({15, 4, 0});
    process_all(engine);
    CYANE_CHECK_EQ(world.light(LightType::Block, {16, 4, 0}), std::uint8_t{13});
    CYANE_CHECK_EQ(world.block({16, 4, 0}), cyane::world::kStateAir);
}

CYANE_TEST(no_skylight_dimension_skips_all_sky_work_and_callbacks) {
    FakeWorld world;
    LightAccess access{
        .block_state = [&world](LightPos pos) { return world.block(pos); },
        .get_light = [&world](LightType type, LightPos pos) { return world.light(type, pos); },
        .set_light = [&world](LightType type, LightPos pos, std::uint8_t value) {
            return world.set_light(type, pos, value);
        },
        .can_see_sky = {},
    };
    LightEngine engine{std::move(access), false, 0, 32};

    engine.generate_skylight_column(0, 0);
    engine.queue_light(LightType::Sky, {0, 8, 0});
    CYANE_CHECK_EQ(engine.process(100), std::size_t{0});
    CYANE_CHECK(!engine.has_pending_work());
    CYANE_CHECK_EQ(world.sky_queries, std::uint32_t{0});

    engine.relight_block({0, 8, 0});
    CYANE_CHECK(engine.has_pending_work());
    (void)engine.process(100);
    CYANE_CHECK(world.sky.empty());
    CYANE_CHECK_EQ(world.sky_queries, std::uint32_t{0});
}
