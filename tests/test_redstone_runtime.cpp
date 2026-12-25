#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "cyane/net/block_ticks.hpp"
#include "cyane/net/player_hub.hpp"
#include "cyane/world/block_drops.hpp"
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

void tick_times(world::RedstoneRuntime& runtime, int count) {
    for (int i = 0; i < count; ++i) {
        (void)runtime.tick();
    }
}

[[nodiscard]] std::uint8_t meta_at(world::World& world, std::int32_t x, std::int32_t y,
                                   std::int32_t z) {
    return static_cast<std::uint8_t>(world::state_meta(world.block_at(x, y, z)));
}

[[nodiscard]] world::RedstoneEntitySample item_entity(double x, double y, double z) {
    world::RedstoneEntitySample sample;
    sample.x = x;
    sample.y = y;
    sample.z = z;
    sample.width = 0.25F;
    sample.height = 0.25F;
    sample.living = false;
    return sample;
}

[[nodiscard]] world::RedstoneEntitySample mob_entity(double x, double y, double z) {
    world::RedstoneEntitySample sample;
    sample.x = x;
    sample.y = y;
    sample.z = z;
    sample.width = 0.6F;
    sample.height = 1.8F;
    sample.living = true;
    return sample;
}

[[nodiscard]] world::RedstoneTickInput make_env(
    std::span<const world::RedstoneEntitySample> entities, std::int64_t total_world_time,
    std::int64_t world_time = 6000, std::int32_t sky_subtracted = 0) {
    world::RedstoneTickInput input;
    input.entities = entities;
    input.total_world_time = total_world_time;
    input.world_time = world_time;
    input.skylight_subtracted = sky_subtracted;
    input.environment = true;
    return input;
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

CYANE_TEST(redstone_repeater_delays_on_and_off) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(1, 64, 0, state(93, 1));  // 朝西（输入 x=0，输出 x=2），1 档延迟
    world.set_block(2, 64, 0, state(55));
    world.set_block(3, 64, 0, state(55));
    (void)runtime.tick();
    world.set_block(0, 64, 0, state(152));
    (void)runtime.tick();  // 断电→来电：按档位延迟 2 tick
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{15});
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{14});

    world.set_block(0, 64, 0, world::kStateAir);
    (void)runtime.tick();  // 断电：按档位延迟 2 tick
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{0});
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{0});
}

CYANE_TEST(redstone_repeater_delay_property_and_locking) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    // 2 档延迟 = 4 tick；输入来自 x=0，输出 x=2
    world.set_block(1, 64, 0, state(93, 1 | 0x4));
    world.set_block(2, 64, 0, state(55));
    (void)runtime.tick();
    world.set_block(0, 64, 0, state(152));
    tick_times(runtime, 3);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{15});

    // 锁定：中继器 A 被南侧朝北输出の中继器 B 锁定，输入变化不响应
    world::World locked_world;
    world::RedstoneRuntime locked{locked_world};
    locked_world.set_block(0, 64, 0, state(152));
    locked_world.set_block(1, 64, 0, state(93, 1));  // A：朝西，输出东
    locked_world.set_block(1, 64, 1, state(94, 0));  // B：朝南，输出北 → 锁 A
    locked_world.set_block(1, 64, 2, state(152));   // B 的输入
    locked_world.set_block(2, 64, 0, state(55));
    tick_times(locked, 4);
    CYANE_CHECK_EQ(world::block_id(block_state(locked_world, 1, 64, 0)), std::uint16_t{93});
    CYANE_CHECK_EQ(wire_power(locked_world, 2, 64, 0), std::uint8_t{0});

    locked_world.set_block(1, 64, 2, world::kStateAir);  // B 断电，2 tick 后解锁 A
    tick_times(locked, 3);
    CYANE_CHECK_EQ(world::block_id(block_state(locked_world, 1, 64, 0)), std::uint16_t{93});
    tick_times(locked, 2);
    CYANE_CHECK_EQ(world::block_id(block_state(locked_world, 1, 64, 0)), std::uint16_t{94});
    CYANE_CHECK_EQ(wire_power(locked_world, 2, 64, 0), std::uint8_t{15});
}

CYANE_TEST(redstone_repeater_pulse_extension) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(1, 64, 0, state(93, 1 | 0x4));  // 4 tick 档
    world.set_block(2, 64, 0, state(55));
    (void)runtime.tick();  // 首次：未激活
    world.set_block(0, 64, 0, state(152));
    (void)runtime.tick();  // 计划 4 tick 后开启
    world.set_block(0, 64, 0, world::kStateAir);
    tick_times(runtime, 4);  // 到 4 tick 时输入已撤销
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{15});
    tick_times(runtime, 3);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    tick_times(runtime, 1);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{0});
}

CYANE_TEST(redstone_comparator_compare_subtract_and_delay) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(2, 64, 0, state(149, 1));  // 朝西：输入 x=1，输出 x=3
    world.set_block(3, 64, 0, state(55));
    world.set_block(4, 64, 0, state(55));
    (void)runtime.tick();
    world.set_block(1, 64, 0, state(55));
    world.set_block(0, 64, 0, state(152));
    (void)runtime.tick();  // 计划 2 tick 后更新
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 0)), std::uint16_t{149});
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{0});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 0)), std::uint16_t{149});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)), 0x09);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{15});
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 0), std::uint8_t{14});

    // 侧输入（南侧线链）10 格：比较模式忽略侧输入
    for (std::int32_t z = 1; z <= 6; ++z) {
        world.set_block(2, 64, z, state(55));
    }
    world.set_block(2, 64, 7, state(152));
    tick_times(runtime, 4);
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 1), std::uint8_t{10});
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)), 0x09);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{15});
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 0), std::uint8_t{14});

    // 切换减法模式：15 - 10 = 5，输出线收到 5/4
    world.set_block(2, 64, 0, state(149, 0x0D));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)), 0x0D);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{5});
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 0), std::uint8_t{4});

    // 撤掉侧输入后回到 15
    world.set_block(2, 64, 7, world::kStateAir);
    tick_times(runtime, 8);
    CYANE_CHECK_EQ(world::state_meta(block_state(world, 2, 64, 0)), 0x0D);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 0), std::uint8_t{15});
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 0), std::uint8_t{14});
}

CYANE_TEST(redstone_torch_burns_out_after_eight_fast_toggles) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, world::kStateStone);
    world.set_block(0, 65, 0, state(76, 5));
    world.set_block(1, 64, 0, state(69, 1));  // 支撑在石头（西侧）
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});

    for (int cycle = 0; cycle < 8; ++cycle) {
        world.set_block(1, 64, 0, state(69, 1 | 8));
        tick_times(runtime, 3);
        CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
        world.set_block(1, 64, 0, state(69, 1));
        tick_times(runtime, 3);
        if (cycle < 7) {
            CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
        }
    }
    // 第 8 次熄灭后烧毁：即使支撑失电也保持熄灭
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
    tick_times(runtime, 5);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{75});
    // 160 tick 后恢复点亮
    tick_times(runtime, 170);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 65, 0)), std::uint16_t{76});
}

CYANE_TEST(redstone_component_block_drops) {
    const auto drops = [](std::uint16_t state) {
        const auto entries = world::block_drops(state, item::ToolInfo{});
        return entries.empty() ? std::int16_t{-1} : entries.front().item_id;
    };
    CYANE_CHECK_EQ(drops(state(55)), std::int16_t{331});
    CYANE_CHECK_EQ(drops(state(75, 5)), std::int16_t{76});
    CYANE_CHECK_EQ(drops(state(76, 5)), std::int16_t{76});
    CYANE_CHECK_EQ(drops(state(93, 1)), std::int16_t{356});
    CYANE_CHECK_EQ(drops(state(94, 1)), std::int16_t{356});
    CYANE_CHECK_EQ(drops(state(124)), std::int16_t{123});
    CYANE_CHECK_EQ(drops(state(149, 1)), std::int16_t{404});
    CYANE_CHECK_EQ(drops(state(150, 1)), std::int16_t{404});
}

CYANE_TEST(redstone_powered_diode_placement_uses_one_tick_delay) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, state(152));
    world.set_block(1, 64, 0, state(93, 1));
    world.set_block(2, 64, 0, state(55));
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{93});
    (void)runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 0)), std::uint16_t{94});
    CYANE_CHECK_EQ(wire_power(world, 2, 64, 0), std::uint8_t{15});

    world::World comparator_world;
    world::RedstoneRuntime comparator_runtime{comparator_world};
    comparator_world.set_block(0, 64, 0, state(152));
    comparator_world.set_block(1, 64, 0, state(55));
    comparator_world.set_block(2, 64, 0, state(149, 1));
    comparator_world.set_block(3, 64, 0, state(55));
    (void)comparator_runtime.tick();
    CYANE_CHECK_EQ(world::block_id(block_state(comparator_world, 2, 64, 0)), std::uint16_t{149});
    (void)comparator_runtime.tick();
    CYANE_CHECK_EQ(world::state_meta(block_state(comparator_world, 2, 64, 0)), 0x09);
    CYANE_CHECK_EQ(wire_power(comparator_world, 3, 64, 0), std::uint8_t{15});
}

CYANE_TEST(redstone_pressure_plates_entity_filter_and_scheduled_release) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    // 石质板(1,64,0) → 线 → 灯；木质板(4,64,0) → 线 → 灯
    world.set_block(1, 64, 0, state(70));
    world.set_block(1, 64, 1, state(55));
    world.set_block(2, 64, 1, state(123));
    world.set_block(4, 64, 0, state(72));
    world.set_block(4, 64, 1, state(55));
    world.set_block(5, 64, 1, state(123));

    // 掉落物只触发木质板；石质板(MOBS)只感应活体
    std::vector<world::RedstoneEntitySample> entities{
        item_entity(1.5, 64.0, 0.5), item_entity(4.5, 64.0, 0.5)};
    auto input = make_env(entities, 1);
    CYANE_CHECK(!runtime.tick(input).empty());
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 0);
    CYANE_CHECK_EQ(meta_at(world, 4, 64, 0), 1);
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 1), 0);
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 1), 15);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 1)), std::uint16_t{123});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 5, 64, 1)), std::uint16_t{124});
    CYANE_CHECK(runtime.tick(input).empty());  // 重复 tick 不刷变更

    // 活体踩上石质板：当 tick 立即上电，tickRate=20 后复检
    entities = {mob_entity(1.5, 64.0, 0.5), item_entity(4.5, 64.0, 0.5)};
    input = make_env(entities, 2);
    CYANE_CHECK(!runtime.tick(input).empty());
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 1);
    CYANE_CHECK_EQ(meta_at(world, 4, 64, 0), 1);
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 1), 15);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 1)), std::uint16_t{124});
    CYANE_CHECK(runtime.tick(input).empty());

    // 实体离开：木质板 t1 按下(到期 21)，石质板 t3 按下(到期 23)；
    // t5..t20 均不复位，t21 木质复位、t23 石质复位。
    entities.clear();
    input = make_env(entities, 3);
    for (int i = 0; i < 16; ++i) {  // t5..t20（t1..t4 已作为按下/去重 tick 消耗）
        CYANE_CHECK(runtime.tick(input).empty());
    }
    CYANE_CHECK_EQ(meta_at(world, 4, 64, 0), 1);
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 1);

    CYANE_CHECK(!runtime.tick(input).empty());  // t21：木质板复位
    CYANE_CHECK_EQ(meta_at(world, 4, 64, 0), 0);
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 1);
    CYANE_CHECK_EQ(wire_power(world, 4, 64, 1), 0);
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 1), 15);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 5, 64, 1)), std::uint16_t{124});

    CYANE_CHECK(runtime.tick(input).empty());  // t22：石质板尚未到期
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 1);

    CYANE_CHECK(!runtime.tick(input).empty());  // t23：石质板复位
    CYANE_CHECK_EQ(meta_at(world, 1, 64, 0), 0);
    CYANE_CHECK_EQ(wire_power(world, 1, 64, 1), 0);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 1)), std::uint16_t{124});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 5, 64, 1)), std::uint16_t{124});

    // 红石灯熄灭延迟 4 tick：木质灯 t25 灭、石质灯 t27 灭
    CYANE_CHECK(runtime.tick(input).empty());  // t24
    CYANE_CHECK_EQ(world::block_id(block_state(world, 5, 64, 1)), std::uint16_t{124});
    (void)runtime.tick(input);  // t25
    CYANE_CHECK_EQ(world::block_id(block_state(world, 5, 64, 1)), std::uint16_t{123});
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 1)), std::uint16_t{124});
    CYANE_CHECK(runtime.tick(input).empty());  // t26
    (void)runtime.tick(input);  // t27
    CYANE_CHECK_EQ(world::block_id(block_state(world, 2, 64, 1)), std::uint16_t{123});
    CYANE_CHECK(runtime.tick(input).empty());
}

CYANE_TEST(redstone_pressure_plate_aabb_bounds) {
    const auto pressed = [](double x, double y, double z, bool living) {
        world::World world;
        world::RedstoneRuntime runtime{world};
        world.set_block(0, 64, 0, state(72));
        std::vector<world::RedstoneEntitySample> entities{
            living ? mob_entity(x, y, z) : item_entity(x, y, z)};
        (void)runtime.tick(make_env(entities, 1));
        return meta_at(world, 0, 64, 0) != 0;
    };
    // 玩家宽 0.6，中心在 x=0 仍与板面 [0.125,0.875] 相交（跨方块边界）
    CYANE_CHECK(pressed(0.0, 64.0, 0.5, true));
    CYANE_CHECK(pressed(0.5, 64.0, 0.5, true));
    // AABB x=[1.0,1.6] 完全离开板面
    CYANE_CHECK(!pressed(1.3, 64.0, 0.5, true));
    // 脚底 64.3 高于板面顶 64.25
    CYANE_CHECK(!pressed(0.5, 64.3, 0.5, true));
    // 木质板感应掉落物（0.25×0.25），且边缘重叠 0.125 即算踩中
    CYANE_CHECK(pressed(0.5, 64.0, 0.5, false));
    CYANE_CHECK(pressed(0.5, 64.0, 0.95, false));
    CYANE_CHECK(!pressed(0.5, 64.0, 1.0, false));  // 恰好贴边不算相交
}

CYANE_TEST(redstone_pressure_plate_strong_powers_block_below) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 63, 0, world::kStateStone);
    world.set_block(0, 64, 0, state(70));
    world.set_block(0, 63, 1, state(55));
    world.set_block(1, 63, 1, state(123));
    std::vector<world::RedstoneEntitySample> entities{mob_entity(0.5, 64.0, 0.5)};
    (void)runtime.tick(make_env(entities, 1));
    // 压力板只对正下方方块强充能：支撑方块上的线取到 15
    CYANE_CHECK_EQ(wire_power(world, 0, 63, 1), 15);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 63, 1)), std::uint16_t{124});
}

CYANE_TEST(redstone_weighted_pressure_plates_count_formula) {
    struct Case {
        std::uint16_t block;
        std::size_t count;
        std::uint8_t expected;
    };
    const std::array<Case, 11> cases{{
        {147, 1, 1},
        {147, 7, 7},
        {147, 15, 15},
        {147, 16, 15},
        {148, 1, 1},
        {148, 10, 1},
        {148, 11, 2},
        {148, 21, 3},
        {148, 150, 15},
        {148, 151, 15},
        {148, 160, 15},
    }};
    for (const auto& test : cases) {
        world::World world;
        world::RedstoneRuntime runtime{world};
        world.set_block(0, 64, 0, state(test.block));
        world.set_block(0, 64, 1, state(55));
        world.set_block(1, 64, 1, state(123));
        std::vector<world::RedstoneEntitySample> entities;
        entities.reserve(test.count);
        // 测重板按 PRESSURE_AABB 内实体数量计数（与堆叠数量无关），掉落物也计数
        for (std::size_t i = 0; i < test.count; ++i) {
            entities.push_back(item_entity(0.5, 64.0, 0.5));
        }
        const auto input = make_env(entities, 20);
        (void)runtime.tick(input);
        CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), test.expected);
        CYANE_CHECK_EQ(wire_power(world, 0, 64, 1), test.expected);
        CYANE_CHECK_EQ(world::block_id(block_state(world, 1, 64, 1)),
                       test.expected > 0 ? std::uint16_t{124} : std::uint16_t{123});
        CYANE_CHECK(runtime.tick(input).empty());
    }
    // 活体同样计数；1 活体 + 1 掉落物 = 2
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, state(147));
    std::vector<world::RedstoneEntitySample> entities{mob_entity(0.5, 64.0, 0.5),
                                                      item_entity(0.5, 64.0, 0.5)};
    (void)runtime.tick(make_env(entities, 20));
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 2);
}

CYANE_TEST(redstone_weighted_pressure_plate_tick_rate_is_ten) {
    for (const std::uint16_t block : {std::uint16_t{147}, std::uint16_t{148}}) {
        world::World world;
        world::RedstoneRuntime runtime{world};
        world.set_block(0, 64, 0, state(block));
        std::vector<world::RedstoneEntitySample> entities{item_entity(0.5, 64.0, 0.5)};
        auto input = make_env(entities, 1);
        (void)runtime.tick(input);
        CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 1);
        entities.clear();
        input = make_env(entities, 2);
        for (int i = 0; i < 9; ++i) {  // t2..t10：未到 tickRate=10
            CYANE_CHECK(runtime.tick(input).empty());
        }
        CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 1);
        CYANE_CHECK(!runtime.tick(input).empty());  // t11 复位
        CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 0);
        CYANE_CHECK(runtime.tick(input).empty());
    }
}

CYANE_TEST(redstone_weighted_pressure_plate_rechecks_count_at_tick_rate) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, state(148));
    world.set_block(0, 64, 1, state(55));
    std::vector<world::RedstoneEntitySample> entities{item_entity(0.5, 64.0, 0.5)};
    auto input = make_env(entities, 1);
    (void)runtime.tick(input);  // t1：1 个实体 → power 1，到期 t11
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 1);

    // 原版 onEntityCollision 在已受压时不重算：数量变化要到下一个 tickRate 才生效
    entities.assign(11, item_entity(0.5, 64.0, 0.5));
    input = make_env(entities, 2);
    for (int i = 0; i < 9; ++i) {  // t2..t10
        CYANE_CHECK(runtime.tick(input).empty());
    }
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 1);
    CYANE_CHECK(!runtime.tick(input).empty());  // t11：重算 11 个实体 → ceil(11/150*15)=2
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 2);
    CYANE_CHECK_EQ(wire_power(world, 0, 64, 1), 2);

    // 下一次到期 t21：实体降回 1 个 → power 1
    entities.assign(1, item_entity(0.5, 64.0, 0.5));
    input = make_env(entities, 12);
    for (int i = 0; i < 9; ++i) {  // t12..t20
        CYANE_CHECK(runtime.tick(input).empty());
    }
    CYANE_CHECK(!runtime.tick(input).empty());  // t21
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 1);
    CYANE_CHECK_EQ(wire_power(world, 0, 64, 1), 1);
}

CYANE_TEST(redstone_pressure_plate_sounds) {
    const auto check = [](std::optional<world::PressurePlateSound> sound, std::int32_t id,
                          float pitch) {
        CYANE_CHECK(sound.has_value());
        if (sound) {
            CYANE_CHECK_EQ(sound->sound_id, id);
            CYANE_CHECK_NEAR(sound->volume, 0.3, 1e-6);
            CYANE_CHECK_NEAR(sound->pitch, pitch, 1e-6);
        }
    };
    check(world::pressure_plate_sound(state(70, 0), state(70, 1)), 112, 0.6F);
    check(world::pressure_plate_sound(state(70, 1), state(70, 0)), 111, 0.5F);
    check(world::pressure_plate_sound(state(72, 0), state(72, 1)), 127, 0.8F);
    check(world::pressure_plate_sound(state(72, 1), state(72, 0)), 126, 0.7F);
    check(world::pressure_plate_sound(state(147, 0), state(147, 5)), 69, 0.90000004F);
    check(world::pressure_plate_sound(state(148, 3), state(148, 0)), 68, 0.75F);
    check(world::pressure_plate_sound(state(147, 15), state(147, 0)), 68, 0.75F);
    // 测重板强度变化（仍处于按下）不发声；换方块类型不发声
    CYANE_CHECK(!world::pressure_plate_sound(state(148, 1), state(148, 2)).has_value());
    CYANE_CHECK(!world::pressure_plate_sound(state(70, 1), state(72, 1)).has_value());
    CYANE_CHECK(!world::pressure_plate_sound(state(70, 0), state(70, 0)).has_value());
}

CYANE_TEST(redstone_daylight_detector_formulas) {
    CYANE_CHECK_EQ(world::skylight_subtracted(6000, 0.0F, 0.0F), 0);
    CYANE_CHECK_EQ(world::skylight_subtracted(18000, 0.0F, 0.0F), 11);
    CYANE_CHECK_EQ(world::skylight_subtracted(6000, 1.0F, 0.0F), 3);
    CYANE_CHECK_NEAR(world::celestial_angle_radians(6000), 0.0, 1e-3);
    CYANE_CHECK_NEAR(world::celestial_angle_radians(18000), 3.14159265, 1e-3);
    // BlockDaylightDetector.updatePower
    CYANE_CHECK_EQ(world::daylight_detector_power(15, 0, 6000, false), 15);
    CYANE_CHECK_EQ(world::daylight_detector_power(15, 0, 6000, true), 0);
    CYANE_CHECK_EQ(world::daylight_detector_power(15, 11, 18000, false), 0);
    CYANE_CHECK_EQ(world::daylight_detector_power(15, 11, 18000, true), 11);
    CYANE_CHECK_EQ(world::daylight_detector_power(0, 0, 6000, true), 15);
    CYANE_CHECK_EQ(world::daylight_detector_power(6, 0, 6000, false), 6);
    // 雨天正午：sun brightness=1*(1-5/16)=0.6875，skylightSubtracted=3，输出 15-3=12
    const auto rain_sub = world::skylight_subtracted(6000, 1.0F, 0.0F);
    CYANE_CHECK_EQ(rain_sub, 3);
    CYANE_CHECK_EQ(world::daylight_detector_power(15, rain_sub, 6000, false), 12);
}

CYANE_TEST(redstone_daylight_sensor_updates_every_twenty_ticks_and_powers_wire) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, state(151));  // 普通阳光传感器 → 线 → 灯
    world.set_block(0, 64, 1, state(55));
    world.set_block(0, 64, 2, state(123));
    world.set_block(3, 64, 0, state(178));  // 反向传感器 → 线 → 灯
    world.set_block(3, 64, 1, state(55));
    world.set_block(3, 64, 2, state(123));

    std::vector<world::RedstoneEntitySample> none;
    // 正午：天光 15，skylightSubtracted=0
    CYANE_CHECK(!runtime.tick(make_env(none, 20, 6000, 0)).empty());
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 15);
    CYANE_CHECK_EQ(wire_power(world, 0, 64, 1), 15);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 64, 2)), std::uint16_t{124});
    CYANE_CHECK_EQ(meta_at(world, 3, 64, 0), 0);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 1), 0);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 3, 64, 2)), std::uint16_t{123});
    CYANE_CHECK(runtime.tick(make_env(none, 20, 6000, 0)).empty());

    // totalWorldTime 21..39 不更新：即使传入午夜参数也保持正午结果
    for (std::int64_t t = 21; t < 40; ++t) {
        CYANE_CHECK(runtime.tick(make_env(none, t, 18000, 11)).empty());
    }
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 15);
    CYANE_CHECK_EQ(meta_at(world, 3, 64, 0), 0);

    // totalWorldTime=40（午夜）：普通=0、反向=11（15 - (15-11)）
    CYANE_CHECK(!runtime.tick(make_env(none, 40, 18000, 11)).empty());
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 0);
    CYANE_CHECK_EQ(wire_power(world, 0, 64, 1), 0);
    CYANE_CHECK_EQ(meta_at(world, 3, 64, 0), 11);
    CYANE_CHECK_EQ(wire_power(world, 3, 64, 1), 11);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 3, 64, 2)), std::uint16_t{124});
    // 普通灯断电延迟 4 tick
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 64, 2)), std::uint16_t{124});
    for (std::int64_t t = 41; t <= 43; ++t) {
        (void)runtime.tick(make_env(none, t, 18000, 11));
        CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 64, 2)), std::uint16_t{124});
    }
    (void)runtime.tick(make_env(none, 44, 18000, 11));
    CYANE_CHECK_EQ(world::block_id(block_state(world, 0, 64, 2)), std::uint16_t{123});
    CYANE_CHECK_EQ(meta_at(world, 3, 64, 0), 11);
    CYANE_CHECK_EQ(world::block_id(block_state(world, 3, 64, 2)), std::uint16_t{124});
    CYANE_CHECK(runtime.tick(make_env(none, 45, 18000, 11)).empty());
}

CYANE_TEST(redstone_daylight_sensor_covered_sky) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    // 直接构造带整块屋顶的已加载区块（不物化邻区块，避免邻区块露天光渗入）
    world::Chunk chunk{world::ChunkPos{0, 0}};
    for (std::int32_t x = 0; x < 16; ++x) {
        for (std::int32_t z = 0; z < 16; ++z) {
            chunk.set_block_state(x, 80, z, world::kStateStone);
        }
    }
    chunk.set_block_state(8, 64, 8, state(151));
    chunk.set_block_state(10, 64, 8, state(178));
    world.load_chunk(world::ChunkPos{0, 0}, std::move(chunk));
    CYANE_CHECK_EQ(world.sky_light_at(8, 64, 8), 0);
    CYANE_CHECK_EQ(world.sky_light_at(40, 64, 0), 0);  // 未加载区块返回 0，且不物化
    CYANE_CHECK(!world.contains(world::ChunkPos{2, 0}));
    std::vector<world::RedstoneEntitySample> none;
    (void)runtime.tick(make_env(none, 20, 6000, 0));
    CYANE_CHECK_EQ(meta_at(world, 8, 64, 8), 0);
    CYANE_CHECK_EQ(meta_at(world, 10, 64, 8), 15);
}

CYANE_TEST(redstone_daylight_sensor_type_toggle_updates_immediately) {
    world::World world;
    world::RedstoneRuntime runtime{world};
    world.set_block(0, 64, 0, state(151));
    std::vector<world::RedstoneEntitySample> none;
    (void)runtime.tick(make_env(none, 20, 6000, 0));
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 15);
    // 模拟原版右键：普通→反向并保留 POWER；下次 tick 不等 20 tick 边界即 updatePower
    world.set_block(0, 64, 0, state(178, 15));
    CYANE_CHECK(!runtime.tick(make_env(none, 21, 6000, 0)).empty());
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 0);
    // 反向→普通：同样立即更新
    world.set_block(0, 64, 0, state(151, 0));
    CYANE_CHECK(!runtime.tick(make_env(none, 22, 6000, 0)).empty());
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 15);
}

CYANE_TEST(redstone_daylight_sensor_ignores_no_skylight_dimension) {
    world::World world;
    world.set_hell_generator(0);  // 下界：hasSkyLight=false，原版 updatePower 直接返回
    world::RedstoneRuntime runtime{world};
    world::Chunk chunk{world::ChunkPos{0, 0}};
    chunk.set_block_state(0, 64, 0, state(178));
    world.load_chunk(world::ChunkPos{0, 0}, std::move(chunk));
    std::vector<world::RedstoneEntitySample> none;
    CYANE_CHECK(runtime.tick(make_env(none, 20, 6000, 0)).empty());
    CYANE_CHECK_EQ(meta_at(world, 0, 64, 0), 0);
}
