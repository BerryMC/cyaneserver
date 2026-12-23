#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include "cyane/world/redstone.hpp"
#include "test_framework.hpp"

using namespace cyane::world;

CYANE_TEST(block_update_scheduler_deduplicates_and_orders_vanilla_entries) {
    BlockUpdateScheduler scheduler;
    constexpr BlockPos3 pos{4, 64, -3};
    CYANE_CHECK(scheduler.schedule(pos, 55, 100, 5, 0));
    CYANE_CHECK(!scheduler.schedule(pos, 55, 100, 0, -9));
    CYANE_CHECK(scheduler.schedule(pos, 93, 100, 5, 0));
    CYANE_CHECK(scheduler.schedule({5, 64, -3}, 55, 100, 5, -1));
    CYANE_CHECK(scheduler.schedule({6, 64, -3}, 55, 100, 5, -1));
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{4});
    CYANE_CHECK(scheduler.is_scheduled(pos, 55));

    std::vector<ScheduledBlockUpdate> processed;
    CYANE_CHECK_EQ(scheduler.tick(104, [&](const auto& update) { processed.push_back(update); }), std::size_t{0});
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{4});
    CYANE_CHECK_EQ(scheduler.tick(105, 2, [&](const auto& update) { processed.push_back(update); }), std::size_t{2});
    CYANE_CHECK_EQ(processed.size(), std::size_t{2});
    CYANE_CHECK_EQ(processed[0].priority, -1);
    CYANE_CHECK_EQ(processed[1].priority, -1);
    CYANE_CHECK(processed[0].tick_entry_id < processed[1].tick_entry_id);
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{2});
    CYANE_CHECK(!scheduler.is_scheduled(processed[0].position, processed[0].block_id));

    CYANE_CHECK_EQ(scheduler.tick(105, 1, [&](const auto& update) { processed.push_back(update); }), std::size_t{1});
    CYANE_CHECK_EQ(processed.back().block_id, std::uint16_t{55});
    CYANE_CHECK_EQ(processed.back().priority, 0);
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{1});
    CYANE_CHECK_EQ(scheduler.tick(105, [&](const auto& update) { processed.push_back(update); }), std::size_t{1});
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{0});

    BlockUpdateScheduler id_scheduler;
    CYANE_CHECK(id_scheduler.schedule({0, 0, 0}, 55, 0, 1));
    CYANE_CHECK(!id_scheduler.schedule({0, 0, 0}, 55, 0, 2));
    CYANE_CHECK(id_scheduler.schedule({1, 0, 0}, 55, 0, 1));
    std::vector<ScheduledBlockUpdate> ids;
    CYANE_CHECK_EQ(id_scheduler.tick(1, [&](const auto& update) { ids.push_back(update); }), std::size_t{2});
    CYANE_CHECK_EQ(ids[1].tick_entry_id - ids[0].tick_entry_id, std::int64_t{2});
}

CYANE_TEST(block_update_scheduler_snapshots_due_entries_and_defers_new_ticks) {
    BlockUpdateScheduler scheduler;
    constexpr BlockPos3 first{1, 70, 1};
    constexpr BlockPos3 second{2, 70, 1};
    CYANE_CHECK(scheduler.schedule(first, 55, 0, 0));
    std::vector<BlockPos3> positions;
    CYANE_CHECK_EQ(scheduler.tick(0, [&](const auto& update) {
        positions.push_back(update.position);
        CYANE_CHECK(scheduler.schedule(second, 55, 0, 0));
    }), std::size_t{1});
    CYANE_CHECK_EQ(positions.size(), std::size_t{1});
    CYANE_CHECK_EQ(positions[0], first);
    CYANE_CHECK_EQ(scheduler.size(), std::size_t{1});
    CYANE_CHECK_EQ(scheduler.tick(0, [&](const auto& update) { positions.push_back(update.position); }), std::size_t{1});
    CYANE_CHECK_EQ(positions.size(), std::size_t{2});
    CYANE_CHECK_EQ(positions[1], second);
}

CYANE_TEST(block_update_scheduler_models_pending_this_tick_and_java_time_wrap) {
    BlockUpdateScheduler scheduler;
    constexpr BlockPos3 first{30, 71, 1};
    constexpr BlockPos3 second{31, 71, 1};
    constexpr BlockPos3 third{32, 71, 1};
    CYANE_CHECK(scheduler.schedule(first, 55, 0, 0));
    CYANE_CHECK(scheduler.schedule(second, 55, 0, 0));
    CYANE_CHECK(scheduler.schedule(third, 55, 0, 0));
    bool first_callback_called = false;
    CYANE_CHECK_EQ(scheduler.tick(0, 3, [&](const auto& update) {
        if (update.position == first) {
            first_callback_called = true;
            CYANE_CHECK(!scheduler.is_block_tick_pending(first, 55));
            CYANE_CHECK(scheduler.is_block_tick_pending(second, 55));
            CYANE_CHECK(scheduler.is_block_tick_pending(third, 55));
            CYANE_CHECK(scheduler.schedule(first, 55, 0, 0));
        } else if (update.position == second) {
            CYANE_CHECK(!scheduler.is_block_tick_pending(second, 55));
            CYANE_CHECK(scheduler.is_block_tick_pending(third, 55));
        } else {
            CYANE_CHECK_EQ(update.position, third);
            CYANE_CHECK(!scheduler.is_block_tick_pending(third, 55));
        }
    }), std::size_t{3});
    CYANE_CHECK(first_callback_called);
    CYANE_CHECK_EQ(scheduler.tick(0, 1, [&](const auto& update) {
        CYANE_CHECK_EQ(update.position, first);
    }), std::size_t{1});
    CYANE_CHECK(scheduler.schedule(first, 55, std::numeric_limits<std::int64_t>::max(), 1));
    CYANE_CHECK_EQ(scheduler.tick(std::numeric_limits<std::int64_t>::min(), [&](const auto& update) {
        CYANE_CHECK_EQ(update.scheduled_time, std::numeric_limits<std::int64_t>::min());
    }), std::size_t{1});
}

CYANE_TEST(redstone_wire_power_uses_sources_and_adjacent_wire_decay) {
    WireContext context;
    context.direct_neighbor_power[static_cast<std::size_t>(Direction::east)] = PowerSample{
        .weak = 8, .strong = 0, .should_check_weak_power = false, .is_wire = false};
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{8});

    context = {};
    context.direct_neighbor_power[static_cast<std::size_t>(Direction::east)] = PowerSample{
        .weak = 2, .strong = 11, .should_check_weak_power = true, .is_wire = false};
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{11});

    context = {};
    context.direct_neighbor_power[static_cast<std::size_t>(Direction::east)] = PowerSample{
        .weak = 15, .strong = 15, .should_check_weak_power = false, .is_wire = true};
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{0});

    context = {};
    context.same_level_is_wire[0] = true;
    context.same_level_wire_power[0] = 12;
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{11});

    context = {};
    context.same_level_is_wire[0] = true;
    context.same_level_wire_power[0] = 15;
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {-1, 64, 0}), std::uint8_t{14});
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, -1}), std::uint8_t{0});
}

CYANE_TEST(redstone_wire_power_respects_vertical_geometry_and_source_sides) {
    WireContext context;
    context.neighbor_is_normal_cube[0] = true;
    context.upper_is_wire[0] = true;
    context.upper_wire_power[0] = 10;
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{9});
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 65, 0}), std::uint8_t{0});

    context = {};
    context.neighbor_is_normal_cube[0] = false;
    context.lower_is_wire[0] = true;
    context.lower_wire_power[0] = 6;
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 64, 0}), std::uint8_t{5});
    CYANE_CHECK_EQ(calculate_wire_power(context, {0, 64, 0}, {0, 63, 0}), std::uint8_t{0});

    CYANE_CHECK(redstone_wire_is_power_source_at(true, false, true, false, false, false));
    CYANE_CHECK(redstone_wire_is_power_source_at(false, true, false, false, true, false));
    CYANE_CHECK(redstone_wire_is_power_source_at(false, true, false, false, false, true));
    CYANE_CHECK(!redstone_wire_is_power_source_at(true, true, false, false, false, true));

    constexpr std::array<bool, 4> no_sources{};
    constexpr std::array<bool, 4> east_source{false, true, false, false};
    constexpr std::array<bool, 4> east_and_north{true, true, false, false};
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::north, no_sources), std::uint8_t{9});
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::up, no_sources), std::uint8_t{9});
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::down, no_sources), std::uint8_t{0});
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::east, east_source), std::uint8_t{9});
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::east, east_and_north), std::uint8_t{0});
    CYANE_CHECK_EQ(redstone_wire_strong_power(9, Direction::east, east_source), std::uint8_t{9});
    CYANE_CHECK_EQ(redstone_wire_weak_power(9, Direction::east, no_sources, false), std::uint8_t{0});
}

CYANE_TEST(repeater_orientation_lock_and_delay_match_metadata) {
    constexpr std::array<Direction, 4> facings{Direction::south, Direction::west, Direction::north, Direction::east};
    for (std::uint8_t delay = 1; delay <= 4; ++delay) {
        CYANE_CHECK_EQ(repeater_delay_ticks(delay), static_cast<std::uint8_t>(delay * 2));
        for (const auto facing : facings) {
            const auto meta = repeater_meta(facing, delay);
            CYANE_CHECK_EQ(repeater_facing_from_meta(meta), facing);
            CYANE_CHECK_EQ((meta >> 2U) + 1U, delay);
        }
    }
    CYANE_CHECK_EQ(repeater_input_side(Direction::east), Direction::east);
    CYANE_CHECK_EQ(repeater_output_side(Direction::east), Direction::west);
    CYANE_CHECK_EQ(repeater_powered_block_id(false), std::uint8_t{93});
    CYANE_CHECK_EQ(repeater_powered_block_id(true), std::uint8_t{94});

    const std::array<DiodeSideInput, 2> side_inputs{{
        {.power = {.weak = 12, .strong = 3}, .is_diode = false, .is_redstone_block = true, .is_wire = false},
        {.power = {.weak = 7, .strong = 5}, .is_diode = true, .is_redstone_block = false, .is_wire = false},
    }};
    CYANE_CHECK_EQ(repeater_side_power(side_inputs), std::uint8_t{5});
    CYANE_CHECK(repeater_is_locked(repeater_side_power(side_inputs)));
    const std::array<DiodeSideInput, 2> non_diode_power_sources{{
        {.power = {.strong = 15}, .is_redstone_block = true},
        {.power = {.weak = 5}, .wire_power = 5, .is_wire = true},
    }};
    CYANE_CHECK_EQ(repeater_side_power(non_diode_power_sources), std::uint8_t{0});
    const std::array<DiodeSideInput, 2> non_diode_sides{{
        {.power = {.strong = 15}, .is_diode = false},
        {.power = {.strong = 7}, .is_diode = false},
    }};
    CYANE_CHECK_EQ(repeater_side_power(non_diode_sides), std::uint8_t{0});
    CYANE_CHECK(!repeater_is_locked(0));

    const DiodeInput rear{.rear_power = {.weak = 4, .strong = 0}, .rear_wire_power = 9, .rear_is_wire = true};
    CYANE_CHECK_EQ(diode_input_strength(rear), std::uint8_t{9});
}

CYANE_TEST(comparator_mode_fullness_and_input_overrides_match_vanilla) {
    constexpr std::array<InventorySlot, 2> empty{};
    constexpr std::array<InventorySlot, 2> half_one_slot{{{32, 64}, {0, 64}}};
    constexpr std::array<InventorySlot, 2> full{{{64, 64}, {64, 64}}};
    constexpr std::array<InventorySlot, 1> half_small_stack{{{8, 16}}};
    CYANE_CHECK_EQ(container_comparator_signal(empty, 64), std::uint8_t{0});
    CYANE_CHECK_EQ(container_comparator_signal(half_one_slot, 64), std::uint8_t{4});
    CYANE_CHECK_EQ(container_comparator_signal(full, 64), std::uint8_t{15});
    CYANE_CHECK_EQ(container_comparator_signal(half_small_stack, 64), std::uint8_t{8});

    CYANE_CHECK_EQ(comparator_output(12, 4, ComparatorMode::compare), std::uint8_t{12});
    CYANE_CHECK_EQ(comparator_output(12, 4, ComparatorMode::subtract), std::uint8_t{8});
    CYANE_CHECK_EQ(comparator_output(3, 4, ComparatorMode::subtract), std::uint8_t{0});
    CYANE_CHECK(comparator_should_be_powered(15, 15));
    CYANE_CHECK(comparator_should_be_powered(8, 0));
    CYANE_CHECK(comparator_should_be_powered(8, 7));
    CYANE_CHECK(!comparator_should_be_powered(8, 9));
    CYANE_CHECK(!comparator_should_be_powered(0, 0));

    constexpr ComparatorState state{Direction::east, ComparatorMode::subtract, true};
    CYANE_CHECK_EQ(comparator_meta(state), std::uint8_t{15});
    const auto decoded = comparator_state_from_meta(15);
    CYANE_CHECK_EQ(decoded.facing, Direction::east);
    CYANE_CHECK_EQ(decoded.mode, ComparatorMode::subtract);
    CYANE_CHECK(decoded.powered);
    CYANE_CHECK_EQ(comparator_powered_block_id(false), std::uint8_t{149});
    CYANE_CHECK_EQ(comparator_powered_block_id(true), std::uint8_t{150});

    const ComparatorInput direct_inventory{
        .rear_power = {.weak = 3, .strong = 0}, .rear_has_analog_override = true, .rear_analog_override = 10};
    CYANE_CHECK_EQ(comparator_input_strength(direct_inventory), std::uint8_t{10});
    const ComparatorInput behind_inventory{
        .rear_power = {.weak = 6, .strong = 0}, .rear_is_normal_cube = true,
        .second_has_analog_override = true, .second_analog_override = 12};
    CYANE_CHECK_EQ(comparator_input_strength(behind_inventory), std::uint8_t{12});
    const ComparatorInput frame{
        .rear_power = {.weak = 2, .strong = 0}, .rear_is_normal_cube = true,
        .second_is_air = true, .matching_item_frame_count = 1, .item_frame_analog = 7};
    CYANE_CHECK_EQ(comparator_input_strength(frame), std::uint8_t{7});
}

CYANE_TEST(piston_push_reactions_and_world_limits_match_vanilla) {
    constexpr PistonBlock stone{.block_id = 1};
    CYANE_CHECK(piston_can_push(stone, {4, 64, 0}, Direction::east, false, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 49}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1, .hardness = -1.0F}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1, .has_tile_entity = true}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1, .inside_world_border = false}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1}, {4, 0, 0}, Direction::down, true, Direction::down));
    CYANE_CHECK(!piston_can_push({.block_id = 1}, {4, 255, 0}, Direction::up, true, Direction::up));
    CYANE_CHECK(!piston_can_push({.block_id = 33, .extended = true}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(piston_can_push({.block_id = 33, .extended = false}, {4, 64, 0}, Direction::east, true, Direction::east));

    CYANE_CHECK(!piston_can_push({.block_id = 1, .reaction = PushReaction::block}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1, .reaction = PushReaction::destroy}, {4, 64, 0}, Direction::east, false, Direction::east));
    CYANE_CHECK(piston_can_push({.block_id = 1, .reaction = PushReaction::destroy}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(piston_can_push({.block_id = 1, .reaction = PushReaction::ignore}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(piston_can_push({.block_id = 1, .reaction = PushReaction::push_only}, {4, 64, 0}, Direction::east, true, Direction::east));
    CYANE_CHECK(!piston_can_push({.block_id = 1, .reaction = PushReaction::push_only}, {4, 64, 0}, Direction::east, true, Direction::west));

    const auto twelve = [](BlockPos3 pos) {
        return pos.x >= 1 && pos.x <= 12 ? PistonBlock{.block_id = 1} : PistonBlock{};
    };
    const auto plan_twelve = plan_piston_line({1, 64, 0}, Direction::east, Direction::east, twelve, {0, 64, 0});
    CYANE_CHECK(plan_twelve.can_move);
    CYANE_CHECK_EQ(plan_twelve.to_move.size(), std::size_t{12});
    CYANE_CHECK(plan_twelve.to_destroy.empty());

    const auto thirteen = [](BlockPos3 pos) {
        return pos.x >= 1 && pos.x <= 13 ? PistonBlock{.block_id = 1} : PistonBlock{};
    };
    const auto plan_thirteen = plan_piston_line({1, 64, 0}, Direction::east, Direction::east, thirteen, {0, 64, 0});
    CYANE_CHECK(!plan_thirteen.can_move);
    CYANE_CHECK_EQ(plan_thirteen.to_move.size(), std::size_t{12});

    const auto destroy_first = [](BlockPos3 pos) {
        return pos.x == 1 ? PistonBlock{.block_id = 1, .reaction = PushReaction::destroy} : PistonBlock{};
    };
    const auto plan_destroy_first = plan_piston_line({1, 64, 0}, Direction::east, Direction::east, destroy_first, {0, 64, 0});
    CYANE_CHECK(plan_destroy_first.can_move);
    CYANE_CHECK(plan_destroy_first.to_move.empty());
    CYANE_CHECK_EQ(plan_destroy_first.to_destroy.size(), std::size_t{1});

    const auto destroy_after_one = [](BlockPos3 pos) {
        if (pos.x == 1) return PistonBlock{.block_id = 1};
        if (pos.x == 2) return PistonBlock{.block_id = 1, .reaction = PushReaction::destroy};
        return PistonBlock{};
    };
    const auto plan_destroy_after_one = plan_piston_line({1, 64, 0}, Direction::east, Direction::east, destroy_after_one, {0, 64, 0});
    CYANE_CHECK(plan_destroy_after_one.can_move);
    CYANE_CHECK_EQ(plan_destroy_after_one.to_move.size(), std::size_t{1});
    CYANE_CHECK_EQ(plan_destroy_after_one.to_destroy.size(), std::size_t{1});
}
