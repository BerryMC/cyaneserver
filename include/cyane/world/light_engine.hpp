#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <limits>
#include <span>
#include <stdexcept>
#include <unordered_set>
#include <utility>

#include "cyane/world/blocks.hpp"

namespace cyane::world {

inline constexpr std::size_t kLightValueCount = 4096;
inline constexpr std::size_t kLightArrayByteCount = kLightValueCount / 2;

class LightArray {
public:
    using Storage = std::array<std::uint8_t, kLightArrayByteCount>;

    [[nodiscard]] static constexpr std::size_t index(std::size_t x, std::size_t y,
                                                     std::size_t z) noexcept {
        return (y << 8) | (z << 4) | x;
    }

    [[nodiscard]] constexpr std::uint8_t get(std::size_t x, std::size_t y,
                                             std::size_t z) const noexcept {
        if (x >= 16 || y >= 16 || z >= 16) {
            return 0;
        }
        return get_index(index(x, y, z));
    }

    constexpr void set(std::size_t x, std::size_t y, std::size_t z,
                       std::uint8_t value) noexcept {
        if (x < 16 && y < 16 && z < 16) {
            set_index(index(x, y, z), value);
        }
    }

    [[nodiscard]] constexpr std::uint8_t get_index(std::size_t value_index) const noexcept {
        if (value_index >= kLightValueCount) {
            return 0;
        }
        const std::uint8_t byte = data_[value_index >> 1];
        return (value_index & 1u) == 0 ? static_cast<std::uint8_t>(byte & 0x0Fu)
                                       : static_cast<std::uint8_t>((byte >> 4) & 0x0Fu);
    }

    constexpr void set_index(std::size_t value_index, std::uint8_t value) noexcept {
        if (value_index >= kLightValueCount) {
            return;
        }
        std::uint8_t& byte = data_[value_index >> 1];
        const auto nibble = static_cast<std::uint8_t>(value & 0x0Fu);
        if ((value_index & 1u) == 0) {
            byte = static_cast<std::uint8_t>((static_cast<unsigned>(byte) & 0xF0u) | nibble);
        } else {
            byte = static_cast<std::uint8_t>((static_cast<unsigned>(byte) & 0x0Fu) |
                                             (static_cast<unsigned>(nibble) << 4U));
        }
    }

    constexpr void fill(std::uint8_t value) noexcept {
        const auto nibble = static_cast<std::uint8_t>(value & 0x0Fu);
        data_.fill(static_cast<std::uint8_t>(nibble | (nibble << 4)));
    }

    [[nodiscard]] constexpr std::span<std::uint8_t, kLightArrayByteCount> data() noexcept {
        return data_;
    }

    [[nodiscard]] constexpr std::span<const std::uint8_t, kLightArrayByteCount> data() const noexcept {
        return data_;
    }

private:
    Storage data_{};
};

[[nodiscard]] consteval std::array<std::uint8_t, 256> make_light_opacity_table() {
    std::array<std::uint8_t, 256> opacity{};
    std::array<bool, 256> assigned{};
    opacity.fill(15);

    const auto assign = [&opacity, &assigned](unsigned id, std::uint8_t value) constexpr {
        if (id >= opacity.size() || assigned[id]) {
            throw "duplicate or invalid block id in light opacity table";
        }
        assigned[id] = true;
        opacity[id] = value;
    };
    const auto set = [&assign](std::uint8_t value, auto ids) constexpr {
        for (const unsigned id : ids) {
            assign(id, value);
        }
    };

    set(0, std::array{
        0u, 6u, 10u, 11u, 20u, 26u, 27u, 28u, 29u, 31u, 32u, 33u, 34u, 36u, 37u, 38u, 39u, 40u,
        50u, 51u, 52u, 54u, 55u, 59u, 63u, 64u, 65u, 66u, 68u, 69u, 70u, 71u, 72u, 75u, 76u,
        77u, 78u, 81u, 83u, 85u, 90u, 92u, 93u, 94u, 95u, 96u, 101u, 102u, 104u, 105u,
        106u, 107u, 111u, 113u, 115u, 116u, 117u, 118u, 119u, 120u, 122u, 127u, 130u, 131u,
        132u, 138u, 139u, 140u, 141u, 142u, 143u, 144u, 145u, 146u, 147u, 148u, 149u,
        150u, 151u, 154u, 157u, 160u, 165u, 167u, 171u, 175u, 176u, 177u, 178u, 183u,
        184u, 185u, 186u, 187u, 188u, 189u, 190u, 191u, 192u, 193u, 194u, 195u, 196u,
        197u, 198u, 199u, 200u, 209u, 217u, 219u, 220u, 221u, 222u, 223u, 224u, 225u,
        207u, 226u, 227u, 228u, 229u, 230u, 231u, 232u, 233u, 234u,
    });
    set(1, std::array{18u, 30u, 161u});
    set(3, std::array{8u, 9u, 79u, 212u});
    set(15, std::array{43u, 44u, 53u, 60u, 67u, 108u, 109u, 114u, 125u, 126u, 128u,
                        134u, 135u, 136u, 156u, 163u, 164u, 180u, 181u, 182u, 203u,
                        204u, 205u, 208u});
    return opacity;
}

inline constexpr auto kLightOpacityByBlock = make_light_opacity_table();

[[nodiscard]] constexpr std::uint8_t light_opacity(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    return id < kLightOpacityByBlock.size() ? kLightOpacityByBlock[id] : 15;
}

[[nodiscard]] constexpr std::uint8_t light_emission(std::uint16_t state) noexcept {
    switch (block_id(state)) {
        case 10: case 11: case 51: case 89: case 91: case 119: case 124: case 138: case 169:
        case 209:
            return 15;
        case 50: case 198:
            return 14;
        case 62:
            return 13;
        case 90:
            return 11;
        case 74: case 150:
            return 9;
        case 76: case 130:
            return 7;
        case 213:
            return 3;
        case 39: case 40: case 117: case 120: case 122:
            return 1;
        default:
            return 0;
    }
}

struct LightPos {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t z{};

    [[nodiscard]] constexpr bool operator==(const LightPos&) const noexcept = default;
};

enum class LightType : std::uint8_t { Sky, Block };

struct LightAccess {
    std::function<std::uint16_t(LightPos)> block_state;
    std::function<std::uint8_t(LightType, LightPos)> get_light;
    std::function<void(LightType, LightPos, std::uint8_t)> set_light;
    std::function<bool(LightPos)> can_see_sky;
};

class LightEngine {
public:
    explicit LightEngine(LightAccess access, bool has_skylight,
                         std::int32_t min_y = 0, std::int32_t max_y = 256)
        : access_{std::move(access)}, has_skylight_{has_skylight}, min_y_{min_y}, max_y_{max_y} {
        if (!access_.block_state || !access_.get_light || !access_.set_light ||
            (has_skylight_ && !access_.can_see_sky) || min_y_ >= max_y_) {
            throw std::invalid_argument("invalid light engine access or height range");
        }
    }

    [[nodiscard]] bool has_skylight() const noexcept { return has_skylight_; }

    void generate_skylight_column(std::int32_t world_x, std::int32_t world_z) {
        if (!has_skylight_) {
            return;
        }

        std::uint8_t light = 15;
        for (std::int64_t y = max_y_; y-- > min_y_;) {
            const LightPos pos{world_x, static_cast<std::int32_t>(y), world_z};
            std::uint8_t opacity = light_opacity(access_.block_state(pos));
            if (opacity == 0 && light != 15) {
                opacity = 1;
            }
            light = opacity >= light ? 0 : static_cast<std::uint8_t>(light - opacity);

            if (read_light(LightType::Sky, pos) != light) {
                access_.set_light(LightType::Sky, pos, light);
                enqueue_neighborhood(LightType::Sky, pos, {world_x, min_y_, world_z}, true);
            }
        }
    }

    void relight_block(LightPos pos) {
        if (!in_height(pos.y)) {
            return;
        }
        if (has_skylight_) {
            queue_removal(LightType::Sky, pos, read_light(LightType::Sky, pos), pos);
        }
        queue_removal(LightType::Block, pos, read_light(LightType::Block, pos), pos);
    }

    void queue_light(LightType type, LightPos pos) {
        if (!in_height(pos.y) || (type == LightType::Sky && !has_skylight_)) {
            return;
        }
        enqueue_neighborhood(type, pos, pos, false);
    }

    [[nodiscard]] std::size_t process(std::size_t max_steps) {
        std::size_t processed = 0;
        while (processed < max_steps && (!removal_pending_.empty() || !pending_.empty())) {
            if (!removal_pending_.empty()) {
                const RemovalWork removal = removal_pending_.front();
                removal_pending_.pop_front();
                removal_queued_.erase(removal.work);
                ++processed;
                process_removal(removal);
                continue;
            }

            const Work work = pending_.front();
            pending_.pop_front();
            queued_.erase(work);
            ++processed;

            const std::uint8_t next = raw_light(work.type, work.pos);
            if (read_light(work.type, work.pos) == next) {
                continue;
            }

            access_.set_light(work.type, work.pos, next);
            enqueue_neighborhood(work.type, work.pos, work.origin, work.column_region);
        }
        return processed;
    }

    [[nodiscard]] bool has_pending_work() const noexcept {
        return !removal_pending_.empty() || !pending_.empty();
    }
    [[nodiscard]] std::size_t pending_work_count() const noexcept {
        return removal_pending_.size() + pending_.size();
    }

private:
    struct Work {
        LightType type{};
        LightPos pos{};
        LightPos origin{};
        bool column_region{};

        [[nodiscard]] constexpr bool operator==(const Work&) const noexcept = default;
    };

    struct WorkHash {
        [[nodiscard]] std::size_t operator()(const Work& work) const noexcept {
            std::size_t hash = std::hash<std::int32_t>{}(work.pos.x);
            hash ^= std::hash<std::int32_t>{}(work.pos.y) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= std::hash<std::int32_t>{}(work.pos.z) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= static_cast<std::size_t>(work.type) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= std::hash<std::int32_t>{}(work.origin.x) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= std::hash<std::int32_t>{}(work.origin.y) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= std::hash<std::int32_t>{}(work.origin.z) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            hash ^= static_cast<std::size_t>(work.column_region) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            return hash;
        }
    };

    struct RemovalWork {
        Work work{};
        LightPos origin{};
        std::uint8_t expected_light{};
    };

    [[nodiscard]] bool in_height(std::int32_t y) const noexcept {
        return y >= min_y_ && y < max_y_;
    }

    [[nodiscard]] std::uint8_t read_light(LightType type, LightPos pos) const {
        return static_cast<std::uint8_t>(std::min<std::uint8_t>(15, access_.get_light(type, pos)));
    }

    [[nodiscard]] static std::int64_t horizontal_distance(LightPos lhs, LightPos rhs) noexcept {
        const auto dx = std::abs(static_cast<std::int64_t>(lhs.x) - rhs.x);
        const auto dz = std::abs(static_cast<std::int64_t>(lhs.z) - rhs.z);
        return dx + dz;
    }

    [[nodiscard]] static std::int64_t manhattan_distance(LightPos lhs, LightPos rhs) noexcept {
        const auto dx = std::abs(static_cast<std::int64_t>(lhs.x) - rhs.x);
        const auto dy = std::abs(static_cast<std::int64_t>(lhs.y) - rhs.y);
        const auto dz = std::abs(static_cast<std::int64_t>(lhs.z) - rhs.z);
        return dx + dy + dz;
    }

    void enqueue(LightType type, LightPos pos, LightPos origin, bool column_region) {
        constexpr std::int64_t kUpdateRange = 17;
        if ((column_region && horizontal_distance(pos, origin) > kUpdateRange) ||
            (!column_region && manhattan_distance(pos, origin) > kUpdateRange)) {
            return;
        }
        const Work work{type, pos, origin, column_region};
        if (queued_.insert(work).second) {
            pending_.push_back(work);
        }
    }

    [[nodiscard]] static bool offset(LightPos pos, std::int32_t dx, std::int32_t dy,
                                     std::int32_t dz, LightPos& result) noexcept {
        const auto x = static_cast<std::int64_t>(pos.x) + dx;
        const auto y = static_cast<std::int64_t>(pos.y) + dy;
        const auto z = static_cast<std::int64_t>(pos.z) + dz;
        if (x < std::numeric_limits<std::int32_t>::min() ||
            x > std::numeric_limits<std::int32_t>::max() ||
            y < std::numeric_limits<std::int32_t>::min() ||
            y > std::numeric_limits<std::int32_t>::max() ||
            z < std::numeric_limits<std::int32_t>::min() ||
            z > std::numeric_limits<std::int32_t>::max()) {
            return false;
        }
        result = {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                  static_cast<std::int32_t>(z)};
        return true;
    }

    void enqueue_neighborhood(LightType type, LightPos pos, LightPos origin, bool column_region) {
        enqueue(type, pos, origin, column_region);
        constexpr std::array<std::array<std::int32_t, 3>, 6> offsets{{
            {{-1, 0, 0}}, {{1, 0, 0}}, {{0, -1, 0}},
            {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}},
        }};
        for (const auto& delta : offsets) {
            LightPos neighbor{};
            if (offset(pos, delta[0], delta[1], delta[2], neighbor) && in_height(neighbor.y)) {
                enqueue(type, neighbor, origin, column_region);
            }
        }
    }

    void queue_removal(LightType type, LightPos pos, std::uint8_t expected_light, LightPos origin) {
        constexpr std::int64_t kUpdateRange = 17;
        if (expected_light == 0) {
            enqueue_neighborhood(type, pos, origin, false);
            return;
        }
        const Work work{type, pos, origin, false};
        if (manhattan_distance(pos, origin) >= kUpdateRange) {
            enqueue_neighborhood(type, pos, origin, false);
            return;
        }
        if (removal_queued_.insert(work).second) {
            removal_pending_.push_back({work, origin, expected_light});
        }
    }

    void process_removal(const RemovalWork& removal) {
        const Work work = removal.work;
        const std::uint8_t current = read_light(work.type, work.pos);
        if (current == 0 || current != removal.expected_light) {
            enqueue_neighborhood(work.type, work.pos, removal.origin, false);
            return;
        }

        access_.set_light(work.type, work.pos, 0);
        enqueue(work.type, work.pos, removal.origin, false);
        constexpr std::array<std::array<std::int32_t, 3>, 6> offsets{{
            {{-1, 0, 0}}, {{1, 0, 0}}, {{0, -1, 0}},
            {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}},
        }};
        for (const auto& delta : offsets) {
            LightPos neighbor{};
            if (!offset(work.pos, delta[0], delta[1], delta[2], neighbor) || !in_height(neighbor.y)) {
                continue;
            }
            const std::uint8_t neighbor_light = read_light(work.type, neighbor);
            const std::uint8_t opacity = light_opacity(access_.block_state(neighbor));
            const std::uint8_t attenuation = std::max<std::uint8_t>(1, opacity);
            const std::uint8_t dependent_light = current > attenuation
                                                     ? static_cast<std::uint8_t>(current - attenuation)
                                                     : 0;
            if (dependent_light > 0 && neighbor_light == dependent_light &&
                manhattan_distance(neighbor, removal.origin) < 17) {
                queue_removal(work.type, neighbor, neighbor_light, removal.origin);
            } else {
                enqueue(work.type, neighbor, removal.origin, false);
            }
        }
    }

    [[nodiscard]] std::uint8_t raw_light(LightType type, LightPos pos) const {
        if (type == LightType::Sky && access_.can_see_sky(pos)) {
            return 15;
        }

        const std::uint16_t state = access_.block_state(pos);
        std::uint8_t result = type == LightType::Block ? light_emission(state) : 0;
        const std::uint8_t opacity = light_opacity(state);
        if (opacity >= 15) {
            return result;
        }
        const std::uint8_t attenuation = std::max<std::uint8_t>(1, opacity);

        constexpr std::array<std::array<std::int32_t, 3>, 6> offsets{{
            {{-1, 0, 0}}, {{1, 0, 0}}, {{0, -1, 0}},
            {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}},
        }};
        for (const auto& delta : offsets) {
            LightPos neighbor{};
            if (!offset(pos, delta[0], delta[1], delta[2], neighbor) || !in_height(neighbor.y)) {
                continue;
            }
            const std::uint8_t neighbor_light = read_light(type, neighbor);
            const std::uint8_t propagated = neighbor_light > attenuation
                                                ? static_cast<std::uint8_t>(neighbor_light - attenuation)
                                                : 0;
            result = std::max(result, propagated);
            if (result == 15) {
                break;
            }
        }
        return result;
    }

    LightAccess access_;
    bool has_skylight_{};
    std::int32_t min_y_{};
    std::int32_t max_y_{};
    std::deque<RemovalWork> removal_pending_;
    std::deque<Work> pending_;
    std::unordered_set<Work, WorkHash> removal_queued_;
    std::unordered_set<Work, WorkHash> queued_;
};

}  // namespace cyane::world
