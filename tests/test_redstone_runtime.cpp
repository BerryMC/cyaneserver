#include <cstdint>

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
