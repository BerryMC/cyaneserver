#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cyane/world/redstone.hpp"

namespace cyane::world {

class World;

struct RedstoneBlockChange {
    BlockPos3 position{};
    std::uint16_t old_state{};
    std::uint16_t new_state{};
};

// 运行期红石核心：邻居更新队列 + 原版延迟 tick 调度。
// 变更通知线程安全；tick() 在服务器主 tick 线程调用。
class RedstoneRuntime {
public:
    struct Config {
        std::size_t neighbor_budget{8192};
        std::size_t scheduled_budget{4096};
    };

    explicit RedstoneRuntime(World& world);
    RedstoneRuntime(World& world, Config config);
    ~RedstoneRuntime();
    RedstoneRuntime(const RedstoneRuntime&) = delete;
    RedstoneRuntime& operator=(const RedstoneRuntime&) = delete;

    void on_block_changed(BlockPos3 position);
    void on_block_changed(std::int32_t x, std::int32_t y, std::int32_t z) {
        on_block_changed(BlockPos3{x, y, z});
    }

    [[nodiscard]] std::vector<RedstoneBlockChange> tick();
    [[nodiscard]] std::size_t pending_neighbor_updates() const;
    [[nodiscard]] std::size_t pending_scheduled_updates() const;
    [[nodiscard]] std::uint64_t current_tick() const noexcept {
        return tick_count_.load(std::memory_order_relaxed);
    }
    void clear();

private:
    [[nodiscard]] static bool is_normal_cube(std::uint16_t state) noexcept;
    [[nodiscard]] static bool can_provide_power(std::uint16_t state) noexcept;
    [[nodiscard]] static Direction torch_facing(std::uint8_t meta) noexcept;
    [[nodiscard]] std::uint8_t weak_power(BlockPos3 source, std::uint16_t state,
                                          Direction from_target_to_source) const noexcept;
    [[nodiscard]] std::uint8_t strong_power_from_neighbor(
        BlockPos3 source, std::uint16_t state, Direction from_target_to_source) const;
    [[nodiscard]] std::uint8_t strong_power_at(
        BlockPos3 position, std::optional<BlockPos3> exclude) const;
    [[nodiscard]] std::uint8_t power_at(BlockPos3 position,
                                        std::optional<BlockPos3> exclude) const;
    [[nodiscard]] std::uint8_t diode_input_power(BlockPos3 position, std::uint16_t state) const;
    [[nodiscard]] std::uint8_t diode_side_power(BlockPos3 position, std::uint16_t state,
                                                bool only_diodes) const;
    [[nodiscard]] std::uint8_t comparator_output_at(BlockPos3 position) const;
    [[nodiscard]] bool torch_burned_out(BlockPos3 position, std::uint64_t now,
                                        bool record_off);
    [[nodiscard]] bool torch_should_be_off(BlockPos3 position, std::uint16_t state) const;

    World& world_;
    Config config_;
    mutable std::mutex incoming_mutex_;
    std::deque<BlockPos3> incoming_;
    std::unordered_set<std::int64_t> incoming_keys_;
    std::deque<BlockPos3> carry_;
    BlockUpdateScheduler scheduler_;
    std::unordered_set<std::int64_t> powered_trapdoors_;
    std::unordered_map<std::int64_t, std::uint8_t> comparator_outputs_;
    std::unordered_map<std::int64_t, std::uint8_t> comparator_modes_;
    std::unordered_set<std::int64_t> repeater_seen_;
    std::unordered_map<std::int64_t, std::deque<std::uint64_t>> torch_toggles_;
    std::atomic<std::uint64_t> tick_count_{0};
};

}  // namespace cyane::world
