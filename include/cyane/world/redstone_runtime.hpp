#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <span>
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

// 压力板/测重压力板感应到的实体样本。坐标语义与原版 Entity 一致：
// x/z 为碰撞盒中心，y 为脚底（AABB 最小 Y）；width/height 为碰撞盒尺寸。
struct RedstoneEntitySample {
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float width{0.6f};
    float height{1.8f};
    bool living{false};  // EntityLivingBase：石质压力板(MOBS)只感应活体；木质/测重感应全部实体
};

// ---- 原版时间/天光纯公式（BlockDaylightDetector.updatePower / World.getSunBrightnessFactor） ----

// WorldProvider.calculateCelestialAngle(world_time, 1.0F) * 2π（World.getCelestialAngleRadians(1.0F)）。
[[nodiscard]] float celestial_angle_radians(std::int64_t world_time) noexcept;

// World.calculateSkylightSubtracted(1.0F)：世界天光衰减值 0..11。
// rain_strength = World.getRainStrength(1.0F)；thunder_strength = World.getThunderStrength(1.0F)
// （= thunderingStrength × rainStrength，原版 World.getThunderStrength 已乘雨强）。
[[nodiscard]] std::int32_t skylight_subtracted(std::int64_t world_time, float rain_strength,
                                               float thunder_strength) noexcept;

// BlockDaylightDetector.updatePower 的纯计算：sky_light 为位置天光，sky_sub 为
// world.getSkylightSubtracted()（Server 在该 tick 计算并传入），world_time 为更新时的
// world.getWorldTime()（1.12.2 中世界时间已先推进），inverted 对应 178。
[[nodiscard]] std::uint8_t daylight_detector_power(std::uint8_t sky_light,
                                                   std::int32_t sky_subtracted,
                                                   std::int64_t world_time,
                                                   bool inverted) noexcept;

// Server 每 tick 注入的运行环境：压力板需要实体快照，阳光传感器需要时间/天光。
// environment=false 时不评估传感器（普通单元测试的 tick() 默认如此）。
struct RedstoneTickInput {
    std::span<const RedstoneEntitySample> entities{};
    std::int64_t total_world_time{0};
    std::int64_t world_time{0};
    std::int32_t skylight_subtracted{0};
    bool environment{false};
};

// 压力板按下/抬起音效（BlockPressurePlate / BlockPressurePlateWeighted.playClickOn/OffSound）。
struct PressurePlateSound {
    std::int32_t sound_id{0};
    float volume{0.3f};
    float pitch{1.0f};
};

// 仅当同一压力板在 meta 0 ↔ 非 0 之间翻转时返回音效；测重压力板强度变化不发声。
[[nodiscard]] std::optional<PressurePlateSound> pressure_plate_sound(
    std::uint16_t old_state, std::uint16_t new_state) noexcept;

// 运行期红石核心：邻居更新队列 + 原版延迟 tick 调度。
// 变更通知线程安全；tick() 在服务器主 tick 线程调用。
class RedstoneRuntime {
public:
    struct Config {
        std::size_t neighbor_budget{8192};
        std::size_t scheduled_budget{4096};
        // 已加载区块扫描：每 discovery_interval_ticks 一次，每次最多扫描 chunk_scan_budget 个新区块。
        std::size_t chunk_scan_budget{32};
        std::int64_t discovery_interval_ticks{5};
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

    [[nodiscard]] std::vector<RedstoneBlockChange> tick(const RedstoneTickInput& input = {});
    [[nodiscard]] std::size_t pending_neighbor_updates() const;
    [[nodiscard]] std::size_t pending_scheduled_updates() const;
    [[nodiscard]] std::uint64_t current_tick() const noexcept {
        return tick_count_.load(std::memory_order_relaxed);
    }
    // Server 主 tick 线程判断是否需要采集非玩家实体（没有压力板时跳过 mobs/掉落物快照）。
    [[nodiscard]] bool has_pressure_plates() const noexcept { return !pressure_plates_.empty(); }
    void clear();

private:
    struct PlateOccupancy {
        std::size_t all{0};
        std::size_t living{0};
    };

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

    [[nodiscard]] std::optional<std::uint16_t> loaded_block_state(BlockPos3 position) const;
    [[nodiscard]] PlateOccupancy plate_occupancy_at(
        BlockPos3 position, std::span<const RedstoneEntitySample> entities) const noexcept;
    [[nodiscard]] static std::uint8_t pressure_plate_output_meta(
        std::uint16_t state, const PlateOccupancy& occupancy) noexcept;
    [[nodiscard]] static std::int64_t pressure_plate_tick_rate(std::uint16_t state) noexcept;
    void register_pressure_plate(BlockPos3 position, std::uint16_t state, std::int64_t now);
    [[nodiscard]] bool register_daylight_sensor(BlockPos3 position, std::uint16_t state);
    void discover_environment_blocks(std::int64_t now,
                                     std::span<const RedstoneEntitySample> entities);
    void prune_environment_blocks(const std::unordered_set<std::int64_t>& loaded_chunks);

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
    std::unordered_set<std::int64_t> pressure_plates_;
    std::unordered_map<std::int64_t, std::uint16_t> daylight_sensors_;
    std::unordered_set<std::int64_t> scanned_chunks_;
    std::optional<std::int64_t> last_discovery_tick_;
    std::atomic<std::uint64_t> tick_count_{0};
};

}  // namespace cyane::world
