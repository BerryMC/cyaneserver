#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "cyane/world/blocks.hpp"

namespace cyane::world {

struct BlockPos3 {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t z{};

    [[nodiscard]] constexpr bool operator==(const BlockPos3&) const noexcept = default;
    [[nodiscard]] constexpr auto operator<=>(const BlockPos3&) const noexcept = default;
};

enum class Direction : std::uint8_t { down = 0, up = 1, north = 2, south = 3, west = 4, east = 5 };
enum class PushReaction : std::uint8_t { normal, destroy, block, ignore, push_only };

inline constexpr std::uint16_t kRedstoneWireBlockId = 55;
inline constexpr std::uint16_t kUnpoweredRepeaterBlockId = 93;
inline constexpr std::uint16_t kPoweredRepeaterBlockId = 94;
inline constexpr std::uint16_t kUnpoweredComparatorBlockId = 149;
inline constexpr std::uint16_t kPoweredComparatorBlockId = 150;
inline constexpr std::uint16_t kRedstoneBlockId = 152;
inline constexpr std::uint16_t kObserverBlockId = 218;
inline constexpr std::uint16_t kPistonBlockId = 33;
inline constexpr std::uint16_t kStickyPistonBlockId = 29;
inline constexpr std::uint16_t kObsidianBlockId = 49;

[[nodiscard]] constexpr BlockPos3 offset(BlockPos3 pos, Direction direction, std::int32_t distance = 1) noexcept {
    const auto add_wrapped = [](std::int32_t value, std::uint32_t delta) constexpr noexcept {
        return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(value) + delta);
    };
    const auto subtract_wrapped = [](std::int32_t value, std::uint32_t delta) constexpr noexcept {
        return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(value) - delta);
    };
    const auto amount = static_cast<std::uint32_t>(distance);
    switch (direction) {
        case Direction::down: pos.y = subtract_wrapped(pos.y, amount); break;
        case Direction::up: pos.y = add_wrapped(pos.y, amount); break;
        case Direction::north: pos.z = subtract_wrapped(pos.z, amount); break;
        case Direction::south: pos.z = add_wrapped(pos.z, amount); break;
        case Direction::west: pos.x = subtract_wrapped(pos.x, amount); break;
        case Direction::east: pos.x = add_wrapped(pos.x, amount); break;
    }
    return pos;
}

[[nodiscard]] constexpr Direction opposite(Direction direction) noexcept {
    return static_cast<Direction>(static_cast<std::uint8_t>(direction) ^ 1U);
}

[[nodiscard]] constexpr bool is_horizontal(Direction direction) noexcept {
    return static_cast<std::uint8_t>(direction) >= static_cast<std::uint8_t>(Direction::north);
}

[[nodiscard]] constexpr Direction rotate_y(Direction direction) noexcept {
    switch (direction) {
        case Direction::north: return Direction::east;
        case Direction::east: return Direction::south;
        case Direction::south: return Direction::west;
        case Direction::west: return Direction::north;
        default: return direction;
    }
}

[[nodiscard]] constexpr Direction rotate_y_ccw(Direction direction) noexcept {
    switch (direction) {
        case Direction::north: return Direction::west;
        case Direction::west: return Direction::south;
        case Direction::south: return Direction::east;
        case Direction::east: return Direction::north;
        default: return direction;
    }
}

[[nodiscard]] constexpr std::array<Direction, 6> directions() noexcept {
    return {Direction::down, Direction::up, Direction::north, Direction::south, Direction::west, Direction::east};
}
[[nodiscard]] constexpr std::array<Direction, 4> horizontal_directions() noexcept {
    return {Direction::north, Direction::east, Direction::south, Direction::west};
}

struct ScheduledBlockUpdate {
    BlockPos3 position{};
    std::uint16_t block_id{};
    std::int64_t scheduled_time{};
    std::int32_t priority{};
    std::int64_t tick_entry_id{};
};

class BlockUpdateScheduler {
public:
    static constexpr std::size_t kVanillaTickBudget = 65536;
    using Callback = std::function<void(const ScheduledBlockUpdate&)>;

    [[nodiscard]] bool schedule(BlockPos3 position, std::uint16_t block_id, std::int64_t now,
                                std::int64_t delay, std::int32_t priority = 0) {
        const auto entry_id = make_tick_entry_id();
        const Target target{position, block_id};
        if (index_.contains(target)) {
            return false;
        }
        const auto scheduled_time = block_id == 0 ? std::int64_t{0} : std::bit_cast<std::int64_t>(
            std::bit_cast<std::uint64_t>(now) + std::bit_cast<std::uint64_t>(delay));
        const ScheduledBlockUpdate update{position, block_id, scheduled_time,
                                          block_id == 0 ? 0 : priority, entry_id};
        const auto it = ordered_.insert(update).first;
        index_.emplace(target, it);
        return true;
    }

    [[nodiscard]] bool is_scheduled(BlockPos3 position, std::uint16_t block_id) const noexcept {
        return index_.contains(Target{position, block_id});
    }
    [[nodiscard]] bool is_block_tick_pending(BlockPos3 position, std::uint16_t block_id) const noexcept {
        const auto it = active_this_tick_.find(Target{position, block_id});
        return it != active_this_tick_.end() && it->second != 0;
    }

    [[nodiscard]] std::size_t size() const noexcept { return ordered_.size(); }

    // Vanilla tickUpdates removes at most 65536 entries from pending before processing them.
    [[nodiscard]] std::size_t tick(std::int64_t now, std::size_t budget, const Callback& callback) {
        const auto count = std::min(budget, kVanillaTickBudget);
        if (pending_cursor_ != 0) {
            pending_this_tick_.erase(pending_this_tick_.begin(), pending_this_tick_.begin() +
                                     static_cast<std::ptrdiff_t>(pending_cursor_));
            pending_cursor_ = 0;
        }
        const auto pending = pending_this_tick_.size();
        const auto extraction_limit = count > pending ? count - pending : 0;
        std::size_t extracted = 0;
        while (extracted < extraction_limit && !ordered_.empty()) {
            const auto it = ordered_.begin();
            if (it->scheduled_time > now) break;
            const Target target{it->position, it->block_id};
            pending_this_tick_.push_back(*it);
            index_.erase(target);
            ++active_this_tick_[target];
            ordered_.erase(it);
            ++extracted;
        }
        std::size_t processed = 0;
        while (processed < count && pending_cursor_ < pending_this_tick_.size()) {
            const auto update = pending_this_tick_[pending_cursor_];
            const Target target{update.position, update.block_id};
            if (auto it = active_this_tick_.find(target); it != active_this_tick_.end()) {
                if (--it->second == 0) active_this_tick_.erase(it);
            }
            ++pending_cursor_;
            ++processed;
            callback(update);
        }
        if (pending_cursor_ == pending_this_tick_.size()) {
            pending_this_tick_.clear();
            pending_cursor_ = 0;
        }
        return processed;
    }

    [[nodiscard]] std::size_t tick(std::int64_t now, const Callback& callback) {
        return tick(now, kVanillaTickBudget, callback);
    }

private:
    [[nodiscard]] static std::int64_t make_tick_entry_id() noexcept {
        return std::bit_cast<std::int64_t>(next_id_++);
    }

    struct Target {
        BlockPos3 position{};
        std::uint16_t block_id{};
        [[nodiscard]] constexpr bool operator==(const Target&) const noexcept = default;
    };
    struct TargetHash {
        [[nodiscard]] std::size_t operator()(const Target& target) const noexcept {
            std::size_t hash = std::hash<std::int32_t>{}(target.position.x);
            hash ^= std::hash<std::int32_t>{}(target.position.y) + 0x9E3779B9U + (hash << 6U) + (hash >> 2U);
            hash ^= std::hash<std::int32_t>{}(target.position.z) + 0x9E3779B9U + (hash << 6U) + (hash >> 2U);
            hash ^= std::hash<std::uint16_t>{}(target.block_id) + 0x9E3779B9U + (hash << 6U) + (hash >> 2U);
            return hash;
        }
    };
    struct Earlier {
        [[nodiscard]] bool operator()(const ScheduledBlockUpdate& a, const ScheduledBlockUpdate& b) const noexcept {
            if (a.scheduled_time != b.scheduled_time) return a.scheduled_time < b.scheduled_time;
            const auto priority_difference = std::bit_cast<std::int32_t>(
                std::bit_cast<std::uint32_t>(a.priority) - std::bit_cast<std::uint32_t>(b.priority));
            if (priority_difference != 0) return priority_difference < 0;
            return a.tick_entry_id < b.tick_entry_id;
        }
    };

    using Queue = std::set<ScheduledBlockUpdate, Earlier>;
    Queue ordered_;
    std::unordered_map<Target, Queue::iterator, TargetHash> index_;
    std::unordered_map<Target, std::size_t, TargetHash> active_this_tick_;
    std::vector<ScheduledBlockUpdate> pending_this_tick_;
    std::size_t pending_cursor_{};
    inline static std::uint64_t next_id_{};
};

struct PowerSample {
    // Final getWeakPower/getStrongPower samples for a requested side.
    std::uint8_t weak{};
    std::uint8_t strong{};
    bool should_check_weak_power{};
    bool is_wire{};
};

[[nodiscard]] constexpr std::uint8_t clamp_power(int strength) noexcept {
    return static_cast<std::uint8_t>(std::clamp(strength, 0, 15));
}

[[nodiscard]] constexpr bool is_redstone_wire_state(std::uint16_t state) noexcept {
    return block_id(state) == kRedstoneWireBlockId;
}
[[nodiscard]] constexpr std::uint8_t redstone_wire_power_from_state(std::uint16_t state) noexcept {
    return is_redstone_wire_state(state) ? static_cast<std::uint8_t>(state_meta(state)) : 0;
}
[[nodiscard]] constexpr bool is_vanilla_slime_block_state(std::uint16_t state) noexcept {
    return block_id(state) == 165;
}
[[nodiscard]] constexpr Direction repeater_facing_from_meta(std::uint8_t meta) noexcept;

[[nodiscard]] constexpr bool redstone_wire_can_connect_to_state(std::uint16_t state,
                                                                  std::optional<Direction> side,
                                                                  bool other_block_can_connect) noexcept {
    const auto id = block_id(state);
    if (id == kRedstoneWireBlockId) return true;
    if (id == kUnpoweredRepeaterBlockId || id == kPoweredRepeaterBlockId) {
        if (!side) return false;
        const auto facing = repeater_facing_from_meta(static_cast<std::uint8_t>(state_meta(state)));
        return facing == *side || opposite(facing) == *side;
    }
    if (id == kObserverBlockId) {
        return side && static_cast<std::uint8_t>(state_meta(state) & 7U) == static_cast<std::uint8_t>(*side);
    }
    return other_block_can_connect;
}
[[nodiscard]] constexpr bool redstone_wire_powered_repeater_source(std::uint16_t state,
                                                                    Direction side) noexcept {
    return block_id(state) == kPoweredRepeaterBlockId &&
           repeater_facing_from_meta(static_cast<std::uint8_t>(state_meta(state))) == side;
}

// World.getRedstonePower uses the strong-power path for blocks overriding
// shouldCheckWeakPower; wire updates temporarily suppress wire power in this query.
[[nodiscard]] constexpr std::uint8_t redstone_power(const PowerSample& sample,
                                                    bool wire_can_provide_power = true) noexcept {
    if (sample.is_wire && !wire_can_provide_power) return 0;
    return clamp_power(sample.should_check_weak_power ? sample.strong : sample.weak);
}

// Exact input needed by BlockRedstoneWire.calculateCurrentChanges and getMaxCurrentStrength.
struct WireContext {
    std::uint8_t comparison_wire_power{};
    bool comparison_position_is_wire{};
    std::array<PowerSample, 6> direct_neighbor_power{};
    std::array<bool, 4> neighbor_is_normal_cube{};
    bool block_above_current_is_normal_cube{};
    std::array<std::uint8_t, 4> same_level_wire_power{};
    std::array<bool, 4> same_level_is_wire{};
    std::array<std::uint8_t, 4> upper_wire_power{};
    std::array<bool, 4> upper_is_wire{};
    std::array<std::uint8_t, 4> lower_wire_power{};
    std::array<bool, 4> lower_is_wire{};
};

// EnumFacing.Plane.HORIZONTAL order: NORTH, EAST, SOUTH, WEST. Wire power at upper/lower
// and same-level positions is pre-resolved from block id + state metadata by the caller.
[[nodiscard]] constexpr std::uint8_t calculate_wire_power(const WireContext& context, BlockPos3 position,
                                                            BlockPos3 comparison_position) noexcept {
    int power = context.comparison_position_is_wire ? clamp_power(context.comparison_wire_power) : 0;
    int direct_power = 0;
    for (const auto& neighbor : context.direct_neighbor_power)
        direct_power = std::max(direct_power, static_cast<int>(redstone_power(neighbor, false)));
    if (direct_power > 0 && direct_power > power - 1) power = direct_power;
    int side_power = 0;
    constexpr auto horizontal = horizontal_directions();
    for (std::size_t i = 0; i < horizontal.size(); ++i) {
        const auto adjacent = offset(position, horizontal[i]);
        const bool differs = adjacent.x != comparison_position.x || adjacent.z != comparison_position.z;
        if (differs && context.same_level_is_wire[i]) side_power = std::max(side_power, static_cast<int>(context.same_level_wire_power[i]));
        if (context.neighbor_is_normal_cube[i] && !context.block_above_current_is_normal_cube) {
            if (differs && position.y >= comparison_position.y && context.upper_is_wire[i])
                side_power = std::max(side_power, static_cast<int>(context.upper_wire_power[i]));
        } else if (!context.neighbor_is_normal_cube[i] && differs && position.y <= comparison_position.y && context.lower_is_wire[i]) {
            side_power = std::max(side_power, static_cast<int>(context.lower_wire_power[i]));
        }
    }
    if (side_power > power) power = side_power - 1;
    else if (power > 0) --power;
    else power = 0;
    if (direct_power > power - 1) power = direct_power;
    return clamp_power(power);
}

// Wire weak output: queried UP always receives full strength; horizontal output only escapes
// toward a connected source, except an isolated wire outputs to all horizontal sides.
[[nodiscard]] constexpr std::uint8_t redstone_wire_weak_power(std::uint8_t strength, Direction queried_side,
                                                               const std::array<bool, 4>& source_at_side,
                                                               bool can_provide_power = true) noexcept {
    if (!can_provide_power || strength == 0) return 0;
    const auto level = clamp_power(strength);
    if (queried_side == Direction::up) return level;
    if (!is_horizontal(queried_side)) return 0;
    const auto index_of = [](Direction side) constexpr noexcept -> std::size_t {
        switch (side) {
            case Direction::north: return 0;
            case Direction::east: return 1;
            case Direction::south: return 2;
            case Direction::west: return 3;
            default: return 4;
        }
    };
    const auto index = index_of(queried_side);
    if (index >= source_at_side.size()) return 0;
    const bool any_source = source_at_side[0] || source_at_side[1] || source_at_side[2] || source_at_side[3];
    if (!any_source || (source_at_side[index] && !source_at_side[index_of(rotate_y(queried_side))] &&
                        !source_at_side[index_of(rotate_y_ccw(queried_side))])) return level;
    return 0;
}

[[nodiscard]] constexpr std::uint8_t redstone_wire_strong_power(std::uint8_t strength, Direction queried_side,
                                                                 const std::array<bool, 4>& source_at_side,
                                                                 bool can_provide_power = true) noexcept {
    return redstone_wire_weak_power(strength, queried_side, source_at_side, can_provide_power);
}

[[nodiscard]] constexpr bool redstone_wire_is_power_source_at(bool neighbor_is_normal_cube,
                                                               bool block_above_wire_is_normal_cube,
                                                               bool can_connect_upwards_above_neighbor,
                                                               bool can_connect_at_neighbor,
                                                               bool is_powered_repeater_facing_side,
                                                               bool can_connect_below_neighbor) noexcept {
    if (!block_above_wire_is_normal_cube && neighbor_is_normal_cube && can_connect_upwards_above_neighbor) return true;
    if (can_connect_at_neighbor || is_powered_repeater_facing_side) return true;
    return !neighbor_is_normal_cube && can_connect_below_neighbor;
}

struct RepeaterState {
    Direction facing{Direction::north};
    std::uint8_t delay{1};
    bool locked{};
    bool powered{};
};

[[nodiscard]] constexpr Direction repeater_input_side(Direction facing) noexcept { return facing; }
[[nodiscard]] constexpr Direction repeater_output_side(Direction facing) noexcept { return opposite(facing); }
[[nodiscard]] constexpr std::uint8_t repeater_delay_ticks(std::uint8_t delay_property) noexcept {
    return static_cast<std::uint8_t>(std::clamp<int>(delay_property, 1, 4) * 2);
}
[[nodiscard]] constexpr Direction repeater_facing_from_meta(std::uint8_t meta) noexcept {
    constexpr std::array<Direction, 4> horizontal{Direction::south, Direction::west, Direction::north, Direction::east};
    return horizontal[meta & 3U];
}
[[nodiscard]] constexpr std::uint8_t repeater_meta(Direction facing, std::uint8_t delay_property) noexcept {
    std::uint8_t horizontal_index = 0;
    switch (facing) {
        case Direction::south: horizontal_index = 0; break;
        case Direction::west: horizontal_index = 1; break;
        case Direction::north: horizontal_index = 2; break;
        case Direction::east: horizontal_index = 3; break;
        default: break;
    }
    const auto delay = static_cast<std::uint8_t>(std::clamp<int>(delay_property, 1, 4));
    return static_cast<std::uint8_t>(horizontal_index | ((delay - 1U) << 2U));
}

[[nodiscard]] constexpr std::uint8_t repeater_powered_block_id(bool powered) noexcept {
    return static_cast<std::uint8_t>(powered ? kPoweredRepeaterBlockId : kUnpoweredRepeaterBlockId);
}
[[nodiscard]] constexpr std::uint8_t repeater_delay_from_meta(std::uint8_t meta) noexcept {
    return static_cast<std::uint8_t>(1U + ((meta >> 2U) & 3U));
}

struct DiodeSideInput {
    PowerSample power{};
    std::uint8_t wire_power{};
    bool is_diode{};
    bool is_redstone_block{};
    bool is_wire{};
};

[[nodiscard]] constexpr std::uint8_t repeater_side_power(const std::array<DiodeSideInput, 2>& sides) noexcept {
    int maximum = 0;
    for (const auto& side : sides) {
        if (!side.is_diode) continue;
        const int power = side.is_redstone_block ? 15 : side.is_wire ? side.wire_power : side.power.strong;
        maximum = std::max(maximum, power);
    }
    return clamp_power(maximum);
}
[[nodiscard]] constexpr bool repeater_is_locked(std::uint8_t side_power) noexcept { return side_power > 0; }

struct ComparatorSideInput {
    PowerSample power{};
    std::uint8_t wire_power{};
    bool can_provide_power{};
    bool is_redstone_block{};
    bool is_wire{};
};
[[nodiscard]] constexpr std::uint8_t comparator_delay_ticks() noexcept { return 2; }
[[nodiscard]] constexpr std::uint8_t comparator_side_power(const std::array<ComparatorSideInput, 2>& sides) noexcept {
    int maximum = 0;
    for (const auto& side : sides) {
        if (!side.can_provide_power) continue;
        const int power = side.is_redstone_block ? 15 : side.is_wire ? clamp_power(side.wire_power) : side.power.strong;
        maximum = std::max(maximum, power);
    }
    return clamp_power(maximum);
}

struct DiodeInput {
    Direction facing{Direction::north};
    PowerSample rear_power{};
    std::uint8_t rear_wire_power{};
    bool rear_is_wire{};
};
[[nodiscard]] constexpr std::uint8_t diode_input_strength(const DiodeInput& input) noexcept {
    const auto power = redstone_power(input.rear_power);
    if (power >= 15) return power;
    return input.rear_is_wire ? std::max(power, clamp_power(input.rear_wire_power)) : power;
}

struct InventorySlot {
    std::uint32_t count{};
    std::uint32_t max_stack_size{64};
};
[[nodiscard]] constexpr std::uint8_t container_comparator_signal(std::span<const InventorySlot> slots,
                                                                   std::uint32_t inventory_stack_limit) noexcept {
    if (slots.empty()) return 0;
    float fullness = 0.0F;
    std::size_t occupied = 0;
    for (const auto& slot : slots) {
        if (slot.count != 0) {
            const auto limit = std::min(inventory_stack_limit, slot.max_stack_size);
            if (limit != 0) fullness += static_cast<float>(slot.count) / static_cast<float>(limit);
            ++occupied;
        }
    }
    fullness /= static_cast<float>(slots.size());
    const auto analog = static_cast<int>(fullness * 14.0F);
    return static_cast<std::uint8_t>(std::clamp(analog + (occupied != 0 ? 1 : 0), 0, 15));
}

enum class ComparatorMode : std::uint8_t { compare, subtract };
struct ComparatorState {
    Direction facing{Direction::north};
    ComparatorMode mode{ComparatorMode::compare};
    bool powered{};
};

[[nodiscard]] constexpr ComparatorState comparator_state_from_meta(std::uint8_t meta) noexcept {
    constexpr std::array<Direction, 4> horizontal{Direction::south, Direction::west, Direction::north, Direction::east};
    return {horizontal[meta & 3U], (meta & 4U) != 0 ? ComparatorMode::subtract : ComparatorMode::compare,
            (meta & 8U) != 0};
}
[[nodiscard]] constexpr std::uint8_t comparator_meta(ComparatorState state) noexcept {
    std::uint8_t horizontal_index = 0;
    switch (state.facing) {
        case Direction::south: horizontal_index = 0; break;
        case Direction::west: horizontal_index = 1; break;
        case Direction::north: horizontal_index = 2; break;
        case Direction::east: horizontal_index = 3; break;
        default: break;
    }
    return static_cast<std::uint8_t>(horizontal_index |
        (state.mode == ComparatorMode::subtract ? 4U : 0U) | (state.powered ? 8U : 0U));
}
[[nodiscard]] constexpr std::uint8_t comparator_powered_block_id(bool powered) noexcept {
    return static_cast<std::uint8_t>(powered ? kPoweredComparatorBlockId : kUnpoweredComparatorBlockId);
}

struct ComparatorInput {
    PowerSample rear_power{};
    std::uint8_t rear_wire_power{};
    bool rear_is_wire{};
    bool rear_has_analog_override{};
    std::uint8_t rear_analog_override{};
    bool rear_is_normal_cube{};
    bool second_is_air{};
    bool second_has_analog_override{};
    std::uint8_t second_analog_override{};
    std::uint8_t matching_item_frame_count{};
    std::uint8_t item_frame_analog{};
};

[[nodiscard]] constexpr std::uint8_t comparator_input_strength(const ComparatorInput& input) noexcept {
    auto strength = redstone_power(input.rear_power);
    if (strength < 15 && input.rear_is_wire) strength = std::max(strength, clamp_power(input.rear_wire_power));
    if (input.rear_has_analog_override) return clamp_power(input.rear_analog_override);
    if (strength < 15 && input.rear_is_normal_cube) {
        if (input.second_has_analog_override) return clamp_power(input.second_analog_override);
        if (input.second_is_air && input.matching_item_frame_count == 1)
            return clamp_power(input.item_frame_analog);
    }
    return clamp_power(strength);
}

[[nodiscard]] constexpr std::uint8_t comparator_output(std::uint8_t rear_input, std::uint8_t side_input,
                                                        ComparatorMode mode) noexcept {
    const auto rear = clamp_power(rear_input);
    return mode == ComparatorMode::subtract ? clamp_power(static_cast<int>(rear) - clamp_power(side_input)) : rear;
}
[[nodiscard]] constexpr bool comparator_should_be_powered(std::uint8_t rear_input,
                                                             std::uint8_t side_input) noexcept {
    const auto rear = clamp_power(rear_input);
    const auto side = clamp_power(side_input);
    return rear >= 15 || (rear > 0 && (side == 0 || rear >= side));
}

struct PistonBlock {
    std::uint16_t block_id{};
    float hardness{1.5F};
    PushReaction reaction{PushReaction::normal};
    bool has_tile_entity{};
    bool extended{};
    bool sticky{};
    bool inside_world_border{true};
};

[[nodiscard]] constexpr bool piston_can_push(const PistonBlock& block, BlockPos3 pos, Direction move_direction,
                                              bool destroy_blocks, Direction push_only_direction,
                                              std::int32_t world_height = 256,
                                              bool inside_world_border = true) noexcept {
    if (block.block_id == kObsidianBlockId || !inside_world_border || !block.inside_world_border || pos.y < 0 || pos.y >= world_height ||
        (move_direction == Direction::down && pos.y == 0) ||
        (move_direction == Direction::up && pos.y == world_height - 1)) return false;
    if (block.block_id == kPistonBlockId || block.block_id == kStickyPistonBlockId) {
        if (block.extended) return false;
    } else {
        if (block.hardness == -1.0F || block.block_id == kObsidianBlockId) return false;
        switch (block.reaction) {
            case PushReaction::block: return false;
            case PushReaction::destroy: return destroy_blocks;
            case PushReaction::push_only: return move_direction == push_only_direction;
            case PushReaction::ignore: break;
            case PushReaction::normal: break;
        }
    }
    return !block.has_tile_entity;
}

struct PistonMovePlan {
    bool can_move{};
    std::vector<BlockPos3> to_move;
    std::vector<BlockPos3> to_destroy;
};

using PistonBlockQuery = std::function<PistonBlock(BlockPos3)>;
namespace detail {

[[nodiscard]] constexpr std::uint8_t axis_id(Direction direction) noexcept {
    if (direction == Direction::down || direction == Direction::up) return 0;
    if (direction == Direction::north || direction == Direction::south) return 1;
    return 2;
}

class PistonStructurePlanner {
public:
    PistonStructurePlanner(BlockPos3 piston_position, Direction move_direction, std::int32_t world_height,
                           const PistonBlockQuery& query)
        : piston_position_(piston_position), move_direction_(move_direction), world_height_(world_height), query_(query) {}

    [[nodiscard]] PistonMovePlan plan(BlockPos3 block_to_move, Direction initial_push_only_direction) {
        const auto initial = query_(block_to_move);
        if (!piston_can_push(initial, block_to_move, move_direction_, false,
                             initial_push_only_direction, world_height_)) {
            if (initial.reaction == PushReaction::destroy) {
                result_.to_destroy.push_back(block_to_move);
                result_.can_move = true;
            }
            return result_;
        }
        if (!add_block_line(block_to_move, move_direction_)) return result_;
        for (std::size_t index = 0; index < result_.to_move.size(); ++index) {
            if (query_(result_.to_move[index]).sticky && !add_branching_blocks(result_.to_move[index])) return result_;
        }
        result_.can_move = true;
        return result_;
    }

private:
    [[nodiscard]] bool contains(BlockPos3 position) const {
        return std::find(result_.to_move.begin(), result_.to_move.end(), position) != result_.to_move.end();
    }

    void reorder_at_collision(std::size_t sticky_count, std::size_t collision_index) {
        const auto& blocks = result_.to_move;
        std::vector<BlockPos3> reordered;
        reordered.reserve(blocks.size());
        reordered.insert(reordered.end(), blocks.begin(), blocks.begin() + static_cast<std::ptrdiff_t>(collision_index));
        reordered.insert(reordered.end(), blocks.end() - static_cast<std::ptrdiff_t>(sticky_count), blocks.end());
        reordered.insert(reordered.end(), blocks.begin() + static_cast<std::ptrdiff_t>(collision_index),
                         blocks.end() - static_cast<std::ptrdiff_t>(sticky_count));
        result_.to_move = std::move(reordered);
    }

    [[nodiscard]] bool add_block_line(BlockPos3 origin, Direction branch_direction) {
        auto block = query_(origin);
        if (block.block_id == 0) return true;
        if (!piston_can_push(block, origin, move_direction_, false, branch_direction, world_height_)) return true;
        if (origin == piston_position_ || contains(origin)) return true;

        std::size_t sticky_chain_size = 1;
        if (sticky_chain_size + result_.to_move.size() > 12) return false;
        while (block.sticky) {
            const auto behind = offset(origin, opposite(move_direction_), static_cast<std::int32_t>(sticky_chain_size));
            block = query_(behind);
            if (block.block_id == 0 ||
                !piston_can_push(block, behind, move_direction_, false, opposite(move_direction_), world_height_) ||
                behind == piston_position_) break;
            ++sticky_chain_size;
            if (sticky_chain_size + result_.to_move.size() > 12) return false;
        }

        for (std::size_t index = sticky_chain_size; index > 0; --index) {
            result_.to_move.push_back(offset(origin, opposite(move_direction_), static_cast<std::int32_t>(index - 1)));
        }
        const std::size_t newly_added = sticky_chain_size;
        std::size_t distance = 1;
        for (;;) {
            const auto next = offset(origin, move_direction_, static_cast<std::int32_t>(distance));
            const auto collision = std::find(result_.to_move.begin(), result_.to_move.end(), next);
            if (collision != result_.to_move.end()) {
                const auto collision_index = static_cast<std::size_t>(collision - result_.to_move.begin());
                reorder_at_collision(newly_added, collision_index);
                const auto last = collision_index + newly_added;
                for (std::size_t index = 0; index <= last; ++index) {
                    const auto position = result_.to_move[index];
                    if (query_(position).sticky && !add_branching_blocks(position)) return false;
                }
                return true;
            }

            block = query_(next);
            if (block.block_id == 0) return true;
            if (!piston_can_push(block, next, move_direction_, true, move_direction_, world_height_) ||
                next == piston_position_) return false;
            if (block.reaction == PushReaction::destroy) {
                result_.to_destroy.push_back(next);
                return true;
            }
            if (result_.to_move.size() >= 12) return false;
            result_.to_move.push_back(next);
            ++distance;
        }
    }

    [[nodiscard]] bool add_branching_blocks(BlockPos3 from) {
        for (const auto direction : directions()) {
            if (axis_id(direction) != axis_id(move_direction_) &&
                !add_block_line(offset(from, direction), direction)) return false;
        }
        return true;
    }

    BlockPos3 piston_position_{};
    Direction move_direction_{};
    std::int32_t world_height_{};
    const PistonBlockQuery& query_;
    PistonMovePlan result_{};
};

}  // namespace detail

// Read-only port of BlockPistonStructureHelper: line pushes, sticky chains/branches,
// collision order, destroy lists, and the vanilla 12-block limit. The query must return
// per-state piston facts (push reaction, hardness, tile entity, border, sticky, extended).
[[nodiscard]] inline PistonMovePlan plan_piston_move(BlockPos3 piston_position, Direction piston_facing,
                                                      bool extending, const PistonBlockQuery& query,
                                                      std::int32_t world_height = 256) {
    const auto move_direction = extending ? piston_facing : opposite(piston_facing);
    const auto block_to_move = offset(piston_position, piston_facing, extending ? 1 : 2);
    return detail::PistonStructurePlanner{piston_position, move_direction, world_height, query}
        .plan(block_to_move, move_direction);
}

[[nodiscard]] inline PistonMovePlan plan_piston_line(BlockPos3 first_block, Direction move_direction,
                                                      Direction push_only_direction, const PistonBlockQuery& query,
                                                      BlockPos3 piston_position, std::int32_t world_height = 256) {
    return detail::PistonStructurePlanner{piston_position, move_direction, world_height, query}
        .plan(first_block, push_only_direction);
}

}  // namespace cyane::world
