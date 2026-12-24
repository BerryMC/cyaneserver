#include <cstdint>

#include "cyane/net/block_ticks.hpp"
#include "cyane/net/player_hub.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/redstone_runtime.hpp"
#include "cyane/world/world.hpp"
#include "test_framework.hpp"

using namespace cyane;

namespace {

[[nodiscard]] constexpr std::uint16_t state(std::int32_t id, std::int32_t meta = 0) {
    return static_cast<std::uint16_t>((id << 4) | (meta & 0x0F));
}

[[nodiscard]] std::uint8_t wire_power(world::World& world, std::int32_t x, std::int32_t y,
                                      std::int32_t z) {
    return static_cast<std::uint8_t>(world::state_meta(world.block_at(x, y, z)));
}

[[nodiscard]] std::uint16_t block_state(world::World& world, std::int32_t x, std::int32_t y,
                                        std::int32_t z) {
    return world.block_at(x, y, z);
}

}  // namespace

CYANE_TEST(redstone_wire_propagates_from_source_and_clears) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    for (std::int32_t x = 2; x <= 6; ++x) {
        world.set_block(x, 64, 0, state(55));
    }
    world.set_block(1, 64, 0, state(152));
    (void)runtime.tick();
    for (std::int32_t i = 0; i < 5; ++i) {
        CYANE_CHECK_EQ(wire_power(world, 2 + i, 64, 0), static_cast<std::uint8_t>(15 - i));
    }
    CYANE_CHECK(runtime.tick().empty());

    world.set_block(1, 64, 0, world::kStateAir);
    const auto changes = runtime.tick();
    CYANE_CHECK(!changes.empty());
    for (std::int32_t x = 2; x <= 6; ++x) {
        CYANE_CHECK_EQ(wire_power(world, x, 64, 0), std::uint8_t{0});
    }
    CYANE_CHECK(runtime.tick().empty());
}

CYANE_TEST(redstone_lever_strong_power_drives_wire_and_lamp_with_delay) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, world::kStateStone);
    world.set_block(0, 65, 0, state(69, 5));
    world.set_block(1, 64, 0, state(55));
    world.set_block(1, 65, 0, state(123));
    (void)runtime.tick();
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 0), std::uint8_t{0});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 65, 0)), std::uint16_t{123});

    world.set_block(0, 65, 0, state(69, 5 | 8));
    (void)runtime.tick();
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 0), std::uint8_t{15});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 65, 0)), std::uint16_t{124});

    world.set_block(0, 65, 0, state(69, 5));
    (void)runtime.tick();
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 0), std::uint8_t{0});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 65, 0)), std::uint16_t{124});
    for (int i = 0; i < 3; ++i) {
        (void)runtime.tick();
        CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 65, 0)), std::uint16_t{124});
    }
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 65, 0)), std::uint16_t{123});
    CYANE_CHECK(runtime.tick().empty());
}

CYANE_TEST(redstone_torch_inverts_support_power_with_delay) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, world::kStateStone);
    world.set_block(0, 65, 0, state(76, 5));
    world.set_block(0, 66, 0, state(55));
    world.set_block(1, 64, 0, state(69, 1));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
    CYANE_CHECK_EQ(wire_power(world, 0, 66, 0), std::uint8_t{15});

    world.set_block(1, 64, 0, state(69, 1 | 8));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
    CYANE_CHECK_EQ(wire_power(world, 0, 66, 0), std::uint8_t{15});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
    CYANE_CHECK_EQ(wire_power(world, 0, 66, 0), std::uint8_t{0});

    world.set_block(1, 64, 0, state(69, 1));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
    CYANE_CHECK_EQ(wire_power(world, 0, 66, 0), std::uint8_t{15});
}

CYANE_TEST(redstone_doors_trapdoor_fence_gate_react_and_keep_manual_state) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(2, 64, 0, state(64, 0));
    world.set_block(2, 65, 0, state(64, 0x8));
    world.set_block(1, 64, 0, state(152));
    world.set_block(2, 64, 2, state(96, 0));
    world.set_block(1, 64, 2, state(152));
    world.set_block(2, 64, 4, state(107, 0));
    world.set_block(1, 64, 4, state(152));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)) & 0x0F, 0x04);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 65, 0)) & 0x0F, 0x0A);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 2)) & 0x0F, 0x04);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 4)) & 0x0F, 0x0C);

    world.set_block(1, 64, 0, world::kStateAir);
    world.set_block(1, 64, 2, world::kStateAir);
    world.set_block(1, 64, 4, world::kStateAir);
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)) & 0x0F, 0x00);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 65, 0)) & 0x0F, 0x08);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 2)) & 0x0F, 0x00);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 4)) & 0x0F, 0x00);

    // 手动开门/活板门/栅栏门：无电时无关邻居更新不应覆盖手动状态
    world.set_block(2, 64, 0, state(64, 0x04));
    world.set_block(2, 64, 2, state(96, 0x04));
    world.set_block(2, 64, 4, state(107, 0x04));
    world.set_block(0, 64, 0, world::kStateStone);
    world.set_block(0, 64, 2, world::kStateStone);
    world.set_block(0, 64, 4, world::kStateStone);
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)) & 0x0F, 0x04);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 2)) & 0x0F, 0x04);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 4)) & 0x0F, 0x04);
}

CYANE_TEST(redstone_neighbor_budget_converges_over_ticks) {
    world::World world;
    world::RedstoneRuntime::Config config;
    config.neighbor_budget = 1;
    world::RedstoneRuntime runtime{world, config};
    for (std::int32_t x = 2; x <= 6; ++x) {
        world.set_block(x, 64, 0, state(55));
    }
    world.set_block(1, 64, 0, state(152));
    (void)runtime.tick();
    CYANE_CHECK(runtime.pending_neighbor_updates() > 0);
    for (int i = 0; i < 200 && runtime.pending_neighbor_updates() > 0; ++i) {
        (void)runtime.tick();
    }
    CYANE_CHECK_EQ(runtime.pending_neighbor_updates(), std::size_t{0});
    for (std::int32_t i = 0; i < 5; ++i) {
        CYANE_CHECK_EQ(wire_power(world, 2 + i, 64, 0), static_cast<std::uint8_t>(15 - i));
    }
    CYANE_CHECK(runtime.tick().empty());
}

CYANE_TEST(redstone_button_release_rescheduled_through_block_ticks) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    net::BlockTicks block_ticks;
    net::PlayerHub hub;
    world.set_block(0, 64, 0, state(77, 5));
    world.set_block(1, 64, 0, state(123));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{123});

    world.set_block(0, 64, 0, state(77, 5 | 8));
    block_ticks.schedule_button_release(0, 64, 0, 1000);
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{124});

    block_ticks.tick(1000, world, hub, 8);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 0, 64, 0)) & 0x08, 0);
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{124});
    for (int i = 0; i < 3; ++i) {
        (void)runtime.tick();
        CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{124});
    }
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{123});
}
