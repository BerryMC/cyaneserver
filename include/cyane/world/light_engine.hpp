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
#include "cyane/world/light_tables.hpp"

namespace cyane::world {

struct LightAccess {
    std::function<std::uint16_t(LightPos)> block_state;
    std::function<std::uint8_t(LightType, LightPos)> get_light;
    // 返回 false 表示该位置不可写（未加载/范围外），传播不再向外扩散
    std::function<bool(LightType, LightPos, std::uint8_t)> set_light;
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
                if (access_.set_light(LightType::Sky, pos, light)) {
                    enqueue_neighborhood(LightType::Sky, pos, {world_x, min_y_, world_z}, true);
                }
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

    // 区块初始化用：所有种子共享同一无界原点，避免每个格子的 17 格邻域
    // 各开一条队列造成同一位置被不同 origin 重复展开。
    void queue_light_bulk(LightType type, LightPos pos) {
        if (!in_height(pos.y) || (type == LightType::Sky && !has_skylight_)) {
            return;
        }
        enqueue(type, pos, {0, 0, 0}, false, true);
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

            if (!access_.set_light(work.type, work.pos, next)) {
                continue;
            }
            enqueue_neighborhood(work.type, work.pos, work.origin, work.column_region,
                                 work.unlimited);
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
        bool unlimited{};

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
            hash ^= static_cast<std::size_t>(work.unlimited) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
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

    void enqueue(LightType type, LightPos pos, LightPos origin, bool column_region,
                 bool unlimited = false) {
        constexpr std::int64_t kUpdateRange = 17;
        if (!unlimited &&
            ((column_region && horizontal_distance(pos, origin) > kUpdateRange) ||
            (!column_region && manhattan_distance(pos, origin) > kUpdateRange))) {
            return;
        }
        const Work work{type, pos, origin, column_region, unlimited};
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

    void enqueue_neighborhood(LightType type, LightPos pos, LightPos origin, bool column_region,
                              bool unlimited = false) {
        enqueue(type, pos, origin, column_region, unlimited);
        constexpr std::array<std::array<std::int32_t, 3>, 6> offsets{{
            {{-1, 0, 0}}, {{1, 0, 0}}, {{0, -1, 0}},
            {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}},
        }};
        for (const auto& delta : offsets) {
            LightPos neighbor{};
            if (offset(pos, delta[0], delta[1], delta[2], neighbor) && in_height(neighbor.y)) {
                enqueue(type, neighbor, origin, column_region, unlimited);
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

        if (!access_.set_light(work.type, work.pos, 0)) {
            enqueue_neighborhood(work.type, work.pos, removal.origin, false);
            return;
        }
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
