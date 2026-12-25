#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/core/config.hpp"
#include "cyane/core/error.hpp"
#include "cyane/core/thread_pool.hpp"
#include "cyane/core/time.hpp"
#include "cyane/entity/player_manager.hpp"
#include "cyane/game/op_manager.hpp"
#include "cyane/game/player_data.hpp"
#include "cyane/game/world_persistence.hpp"
#include "cyane/world/save_handler.hpp"
#include "cyane/item/crafting.hpp"
#include "cyane/net/block_ticks.hpp"
#include "cyane/net/projectile_manager.hpp"
#include "cyane/net/xp_orb.hpp"
#include "cyane/net/crafting_table_store.hpp"
#include "cyane/net/mob_manager.hpp"
#include "cyane/net/item_drop.hpp"
#include "cyane/game/status.hpp"
#include "cyane/net/net_service.hpp"
#include "cyane/world/boss_info.hpp"
#include "cyane/game/scoreboard.hpp"
#include "cyane/game/advancement.hpp"
#include "cyane/world/loot/loot_table.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/end_spikes.hpp"
#include "cyane/world/world.hpp"

namespace cyane::world {
class RedstoneRuntime;
}

namespace cyane {

inline constexpr std::string_view kServerVersion = "0.1.0";

struct ServerConfig {
    std::string bind_address{"0.0.0.0"};
    std::uint16_t port{25565};
    std::string motd{"CyaneServer 1.12.2"};
    int max_players{20};
    int view_distance{10};
    bool online_mode{true};
    int tick_rate{20};
    unsigned worker_threads{0};
    unsigned io_threads{1};
    std::int32_t compression_threshold{proto::kDefaultCompressionThreshold};
    std::string world_dir{"world"};
    std::string log_level{"info"};
    std::string log_file{"logs/latest.log"};
    std::string game_mode{"creative"};
    std::string op_file{"config/ops.json"};
    // 原版配方目录（assets/minecraft/recipes 下的 JSON）
    std::string recipe_dir{"assets/minecraft/recipes"};
    // 结构模板目录（assets/minecraft/structures 下的 NBT）
    std::string structure_dir{"assets/minecraft/structures"};
    std::string loot_table_dir{"assets/minecraft/loot_tables"};
    std::string advancement_dir{"assets/minecraft/advancements"};
    std::string player_data_dir{"world/playerdata"};  // 原版布局：<world>/playerdata/<uuid>.dat
    int autosave_interval{300};  // 秒；0 = 关闭
    std::string seed{""};  // 种子：支持数字或文本；留空首启时随机，已存在则以 level.dat 为准

    [[nodiscard]] static Result<ServerConfig> from(const Config& config);
    // from() 实际读取的配置键。默认配置文本里的键必须都在这里，
    // 否则会被静默忽略——这个坑踩过一次（log_level vs log.level）。
    [[nodiscard]] static std::span<const std::string_view> known_keys() noexcept;
};

class Server {
public:
    [[nodiscard]] static Result<std::unique_ptr<Server>> create(ServerConfig config);
    ~Server();

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    int run(std::uint64_t max_ticks = 0);
    void request_stop() noexcept { running_.store(false, std::memory_order_relaxed); }

    [[nodiscard]] const ServerConfig& config() const noexcept { return config_; }
    [[nodiscard]] const TickStats& stats() const noexcept { return stats_; }
    [[nodiscard]] const net::NetService& network() const noexcept { return *network_; }
    [[nodiscard]] const game::ServerStatus& status() const noexcept { return *status_; }
    [[nodiscard]] std::int64_t seed() const noexcept { return seed_; }
    [[nodiscard]] const game::advancement::AdvancementManager* advancement_manager() const noexcept {
        return advancement_manager_.get();
    }

    // 控制台命令支持
    [[nodiscard]] double current_tps() const noexcept { return stats_.tps(); }
    // 在线玩家数 = 已进入 play 阶段的玩家（hub 注册表），不含 status ping 握手连接
    [[nodiscard]] std::uint64_t online_players() const noexcept {
        return hub_ != nullptr ? hub_->size() : 0;
    }
    // 以系统身份向所有在线玩家广播一条聊天消息（控制台 say 命令）
    void broadcast_system_message(std::string_view message);
    // 根据玩家名杀死一名在线玩家（控制台 /kill 命令）
    [[nodiscard]] bool kill_player_by_name(std::string_view name);
    // 药水效果：给某个玩家施加/清除（/effect 与药水投掷物用）
    [[nodiscard]] bool apply_potion_effect(std::string_view name, std::int32_t effect_id,
                                           std::int32_t duration, std::int32_t amplifier,
                                           bool ambient, bool particles);
    [[nodiscard]] bool clear_potion_effects(std::string_view name);
    // 计分板（ServerScoreboard：每个世界一份，随 level.dat/data 存档）
    [[nodiscard]] game::Scoreboard& scoreboard() noexcept { return scoreboard_; }
    [[nodiscard]] const game::Scoreboard& scoreboard() const noexcept { return scoreboard_; }
    // /xp <n>L：直接增减经验等级
    [[nodiscard]] bool modify_experience_level(std::string_view name, std::int32_t delta);
    // /summon 与刷怪笼：在指定位置生成一个生物并广播 SpawnMob
    [[nodiscard]] std::uint32_t summon_mob(std::int32_t type, double x, double y, double z,
                                           float yaw);
    // 杀死所有在线玩家（/kill @a），返回被杀玩家名列表
    std::vector<std::string> kill_all_players();
    // 杀死指定坐标附近最近的玩家（/kill @p），返回被杀玩家名（空表示无）
    [[nodiscard]] std::string kill_nearest_player(double x, double y, double z);
    // 随机杀死一名在线玩家（/kill @r），返回被杀玩家名（空表示无）
    [[nodiscard]] std::string kill_random_player();
    // 杀死所有实体（/kill @e，玩家+生物+掉落物），返回被杀实体名列表
    std::vector<std::string> kill_all_entities();
    // 杀死指定实体 id 的生物并广播
    void kill_mob(std::uint32_t entity_id);
    // 获取所有生物快照（命令系统用）
    [[nodiscard]] std::vector<net::Mob> all_mobs() const;
    // OP 管理
    [[nodiscard]] const game::OpManager& op_manager() const noexcept { return *op_manager_; }
    [[nodiscard]] bool set_player_gamemode(std::string_view name, std::string_view mode);
    [[nodiscard]] bool op_player(std::string_view name);
    [[nodiscard]] bool deop_player(std::string_view name);
    // 在线玩家名列表（控制台 list 命令）
    [[nodiscard]] std::vector<std::string> player_names() const;
    // 玩家控制
    [[nodiscard]] bool teleport_player(std::string_view name, double x, double y, double z, float yaw = 0.0f, float pitch = 0.0f);
    [[nodiscard]] bool give_player_item(std::string_view name, std::int16_t item_id, std::uint8_t count = 1, std::int16_t damage = 0);
    [[nodiscard]] bool clear_player_inventory(std::string_view name);
    // 天气（对齐 WorldInfo 的 raining/thunderTime 等 + World.rainingStrength）
    [[nodiscard]] bool is_raining() const noexcept { return world_info_.raining; }
    [[nodiscard]] bool is_thundering() const noexcept { return world_info_.thundering; }
    [[nodiscard]] float raining_strength() const noexcept { return raining_strength_; }
    // CommandWeather：clear/rain/thunder + 可选时长（秒），内部按原版写入 5 个字段
    void set_weather(std::string_view mode, std::int32_t duration_seconds = -1);
    // GameRules（主世界）
    [[nodiscard]] world::GameRules& game_rules() noexcept { return world_info_.game_rules; }
    [[nodiscard]] const world::GameRules& game_rules() const noexcept { return world_info_.game_rules; }
    [[nodiscard]] const item::CraftingRegistry* crafting() const noexcept { return crafting_.get(); }
    // CommandGameRule.notifyGameRuleChange：reducedDebugInfo 变化时广播 EntityStatus 22/23
    void notify_game_rule_change(std::string_view rule);
    // 难度
    [[nodiscard]] world::EnumDifficulty difficulty() const noexcept { return world_info_.difficulty; }
    void set_difficulty(world::EnumDifficulty difficulty);
    // 时间管理
    [[nodiscard]] std::int64_t world_age() const noexcept { return world_age_; }
    [[nodiscard]] std::int64_t time_of_day() const noexcept { return time_of_day_; }
    void set_time_of_day(std::int64_t time);
    void add_time(std::int64_t delta);
    // 核心组件访问
    [[nodiscard]] net::PlayerHub* hub() noexcept { return hub_.get(); }
    [[nodiscard]] world::World* world() noexcept { return world_.get(); }
    // 世界存档：立即把方块编辑与箱子/熔炉落盘（控制台 save 命令）
    void save_world_now();
    void request_save() { save_pending_.store(true, std::memory_order_relaxed); }

private:
    explicit Server(ServerConfig config);

    std::int64_t world_age_{0};
    std::int64_t time_of_day_{0};
    std::int64_t seed_{0};
    // 天气强度渐变（World.rainingStrength / thunderingStrength，0.01/tick）
    float raining_strength_{0.0f};
    float thundering_strength_{0.0f};
    float prev_raining_strength_{0.0f};
    float prev_thundering_strength_{0.0f};
    // World.updateWeatherBody 用的世界随机（原版 world.rand）
    world::gen::JavaRandom weather_rand_{0};

    void tick();
    // 末地龙战：tick 末影龙 + 血条 + 死亡后激活返回门
    void tick_end_dragon();
    // World.updateWeatherBody + WorldServer.updateWeather
    void update_weather();
    // 苦力怕爆炸：范围伤害（玩家+生物）+ 破坏方块（含掉落）+ 音效/Explosion 包
    // damages_terrain：对应 Explosion 的 isSmoking（苦力怕取 mobGriefing 规则）
    void apply_explosion(double x, double y, double z, float power, bool damages_terrain = true);
    // 骷髅射箭：生成箭实体并广播 SpawnObject + 射击音效
    void fire_arrow(const net::MobShot& shot);
    // 掉落物 tick 事件落地：消失/位置同步/合并/燃烧音
    void apply_item_tick(const net::ItemTickResult& events);
    // 服务端侧生成掉落物（爆炸破坏方块等非玩家来源），广播给附近玩家
    void spawn_drop_world(double x, double y, double z, item::ItemStack stack,
                          double vx = 0.0, double vy = 0.0, double vz = 0.0);

    ServerConfig config_;
    std::unique_ptr<game::ServerStatus> status_;
    std::unique_ptr<entity::PlayerManager> player_manager_;
    std::unique_ptr<net::PlayerHub> hub_;
    std::unique_ptr<net::BlockTicks> block_ticks_;
    std::unique_ptr<net::ProjectileManager> projectiles_;
    std::unique_ptr<net::ItemDropManager> item_drops_;
    std::unique_ptr<net::ContainerStore> containers_;
    std::unique_ptr<net::FurnaceStore> furnaces_;
    std::unique_ptr<world::CraftingTableStore> crafting_tables_;
    std::unique_ptr<net::MobManager> mobs_;
    std::unique_ptr<net::XPOrbManager> xp_orb_manager_;
    std::unique_ptr<game::OpManager> op_manager_;
    std::unique_ptr<item::CraftingRegistry> crafting_;
    std::unique_ptr<world::World> world_;
    // 下界维度（与主世界共用种子，存档在 world_dir/DIM-1/）
    std::unique_ptr<world::World> nether_world_;
    std::unique_ptr<net::ContainerStore> nether_containers_;
    std::unique_ptr<net::FurnaceStore> nether_furnaces_;
    std::unique_ptr<net::ItemDropManager> nether_item_drops_;
    std::unique_ptr<net::MobManager> nether_mobs_;
    std::unique_ptr<world::CraftingTableStore> nether_crafting_tables_;
    std::unique_ptr<game::WorldPersistence> nether_persistence_;
    // 末地维度（world_the_end）
    std::unique_ptr<world::World> end_world_;
    std::unique_ptr<net::ContainerStore> end_containers_;
    std::unique_ptr<net::FurnaceStore> end_furnaces_;
    std::unique_ptr<net::ItemDropManager> end_item_drops_;
    std::unique_ptr<net::MobManager> end_mobs_;
    std::unique_ptr<world::CraftingTableStore> end_crafting_tables_;
    std::unique_ptr<game::WorldPersistence> end_persistence_;
    std::unique_ptr<game::WorldPersistence> persistence_;
    // 战利品表（三套维度共用一份只读表集）
    std::shared_ptr<world::loot::LootTableManager> loot_tables_;
    game::Scoreboard scoreboard_;
    // 末地龙战状态（DragonFightManager 的服务端等价物）
    world::BossInfoServer dragon_boss_{0, "Ender Dragon", world::BossColor::Pink,
                                       world::BossOverlay::Progress};
    std::unordered_set<std::uint32_t> dragon_bar_players_;
    bool dragon_bar_visible_{false};
    bool end_podium_egg_placed_{false};
    std::array<world::gen::EndSpike, 10> end_spikes_{};
    std::vector<std::uint32_t> end_crystal_ids_;
    int end_gateway_index_{0};
    std::unique_ptr<net::XPOrbManager> end_xp_orb_manager_;
    // 三维度红石运行期（下界/末地各自维护邻居更新与延迟 tick）
    std::array<std::unique_ptr<world::RedstoneRuntime>, 3> redstone_;
    world::storage::SaveHandler save_handler_;
    world::storage::WorldInfo world_info_;
    std::unique_ptr<net::NetService> network_;
    std::unique_ptr<ThreadPool> workers_;
    TickStats stats_;
    std::atomic<bool> running_{true};
    std::unique_ptr<game::PlayerDataStore> player_data_store_;
    std::unique_ptr<game::advancement::AdvancementManager> advancement_manager_;
    std::uint64_t ticks_since_save_{0};
    std::atomic<bool> save_pending_{false};
    std::chrono::steady_clock::time_point last_save_time_{std::chrono::steady_clock::now()};
    static constexpr std::uint64_t kMinSaveIntervalMs = 5000;  // 断开触发保存的最小间隔
};

}
