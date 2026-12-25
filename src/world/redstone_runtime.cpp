#include "cyane/world/redstone_runtime.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <optional>
#include <utility>

#include "cyane/world/blocks.hpp"
#include "cyane/world/world.hpp"

namespace cyane::world {

namespace {

thread_local const RedstoneRuntime* tls_active_runtime = nullptr;

[[nodiscard]] BlockPos3 add(BlockPos3 pos, BlockFaceDelta delta) noexcept {
    return {pos.x + delta.dx, pos.y + delta.dy, pos.z + delta.dz};
}

[[nodiscard]] bool in_height(std::int32_t y) noexcept {
    return y >= 0 && y < kChunkSizeY;
}

[[nodiscard]] bool is_trapdoor_id(std::uint16_t id) noexcept {
    return id == 96 || id == 167;
}

[[nodiscard]] bool is_fence_gate_id(std::uint16_t id) noexcept {
    return id == 107 || (id >= 183 && id <= 187);
}

[[nodiscard]] bool is_diode_id(std::uint16_t id) noexcept {
    return id == 93 || id == 94 || id == 149 || id == 150;
}

[[nodiscard]] bool is_pressure_plate_id(std::uint16_t id) noexcept {
    return id == 70 || id == 72 || id == 147 || id == 148;
}

[[nodiscard]] bool is_weighted_pressure_plate_id(std::uint16_t id) noexcept {
    return id == 147 || id == 148;
}

[[nodiscard]] bool is_daylight_sensor_id(std::uint16_t id) noexcept {
    return id == 151 || id == 178;
}

[[nodiscard]] std::int64_t chunk_key(std::int32_t cx, std::int32_t cz) noexcept {
    return (static_cast<std::int64_t>(cx) << 32) | static_cast<std::uint32_t>(cz);
}

[[nodiscard]] BlockPos3 unpack_pos(std::int64_t key) noexcept {
    const auto pos = unpack_block_pos(key);
    return {pos.x, pos.y, pos.z};
}

// BlockBasePressurePlate.PRESSURE_AABB.offset(pos)：x/z 内缩 0.125..0.875，高 0.25。
constexpr double kPressurePlateMin = 0.125;
constexpr double kPressurePlateMax = 0.875;
constexpr double kPressurePlateHeight = 0.25;

// BlockBasePressurePlate.tickRate=20；BlockPressurePlateWeighted.tickRate=10。
constexpr std::int64_t kPressurePlateTickRate = 20;
constexpr std::int64_t kWeightedPressurePlateTickRate = 10;

// TileEntityDaylightDetector.update：world.getTotalWorldTime() % 20 == 0 时 updatePower。
constexpr std::int64_t kDaylightUpdateInterval = 20;

constexpr float kPi = 3.14159265358979323846F;
constexpr float kTwoPi = 6.28318530717958647692F;
constexpr double kPiDouble = 3.14159265358979323846;
constexpr double kTwoPiDouble = 6.28318530717958647692;

// WorldProvider.calculateCelestialAngle(worldTime, 1.0F)（0..1 的一天相位）。
[[nodiscard]] float celestial_angle(std::int64_t world_time) noexcept {
    const auto ticks = static_cast<std::int32_t>(world_time % 24000);
    float f = (static_cast<float>(ticks) + 1.0F) / 24000.0F - 0.25F;
    if (f < 0.0F) {
        f += 1.0F;
    }
    if (f > 1.0F) {
        f -= 1.0F;
    }
    const float curve =
        1.0F - static_cast<float>((std::cos(static_cast<double>(f) * kPiDouble) + 1.0) / 2.0);
    return f + (curve - f) / 3.0F;
}

[[nodiscard]] std::uint8_t plate_strength(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    const auto meta = static_cast<std::uint8_t>(state_meta(state));
    if (id == 70 || id == 72) {
        return meta != 0 ? 15 : 0;
    }
    return meta;
}

}  // namespace

float celestial_angle_radians(std::int64_t world_time) noexcept {
    return celestial_angle(world_time) * kTwoPi;
}

std::int32_t skylight_subtracted(std::int64_t world_time, float rain_strength,
                                 float thunder_strength) noexcept {
    // World.getSunBrightnessFactor(1.0F)
    const float angle = celestial_angle(world_time);
    float brightness =
        1.0F - (static_cast<float>(std::cos(static_cast<double>(angle) * kTwoPiDouble)) * 2.0F +
                0.5F);
    brightness = std::clamp(brightness, 0.0F, 1.0F);
    brightness = 1.0F - brightness;
    brightness = static_cast<float>(static_cast<double>(brightness) *
                                    (1.0 - static_cast<double>(rain_strength * 5.0F) / 16.0));
    brightness = static_cast<float>(static_cast<double>(brightness) *
                                    (1.0 - static_cast<double>(thunder_strength * 5.0F) / 16.0));
    // World.calculateSkylightSubtracted(1.0F)
    return static_cast<std::int32_t>((1.0F - brightness) * 11.0F);
}

std::uint8_t daylight_detector_power(std::uint8_t sky_light, std::int32_t sky_subtracted,
                                     std::int64_t world_time, bool inverted) noexcept {
    auto power = static_cast<std::int32_t>(sky_light) - sky_subtracted;
    float angle = celestial_angle_radians(world_time);
    if (inverted) {
        power = 15 - power;
    }
    if (power > 0 && !inverted) {
        const float wrap = angle < kPi ? 0.0F : kTwoPi;
        angle += (wrap - angle) * 0.2F;
        // Java Math.round(float) = floor(a + 0.5F)
        power = static_cast<std::int32_t>(std::floor(
            static_cast<float>(power) * static_cast<float>(std::cos(static_cast<double>(angle))) +
            0.5F));
    }
    return static_cast<std::uint8_t>(std::clamp(power, 0, 15));
}

std::optional<PressurePlateSound> pressure_plate_sound(std::uint16_t old_state,
                                                       std::uint16_t new_state) noexcept {
    const auto old_id = block_id(old_state);
    const auto new_id = block_id(new_state);
    if (old_id != new_id || !is_pressure_plate_id(new_id)) {
        return std::nullopt;
    }
    const bool was_pressed = state_meta(old_state) != 0;
    const bool pressed = state_meta(new_state) != 0;
    if (was_pressed == pressed) {
        return std::nullopt;
    }
    switch (new_id) {
        case 70:  // 石质：on 112/0.6，off 111/0.5
            return PressurePlateSound{pressed ? 112 : 111, 0.3F, pressed ? 0.6F : 0.5F};
        case 72:  // 木质：on 127/0.8，off 126/0.7
            return PressurePlateSound{pressed ? 127 : 126, 0.3F, pressed ? 0.8F : 0.7F};
        default:  // 测重（金属）：on 69/0.9，off 68/0.75
            return PressurePlateSound{pressed ? 69 : 68, 0.3F, pressed ? 0.90000004F : 0.75F};
    }
}

RedstoneRuntime::RedstoneRuntime(World& world) : RedstoneRuntime{world, Config{}} {}

RedstoneRuntime::RedstoneRuntime(World& world, Config config)
    : world_{world}, config_{config} {
    world_.set_block_change_observer(
        [this](std::int32_t x, std::int32_t y, std::int32_t z) { on_block_changed(x, y, z); });
}

RedstoneRuntime::~RedstoneRuntime() {
    world_.set_block_change_observer({});
}

void RedstoneRuntime::on_block_changed(BlockPos3 position) {
    if (tls_active_runtime == this || !in_height(position.y)) {
        return;
    }
    const auto key = pack_block_pos(position.x, position.y, position.z);
    std::lock_guard<std::mutex> lock{incoming_mutex_};
    if (incoming_keys_.insert(key).second) {
        incoming_.push_back(position);
    }
}

std::size_t RedstoneRuntime::pending_neighbor_updates() const {
    std::lock_guard<std::mutex> lock{incoming_mutex_};
    return incoming_.size() + carry_.size();
}

std::size_t RedstoneRuntime::pending_scheduled_updates() const {
    return scheduler_.size();
}

void RedstoneRuntime::clear() {
    {
        std::lock_guard<std::mutex> lock{incoming_mutex_};
        incoming_.clear();
        incoming_keys_.clear();
    }
    scheduler_ = BlockUpdateScheduler{};
    carry_.clear();
    powered_trapdoors_.clear();
    comparator_outputs_.clear();
    comparator_modes_.clear();
    repeater_seen_.clear();
    torch_toggles_.clear();
    pressure_plates_.clear();
    daylight_sensors_.clear();
    scanned_chunks_.clear();
    last_discovery_tick_.reset();
    tick_count_.store(0, std::memory_order_relaxed);
}

bool RedstoneRuntime::is_normal_cube(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    if (!is_solid(state)) {
        return false;
    }
    switch (id) {
        case 18:   // leaves
        case 20:   // glass
        case 29: case 33: case 34: case 36:  // pistons
        case 54:   // chest
        case 61: case 62:  // furnace
        case 64: case 71:  // doors
        case 193: case 194: case 195: case 196: case 197:  // wooden doors
        case 79: case 174: case 212:  // ice
        case 95: case 160:  // stained glass
        case 96: case 167:  // trapdoor
        case 107: case 183: case 184: case 185: case 186: case 187:  // fence gate
        case 93: case 94: case 149: case 150:  // repeater / comparator
        case 123: case 124:  // redstone lamp
        case 152:  // redstone block
        case 151: case 178:  // daylight detector
            return false;
        default:
            return true;
    }
}

bool RedstoneRuntime::can_provide_power(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    switch (id) {
        case 55: case 69: case 75: case 76: case 77: case 143:
        case 93: case 94: case 149: case 150: case 152:
        case 70: case 72: case 147: case 148:  // pressure plates
        case 151: case 178:  // daylight detectors
            return true;
        default:
            return false;
    }
}

Direction RedstoneRuntime::torch_facing(std::uint8_t meta) noexcept {
    switch (meta & 0x07U) {
        case 1: return Direction::east;
        case 2: return Direction::west;
        case 3: return Direction::south;
        case 4: return Direction::north;
        default: return Direction::up;
    }
}

std::uint8_t RedstoneRuntime::comparator_output_at(BlockPos3 position) const {
    const auto it = comparator_outputs_.find(
        pack_block_pos(position.x, position.y, position.z));
    return it != comparator_outputs_.end() ? it->second : std::uint8_t{0};
}

std::uint8_t RedstoneRuntime::weak_power(BlockPos3 source, std::uint16_t state,
                                         Direction from_target_to_source) const noexcept {
    const auto id = block_id(state);
    if (id == 152) {
        return 15;
    }
    if (is_pressure_plate_id(id)) {
        return plate_strength(state);
    }
    if (is_daylight_sensor_id(id)) {
        return static_cast<std::uint8_t>(state_meta(state));
    }
    if (id == 69 || id == 77 || id == 143) {
        return (state_meta(state) & 0x08U) != 0 ? 15 : 0;
    }
    if (id == 76) {
        return from_target_to_source != torch_facing(static_cast<std::uint8_t>(state_meta(state)))
                   ? 15
                   : 0;
    }
    if (id == 93 || id == 94 || id == 149 || id == 150) {
        const auto facing = repeater_facing_from_meta(static_cast<std::uint8_t>(state_meta(state)));
        if (from_target_to_source != facing) {
            return 0;
        }
        if (id == 94) {
            return 15;
        }
        if (id == 149 || id == 150) {
            const bool powered = id == 150 || (state_meta(state) & 0x08U) != 0;
            return powered ? comparator_output_at(source) : 0;
        }
    }
    return 0;
}

std::uint8_t RedstoneRuntime::strong_power_from_neighbor(
    BlockPos3 source, std::uint16_t state, Direction from_target_to_source) const {
    const auto id = block_id(state);
    const auto meta = static_cast<std::uint8_t>(state_meta(state));
    if (is_pressure_plate_id(id)) {
        // BlockBasePressurePlate.getStrongPower：仅 UP 面（正下方方块）得到强充能。
        return from_target_to_source == Direction::up ? plate_strength(state) : 0;
    }
    if (id == 69 || id == 77 || id == 143) {
        if ((meta & 0x08U) == 0) {
            return 0;
        }
        const auto target = offset(source, opposite(from_target_to_source));
        return add(source, support_delta(meta)) == target ? 15 : 0;
    }
    if (id == 76) {
        return from_target_to_source == Direction::down ? 15 : 0;
    }
    if (id == 94) {
        return repeater_facing_from_meta(meta) == from_target_to_source ? 15 : 0;
    }
    if (id == 149 || id == 150) {
        const bool powered = id == 150 || (meta & 0x08U) != 0;
        if (powered && repeater_facing_from_meta(meta) == from_target_to_source) {
            return comparator_output_at(source);
        }
    }
    return 0;
}

std::uint8_t RedstoneRuntime::strong_power_at(
    BlockPos3 position, std::optional<BlockPos3> exclude) const {
    std::uint8_t best = 0;
    for (const auto direction : directions()) {
        const auto neighbor = offset(position, direction);
        if (!in_height(neighbor.y) || (exclude && neighbor == *exclude)) {
            continue;
        }
        const auto state = world_.block_at(neighbor.x, neighbor.y, neighbor.z);
        best = std::max(best, strong_power_from_neighbor(neighbor, state, direction));
        if (best == 15) {
            return 15;
        }
    }
    return best;
}

std::uint8_t RedstoneRuntime::power_at(BlockPos3 position,
                                       std::optional<BlockPos3> exclude) const {
    std::uint8_t best = 0;
    for (const auto direction : directions()) {
        const auto neighbor = offset(position, direction);
        if (!in_height(neighbor.y) || (exclude && neighbor == *exclude)) {
            continue;
        }
        const auto state = world_.block_at(neighbor.x, neighbor.y, neighbor.z);
        const auto id = block_id(state);
        std::uint8_t power = 0;
        if (id == 55) {
            power = static_cast<std::uint8_t>(state_meta(state));
        } else if (is_normal_cube(state)) {
            power = strong_power_at(neighbor, exclude);
        } else {
            power = weak_power(neighbor, state, direction);
        }
        best = std::max(best, power);
        if (best == 15) {
            return 15;
        }
    }
    return best;
}

std::uint8_t RedstoneRuntime::diode_input_power(BlockPos3 position, std::uint16_t state) const {
    const auto facing =
        repeater_facing_from_meta(static_cast<std::uint8_t>(state_meta(state)));
    const auto input = offset(position, facing);
    if (!in_height(input.y)) {
        return 0;
    }
    const auto input_state = world_.block_at(input.x, input.y, input.z);
    if (block_id(input_state) == 55) {
        return static_cast<std::uint8_t>(state_meta(input_state));
    }
    if (is_normal_cube(input_state)) {
        return strong_power_at(input, std::nullopt);
    }
    return weak_power(input, input_state, facing);
}

std::uint8_t RedstoneRuntime::diode_side_power(BlockPos3 position, std::uint16_t state,
                                               bool only_diodes) const {
    const auto facing =
        repeater_facing_from_meta(static_cast<std::uint8_t>(state_meta(state)));
    std::uint8_t best = 0;
    for (const auto side : {rotate_y(facing), rotate_y_ccw(facing)}) {
        const auto neighbor = offset(position, side);
        if (!in_height(neighbor.y)) {
            continue;
        }
        const auto neighbor_state = world_.block_at(neighbor.x, neighbor.y, neighbor.z);
        const auto neighbor_id = block_id(neighbor_state);
        std::uint8_t power = 0;
        if (only_diodes) {
            if (is_diode_id(neighbor_id)) {
                power = strong_power_from_neighbor(neighbor, neighbor_state, side);
            }
        } else if (neighbor_id == 55) {
            power = static_cast<std::uint8_t>(state_meta(neighbor_state));
        } else if (neighbor_id == 152) {
            power = 15;
        } else if (can_provide_power(neighbor_state)) {
            power = strong_power_from_neighbor(neighbor, neighbor_state, side);
        }
        best = std::max(best, power);
        if (best == 15) {
            return 15;
        }
    }
    return best;
}

bool RedstoneRuntime::torch_should_be_off(BlockPos3 position, std::uint16_t state) const {
    const auto facing = torch_facing(static_cast<std::uint8_t>(state_meta(state)));
    const auto support = offset(position, opposite(facing));
    const auto support_state = world_.block_at(support.x, support.y, support.z);
    if (!is_normal_cube(support_state)) {
        return weak_power(support, support_state, facing) > 0 ||
               power_at(support, position) > 0;
    }
    return strong_power_at(support, position) > 0;
}

bool RedstoneRuntime::torch_burned_out(BlockPos3 position, std::uint64_t now,
                                       bool record_off) {
    auto& toggles = torch_toggles_[pack_block_pos(position.x, position.y, position.z)];
    while (!toggles.empty() && now > toggles.front() && now - toggles.front() > 60) {
        toggles.pop_front();
    }
    if (record_off) {
        toggles.push_back(now);
    }
    return toggles.size() >= 8;
}

std::optional<std::uint16_t> RedstoneRuntime::loaded_block_state(BlockPos3 position) const {
    if (!in_height(position.y)) {
        return std::nullopt;
    }
    const auto chunk_pos = ChunkPos::from_world(position.x, position.z);
    if (!chunk_pos || !world_.contains(*chunk_pos)) {
        return std::nullopt;
    }
    return world_.block_at(position.x, position.y, position.z);
}

RedstoneRuntime::PlateOccupancy RedstoneRuntime::plate_occupancy_at(
    BlockPos3 position, std::span<const RedstoneEntitySample> entities) const noexcept {
    PlateOccupancy occupancy;
    const double min_x = position.x + kPressurePlateMin;
    const double max_x = position.x + kPressurePlateMax;
    const double min_y = position.y;
    const double max_y = position.y + kPressurePlateHeight;
    const double min_z = position.z + kPressurePlateMin;
    const double max_z = position.z + kPressurePlateMax;
    for (const auto& entity : entities) {
        if (entity.width <= 0.0F || entity.height <= 0.0F) {
            continue;
        }
        const double half = 0.5 * static_cast<double>(entity.width);
        const double entity_min_x = entity.x - half;
        const double entity_max_x = entity.x + half;
        const double entity_min_y = entity.y;
        const double entity_max_y = entity.y + static_cast<double>(entity.height);
        const double entity_min_z = entity.z - half;
        const double entity_max_z = entity.z + half;
        // AxisAlignedBB.intersects：严格不等（贴边不算重叠）
        if (!(entity_min_x < max_x && entity_max_x > min_x &&
              entity_min_y < max_y && entity_max_y > min_y &&
              entity_min_z < max_z && entity_max_z > min_z)) {
            continue;
        }
        ++occupancy.all;
        if (entity.living) {
            ++occupancy.living;
        }
    }
    return occupancy;
}

std::uint8_t RedstoneRuntime::pressure_plate_output_meta(
    std::uint16_t state, const PlateOccupancy& occupancy) noexcept {
    const auto id = block_id(state);
    if (id == 70) {  // 石质：MOBS（仅 EntityLivingBase）
        return occupancy.living > 0 ? 1 : 0;
    }
    if (id == 72) {  // 木质：EVERYTHING
        return occupancy.all > 0 ? 1 : 0;
    }
    if (!is_weighted_pressure_plate_id(id)) {
        return 0;
    }
    const auto max_weight = id == 147 ? std::size_t{15} : std::size_t{150};
    const auto count = std::min(occupancy.all, max_weight);
    if (count == 0) {
        return 0;
    }
    // BlockPressurePlateWeighted.computeRedstoneStrength
    const float fraction = static_cast<float>(count) / static_cast<float>(max_weight);
    const auto power = static_cast<std::int32_t>(std::ceil(fraction * 15.0F));
    return static_cast<std::uint8_t>(std::clamp(power, 0, 15));
}

std::int64_t RedstoneRuntime::pressure_plate_tick_rate(std::uint16_t state) noexcept {
    return is_weighted_pressure_plate_id(block_id(state)) ? kWeightedPressurePlateTickRate
                                                          : kPressurePlateTickRate;
}

void RedstoneRuntime::register_pressure_plate(BlockPos3 position, std::uint16_t state,
                                              std::int64_t now) {
    const auto id = block_id(state);
    if (!is_pressure_plate_id(id)) {
        return;
    }
    pressure_plates_.insert(pack_block_pos(position.x, position.y, position.z));
    if (state_meta(state) != 0 && !scheduler_.is_scheduled(position, id)) {
        (void)scheduler_.schedule(position, id, now, pressure_plate_tick_rate(state));
    }
}

bool RedstoneRuntime::register_daylight_sensor(BlockPos3 position, std::uint16_t state) {
    const auto id = block_id(state);
    // BlockDaylightDetector.updatePower 在无天空光维度直接返回
    if (!is_daylight_sensor_id(id) || !world_.has_skylight()) {
        return false;
    }
    const auto key = pack_block_pos(position.x, position.y, position.z);
    const auto it = daylight_sensors_.find(key);
    if (it == daylight_sensors_.end()) {
        daylight_sensors_.emplace(key, id);
        return false;
    }
    if (it->second != id) {
        it->second = id;
        return true;
    }
    return false;
}

void RedstoneRuntime::prune_environment_blocks(
    const std::unordered_set<std::int64_t>& loaded_chunks) {
    for (auto it = pressure_plates_.begin(); it != pressure_plates_.end();) {
        const auto pos = unpack_pos(*it);
        const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
        if (!chunk_pos || !loaded_chunks.contains(chunk_key(chunk_pos->x, chunk_pos->z))) {
            it = pressure_plates_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = daylight_sensors_.begin(); it != daylight_sensors_.end();) {
        const auto pos = unpack_pos(it->first);
        const auto chunk_pos = ChunkPos::from_world(pos.x, pos.z);
        if (!chunk_pos || !loaded_chunks.contains(chunk_key(chunk_pos->x, chunk_pos->z))) {
            it = daylight_sensors_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = scanned_chunks_.begin(); it != scanned_chunks_.end();) {
        if (!loaded_chunks.contains(*it)) {
            it = scanned_chunks_.erase(it);
        } else {
            ++it;
        }
    }
}

void RedstoneRuntime::discover_environment_blocks(
    std::int64_t now, std::span<const RedstoneEntitySample> entities) {
    if (last_discovery_tick_ &&
        now - *last_discovery_tick_ < config_.discovery_interval_ticks) {
        return;
    }
    last_discovery_tick_ = now;
    const auto loaded_positions = world_.loaded_chunk_positions();
    std::unordered_set<std::int64_t> loaded;
    loaded.reserve(loaded_positions.size());
    for (const auto& pos : loaded_positions) {
        loaded.insert(chunk_key(pos.x, pos.z));
    }
    prune_environment_blocks(loaded);
    if (config_.chunk_scan_budget == 0) {
        return;
    }
    std::vector<ChunkPos> candidates;
    candidates.reserve(loaded_positions.size());
    for (const auto& pos : loaded_positions) {
        if (!scanned_chunks_.contains(chunk_key(pos.x, pos.z))) {
            candidates.push_back(pos);
        }
    }
    if (candidates.empty()) {
        return;
    }
    // 含实体样本的区块优先扫描，保证玩家/生物附近的压力板与阳光传感器尽快登记。
    std::unordered_set<std::int64_t> hot;
    hot.reserve(entities.size());
    for (const auto& entity : entities) {
        const auto pos = ChunkPos::from_world(entity.x, entity.z);
        if (pos) {
            hot.insert(chunk_key(pos->x, pos->z));
        }
    }
    std::vector<ChunkPos> ordered;
    ordered.reserve(candidates.size());
    for (const auto& pos : candidates) {
        if (hot.contains(chunk_key(pos.x, pos.z))) {
            ordered.push_back(pos);
        }
    }
    for (const auto& pos : candidates) {
        if (!hot.contains(chunk_key(pos.x, pos.z))) {
            ordered.push_back(pos);
        }
    }
    const auto limit = std::min(config_.chunk_scan_budget, ordered.size());
    for (std::size_t i = 0; i < limit; ++i) {
        const auto pos = ordered[i];
        std::vector<std::pair<BlockPos3, std::uint16_t>> plates;
        std::vector<std::pair<BlockPos3, std::uint16_t>> sensors;
        world_.scan_loaded_chunk(
            pos, [&](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                const auto id = block_id(state);
                if (is_pressure_plate_id(id)) {
                    plates.emplace_back(BlockPos3{x, y, z}, state);
                } else if (is_daylight_sensor_id(id)) {
                    sensors.emplace_back(BlockPos3{x, y, z}, state);
                }
            });
        scanned_chunks_.insert(chunk_key(pos.x, pos.z));
        for (const auto& [position, state] : plates) {
            register_pressure_plate(position, state, now);
        }
        for (const auto& [position, state] : sensors) {
            (void)register_daylight_sensor(position, state);
        }
    }
}

std::vector<RedstoneBlockChange> RedstoneRuntime::tick(const RedstoneTickInput& input) {
    std::vector<RedstoneBlockChange> changes;
    const auto now = static_cast<std::int64_t>(
        tick_count_.fetch_add(1, std::memory_order_relaxed) + 1);

    struct TlsGuard {
        const RedstoneRuntime*& slot;
        ~TlsGuard() { slot = nullptr; }
    } tls_guard{tls_active_runtime};
    tls_active_runtime = this;

    struct WorkItem {
        BlockPos3 position{};
        bool scheduled{false};
    };
    std::deque<WorkItem> work;
    std::unordered_set<std::uint64_t> work_seen;
    const auto work_key = [](BlockPos3 position, bool scheduled) noexcept {
        const auto packed = static_cast<std::uint64_t>(
            pack_block_pos(position.x, position.y, position.z));
        return (packed << 1U) | (scheduled ? 1U : 0U);
    };
    const auto enqueue_work = [&](BlockPos3 position, bool scheduled) {
        if (!in_height(position.y)) {
            return;
        }
        if (work_seen.insert(work_key(position, scheduled)).second) {
            work.push_back(WorkItem{position, scheduled});
        }
    };
    const auto enqueue_neighborhood = [&](BlockPos3 center) {
        for (std::int32_t dx = -2; dx <= 2; ++dx) {
            for (std::int32_t dy = -2; dy <= 2; ++dy) {
                for (std::int32_t dz = -2; dz <= 2; ++dz) {
                    if (std::abs(dx) + std::abs(dy) + std::abs(dz) > 2) {
                        continue;
                    }
                    enqueue_work({center.x + dx, center.y + dy, center.z + dz}, false);
                }
            }
        }
    };
    const auto apply_state = [&](BlockPos3 position, std::uint16_t desired) {
        const auto old = world_.block_at(position.x, position.y, position.z);
        if (old == desired) {
            return;
        }
        world_.set_block(position.x, position.y, position.z, desired);
        changes.push_back(RedstoneBlockChange{position, old, desired});
        enqueue_neighborhood(position);
    };
    const auto schedule_update = [&](BlockPos3 position, std::uint16_t block_id,
                                     std::int64_t delay) {
        (void)scheduler_.schedule(position, block_id, now, delay);
    };
    std::unordered_set<std::int64_t> scheduled_this_tick;
    const auto diode_pending = [&](BlockPos3 position, std::uint16_t canonical_id) {
        const auto key = pack_block_pos(position.x, position.y, position.z);
        return scheduled_this_tick.contains(key) ||
               scheduler_.is_scheduled(position, canonical_id);
    };

    std::deque<BlockPos3> pulled;
    {
        std::lock_guard<std::mutex> lock{incoming_mutex_};
        pulled.swap(incoming_);
        incoming_keys_.clear();
    }
    for (const auto& position : pulled) {
        enqueue_neighborhood(position);
    }
    for (const auto& position : carry_) {
        enqueue_work(position, false);
    }
    carry_.clear();
    (void)scheduler_.tick(now, config_.scheduled_budget, [&](const ScheduledBlockUpdate& update) {
        scheduled_this_tick.insert(
            pack_block_pos(update.position.x, update.position.y, update.position.z));
        enqueue_work(update.position, true);
    });

    // ---- 压力板 / 阳光传感器 ----
    discover_environment_blocks(now, input.entities);

    const auto update_daylight_sensor = [&](BlockPos3 position, std::uint16_t state) {
        if (!world_.has_skylight()) {
            return;
        }
        const auto sky = world_.sky_light_at(position.x, position.y, position.z);
        const bool inverted = block_id(state) == 178;
        const auto desired = daylight_detector_power(
            sky, input.skylight_subtracted, input.world_time, inverted);
        apply_state(position, static_cast<std::uint16_t>((block_id(state) << 4) | desired));
    };

    // 变更位置先同步登记：压力板需在实体感应前进入登记表；
    // 阳光传感器类型切换（151↔178，原版右键翻转）会立即 updatePower。
    const auto sync_environment_position = [&](BlockPos3 position) {
        const auto key = pack_block_pos(position.x, position.y, position.z);
        const auto state = loaded_block_state(position);
        if (!state) {
            return;
        }
        const auto id = block_id(*state);
        if (is_pressure_plate_id(id)) {
            pressure_plates_.insert(key);
            if (state_meta(*state) != 0 && !scheduler_.is_scheduled(position, id)) {
                schedule_update(position, id, pressure_plate_tick_rate(*state));
            }
        } else {
            pressure_plates_.erase(key);
        }
        if (is_daylight_sensor_id(id)) {
            const bool kind_changed = register_daylight_sensor(position, *state);
            if (kind_changed && input.environment) {
                update_daylight_sensor(position, *state);
            }
        } else {
            daylight_sensors_.erase(key);
        }
    };
    for (const auto& position : pulled) {
        sync_environment_position(position);
    }

    // 实体样本 → 登记压力板的占用计数。按实体包围盒枚举候选方块，
    // 只对登记在表的压力板做精确 AABB 判定，避免 压力板×实体 全量交叉扫描。
    std::unordered_map<std::int64_t, PlateOccupancy> occupancy;
    if (input.environment && !pressure_plates_.empty() && !input.entities.empty()) {
        for (const auto& entity : input.entities) {
            if (entity.width <= 0.0F || entity.height <= 0.0F) {
                continue;
            }
            const double half = 0.5 * static_cast<double>(entity.width);
            const double entity_min_x = entity.x - half;
            const double entity_max_x = entity.x + half;
            const double entity_min_y = entity.y;
            const double entity_max_y = entity.y + static_cast<double>(entity.height);
            const double entity_min_z = entity.z - half;
            const double entity_max_z = entity.z + half;
            const auto bx0 = static_cast<std::int32_t>(std::floor(entity_min_x)) - 1;
            const auto bx1 = static_cast<std::int32_t>(std::floor(entity_max_x)) + 1;
            const auto by0 = static_cast<std::int32_t>(std::floor(entity_min_y)) - 1;
            const auto by1 = static_cast<std::int32_t>(std::floor(entity_max_y)) + 1;
            const auto bz0 = static_cast<std::int32_t>(std::floor(entity_min_z)) - 1;
            const auto bz1 = static_cast<std::int32_t>(std::floor(entity_max_z)) + 1;
            for (auto by = by0; by <= by1; ++by) {
                if (!in_height(by)) {
                    continue;
                }
                for (auto bz = bz0; bz <= bz1; ++bz) {
                    for (auto bx = bx0; bx <= bx1; ++bx) {
                        const auto key = pack_block_pos(bx, by, bz);
                        if (!pressure_plates_.contains(key)) {
                            continue;
                        }
                        if (!(entity_min_x < bx + kPressurePlateMax &&
                              entity_max_x > bx + kPressurePlateMin &&
                              entity_min_y < by + kPressurePlateHeight && entity_max_y > by &&
                              entity_min_z < bz + kPressurePlateMax &&
                              entity_max_z > bz + kPressurePlateMin)) {
                            continue;
                        }
                        auto& entry = occupancy[key];
                        ++entry.all;
                        if (entity.living) {
                            ++entry.living;
                        }
                    }
                }
            }
        }
    }

    if (input.environment) {
        // 未受压压力板对应原版 onEntityCollision：本 tick 立即上电并排定 tickRate 后复检。
        for (const auto& [key, entry] : occupancy) {
            const auto position = unpack_pos(key);
            const auto state = loaded_block_state(position);
            if (!state) {
                pressure_plates_.erase(key);
                continue;
            }
            const auto id = block_id(*state);
            if (!is_pressure_plate_id(id)) {
                pressure_plates_.erase(key);
                continue;
            }
            if (state_meta(*state) == 0) {
                const auto desired = pressure_plate_output_meta(*state, entry);
                if (desired != 0) {
                    apply_state(position, static_cast<std::uint16_t>((id << 4) | desired));
                    schedule_update(position, id, pressure_plate_tick_rate(*state));
                }
            } else if (!scheduled_this_tick.contains(key) &&
                       !scheduler_.is_scheduled(position, id)) {
                schedule_update(position, id, pressure_plate_tick_rate(*state));
            }
        }
        // 阳光传感器：原版 TileEntityDaylightDetector 在 totalWorldTime % 20 == 0 时 updatePower。
        if (input.total_world_time % kDaylightUpdateInterval == 0) {
            for (auto it = daylight_sensors_.begin(); it != daylight_sensors_.end();) {
                const auto position = unpack_pos(it->first);
                const auto state = loaded_block_state(position);
                if (!state) {
                    ++it;
                    continue;
                }
                if (!is_daylight_sensor_id(block_id(*state))) {
                    it = daylight_sensors_.erase(it);
                    continue;
                }
                update_daylight_sensor(position, *state);
                ++it;
            }
        }
    }

    std::size_t neighbor_processed = 0;
    std::vector<WorkItem> leftovers;
    while (!work.empty()) {
        const auto item = work.front();
        work.pop_front();
        work_seen.erase(work_key(item.position, item.scheduled));
        if (!item.scheduled) {
            if (neighbor_processed >= config_.neighbor_budget) {
                leftovers.push_back(item);
                continue;
            }
            ++neighbor_processed;
        }
        if (!in_height(item.position.y)) {
            continue;
        }
        const auto position = item.position;
        // 延迟 tick 也可能指向已卸载区块：不要因陈旧调度而物化/重载区块。
        if (item.scheduled) {
            const auto chunk_pos = ChunkPos::from_world(position.x, position.z);
            if (!chunk_pos || !world_.contains(*chunk_pos)) {
                // 区块重载后需重新扫描其中的压力板/阳光传感器（可能丢失本次调度）
                if (chunk_pos) {
                    scanned_chunks_.erase(chunk_key(chunk_pos->x, chunk_pos->z));
                }
                continue;
            }
        }
        const auto state = world_.block_at(position.x, position.y, position.z);
        const auto id = block_id(state);
        const auto pack_key = pack_block_pos(position.x, position.y, position.z);
        if (id != 96 && id != 167) {
            powered_trapdoors_.erase(pack_key);
        }
        if (id != 75 && id != 76) {
            torch_toggles_.erase(pack_key);
        }
        if (id != 93 && id != 94) {
            repeater_seen_.erase(pack_key);
        }
        if (id != 149 && id != 150) {
            comparator_outputs_.erase(pack_key);
            comparator_modes_.erase(pack_key);
        }
        if (!is_pressure_plate_id(id) && !pressure_plates_.empty()) {
            pressure_plates_.erase(pack_key);
        }
        if (!is_daylight_sensor_id(id) && !daylight_sensors_.empty()) {
            daylight_sensors_.erase(pack_key);
        }
        if (state == kStateAir) {
            continue;
        }
        const auto meta = static_cast<std::uint8_t>(state_meta(state));

        if (is_pressure_plate_id(id)) {
            pressure_plates_.insert(pack_key);
            if (item.scheduled) {
                const auto count = plate_occupancy_at(position, input.entities);
                const auto desired = pressure_plate_output_meta(state, count);
                if (desired != meta) {
                    apply_state(position, static_cast<std::uint16_t>((id << 4) | desired));
                }
                if (desired > 0) {
                    schedule_update(position, id, pressure_plate_tick_rate(state));
                }
            } else if (meta != 0 && !scheduler_.is_scheduled(position, id)) {
                schedule_update(position, id, pressure_plate_tick_rate(state));
            }
            continue;
        }
        if (is_daylight_sensor_id(id)) {
            const bool kind_changed = register_daylight_sensor(position, state);
            if (kind_changed && input.environment) {
                update_daylight_sensor(position, state);
            }
            continue;
        }
        if (id == 55) {
            std::uint8_t power = 0;
            for (const auto direction : directions()) {
                const auto neighbor = offset(position, direction);
                if (!in_height(neighbor.y)) {
                    continue;
                }
                const auto neighbor_state =
                    world_.block_at(neighbor.x, neighbor.y, neighbor.z);
                if (block_id(neighbor_state) == 55) {
                    const auto neighbor_power =
                        static_cast<std::uint8_t>(state_meta(neighbor_state));
                    power = std::max(power, neighbor_power > 0
                                                ? static_cast<std::uint8_t>(neighbor_power - 1)
                                                : std::uint8_t{0});
                } else if (is_normal_cube(neighbor_state)) {
                    power = std::max(power, strong_power_at(neighbor, std::nullopt));
                } else {
                    power = std::max(power, weak_power(neighbor, neighbor_state, direction));
                }
                if (power == 15) {
                    break;
                }
            }
            apply_state(position, static_cast<std::uint16_t>((55 << 4) | power));
            continue;
        }
        if (id == 75 || id == 76) {
            const bool on = id == 76;
            const bool should_be_off = torch_should_be_off(position, state);
            if (item.scheduled) {
                if (on && should_be_off) {
                    apply_state(position, static_cast<std::uint16_t>((75 << 4) | meta));
                    if (torch_burned_out(position, static_cast<std::uint64_t>(now), true)) {
                        schedule_update(position, 76, 160);
                    }
                } else if (!on && !should_be_off &&
                           !torch_burned_out(position, static_cast<std::uint64_t>(now), false)) {
                    apply_state(position, static_cast<std::uint16_t>((76 << 4) | meta));
                }
            } else if (on == should_be_off) {
                schedule_update(position, 76, 2);
            }
            continue;
        }
        if (id == 93 || id == 94) {
            const auto first_seen = repeater_seen_.insert(pack_key).second;
            const bool locked = diode_side_power(position, state, true) > 0;
            const bool desired_powered = diode_input_power(position, state) > 0;
            const bool powered = id == 94;
            if (item.scheduled) {
                if (locked) {
                    continue;
                }
                if (powered && !desired_powered) {
                    apply_state(position, static_cast<std::uint16_t>((93 << 4) | meta));
                } else if (!powered) {
                    apply_state(position, static_cast<std::uint16_t>((94 << 4) | meta));
                    if (!desired_powered) {
                        const auto delay_ticks = static_cast<std::int64_t>(
                            repeater_delay_ticks(repeater_delay_from_meta(meta)));
                        schedule_update(position, 93, delay_ticks);
                    }
                }
            } else if (!locked && desired_powered != powered &&
                       !diode_pending(position, 93)) {
                const auto delay_ticks =
                    first_seen ? std::int64_t{1}
                               : static_cast<std::int64_t>(
                                     repeater_delay_ticks(repeater_delay_from_meta(meta)));
                schedule_update(position, 93, delay_ticks);
            }
            continue;
        }
        if (id == 149 || id == 150) {
            const bool subtract = (meta & 0x04U) != 0;
            const auto rear = diode_input_power(position, state);
            const auto side = diode_side_power(position, state, false);
            const auto desired_output = comparator_output(
                rear, side, subtract ? ComparatorMode::subtract : ComparatorMode::compare);
            const bool desired_powered = comparator_should_be_powered(rear, side);
            const auto previous_output = comparator_output_at(position);
            const auto mode_bits = static_cast<std::uint8_t>(meta & 0x07U);
            const auto mode_it = comparator_modes_.find(pack_key);
            const bool first_seen = mode_it == comparator_modes_.end();
            const bool mode_changed = !first_seen && mode_it->second != mode_bits;
            comparator_modes_[pack_key] = mode_bits;
            const bool powered = id == 150 || (meta & 0x08U) != 0;
            if (item.scheduled || mode_changed) {
                comparator_outputs_[pack_key] = desired_output;
                const auto new_meta = static_cast<std::uint8_t>(
                    (meta & 0x07U) | (desired_powered ? 0x08U : 0x00U));
                const auto desired_state =
                    static_cast<std::uint16_t>((149 << 4) | new_meta);
                const bool state_changed =
                    world_.block_at(position.x, position.y, position.z) != desired_state;
                if (state_changed) {
                    apply_state(position, desired_state);
                }
                if (state_changed || mode_changed || previous_output != desired_output) {
                    enqueue_neighborhood(position);
                }
            } else if ((previous_output != desired_output || powered != desired_powered) &&
                       !diode_pending(position, 149)) {
                schedule_update(position, 149, first_seen ? 1 : 2);
            }
            continue;
        }
        if (id == 123 || id == 124) {
            const bool powered = power_at(position, std::nullopt) > 0;
            if (item.scheduled) {
                if (id == 124 && !powered) {
                    apply_state(position, static_cast<std::uint16_t>((123 << 4) | meta));
                }
            } else if (id == 123 && powered) {
                apply_state(position, static_cast<std::uint16_t>((124 << 4) | meta));
            } else if (id == 124 && !powered) {
                schedule_update(position, 124, 4);
            }
            continue;
        }
        if (is_door(id)) {
            const BlockPos3 lower = (meta & 0x08U) != 0
                                        ? BlockPos3{position.x, position.y - 1, position.z}
                                        : position;
            const BlockPos3 upper{lower.x, lower.y + 1, lower.z};
            if (!in_height(lower.y) || !in_height(upper.y)) {
                continue;
            }
            const auto lower_state = world_.block_at(lower.x, lower.y, lower.z);
            const auto upper_state = world_.block_at(upper.x, upper.y, upper.z);
            if (block_id(lower_state) != id || block_id(upper_state) != id) {
                continue;
            }
            const bool powered = power_at(lower, std::nullopt) > 0 ||
                                 power_at(upper, std::nullopt) > 0;
            const auto lower_meta = static_cast<std::uint8_t>(state_meta(lower_state));
            const auto upper_meta = static_cast<std::uint8_t>(state_meta(upper_state));
            const bool upper_powered = (upper_meta & 0x02U) != 0;
            if (powered == upper_powered) {
                continue;
            }
            const auto powered_bit = powered ? std::uint8_t{0x02} : std::uint8_t{0x00};
            apply_state(upper, static_cast<std::uint16_t>(
                                   (id << 4) | ((upper_meta & ~uint8_t{0x02}) | powered_bit)));
            const auto open_bit = powered ? std::uint8_t{0x04} : std::uint8_t{0x00};
            apply_state(lower, static_cast<std::uint16_t>(
                                   (id << 4) | ((lower_meta & ~uint8_t{0x04}) | open_bit)));
            continue;
        }
        if (is_trapdoor_id(id)) {
            const bool powered = power_at(position, std::nullopt) > 0;
            const auto key = pack_block_pos(position.x, position.y, position.z);
            if (powered) {
                powered_trapdoors_.insert(key);
                if ((meta & 0x04U) == 0) {
                    apply_state(position, static_cast<std::uint16_t>(
                                              (id << 4) | static_cast<std::uint8_t>(meta | 0x04U)));
                }
            } else if (powered_trapdoors_.erase(key) != 0 && (meta & 0x04U) != 0) {
                apply_state(position, static_cast<std::uint16_t>(
                                          (id << 4) | static_cast<std::uint8_t>(meta & ~uint8_t{0x04})));
            }
            continue;
        }
        if (is_fence_gate_id(id)) {
            const bool powered = power_at(position, std::nullopt) > 0;
            if (((meta & 0x08U) != 0) != powered) {
                const auto new_meta = static_cast<std::uint8_t>(
                    (meta & ~uint8_t{0x0C}) | (powered ? std::uint8_t{0x0C} : std::uint8_t{0x00}));
                apply_state(position, static_cast<std::uint16_t>((id << 4) | new_meta));
            }
        }
    }

    if (!leftovers.empty()) {
        for (const auto& item : leftovers) {
            carry_.push_back(item.position);
        }
    }
    return changes;
}

}  // namespace cyane::world
