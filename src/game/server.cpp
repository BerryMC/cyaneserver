#include "cyane/game/server.hpp"
#include "cyane/game/player_data.hpp"

#include <algorithm>
#include <format>
#include <iostream>
#include <random>
#include <thread>
#include <unordered_set>

#include "cyane/core/log.hpp"
#include "cyane/crypto/digest.hpp"
#include "cyane/generated/registry_meta.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/net/boss_bar.hpp"
#include "cyane/world/end_spikes.hpp"
#include "cyane/world/redstone_runtime.hpp"
#include "cyane/world/block_sounds.hpp"
#include "cyane/net/packet_writers.hpp"
#include "cyane/proto/json.hpp"
#include "cyane/proto/packet_ids.hpp"
#include "cyane/proto/play_fields.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/block_drops.hpp"
#include "cyane/world/level_dat.hpp"

namespace cyane {

// 骷髅箭的 SpawnObject object id（R-022：EntityTrackerEntry 对 EntityArrow 传 60）
inline constexpr std::uint8_t kObjectTypeArrow = 60;
namespace {

[[nodiscard]] Result<std::string> string_value(const Config& config, std::string_view key, std::string fallback) {
    if (!config.contains(key)) {
        return fallback;
    }
    auto parsed = config.get<std::string>(key);
    if (!parsed) {
        return make_error(ErrorCode::config, std::format("{}: expected a string", key));
    }
    return *parsed;
}

[[nodiscard]] Result<bool> bool_value(const Config& config, std::string_view key, bool fallback) {
    if (!config.contains(key)) {
        return fallback;
    }
    auto parsed = config.get<bool>(key);
    if (!parsed) {
        return make_error(ErrorCode::config, std::format("{}: expected a boolean", key));
    }
    return *parsed;
}

[[nodiscard]] Result<std::int64_t> int_value(
    const Config& config, std::string_view key, std::int64_t fallback, std::int64_t low, std::int64_t high) {
    std::int64_t value = fallback;
    if (config.contains(key)) {
        auto parsed = config.get<std::int64_t>(key);
        if (!parsed) {
            return make_error(ErrorCode::config, std::format("{}: expected an integer", key));
        }
        value = *parsed;
    }
    if (value < low || value > high) {
        return make_error(
            ErrorCode::config, std::format("{}: must be within [{}, {}], got {}", key, low, high, value));
    }
    return value;
}

[[nodiscard]] std::int64_t parse_seed(std::string_view s) {
    if (s.empty()) {
        std::random_device rd;
        return (static_cast<std::int64_t>(rd()) << 32) | static_cast<std::int64_t>(rd());
    }
    std::int64_t num = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), num);
    if (ec == std::errc{} && ptr == s.data() + s.size() && num != 0) {
        return num;
    }
    // 对齐原版 DedicatedServer: (long)s.hashCode()
    std::int32_t h = 0;
    for (char c : s) {
        h = 31 * h + static_cast<unsigned char>(c);
    }
    return static_cast<std::int64_t>(h);
}

}

std::span<const std::string_view> ServerConfig::known_keys() noexcept {
    static constexpr std::string_view keys[] = {
        "network.bind", "network.port", "network.motd", "network.online_mode",
        "network.compression_threshold", "network.io_threads",
        "server.max_players", "server.view_distance", "server.tick_rate",
        "server.game_mode", "server.worker_threads", "server.world_dir",
        "server.autosave_interval", "server.player_data_dir", "server.op_file",
        "server.recipe_dir", "server.structure_dir", "server.loot_table_dir", "server.advancement_dir",
        "server.seed",
        "log.level", "log.file",
    };
    return keys;
}

Result<ServerConfig> ServerConfig::from(const Config& config) {
    ServerConfig out;

    auto bind = string_value(config, "network.bind", out.bind_address);
    if (!bind) {
        return std::unexpected{std::move(bind.error())};
    }
    out.bind_address = std::move(*bind);

    auto port = int_value(config, "network.port", out.port, 0, 65535);
    if (!port) {
        return std::unexpected{std::move(port.error())};
    }
    out.port = static_cast<std::uint16_t>(*port);

    auto motd = string_value(config, "network.motd", out.motd);
    if (!motd) {
        return std::unexpected{std::move(motd.error())};
    }
    out.motd = std::move(*motd);

    auto online_mode = bool_value(config, "network.online_mode", out.online_mode);
    if (!online_mode) {
        return std::unexpected{std::move(online_mode.error())};
    }
    out.online_mode = *online_mode;

    auto max_players = int_value(config, "server.max_players", out.max_players, 1, 100'000);
    if (!max_players) {
        return std::unexpected{std::move(max_players.error())};
    }
    out.max_players = static_cast<int>(*max_players);

    auto view_distance = int_value(config, "server.view_distance", out.view_distance, 3, 32);
    if (!view_distance) {
        return std::unexpected{std::move(view_distance.error())};
    }
    out.view_distance = static_cast<int>(*view_distance);

    auto tick_rate = int_value(config, "server.tick_rate", out.tick_rate, 1, 200);
    if (!tick_rate) {
        return std::unexpected{std::move(tick_rate.error())};
    }
    out.tick_rate = static_cast<int>(*tick_rate);

    auto workers = int_value(config, "server.worker_threads", 0, 0, 1024);
    if (!workers) {
        return std::unexpected{std::move(workers.error())};
    }
    out.worker_threads = static_cast<unsigned>(*workers);

    auto io_threads = int_value(config, "network.io_threads", 1, 1, 64);
    if (!io_threads) {
        return std::unexpected{std::move(io_threads.error())};
    }
    out.io_threads = static_cast<unsigned>(*io_threads);

    auto threshold =
        int_value(config, "network.compression_threshold", proto::kDefaultCompressionThreshold, -1, 65535);
    if (!threshold) {
        return std::unexpected{std::move(threshold.error())};
    }
    out.compression_threshold = static_cast<std::int32_t>(*threshold);

    auto world_dir = string_value(config, "server.world_dir", out.world_dir);
    if (!world_dir) {
        return std::unexpected{std::move(world_dir.error())};
    }
    out.world_dir = std::move(*world_dir);

    auto game_mode = string_value(config, "server.game_mode", out.game_mode);
    if (!game_mode) {
        return std::unexpected{std::move(game_mode.error())};
    }
    if (*game_mode != "survival" && *game_mode != "creative" && *game_mode != "spectator") {
        return make_error(ErrorCode::config, "server.game_mode must be 'survival', 'creative', or 'spectator'");
    }
    out.game_mode = std::move(*game_mode);

    auto op_file = string_value(config, "server.op_file", out.op_file);
    if (!op_file) {
        return std::unexpected{std::move(op_file.error())};
    }
    out.op_file = std::move(*op_file);

    auto recipe_dir = string_value(config, "server.recipe_dir", out.recipe_dir);
    if (!recipe_dir) {
        return std::unexpected{std::move(recipe_dir.error())};
    }
    out.recipe_dir = std::move(*recipe_dir);

    auto structure_dir = string_value(config, "server.structure_dir", out.structure_dir);
    if (!structure_dir) {
        return std::unexpected{std::move(structure_dir.error())};
    }
    out.structure_dir = std::move(*structure_dir);

    auto loot_table_dir = string_value(config, "server.loot_table_dir", out.loot_table_dir);
    if (!loot_table_dir) {
        return std::unexpected{std::move(loot_table_dir.error())};
    }
    out.loot_table_dir = std::move(*loot_table_dir);

    auto advancement_dir = string_value(config, "server.advancement_dir", out.advancement_dir);
    if (!advancement_dir) {
        return std::unexpected{std::move(advancement_dir.error())};
    }
    out.advancement_dir = std::move(*advancement_dir);

    auto log_level = string_value(config, "log.level", out.log_level);
    if (!log_level) {
        return std::unexpected{std::move(log_level.error())};
    }
    if (!log::level_from_string(*log_level)) {
        return make_error(ErrorCode::config, std::format("log.level: unknown level '{}'", *log_level));
    }
    out.log_level = std::move(*log_level);

    auto log_file = string_value(config, "log.file", out.log_file);
    if (!log_file) {
        return std::unexpected{std::move(log_file.error())};
    }
    out.log_file = std::move(*log_file);

    auto player_data_dir = string_value(config, "server.player_data_dir", out.player_data_dir);
    if (!player_data_dir) {
        return std::unexpected{std::move(player_data_dir.error())};
    }
    out.player_data_dir = std::move(*player_data_dir);

    auto autosave = int_value(config, "server.autosave_interval", out.autosave_interval, 0, 86'400);
    if (!autosave) {
        return std::unexpected{std::move(autosave.error())};
    }
    out.autosave_interval = static_cast<int>(*autosave);

    auto seed = string_value(config, "server.seed", out.seed);
    if (!seed) {
        return std::unexpected{std::move(seed.error())};
    }
    out.seed = std::move(*seed);

    return out;
}

Server::Server(ServerConfig config) : config_{std::move(config)} {}

Server::~Server() = default;

Result<std::unique_ptr<Server>> Server::create(ServerConfig config) {
    const unsigned hardware = std::thread::hardware_concurrency();
    if (config.worker_threads == 0) {
        config.worker_threads = hardware > 1 ? hardware - 1 : 1;
    }
    auto server = std::unique_ptr<Server>{new Server{std::move(config)}};
    if (auto opened = server->save_handler_.open(server->config_.world_dir); !opened) {
        return std::unexpected{std::move(opened.error())};
    }
    server->workers_ = std::make_unique<ThreadPool>("chunk", server->config_.worker_threads);

    server->status_ = std::make_unique<game::ServerStatus>(
        server->config_.motd, static_cast<std::int32_t>(server->config_.max_players));

    net::ConnectionContext context;
    context.server = server.get();
    context.status = server->status_.get();
    context.online_mode = server->config_.online_mode;
    context.compression_threshold = server->config_.compression_threshold;
    context.disconnect_message = "CyaneServer";
    server->op_manager_ = std::make_unique<game::OpManager>();
    if (const auto rc = server->op_manager_->load(server->config_.op_file); !rc) {
        log::warn("failed to load ops file: {}", rc.error().message);
    }
    server->crafting_ = std::make_unique<item::CraftingRegistry>();
    // 原版配方是 assets/minecraft/recipes 下的 JSON（1.12.2 共 432 条）
    if (const auto rc = server->crafting_->load_json_directory(server->config_.recipe_dir);
        !rc) {
        log::warn("failed to load recipes from {}: {}", server->config_.recipe_dir,
                  rc.error().message);
    } else {
        log::info("loaded {} recipes from {}", server->crafting_->size(),
                  server->config_.recipe_dir);
    }
    server->projectiles_ = std::make_unique<net::ProjectileManager>();
    server->item_drops_ = std::make_unique<net::ItemDropManager>();
    context.item_drops = server->item_drops_.get();
    // 战利品表：从 assets/minecraft/loot_tables 载入全部表（vanilla LootTableManager.loadLootTables）
    server->loot_tables_ = std::make_shared<world::loot::LootTableManager>(
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        },
        [](std::int16_t input) -> std::optional<std::int16_t> {
            const auto result = net::FurnaceStore::smelt_result(item::ItemStack{input, 1, 0});
            return result ? std::optional<std::int16_t>(result->id) : std::nullopt;
        });
    const auto loot_loaded = server->loot_tables_->load_directory(server->config_.loot_table_dir);
    if (loot_loaded == 0) {
        log::warn("no loot tables loaded from {}", server->config_.loot_table_dir);
    } else {
        log::info("loaded {} loot tables", loot_loaded);
    }

    server->advancement_manager_ =
        std::make_unique<game::advancement::AdvancementManager>();
    const auto advancement_report =
        server->advancement_manager_->load_directory(server->config_.advancement_dir);
    if (advancement_report.loaded == 0) {
        log::warn("no advancements loaded from {}", server->config_.advancement_dir);
    } else {
        log::info("loaded {} advancements from {}", advancement_report.loaded,
                  server->config_.advancement_dir);
    }
    for (const auto& error : advancement_report.errors) {
        log::warn("advancement load: {}", error);
    }
    for (const auto& trigger : advancement_report.unknown_triggers) {
        log::warn("advancement uses unknown trigger {}", trigger);
    }

    server->containers_ = std::make_unique<net::ContainerStore>();
    server->containers_->set_loot_manager(server->loot_tables_);
    context.containers = server->containers_.get();
    server->furnaces_ = std::make_unique<net::FurnaceStore>();
    context.furnaces = server->furnaces_.get();
    server->crafting_tables_ = std::make_unique<world::CraftingTableStore>();
    context.crafting_tables = server->crafting_tables_.get();
    server->mobs_ = std::make_unique<net::MobManager>();
    server->mobs_->set_dimension(0);
    context.mobs = server->mobs_.get();
    server->xp_orb_manager_ = std::make_unique<net::XPOrbManager>();
    context.xp_orbs = server->xp_orb_manager_.get();
    // 玩家数据持久化存储
    server->player_data_store_ = std::make_unique<game::PlayerDataStore>();
    server->player_data_store_->set_dir(server->config_.player_data_dir);
    context.player_data_store = server->player_data_store_.get();
    context.advancement_manager = server->advancement_manager_.get();
    context.advancement_data_dir =
        std::filesystem::path{server->config_.world_dir} / "advancements";
    server->player_manager_ = std::make_unique<entity::PlayerManager>();
    context.player_manager = server->player_manager_.get();
    context.op_manager = server->op_manager_.get();
    context.crafting = server->crafting_.get();
    server->hub_ = std::make_unique<net::PlayerHub>();
    context.hub = server->hub_.get();
    context.game_rules = &server->world_info_.game_rules;
    context.difficulty = server->world_info_.difficulty;
    server->block_ticks_ = std::make_unique<net::BlockTicks>();
    context.block_ticks = server->block_ticks_.get();
    server->world_ = std::make_unique<world::World>();
    // 结构生成时登记的箱子 → 容器库的掉落表标记（TileEntityChest.setLootTable）
    server->world_->set_loot_chest_callback(
        [containers = server->containers_.get()](std::int32_t x, std::int32_t y, std::int32_t z,
                                                 std::string_view table, std::int64_t seed) {
            containers->mark_loot(net::block_key(x, y, z), std::string{table}, seed);
        });
    context.world = server->world_.get();
    // 三维度的 World 与 store 表：切维度时按索引整体替换 context_ 的当前指针
    context.dimensions[0] = {context.world, context.containers, context.furnaces,
                             context.item_drops, context.mobs, context.crafting_tables};
    context.dimensions[1] = {server->nether_world_.get(), server->nether_containers_.get(),
                             server->nether_furnaces_.get(), server->nether_item_drops_.get(),
                             server->nether_mobs_.get(),
                             server->nether_crafting_tables_.get()};
    context.dimensions[2] = {server->end_world_.get(), server->end_containers_.get(),
                             server->end_furnaces_.get(), server->end_item_drops_.get(),
                             server->end_mobs_.get(), server->end_crafting_tables_.get()};
    context.end_mobs = server->end_mobs_.get();
    // 下界与末地：各自独立的 World + store（同坐标跨维度互不影响）
    server->nether_world_ = std::make_unique<world::World>();
    server->nether_world_->set_loot_chest_callback(
        [containers = server->nether_containers_.get()](std::int32_t x, std::int32_t y, std::int32_t z,
                                         std::string_view table, std::int64_t seed) {
            containers->mark_loot(net::block_key(x, y, z), std::string{table}, seed);
        });
    server->nether_containers_ = std::make_unique<net::ContainerStore>();
    server->nether_containers_->set_loot_manager(server->loot_tables_);
    server->nether_furnaces_ = std::make_unique<net::FurnaceStore>();
    server->nether_item_drops_ = std::make_unique<net::ItemDropManager>();
    server->nether_mobs_ = std::make_unique<net::MobManager>();
    server->nether_mobs_->set_dimension(1);
    server->nether_crafting_tables_ = std::make_unique<world::CraftingTableStore>();

    server->end_world_ = std::make_unique<world::World>();
    server->end_world_->set_loot_chest_callback(
        [containers = server->end_containers_.get()](std::int32_t x, std::int32_t y, std::int32_t z,
                                         std::string_view table, std::int64_t seed) {
            containers->mark_loot(net::block_key(x, y, z), std::string{table}, seed);
        });
    server->end_containers_ = std::make_unique<net::ContainerStore>();
    server->end_containers_->set_loot_manager(server->loot_tables_);
    server->end_furnaces_ = std::make_unique<net::FurnaceStore>();
    server->end_item_drops_ = std::make_unique<net::ItemDropManager>();
    server->end_mobs_ = std::make_unique<net::MobManager>();
    server->end_mobs_->set_dimension(2);
    server->end_xp_orb_manager_ = std::make_unique<net::XPOrbManager>();
    server->end_crafting_tables_ = std::make_unique<world::CraftingTableStore>();
    context.tick_stats = &server->stats_;
    context.view_distance = server->config_.view_distance;
    context.save_world = [srv = server.get()] { srv->request_save(); };
    context.max_players = static_cast<std::int32_t>(server->config_.max_players);
    context.game_mode = server->config_.game_mode == "survival" ? proto::game_mode::kSurvival
                         : (server->config_.game_mode == "spectator" ? proto::game_mode::kSpectator
                                                                      : proto::game_mode::kCreative);

    const std::int64_t parsed_seed = parse_seed(server->config_.seed);

    // 世界元数据：level.dat 出生点与种子（首启缺失时建档）
    if (auto created = world::ensure_level_dat(server->config_.world_dir,
                                                static_cast<std::int32_t>(context.game_mode),
                                                parsed_seed);
        !created) {
        return std::unexpected{std::move(created.error())};
    } else if (*created) {
        log::info("created {} level.dat (seed: {})", server->config_.world_dir, parsed_seed);
    }
    if (auto level = server->save_handler_.load_world_info(); !level) {
        return std::unexpected{std::move(level.error())};
    } else {
        server->world_info_ = *level;
        context.spawn_x = level->spawn_x;
        context.spawn_y = level->spawn_y;
        context.spawn_z = level->spawn_z;
        server->world_age_ = level->world_time;
        server->time_of_day_ = level->day_time;
        log::info("world spawn at ({}, {}, {})", level->spawn_x, level->spawn_y, level->spawn_z);
        // 如果 level.dat 中没有种子且配置了种子，优先使用配置种子；否则使用 level.dat 的种子
        std::int64_t actual_seed = level->random_seed;
        if (actual_seed == 0 && !server->config_.seed.empty()) {
            actual_seed = parsed_seed;
        }
        server->seed_ = actual_seed;
        context.world_seed = static_cast<std::uint64_t>(actual_seed);
        server->weather_rand_ = world::gen::JavaRandom{static_cast<std::uint64_t>(actual_seed)};
        // 生物 AI 的随机源跟随世界种子（原版走 world.rand）
        net::set_ai_rng_seed(static_cast<std::uint64_t>(actual_seed));
        // 注入世界生成器（使用 level.dat 的 RandomSeed）
        server->world_->set_generator(static_cast<std::uint64_t>(actual_seed),
                                      server->config_.structure_dir);
        server->nether_world_->set_hell_generator(static_cast<std::uint64_t>(actual_seed));
        server->end_world_->set_end_structure_dir(server->config_.structure_dir);
        server->end_world_->set_end_generator(static_cast<std::uint64_t>(actual_seed));
        server->end_spikes_ = world::gen::end_spikes_for_world(actual_seed);
        log::info("world generator initialized with seed {}", actual_seed);
    }

    // 世界存档：载入 region/*.mca（方块编辑 + 方块实体 + 掉落物/生物实体），
    // 并注入按需加载（被视距释放的区块回归时从磁盘重读真实地形）
    server->persistence_ = std::make_unique<game::WorldPersistence>(
        *server->world_, *server->containers_, *server->furnaces_, *server->item_drops_,
        *server->mobs_, server->config_.world_dir, &server->save_handler_);
    server->persistence_->attach_loader();
    if (auto loaded = server->persistence_->load(); !loaded) {
        log::warn("world load failed: {}", loaded.error().message);
    } else if (*loaded > 0) {
        log::info("loaded {} chunks from {}", *loaded, server->config_.world_dir);
    }

    // 末地龙战：未击杀过时在 (0,128,0) 生成末影龙（DragonFightManager.createNewDragon）
    if (!server->end_mobs_->has_dragon()) {
        server->end_mobs_->spawn_dragon(0.0, 128.0, 0.0, 0.0f);
    }
    // 10 根黑曜石柱各放一个末地水晶（WorldGenSpikes.generate 里的 spawnEntity）
    for (const auto& spike : server->end_spikes_) {
        const auto crystal_id = entity::allocate_entity_id();
        server->end_mobs_->spawn_crystal(crystal_id, spike.crystal_x(), spike.crystal_y(),
                                         spike.crystal_z());
        server->end_crystal_ids_.push_back(crystal_id);
    }

    // 末地存档：<world_dir>_the_end
    server->end_persistence_ = std::make_unique<game::WorldPersistence>(
        *server->end_world_, *server->end_containers_, *server->end_furnaces_,
        *server->end_item_drops_, *server->end_mobs_,
        game::end_world_dir(server->config_.world_dir), &server->save_handler_);
    server->end_persistence_->attach_loader();
    if (auto loaded = server->end_persistence_->load(); !loaded) {
        log::warn("end load failed: {}", loaded.error().message);
    } else if (*loaded > 0) {
        log::info("loaded {} chunks from {}", *loaded,
                  game::end_world_dir(server->config_.world_dir));
    }

    // 下界存档是独立的兄弟目录 <world_dir>_nether（Spigot 布局：
    // 每个维度一个完整世界目录，各自有 region/ 与 level.dat）
    server->nether_persistence_ = std::make_unique<game::WorldPersistence>(
        *server->nether_world_, *server->nether_containers_, *server->nether_furnaces_,
        *server->nether_item_drops_, *server->nether_mobs_,
        game::nether_world_dir(server->config_.world_dir),
        &server->save_handler_);
    server->nether_persistence_->attach_loader();
    if (auto loaded = server->nether_persistence_->load(); !loaded) {
        log::warn("nether load failed: {}", loaded.error().message);
    } else if (*loaded > 0) {
        log::info("loaded {} chunks from {}", *loaded,
                  game::nether_world_dir(server->config_.world_dir));
    }

    // 生成出生点附近的被动生物；存档已有生物时不再重复生成
    if (server->mobs_->size() == 0) {
        server->mobs_->spawn_passive(12, *server->world_,
                                     static_cast<double>(context.spawn_x) + 0.5,
                                     static_cast<double>(context.spawn_z) + 0.5);
    }

    if (server->world_ != nullptr) {
        server->redstone_[0] = std::make_unique<world::RedstoneRuntime>(*server->world_);
    }
    if (server->nether_world_ != nullptr) {
        server->redstone_[1] =
            std::make_unique<world::RedstoneRuntime>(*server->nether_world_);
    }
    if (server->end_world_ != nullptr) {
        server->redstone_[2] = std::make_unique<world::RedstoneRuntime>(*server->end_world_);
    }
    server->network_ = std::make_unique<net::NetService>(
        server->config_.bind_address, server->config_.port, server->config_.io_threads, std::move(context));
    return server;
}

int Server::run(std::uint64_t max_ticks) {
    log::info("cyaneserver {} | Minecraft {} (protocol {}) | tick {}Hz | view {} | {} workers | online-mode {}",
              kServerVersion,
              generated::kMinecraftVersion,
              generated::kProtocolVersion,
              config_.tick_rate,
              config_.view_distance,
              workers_->threads(),
              config_.online_mode);

    if (auto started = network_->start(); !started) {
        log::error("cannot listen on {}:{}: {}", config_.bind_address, config_.port, started.error().message);
        return 1;
    }

    Ticker ticker{config_.tick_rate};
    const auto rate = static_cast<std::uint64_t>(config_.tick_rate);

    while (running_.load(std::memory_order_relaxed)) {
        const auto tick_start = now();
        tick();
        stats_.record(elapsed_nanos(tick_start));
        ticker.wait_next();

        // 每秒结算一次 TPS 窗口，供 /tps 命令读取（不再打印刷屏日志）
        if (ticker.tick() % rate == 0) {
            stats_.complete_second();
        }
        if (max_ticks != 0 && ticker.tick() >= max_ticks) {
            break;
        }
    }

    const auto workers = workers_->stats();
    const auto accepted = network_->accepted();
    log::info("stopping after {} ticks ({} overruns) | worker tasks {} rejected {} | connections {}",
              ticker.tick(),
              ticker.overruns(),
              workers.executed,
              workers.rejected,
              accepted);
    network_->stop();
    // 停机前落盘世界（方块编辑 + 箱子/熔炉）
    save_world_now();
    workers_->shutdown();
    return 0;
}

namespace {

// 维度目录也各写一份 level.dat（Spigot 每个世界目录都有独立的 level.dat）
void write_dimension_level_dat(const std::string& dir, const world::storage::WorldInfo& info) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    world::storage::SaveHandler handler;
    if (!handler.open(dir, std::nullopt, /*store_player_data=*/false)) {
        return;
    }
    (void)handler.save_world_info(info);
}

}  // namespace

void Server::save_world_now() {
    if (nether_persistence_ != nullptr) {
        if (auto saved = nether_persistence_->save(); !saved) {
            log::warn("nether save failed: {}", saved.error().message);
        }
    }
    if (end_persistence_ != nullptr) {
        if (auto saved = end_persistence_->save(); !saved) {
            log::warn("end save failed: {}", saved.error().message);
        }
    }
    // 维度目录各写一份 level.dat
    write_dimension_level_dat(game::nether_world_dir(config_.world_dir), world_info_);
    write_dimension_level_dat(game::end_world_dir(config_.world_dir), world_info_);
    if (persistence_ == nullptr) {
        return;
    }
    if (auto saved = persistence_->save(); !saved) {
        log::warn("world save failed: {}", saved.error().message);
    } else {
        world_info_.random_seed = seed_;
        world_info_.world_time = world_age_;
        world_info_.day_time = time_of_day_;
        if (auto metadata = save_handler_.save_world_info(world_info_); !metadata) {
            log::warn("level.dat save failed: {}", metadata.error().message);
            return;
        }
        log::info("saved {} chunks to {}", *saved, config_.world_dir);
    }
}

void Server::update_weather() {
    const bool was_raining = world_info_.raining;
    auto& rand = weather_rand_;

    if (world_info_.game_rules.get_bool("doWeatherCycle")) {
        // clearWeatherTime：倒计时期间把 rain/thunder 钉在 1 或 2
        if (world_info_.clear_weather_time > 0) {
            --world_info_.clear_weather_time;
            world_info_.thunder_time = world_info_.thundering ? 1 : 2;
            world_info_.rain_time = world_info_.raining ? 1 : 2;
        }
        if (world_info_.thunder_time <= 0) {
            world_info_.thunder_time = world_info_.thundering ? rand.next_int(12000) + 3600
                                                              : rand.next_int(168000) + 12000;
        } else {
            --world_info_.thunder_time;
            if (world_info_.thunder_time <= 0) {
                world_info_.thundering = !world_info_.thundering;
            }
        }
        if (world_info_.rain_time <= 0) {
            world_info_.rain_time = world_info_.raining ? rand.next_int(12000) + 12000
                                                        : rand.next_int(168000) + 12000;
        } else {
            --world_info_.rain_time;
            if (world_info_.rain_time <= 0) {
                world_info_.raining = !world_info_.raining;
            }
        }
    }

    // 强度渐变：原版用 double 中间量累加 0.01D
    prev_thundering_strength_ = thundering_strength_;
    thundering_strength_ = static_cast<float>(
        std::clamp(static_cast<double>(thundering_strength_) + (world_info_.thundering ? 0.01 : -0.01),
                   0.0, 1.0));
    prev_raining_strength_ = raining_strength_;
    raining_strength_ = static_cast<float>(
        std::clamp(static_cast<double>(raining_strength_) + (world_info_.raining ? 0.01 : -0.01),
                   0.0, 1.0));

    if (hub_ == nullptr) return;
    const auto send_state = [this](std::uint8_t state, float value) {
        ByteWriter packet;
        packet.u8(state);
        packet.f32(value);
        hub_->broadcast_all(proto::play_cb::kGameStateChange, packet.data());
    };
    // WorldServer.updateWeather：强度变化发 7/8，降雨状态翻转再补 1/2 + 7/8
    if (prev_raining_strength_ != raining_strength_) send_state(7, raining_strength_);
    if (prev_thundering_strength_ != thundering_strength_) send_state(8, thundering_strength_);
    if (was_raining != world_info_.raining) {
        send_state(was_raining ? 2 : 1, 0.0f);
        send_state(7, raining_strength_);
        send_state(8, thundering_strength_);
    }
}

void Server::set_weather(std::string_view mode, std::int32_t duration_seconds) {
    // CommandWeather.execute：默认 (300 + new Random().nextInt(600)) * 20 tick；
    // 显式时长 1..1000000 秒。原版用的是临时 Random 而非 world.rand，故不按世界种子。
    static thread_local std::mt19937 default_rng{std::random_device{}()};
    std::int32_t ticks =
        (300 + static_cast<std::int32_t>(default_rng() % 600)) * 20;
    if (duration_seconds >= 0) {
        ticks = std::clamp(duration_seconds, 1, 1000000) * 20;
    }
    if (mode == "clear") {
        world_info_.clear_weather_time = ticks;
        world_info_.rain_time = 0;
        world_info_.thunder_time = 0;
        world_info_.raining = false;
        world_info_.thundering = false;
    } else if (mode == "rain") {
        world_info_.clear_weather_time = 0;
        world_info_.rain_time = ticks;
        world_info_.thunder_time = ticks;
        world_info_.raining = true;
        world_info_.thundering = false;
    } else if (mode == "thunder") {
        world_info_.clear_weather_time = 0;
        world_info_.rain_time = ticks;
        world_info_.thunder_time = ticks;
        world_info_.raining = true;
        world_info_.thundering = true;
    }
    // 不在此处发包：原版 updateWeather() 在 tick 循环里先于世界 tick 执行，
    // 下一个 tick 就会按 was_raining 的差异发出 1/2 + 7/8。
}

void Server::notify_game_rule_change(std::string_view rule) {
    if (rule != "reducedDebugInfo" || hub_ == nullptr) return;
    // EntityStatus 22 = 开启 reducedDebugInfo，23 = 关闭
    ByteWriter packet;
    packet.varint(world_info_.game_rules.get_bool("reducedDebugInfo") ? 22 : 23);
    hub_->broadcast_all(proto::play_cb::kEntityStatus, packet.data());
}

void Server::set_difficulty(world::EnumDifficulty difficulty) {
    world_info_.difficulty = difficulty;
    if (hub_ != nullptr) {
        ByteWriter packet;
        packet.u8(static_cast<std::uint8_t>(static_cast<int>(difficulty)));
        packet.boolean(world_info_.difficulty_locked);
        hub_->broadcast_all(proto::play_cb::kServerDifficulty, packet.data());
    }
    // EntityMob.onUpdate：和平难度下敌对生物立即消失
    if (difficulty == world::EnumDifficulty::Peaceful && mobs_ != nullptr) {
        const auto removed = mobs_->despawn_hostile();
        if (!removed.empty() && hub_ != nullptr) {
            ByteWriter packet;
            packet.varint(static_cast<std::int32_t>(removed.size()));
            for (const auto id : removed) packet.varint(static_cast<std::int32_t>(id));
            hub_->broadcast_all(proto::play_cb::kDestroyEntities, packet.data());
        }
    }
}

void Server::tick() {
    // 光照增量队列：单次方块更新的重算预算用尽后，后续 tick 继续排空
    if (world_ != nullptr) {
        world_->tick_light();
    }
    if (nether_world_ != nullptr) {
        nether_world_->tick_light();
    }
    if (end_world_ != nullptr) {
        end_world_->tick_light();
    }
    struct DimensionSlot {
        world::World* world;
        std::int32_t dimension;
    };
    const std::array<DimensionSlot, 3> dimension_slots{{
        {world_.get(), 0},
        {nether_world_.get(), -1},
        {end_world_.get(), 1},
    }};
    // 延迟方块更新（按钮回弹）：到期清位并广播，与按下者是否在线无关
    if (block_ticks_ != nullptr && hub_ != nullptr) {
        for (const auto& slot : dimension_slots) {
            if (slot.world != nullptr) {
                block_ticks_->tick(now_ms(), *slot.world, slot.dimension, *hub_,
                                   config_.view_distance);
            }
        }
    }
    // 红石运行期：邻居更新 + 原版延迟 tick；已写回 World，此处只广播实际变更
    {
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        // 每 tick 取一次玩家快照供三维度共用；其余实体只在存在压力板时采集。
        const auto players =
            hub_ != nullptr ? hub_->others(net::kNoExclude) : std::vector<net::PlayerSnapshot>{};
        const bool daylight_cycle = world_info_.game_rules.get_bool("doDaylightCycle");
        const float rain_strength = raining_strength_;
        const float thunder_strength = thundering_strength_ * raining_strength_;
        // WorldServer.tick：先按当前时间/天气算 skylightSubtracted，再推进世界时间；
        // 阳光传感器在 worldTime 已推进的 tick 读到新的 celestialAngle。
        const auto sky_subtracted =
            world::skylight_subtracted(time_of_day_, rain_strength, thunder_strength);
        const auto collect_samples = [&](std::size_t index, bool include_all) {
            std::vector<world::RedstoneEntitySample> samples;
            const auto dimension = dimension_slots[index].dimension;
            for (const auto& player : players) {
                if (player.dimension == dimension) {
                    samples.push_back({player.x, player.y, player.z, 0.6F, 1.8F, true});
                }
            }
            if (!include_all) {
                return samples;
            }
            const auto append_mobs = [&](const net::MobManager* manager) {
                if (manager == nullptr) {
                    return;
                }
                for (const auto& mob : manager->snapshot()) {
                    const auto species = world::mob_type(mob.type);
                    samples.push_back({mob.pos.x, mob.pos.y, mob.pos.z,
                                       species ? species->width : 0.6F,
                                       species ? species->height : 1.8F, true});
                }
            };
            const auto append_drops = [&](const net::ItemDropManager* manager) {
                if (manager == nullptr) {
                    return;
                }
                for (const auto& drop : manager->snapshot()) {
                    samples.push_back({drop.x, drop.y, drop.z, 0.25F, 0.25F, false});
                }
            };
            const auto append_xp_orbs = [&](const net::XPOrbManager* manager) {
                if (manager == nullptr) {
                    return;
                }
                for (const auto& orb : manager->snapshot()) {
                    samples.push_back({orb.x, orb.y, orb.z, 0.25F, 0.25F, false});
                }
            };
            if (index == 0) {
                append_mobs(mobs_.get());
                append_drops(item_drops_.get());
                append_xp_orbs(xp_orb_manager_.get());
                if (projectiles_ != nullptr) {
                    for (const auto& arrow : projectiles_->snapshot()) {
                        samples.push_back({arrow.x, arrow.y, arrow.z, 0.5F, 0.5F, false});
                    }
                    for (const auto& potion : projectiles_->potion_snapshot()) {
                        samples.push_back({potion.x, potion.y, potion.z, 0.25F, 0.25F, false});
                    }
                }
            } else if (index == 1) {
                append_mobs(nether_mobs_.get());
                append_drops(nether_item_drops_.get());
            } else {
                append_mobs(end_mobs_.get());
                append_drops(end_item_drops_.get());
                append_xp_orbs(end_xp_orb_manager_.get());
                if (end_mobs_ != nullptr) {
                    for (const auto& crystal : end_mobs_->crystals()) {
                        if (!crystal.dead) {
                            samples.push_back({crystal.x, crystal.y, crystal.z, 2.0F, 2.0F,
                                               false});
                        }
                    }
                }
            }
            return samples;
        };
        for (std::size_t i = 0; i < dimension_slots.size(); ++i) {
            if (redstone_[i] == nullptr || dimension_slots[i].world == nullptr) {
                continue;
            }
            auto entities = collect_samples(i, redstone_[i]->has_pressure_plates());
            world::RedstoneTickInput input;
            input.entities = entities;
            input.total_world_time = world_age_ + 1;
            input.world_time = time_of_day_ + (daylight_cycle ? 1 : 0);
            input.skylight_subtracted = sky_subtracted;
            input.environment = true;
            const auto redstone_changes = redstone_[i]->tick(input);
            if (hub_ == nullptr || redstone_changes.empty()) {
                continue;
            }
            for (const auto& change : redstone_changes) {
                ByteWriter packet;
                packet.position(change.position.x, change.position.y, change.position.z);
                packet.varint(static_cast<std::int32_t>(change.new_state));
                if (const auto cpos =
                        world::ChunkPos::from_world(change.position.x, change.position.z);
                    cpos) {
                    hub_->broadcast_near_dimension(cpos->x, cpos->z, radius,
                                                   dimension_slots[i].dimension, 0,
                                                   proto::play_cb::kBlockChange, packet.data());
                    const auto old_id = world::block_id(change.old_state);
                    const auto new_id = world::block_id(change.new_state);
                    const bool open_changed =
                        ((world::state_meta(change.old_state) ^
                          world::state_meta(change.new_state)) &
                         0x04U) != 0;
                    if (open_changed && old_id == new_id) {
                        if (const auto sound = world::toggle_sound(new_id); sound) {
                            const bool opened =
                                (world::state_meta(change.new_state) & 0x04U) != 0;
                            ByteWriter sound_packet;
                            net::writers::write_named_sound(
                                sound_packet, opened ? sound->on_id : sound->off_id,
                                proto::sound_category::kBlocks, change.position.x,
                                change.position.y, change.position.z, sound->volume,
                                opened ? sound->on_pitch : sound->off_pitch);
                            hub_->broadcast_near_dimension(
                                cpos->x, cpos->z, std::max(1, sound->radius / 16),
                                dimension_slots[i].dimension, 0, proto::play_cb::kSoundEffect,
                                sound_packet.data());
                        }
                    }
                    if (const auto press = world::pressure_plate_sound(change.old_state,
                                                                       change.new_state);
                        press) {
                        ByteWriter sound_packet;
                        net::writers::write_named_sound(
                            sound_packet, press->sound_id, proto::sound_category::kBlocks,
                            change.position.x, change.position.y, change.position.z,
                            press->volume, press->pitch);
                        hub_->broadcast_near_dimension(cpos->x, cpos->z, 1,
                                                       dimension_slots[i].dimension, 0,
                                                       proto::play_cb::kSoundEffect,
                                                       sound_packet.data());
                    }
                }
            }
        }
    }
    // 在线数 = 已进入 play 阶段的玩家（hub 注册表），而非活跃 TCP 连接——
    // 后者会把 server list ping 的握手连接也计成玩家
    status_->set_online(hub_ != nullptr ? static_cast<std::int32_t>(hub_->size()) : 0);
    // 周期性世界存档（autosave_interval 秒，0 = 关闭）+ 断开触发的防抖保存
    const bool autosave_due = config_.autosave_interval > 0 &&
        ++ticks_since_save_ >= static_cast<std::uint64_t>(config_.autosave_interval) *
                               static_cast<std::uint64_t>(config_.tick_rate);
    const bool disconnect_save = save_pending_.exchange(false, std::memory_order_relaxed);
    if (persistence_ != nullptr && (autosave_due || disconnect_save) &&
        persistence_->needs_save()) {
        const auto now = std::chrono::steady_clock::now();
        const auto since_last = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    now - last_save_time_).count();
        if (disconnect_save && !autosave_due &&
            static_cast<std::uint64_t>(since_last) < kMinSaveIntervalMs) {
            // 距上次保存不足最小间隔：推迟到下一个 autosave 窗口（或下次触发）
            save_pending_.store(true, std::memory_order_relaxed);
        } else {
            ticks_since_save_ = 0;
            last_save_time_ = now;
            if (auto saved = persistence_->save(); !saved) {
                log::warn("world save failed: {}", saved.error().message);
            } else if (*saved > 0) {
                log::info("saved {} chunks to {}", *saved, config_.world_dir);
            }
        }
    }
    if (furnaces_ != nullptr) {
        furnaces_->tick();
        // 燃烧状态翻转 → 更新熔炉方块 meta 点亮位（bit 3）并广播，
        // 客户端方块材质才会切换到烧制中的样子
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        for (const auto& [key, lit] : furnaces_->take_lit_changes()) {
            const std::int32_t bx = position_x(key);
            const std::int32_t by = position_y(key);
            const std::int32_t bz = position_z(key);
            const std::uint16_t cur = world_->block_at(bx, by, bz);
            if (world::block_id(cur) != world::block_id(world::kStateFurnace)) {
                continue;
            }
            auto meta = world::state_meta(cur);
            meta = static_cast<std::uint16_t>((meta & ~std::uint16_t(8)) | (lit ? 8 : 0));
            const std::uint16_t next = static_cast<std::uint16_t>(world::block_id(cur) << 4) | meta;
            if (next == cur) {
                continue;
            }
            world_->set_block(bx, by, bz, next);
            ByteWriter change;
            change.position(bx, by, bz);
            change.varint(static_cast<std::int32_t>(next));
            const auto cpos = world::ChunkPos::from_world(bx, bz);
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kBlockChange,
                                      change.data());
            }
        }
    }
    if (item_drops_ != nullptr && world_ != nullptr) {
        apply_item_tick(item_drops_->tick(*world_));
    }
    // 更新经验球
    if (xp_orb_manager_ != nullptr && world_ != nullptr && hub_ != nullptr) {
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        const auto players = hub_->others(net::kNoExclude);
        const auto xp_events = xp_orb_manager_->tick(*world_, players);
        // 出生包
        for (const auto& spawned : xp_events.spawned) {
            ByteWriter spawn;
            net::writers::write_spawn_experience_orb(spawn, spawned.entity_id, spawned.x,
                                                     spawned.y, spawned.z, spawned.value);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(spawned.x),
                                                          static_cast<std::int32_t>(spawned.z));
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSpawnExperienceOrb,
                                     spawn.data());
            }
        }
        // 位置同步
        for (const auto& tp : xp_events.teleported) {
            ByteWriter teleport;
            net::writers::write_entity_teleport(teleport, tp.entity_id, tp.x, tp.y, tp.z, 0.0f, 0.0f,
                                                true);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(tp.x),
                                                          static_cast<std::int32_t>(tp.z));
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityTeleport,
                                     teleport.data());
            }
        }
        // 销毁（消失/拾取）
        for (const auto& destroyed : xp_events.destroyed) {
            ByteWriter destroy;
            const std::uint32_t ids[] = {destroyed.entity_id};
            net::writers::write_destroy_entities(destroy, ids);
            // 广播给附近玩家
            // （这里我们没有位置信息，所以广播给所有玩家）
            hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
        }
        // 拾取：给玩家经验
        for (const auto& collected : xp_events.collected) {
            hub_->send_experience(collected.player_entity_id, collected.xp_value);
            // 拾取音效（entity.experience_orb.pickup，id 163）
            ByteWriter sound;
            net::writers::write_named_sound(sound, 163, proto::sound_category::kBlocks,
                                            static_cast<std::int32_t>(collected.x),
                                            static_cast<std::int32_t>(collected.y),
                                            static_cast<std::int32_t>(collected.z), 0.1f, 1.0f);
            hub_->send_to(collected.player_entity_id, proto::play_cb::kSoundEffect, sound.data());
            // CollectItem 展示飞入玩家动画
            ByteWriter collect;
            net::writers::write_collect_item(collect, collected.orb_entity_id,
                                            collected.player_entity_id, 1);
            hub_->send_to(collected.player_entity_id, proto::play_cb::kCollectItem, collect.data());
        }
    }
    // 末地维度：龙战 tick + 血条
    if (end_mobs_ != nullptr && end_world_ != nullptr && hub_ != nullptr) {
        tick_end_dragon();
    }
    if (mobs_ != nullptr) {
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        // 目标选择用玩家快照（本 tick 取一次，避免每个生物各扫一遍）
        const auto players = hub_->others(net::kNoExclude);
        ++world_age_;
        if (world_info_.game_rules.get_bool("doDaylightCycle")) ++time_of_day_;
        if (world_age_ % 20 == 0 && hub_ != nullptr) {
            ByteWriter time_pkt;
            time_pkt.i64(world_age_);
            time_pkt.i64(time_of_day_);
            hub_->broadcast_all(proto::play_cb::kTimeUpdate, time_pkt.data());
        }
        // 原版 World.getWorldTime 存绝对值；昼夜相位按 % 24000 判定（负值视为冻结的夜晚）
        update_weather();
        const auto day_phase = time_of_day_ >= 0 ? time_of_day_ % 24000 : 24000;
        const bool daytime = day_phase < 12000;
        mobs_->set_mob_spawning(world_info_.game_rules.get_bool("doMobSpawning"));
        const auto mob_events = mobs_->tick(*world_, players, daytime,
                                            world_info_.game_rules.get_int("maxEntityCramming"));
        for (const auto& mob : mob_events.moved) {
            const auto old_cpos = world::ChunkPos::from_world(mob.old_x, mob.old_z);
            const auto new_cpos = world::ChunkPos::from_world(mob.x, mob.z);
            if (old_cpos && new_cpos && *old_cpos != *new_cpos) {
                ByteWriter spawn;
                net::writers::encode_spawn_mob(spawn, mob.entity_id, mob.type, mob.x, mob.y, mob.z,
                                               mob.yaw);
                std::vector<std::pair<std::int32_t, Bytes>> pkts;
                pkts.push_back({proto::play_cb::kSpawnMob,
                                Bytes{spawn.data().begin(), spawn.data().end()}});
                if (mob.type == 51) {
                    ByteWriter equip;
                    net::writers::encode_skeleton_bow(equip, mob.entity_id);
                    pkts.push_back({proto::play_cb::kEntityEquipment,
                                    Bytes{equip.data().begin(), equip.data().end()}});
                }
                hub_->transition_entity(old_cpos->x, old_cpos->z, new_cpos->x, new_cpos->z,
                                        radius, mob.entity_id, pkts);
            }
            if (!new_cpos) {
                continue;
            }
            ByteWriter tp;
            net::writers::write_entity_teleport(tp, mob.entity_id, mob.x, mob.y, mob.z, mob.yaw, 0.0f,
                                                true);
            hub_->broadcast_near(new_cpos->x, new_cpos->z, radius, 0, proto::play_cb::kEntityTeleport,
                                 tp.data());
            ByteWriter head;
            net::writers::write_entity_head_look(head, mob.entity_id, mob.yaw);
            hub_->broadcast_near(new_cpos->x, new_cpos->z, radius, 0, proto::play_cb::kEntityHeadLook,
                                 head.data());
        }
        // 生物近战命中：走 hub 邮箱在目标连接线程扣血（受伤状态/击退/致死）
        for (const auto& attack : mob_events.attacks) {
            hub_->send_damage(attack.target_player, attack.damage, attack.x, attack.z);
            // 攻击者的挥臂动画广播给附近玩家（受击者由 UpdateHealth 红闪感知）
            ByteWriter anim;
            net::writers::write_animation(anim, attack.mob_id, 0);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(attack.x),
                                                           static_cast<std::int32_t>(attack.z));
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kAnimation,
                                     anim.data());
            }
        }
        // 生物死亡：死亡瞬间（despawn=false）播 EntityStatus 3 + 死亡音 + 掉落；
        // 动画结束/despawn（despawn=true）只销毁实体
        for (const auto& death : mob_events.deaths) {
            const auto species = world::mob_type(death.type);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(death.x),
                                                           static_cast<std::int32_t>(death.z));
            if (death.despawn) {
                ByteWriter destroy;
                const std::uint32_t ids[] = {death.mob_id};
                net::writers::write_destroy_entities(destroy, ids);
                if (cpos) {
                    hub_->broadcast_near(cpos->x, cpos->z, radius, 0,
                                         proto::play_cb::kDestroyEntities, destroy.data());
                }
                continue;
            }
            // EntityStatus 3：客户端播倒地死亡动画（实体 20 tick 后由 despawn 事件销毁）
            ByteWriter dead_status;
            net::writers::write_entity_status(dead_status, death.mob_id, 3);
            ByteWriter sound;
            if (species) {
                net::writers::write_named_sound(sound, species->death_sound,
                                                proto::sound_category::kBlocks,
                                                static_cast<std::int32_t>(death.x),
                                                static_cast<std::int32_t>(death.y),
                                                static_cast<std::int32_t>(death.z), 1.0f, 1.0f);
            }
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityStatus,
                                     dead_status.data());
                if (species) {
                    hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSoundEffect,
                                         sound.data());
                }
            }
            // 掉落（onDeath 立即掉落；玩家击杀与自然环境死亡统一走这里，避免双份）
            // EntityLivingBase.onDeath：canDropLoot() && doMobLoot
            const bool mob_loot = world_info_.game_rules.get_bool("doMobLoot");
            // EntityLiving.dropLoot → LootTableList.ENTITIES_<name>：
            // killed_by_player 条件由 MobDeath.by_player 提供（recentlyHit > 0）
            const auto drop_table_name = [&] {
                std::string name{"minecraft:entities/"};
                name += species->name;
                return name;
            };
            if (species && mob_loot && loot_tables_ != nullptr && item_drops_ != nullptr &&
                loot_tables_->find(drop_table_name()) != nullptr) {
                static thread_local world::gen::JavaRandom loot_rand{std::random_device{}()};
                world::loot::LootContext ctx;
                ctx.killer_is_player = death.by_player;
                ctx.has_living_killer = death.by_player;
                for (const auto& stack :
                     loot_tables_->generate(drop_table_name(), loot_rand, ctx)) {
                    if (stack.empty()) {
                        continue;
                    }
                    const auto [vx, vy, vz] = net::throw_velocity();
                    spawn_drop_world(death.x, death.y, death.z, stack, vx, vy, vz);
                }
            } else if (species && mob_loot && item_drops_ != nullptr) {
                static thread_local std::mt19937 drop_engine{std::random_device{}()};
                for (const auto& drop : species->drops) {
                    if (drop.item_id == 0) {
                        break;
                    }
                    if (drop.chance_percent < 100 &&
                        std::uniform_int_distribution<int>(1, 100)(drop_engine) >
                            drop.chance_percent) {
                        continue;
                    }
                    const auto count =
                        drop.max_count > drop.min_count
                            ? static_cast<std::uint8_t>(std::uniform_int_distribution<int>(
                                  drop.min_count, drop.max_count)(drop_engine))
                            : drop.min_count;
                    if (count == 0) {
                        continue;
                    }
                    const auto [vx, vy, vz] = net::throw_velocity();
                    spawn_drop_world(death.x, death.y, death.z,
                                     item::ItemStack{drop.item_id, count, drop.damage},
                                     vx, vy, vz);
                }
            }
            // 生成经验球
            // 经验同样受 doMobLoot 门控（onDeathUpdate 里的同一个 if）
            if (xp_orb_manager_ != nullptr && species && death.experience > 0 && mob_loot) {
                xp_orb_manager_->spawn(death.x, death.y, death.z, death.experience);
            }
        }
        // 苦力怕 swell 状态变化：引信中播引信音效 + 白闪 metadata（index 16 VarInt）；
        // 熄灭只广播 metadata -1（vanilla 引信可回退）
        for (const auto& ignition : mob_events.ignitions) {
            ByteWriter meta;
            meta.varint(static_cast<std::int32_t>(ignition.mob_id));
            meta.u8(12);   // EntityCreeper.STATE（defineId 父类链计数：12）
            meta.varint(1);  // VarInt（serializer 序 1）
            meta.varint(static_cast<std::int32_t>(ignition.fuse_state));  // 1 引信中 / -1 熄灭
            meta.u8(0xFF);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(ignition.x),
                                                           static_cast<std::int32_t>(ignition.z));
            if (!cpos) {
                continue;
            }
            if (ignition.fuse_state > 0) {
                ByteWriter sound;
                net::writers::write_named_sound(
                    sound, 173 /*entity.creeper.primed*/, proto::sound_category::kBlocks,
                    static_cast<std::int32_t>(ignition.x), static_cast<std::int32_t>(ignition.y),
                    static_cast<std::int32_t>(ignition.z), 1.0f, 0.5f);  // vanilla 音高 0.5
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSoundEffect,
                                     sound.data());
            }
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityMetadata,
                                 meta.data());
        }
        // 骷髅举弓/收弓：SWINGING_ARMS（索引 12，Boolean 序 7）
        for (const auto& draw : mob_events.draws) {
            ByteWriter meta;
            meta.varint(static_cast<std::int32_t>(draw.mob_id));
            meta.u8(12);
            meta.varint(6);  // Forge DataSerializers：BOOLEAN=6（原版 7=ROTATIONS 会把包读穿）
            meta.u8(draw.drawing ? 1 : 0);
            meta.u8(0xFF);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(draw.x),
                                                           static_cast<std::int32_t>(draw.z));
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityMetadata,
                                     meta.data());
            }
        }
        // 环境音（闲置哼声）与环境伤害音（火/岩浆/摔落，传播范围 16 格使用 1 区块半径）
        for (const auto& snd : mob_events.sounds) {
            ByteWriter sound;
            net::writers::write_named_sound(sound, snd.sound_id, proto::sound_category::kBlocks,
                                            static_cast<std::int32_t>(snd.x),
                                            static_cast<std::int32_t>(snd.y),
                                            static_cast<std::int32_t>(snd.z), 1.0f, 1.0f);
            const auto cpos = world::ChunkPos::from_world(snd.x, snd.z);
            if (cpos) {
                constexpr std::int32_t kSoundRadius = 1;
                hub_->broadcast_near(cpos->x, cpos->z, kSoundRadius, 0, proto::play_cb::kSoundEffect,
                                     sound.data());
            }
        }
        // 骷髅射箭
        for (const auto& shot : mob_events.shots) {
            fire_arrow(shot);
        }
        // 苦力怕引爆
        for (const auto& explosion : mob_events.explosions) {
            // EntityCreeper.explode：isSmoking = mobGriefing
            apply_explosion(explosion.x, explosion.y, explosion.z, explosion.power,
                            world_info_.game_rules.get_bool("mobGriefing"));
        }
        // 自然刷怪生成
        for (const auto& spawn : mob_events.spawns) {
            const auto cpos = world::ChunkPos::from_world(spawn.x, spawn.z);
            if (!cpos) {
                continue;
            }
            ByteWriter writer;
            net::writers::encode_spawn_mob(writer, spawn.entity_id, spawn.type, spawn.x, spawn.y,
                                           spawn.z, spawn.yaw);
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSpawnMob,
                                 writer.data());
            if (spawn.type == 51) {
                ByteWriter equip;
                net::writers::encode_skeleton_bow(equip, spawn.entity_id);
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0,
                                     proto::play_cb::kEntityEquipment, equip.data());
            }
        }
    }
    // 箭飞行与命中
    if (projectiles_ != nullptr && world_ != nullptr && hub_ != nullptr && mobs_ != nullptr) {
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        for (const auto& hit : projectiles_->tick(*world_, *hub_, *mobs_)) {
            // 击退方向用射手位置（vanilla getTrueSource），而非箭的命中点
            if (hit.hit_player) {
                hub_->send_damage(hit.target_player, hit.damage, hit.source_x, hit.source_z);
            } else if (hit.hit_mob) {
                mobs_->damage(hit.target_mob, hit.damage, hit.source_x, hit.source_z);
            }
            ByteWriter destroy;
            const std::uint32_t ids[] = {hit.arrow_id};
            net::writers::write_destroy_entities(destroy, ids);
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(hit.x),
                                                           static_cast<std::int32_t>(hit.z));
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kDestroyEntities,
                                     destroy.data());
            }
        }
    }
}

namespace {
// BossBar 的 UUID：末影龙固定一个（客户端只按 UUID 去重）
constexpr std::array<std::uint8_t, 16> kDragonBossUuid{
    0x2c, 0x11, 0x5f, 0x4a, 0x9b, 0x6e, 0x4c, 0x1d,
    0x8a, 0x33, 0x0e, 0x7c, 0xd5, 0x92, 0x6b, 0x01};
}  // namespace

void Server::tick_end_dragon() {
    const auto players = hub_->others(net::kNoExclude);
    const auto events = end_mobs_->tick(*end_world_, players, false);
    if (!events.dragon_present) {
        // 血条对所有玩家隐藏（dragonKilled）
        if (dragon_bar_visible_) {
            ByteWriter remove;
            net::writers::write_boss_bar(remove, kDragonBossUuid,
                                         net::writers::BossBarOperation::remove, dragon_boss_);
            hub_->broadcast_all(proto::play_cb::kBossBar, remove.data());
            dragon_bar_visible_ = false;
            dragon_bar_players_.clear();
        }
        return;
    }

    // 血条：首次出现或玩家集合变化时发 ADD
    dragon_boss_.set_percent(events.dragon_health / world::dragon::kMaxHealth);
    std::unordered_set<std::uint32_t> in_end;
    for (const auto& p : players) {
        in_end.insert(p.entity_id);
    }
    bool changed = false;
    for (const auto id : in_end) {
        if (!dragon_bar_players_.contains(id)) {
            changed = true;
            break;
        }
    }
    if (!changed) {
        for (const auto id : dragon_bar_players_) {
            if (!in_end.contains(id)) {
                changed = true;
                break;
            }
        }
    }
    if (changed || !dragon_bar_visible_) {
        // 移除已离开末地的玩家
        for (const auto id : dragon_bar_players_) {
            if (!in_end.contains(id)) {
                ByteWriter remove;
                net::writers::write_boss_bar(remove, kDragonBossUuid,
                                             net::writers::BossBarOperation::remove, dragon_boss_);
                hub_->send_to(id, proto::play_cb::kBossBar, remove.data());
            }
        }
        for (const auto id : in_end) {
            if (!dragon_bar_players_.contains(id)) {
                ByteWriter add;
                net::writers::write_boss_bar(add, kDragonBossUuid,
                                             net::writers::BossBarOperation::add, dragon_boss_);
                hub_->send_to(id, proto::play_cb::kBossBar, add.data());
            }
        }
        dragon_bar_players_ = in_end;
        dragon_bar_visible_ = true;
    } else {
        ByteWriter pct;
        net::writers::write_boss_bar(pct, kDragonBossUuid,
                                     net::writers::BossBarOperation::update_pct, dragon_boss_);
        for (const auto id : dragon_bar_players_) {
            hub_->send_to(id, proto::play_cb::kBossBar, pct.data());
        }
    }

    // 水晶被毁：移除实体并引爆（EntityEnderCrystal.attackEntityFrom 的 createExplosion(6.0)）
    const auto dead_ids = end_mobs_->dead_crystal_ids();
    if (!dead_ids.empty()) {
        for (const auto& crystal : end_mobs_->crystals()) {
            if (!crystal.dead) {
                continue;
            }
            ByteWriter destroy;
            const std::uint32_t ids[] = {crystal.entity_id};
            net::writers::write_destroy_entities(destroy, ids);
            hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
            // 末地爆炸：半径 6、破坏地形
            apply_explosion(crystal.x, crystal.y, crystal.z, 6.0f, true);
        }
        end_mobs_->purge_dead_crystals();
    }

    // 末地水晶：SpawnObject(0x00) type=51 补发（玩家进入末地时由区块补发路径处理）
    for (const auto& crystal : end_mobs_->crystals()) {
        if (crystal.dead) {
            continue;
        }
        ByteWriter spawn;
        net::writers::write_spawn_object(spawn, crystal.entity_id, 51, crystal.x, crystal.y,
                                         crystal.z, 0.0f, 0.0f, 0, 0.0, 0.0, 0.0);
        hub_->broadcast_all(proto::play_cb::kSpawnObject, spawn.data());
    }

    // 位置同步 + 阶段 metadata（DataWatcher PHASE，客户端据此切换部件动画）
    for (const auto& mob : end_mobs_->snapshot()) {
        if (mob.type != 63) {
            continue;
        }
        ByteWriter tp;
        net::writers::write_entity_teleport(tp, mob.entity_id, mob.pos.x, mob.pos.y, mob.pos.z,
                                            mob.pos.yaw, 0.0f, true);
        hub_->broadcast_all(proto::play_cb::kEntityTeleport, tp.data());
        const auto dragon = end_mobs_->dragon_snapshot();
        if (dragon) {
            ByteWriter meta;
            meta.varint(static_cast<std::int32_t>(mob.entity_id));
            meta.u8(12);  // EntityDragon.PHASE
            meta.varint(1);
            meta.varint(static_cast<std::int32_t>(dragon->phase));
            meta.u8(0xFF);
            hub_->broadcast_all(proto::play_cb::kEntityMetadata, meta.data());
        }
    }

    // 咆哮等音效
    for (const auto& snd : events.sounds) {
        ByteWriter sound;
        net::writers::write_named_sound(sound, snd.sound_id, proto::sound_category::kHostile,
                                        static_cast<std::int32_t>(snd.x),
                                        static_cast<std::int32_t>(snd.y),
                                        static_cast<std::int32_t>(snd.z), 2.5f, 1.0f);
        hub_->broadcast_all(proto::play_cb::kSoundEffect, sound.data());
    }

    // 龙息弹：EntityFireball 飞行实体，命中方块/超时后留下龙息云
    static thread_local world::gen::JavaRandom fireball_rand{std::random_device{}()};
    static thread_local world::gen::GaussianCache fireball_gaussian;
    for (const auto& ev : events.dragon) {
        if (ev.fireball) {
            ByteWriter sound;
            net::writers::write_named_sound(sound, 193 /* entity.enderdragon.shoot */,
                                            proto::sound_category::kHostile,
                                            static_cast<std::int32_t>(ev.fireball_x),
                                            static_cast<std::int32_t>(ev.fireball_y),
                                            static_cast<std::int32_t>(ev.fireball_z), 2.5f, 1.0f);
            hub_->broadcast_all(proto::play_cb::kSoundEffect, sound.data());
            const auto fb_id = entity::allocate_entity_id();
            end_mobs_->spawn_fireball(world::dragon::make_dragon_fireball(
                fb_id, ev.fireball_x, ev.fireball_y, ev.fireball_z, ev.fireball_dx, ev.fireball_dy,
                ev.fireball_dz, fireball_rand, fireball_gaussian));
            // SpawnObject type=93（EntityDragonFireball）
            ByteWriter spawn;
            net::writers::write_spawn_object(spawn, fb_id, 93, ev.fireball_x, ev.fireball_y,
                                             ev.fireball_z, 0.0f, 0.0f, 0, 0.0, 0.0, 0.0);
            hub_->broadcast_all(proto::play_cb::kSpawnObject, spawn.data());
        }
        if (ev.flame_cloud) {
            end_mobs_->spawn_area_cloud(
                world::dragon::make_flaming_cloud(ev.cloud_x, ev.cloud_y, ev.cloud_z));
        }
    }

    // 龙息弹位置同步 + 命中结算（EntityDragonFireball.onImpact）
    for (const auto& fb : end_mobs_->fireballs()) {
        if (fb.dead) {
            continue;
        }
        ByteWriter tp;
        net::writers::write_entity_teleport(tp, fb.entity_id, fb.x, fb.y, fb.z, 0.0f, 0.0f, false);
        hub_->broadcast_all(proto::play_cb::kEntityTeleport, tp.data());
    }
    for (const auto& impact : events.fireball_impacts) {
        end_mobs_->spawn_area_cloud(
            world::dragon::make_fireball_cloud(impact.x, impact.y, impact.z));
        ByteWriter destroy;
        const std::uint32_t ids[] = {impact.entity_id};
        net::writers::write_destroy_entities(destroy, ids);
        hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
        // world.playEvent(2006, pos, 0)：龙息弹爆裂音效/粒子
        ByteWriter event;
        net::writers::write_world_event(event, 2006, static_cast<std::int32_t>(impact.x),
                                        static_cast<std::int32_t>(impact.y),
                                        static_cast<std::int32_t>(impact.z), 0);
        hub_->broadcast_all(proto::play_cb::kWorldEvent, event.data());
    }

    // 龙息云：每 10 tick 对半径内玩家结算瞬间伤害（EntityAreaEffectCloud）
    for (auto cloud : end_mobs_->area_clouds()) {
        if (!world::dragon::update_area_cloud(cloud)) {
            continue;
        }
        const double r = static_cast<double>(cloud.radius);
        for (const auto& p : players) {
            const double dx = p.x - cloud.x;
            const double dy = p.y - cloud.y;
            const double dz = p.z - cloud.z;
            if (dx * dx + dy * dy + dz * dz <= r * r) {
                // MobEffects.INSTANT_DAMAGE 1 级：6 点
                hub_->send_damage(p.entity_id, 6.0f, cloud.x, cloud.z,
                                  net::DamageKind::magic);
            }
        }
    }

    // 水晶光束目标（BEAM_TARGET：DataWatcher 索引 6，OPTIONAL_BLOCK_POS 序 9）
    for (const auto& crystal : end_mobs_->crystals()) {
        if (crystal.dead) {
            continue;
        }
        ByteWriter meta;
        meta.varint(static_cast<std::int32_t>(crystal.entity_id));
        meta.u8(6);
        meta.varint(9);
        meta.boolean(crystal.has_beam_target);
        if (crystal.has_beam_target) {
            meta.position(crystal.beam_x, crystal.beam_y, crystal.beam_z);
        }
        meta.u8(0xFF);
        hub_->broadcast_all(proto::play_cb::kEntityMetadata, meta.data());
    }

    // 龙的重生序列（DragonFightManager.respawnDragon + DragonSpawnManager）
    if (end_mobs_->can_respawn()) {
        (void)end_mobs_->try_start_respawn(world::dragon::kPodiumX, world::dragon::kPodiumY,
                                           world::dragon::kPodiumZ);
    }
    if (end_mobs_->respawn_state() != world::dragon::RespawnState::none) {
        const auto respawn = end_mobs_->tick_respawn(10);
        if (respawn.play_event_3001) {
            ByteWriter event;
            net::writers::write_world_event(event, 3001, 0, 128, 0, 0);
            hub_->broadcast_all(proto::play_cb::kWorldEvent, event.data());
        }
        if (respawn.set_beam_to_dragon) {
            for (const auto& c : end_mobs_->crystals()) {
                end_mobs_->set_crystal_beam(c.entity_id, 0, 128, 0);
            }
        }
        if (respawn.beam_pillar >= 0 &&
            static_cast<std::size_t>(respawn.beam_pillar) < end_spikes_.size()) {
            const auto& spike = end_spikes_[static_cast<std::size_t>(respawn.beam_pillar)];
            for (const auto& c : end_mobs_->crystals()) {
                end_mobs_->set_crystal_beam(c.entity_id, spike.center_x, spike.height + 1,
                                            spike.center_z);
            }
        }
        if (respawn.rebuild_pillar >= 0 &&
            static_cast<std::size_t>(respawn.rebuild_pillar) < end_spikes_.size()) {
            // SUMMONING_PILLARS：清空柱顶 21³ 立方体 → 爆炸 5.0 → 重新生成（水晶无敌）
            const auto& spike = end_spikes_[static_cast<std::size_t>(respawn.rebuild_pillar)];
            for (std::int32_t y = spike.height - 10; y <= spike.height + 10; ++y) {
                for (std::int32_t x = spike.center_x - 10; x <= spike.center_x + 10; ++x) {
                    for (std::int32_t z = spike.center_z - 10; z <= spike.center_z + 10; ++z) {
                        end_world_->set_block(x, y, z, world::kStateAir);
                    }
                }
            }
            apply_explosion(static_cast<double>(spike.center_x) + 0.5,
                            static_cast<double>(spike.height),
                            static_cast<double>(spike.center_z) + 0.5, 5.0f, true);
            world::gen::BlockTarget spike_target{
                .get = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz) {
                    return end_world_->block_at(wx, wy, wz);
                },
                .set = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                              std::uint16_t state) { end_world_->set_block(wx, wy, wz, state); }};
            world::gen::generate_end_spike(spike_target, spike);
        }
        if (respawn.destroy_crystals) {
            // 序列结束：参与的水晶全部引爆（半径 6，不破坏地形）并移除
            for (const auto& c : end_mobs_->crystals()) {
                if (c.dead) {
                    continue;
                }
                (void)end_mobs_->hit_crystal(c.entity_id, /*from_dragon=*/true,
                                              /*from_explosion=*/true, /*from_player=*/false);
                apply_explosion(c.x, c.y, c.z, 6.0f, false);
            }
            end_mobs_->purge_dead_crystals();
            end_mobs_->clear_crystal_beams();
        }
        if (respawn.summon_dragon) {
            end_mobs_->set_dragon_killed(false);
            end_mobs_->spawn_dragon(0.0, 128.0, 0.0, 0.0f);
            const auto id = end_mobs_->dragon_id();
            ByteWriter spawn;
            net::writers::encode_spawn_mob(spawn, id, 63, 0.0, 128.0, 0.0, 0.0f);
            hub_->broadcast_all(proto::play_cb::kSpawnMob, spawn.data());
            log::info("ender dragon respawned");
        }
    }

    // 死亡序列结束：激活返回门 + 放龙蛋（DragonFightManager.processDragonDeath）
    if (events.dragon_died) {
        end_world_->activate_end_exit_portal();
        end_mobs_->set_dragon_killed(true);
        if (!end_podium_egg_placed_) {
            end_world_->set_block(world::dragon::kPodiumX, world::dragon::kPodiumY + 4,
                                  world::dragon::kPodiumZ, world::kStateDragonEgg);
            end_podium_egg_placed_ = true;
        }
        ByteWriter destroy;
        const std::uint32_t ids[] = {end_mobs_->dragon_id()};
        net::writers::write_destroy_entities(destroy, ids);
        hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
        // DragonFightManager.spawnNewGateway：按网关序号在半径 96 处生成折跃门
        const auto [gx, gz] = world::gen::end_gateway_position(end_gateway_index_);
        world::gen::BlockTarget gw_target{
            .get = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz) {
                return end_world_->block_at(wx, wy, wz);
            },
            .set = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
                end_world_->set_block(wx, wy, wz, state);
            }};
        world::gen::generate_end_gateway(gw_target, gx, 75, gz);
        end_gateway_index_ = (end_gateway_index_ + 1) % 20;
        log::info("ender dragon killed: exit portal activated, gateway at ({}, 75, {})", gx, gz);
    }

    if (events.dragon_experience > 0 && end_xp_orb_manager_ != nullptr) {
        const auto dragon = end_mobs_->dragon_snapshot();
        const double x = dragon ? dragon->x : 0.0;
        const double y = dragon ? dragon->y : 64.0;
        const double z = dragon ? dragon->z : 0.0;
        end_xp_orb_manager_->spawn(x, y, z, events.dragon_experience);
    }
}

void Server::apply_item_tick(const net::ItemTickResult& events) {
    const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
    const auto chunk_of = [](double x, double z) {
        return world::ChunkPos::from_world(x, z);
    };
    // 消失（5 分钟寿命 / 烧毁）：DestroyEntities；岩浆烧毁附燃烧音
    for (const auto& gone : events.destroyed) {
        ByteWriter destroy;
        const std::uint32_t ids[] = {gone.entity_id};
        net::writers::write_destroy_entities(destroy, ids);
        const auto cpos = chunk_of(gone.x, gone.z);
        if (cpos) {
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kDestroyEntities,
                                 destroy.data());
        }
        if (gone.burn_sound) {
            ByteWriter sound;
            net::writers::write_named_sound(sound, 233 /*entity.generic.burn*/,
                                            proto::sound_category::kBlocks,
                                            static_cast<std::int32_t>(gone.x),
                                            static_cast<std::int32_t>(gone.y),
                                            static_cast<std::int32_t>(gone.z), 0.4f, 1.0f);
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSoundEffect,
                                     sound.data());
            }
        }
    }
    // 位置同步：vanilla tracker 每 20 tick 一次校正（EntityTeleport，客户端本地模拟物理）
    for (const auto& move : events.moved) {
        const auto old_cpos = world::ChunkPos::from_world(move.old_x, move.old_z);
        const auto new_cpos = world::ChunkPos::from_world(move.x, move.z);
        if (old_cpos && new_cpos && *old_cpos != *new_cpos) {
            ByteWriter spawn;
            ByteWriter meta;
            net::writers::encode_dropped_item(spawn, meta, move.entity_id, move.x, move.y, move.z,
                                              0.0, 0.0, 0.0, move.stack);
            const std::pair<std::int32_t, Bytes> pkts[] = {
                {proto::play_cb::kSpawnObject, Bytes{spawn.data().begin(), spawn.data().end()}},
                {proto::play_cb::kEntityMetadata, Bytes{meta.data().begin(), meta.data().end()}}
            };
            hub_->transition_entity(old_cpos->x, old_cpos->z, new_cpos->x, new_cpos->z,
                                    radius, move.entity_id, pkts);
        }
        ByteWriter tp;
        net::writers::write_entity_teleport(tp, move.entity_id, move.x, move.y, move.z, 0.0f, 0.0f,
                                            true);
        if (new_cpos) {
            hub_->broadcast_near(new_cpos->x, new_cpos->z, radius, 0, proto::play_cb::kEntityTeleport,
                                 tp.data());
        }
    }
    // 合并：吸收方销毁 + 存活方重发堆叠 metadata（index 6, Slot）
    for (const auto& merged : events.merged) {
        ByteWriter destroy;
        const std::uint32_t ids[] = {merged.victim_id};
        net::writers::write_destroy_entities(destroy, ids);
        ByteWriter meta;
        meta.varint(static_cast<std::int32_t>(merged.survivor_id));
        meta.u8(6);
        meta.varint(5);
        item::write_slot(meta, merged.stack);
        meta.u8(0xFF);
        const auto cpos = chunk_of(merged.x, merged.z);
        if (cpos) {
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kDestroyEntities,
                                 destroy.data());
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityMetadata,
                                 meta.data());
        }
    }
    // 岩浆浮起的燃烧音（实体未销毁，仅音效）
    for (const auto& sound_at : events.burn_sounds) {
        ByteWriter sound;
        net::writers::write_named_sound(sound, 233 /*entity.generic.burn*/,
                                        proto::sound_category::kBlocks,
                                        static_cast<std::int32_t>(sound_at.x),
                                        static_cast<std::int32_t>(sound_at.y),
                                        static_cast<std::int32_t>(sound_at.z), 0.4f, 1.0f);
        const auto cpos = chunk_of(sound_at.x, sound_at.z);
        if (cpos) {
            hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSoundEffect,
                                 sound.data());
        }
    }
}

void Server::spawn_drop_world(double x, double y, double z, item::ItemStack stack,
                              double vx, double vy, double vz) {
    if (item_drops_ == nullptr || stack.empty()) {
        return;
    }
    const auto eid = item_drops_->spawn(x, y, z, stack, vx, vy, vz, 10);
    if (eid == 0) {
        return;
    }
    ByteWriter spawn;
    ByteWriter meta;
    net::writers::encode_dropped_item(spawn, meta, eid, x, y, z, vx, vy, vz, stack);
    const auto cpos = world::ChunkPos::from_world(x, z);
    if (!cpos) {
        return;
    }
    const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
    hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSpawnObject, spawn.data());
    hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kEntityMetadata, meta.data());
}

namespace {
std::mt19937& explosion_rng() {
    static thread_local std::mt19937 engine{std::random_device{}()};
    return engine;
}
}  // namespace

void Server::fire_arrow(const net::MobShot& shot) {
    // EntitySkeletonAbstract.a(EntityLiving, float)：
    //   d1 = 目标 y + length/3 - 箭 y；d3 = 水平距离；
    //   arrow.shoot(dx, d1 + d3*0.2, dz, 1.6, 14 - difficulty*4)
    // EntityArrow.shoot：方向归一化 × 1.6，再叠加各轴 nextGaussian*0.0075*inaccuracy
    const double dx = shot.tx - shot.x;
    const double dy = shot.ty - shot.y;
    const double dz = shot.tz - shot.z;
    const double horizontal = std::sqrt(dx * dx + dz * dz);
    const double aim_y = dy + horizontal * 0.2;
    const double len = std::sqrt(dx * dx + aim_y * aim_y + dz * dz);
    constexpr double kArrowSpeed = 1.6;
    static thread_local std::normal_distribution<double> gauss(0.0, 1.0);
    constexpr double kInaccuracy = 6.0;  // 14 - 难度(普通=2)*4
    const double scatter = 0.0075 * kInaccuracy;
    const double vx = (dx / len + gauss(explosion_rng()) * scatter) * kArrowSpeed;
    const double vy = (aim_y / len + gauss(explosion_rng()) * scatter) * kArrowSpeed;
    const double vz = (dz / len + gauss(explosion_rng()) * scatter) * kArrowSpeed;
    // damage 系数 2.0（EntityArrow 默认）：实际伤害在命中时按当时速度计算
    projectiles_->spawn(shot.mob_id, shot.x, shot.y, shot.z, vx, vy, vz, 2.0f);
    const auto arrow_id = projectiles_->snapshot().back().entity_id;

    // EntityArrow.shoot 角度计算：
    // rotationYaw = atan2(vx, vz) * 180 / PI
    // rotationPitch = atan2(vy, horizontal_speed) * 180 / PI
    constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
    const double horiz_v = std::sqrt(vx * vx + vz * vz);
    const float yaw = static_cast<float>(std::atan2(vx, vz) * kRadToDeg);
    const float pitch = static_cast<float>(std::atan2(vy, horiz_v) * kRadToDeg);
    // 原版 data = 1 + shooter_id（客户端 handleSpawnObject 解析为 data - 1）
    const std::int32_t arrow_data = static_cast<std::int32_t>(shot.mob_id + 1);

    ByteWriter spawn;
    net::writers::write_spawn_object(spawn, arrow_id, kObjectTypeArrow, shot.x, shot.y, shot.z,
                                     yaw, pitch, arrow_data, vx, vy, vz);
    ByteWriter sound;
    net::writers::write_named_sound(sound, 407 /*entity.skeleton.shoot*/,
                                    proto::sound_category::kBlocks,
                                    static_cast<std::int32_t>(shot.x), static_cast<std::int32_t>(shot.y),
                                    static_cast<std::int32_t>(shot.z), 1.0f, 1.0f);
    const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(shot.x),
                                                   static_cast<std::int32_t>(shot.z));
    if (cpos) {
        const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
        hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSpawnObject,
                             spawn.data());
        hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kSoundEffect,
                             sound.data());
    }
}

void Server::apply_explosion(double x, double y, double z, float power, bool damages_terrain) {
    const double power_d = static_cast<double>(power);
    const double blast_radius = power_d * 2.0;  // vanilla f3 = size * 2
    const std::int32_t radius = std::clamp(config_.view_distance, 2, 8);
    static thread_local std::mt19937 rng{std::random_device{}()};

    // 破坏方块：vanilla Explosion.a() 的射线追踪（同 Cuberite Explodinator::DamageBlocks）。
    // 16³ 立方体表面 1352 条射线，强度 = power*(0.7+rand*0.6)，步长 0.3，
    // 每步衰减 (抗性+0.3)*0.3（blocks.hpp::explosion_absorption），强度耗尽即停。
    // 同时收集被毁方块相对爆心的 byte 偏移——1.12.2 的 Explosion 包记录就是它们。
    std::vector<std::array<std::int8_t, 3>> records;
    if (world_ != nullptr && power >= 0.1f && damages_terrain) {
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::uniform_int_distribution<int> drop_chance(1, 100);
        std::unordered_set<std::int64_t> destroyed;
        for (int k = 0; k < 16; ++k) {
            for (int i = 0; i < 16; ++i) {
                for (int j = 0; j < 16; ++j) {
                    if (k != 0 && k != 15 && i != 0 && i != 15 && j != 0 && j != 15) {
                        continue;
                    }
                    double d0 = k / 15.0 * 2.0 - 1.0;
                    double d1 = i / 15.0 * 2.0 - 1.0;
                    double d2 = j / 15.0 * 2.0 - 1.0;
                    const double norm = std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
                    d0 /= norm;
                    d1 /= norm;
                    d2 /= norm;
                    float intensity = power * (0.7f + unit(rng) * 0.6f);
                    double cx = x;
                    double cy = y;
                    double cz = z;
                    while (intensity > 0.0f) {
                        const auto bx = static_cast<std::int32_t>(std::floor(cx));
                        const auto by = static_cast<std::int32_t>(std::floor(cy));
                        const auto bz = static_cast<std::int32_t>(std::floor(cz));
                        const auto state = world_->block_at(bx, by, bz);
                        if (state != world::kStateAir) {
                            intensity -= (world::explosion_absorption(state) + 0.3f) * 0.3f;
                            if (intensity > 0.0f && by >= 0 && by < 256) {
                                destroyed.insert(world::pack_block_pos(bx, by, bz));
                            }
                        }
                        intensity -= 0.22500001f;
                        cx += d0 * 0.3;
                        cy += d1 * 0.3;
                        cz += d2 * 0.3;
                    }
                }
            }
        }
        // 掉落率 = 1/power（Explosion.a(boolean) 的 yield）
        for (const auto key : destroyed) {
            const auto pos = world::unpack_block_pos(key);
            const auto state = world_->block_at(pos.x, pos.y, pos.z);
            if (state == world::kStateAir) {
                continue;
            }
            world_->set_block(pos.x, pos.y, pos.z, world::kStateAir);
            if (drop_chance(rng) <= static_cast<int>(100.0f / power)) {
                for (const auto& drop : world::block_drops(state, item::ToolInfo{})) {
                    const auto [sx, sy, sz] = net::in_block_spawn_pos(pos.x, pos.y, pos.z);
                    spawn_drop_world(sx, sy, sz,
                                     item::ItemStack{drop.item_id, drop.count, drop.damage});
                }
            }
            ByteWriter change;
            change.position(pos.x, pos.y, pos.z);
            change.varint(0);
            const auto cpos = world::ChunkPos::from_world(pos.x, pos.z);
            if (cpos) {
                hub_->broadcast_near(cpos->x, cpos->z, radius, 0, proto::play_cb::kBlockChange,
                                     change.data());
            }
            // 原版 SPacketExplosion.writePacketData 用 (int)posX 向零截断；
            // 客户端解码同样用 (int)posX。用 floor 会在爆心坐标为负非整数时整体偏移 1 格。
            const auto base_x = static_cast<std::int32_t>(x);
            const auto base_y = static_cast<std::int32_t>(y);
            const auto base_z = static_cast<std::int32_t>(z);
            records.push_back({static_cast<std::int8_t>(pos.x - base_x),
                               static_cast<std::int8_t>(pos.y - base_y),
                               static_cast<std::int8_t>(pos.z - base_z)});
        }
    }

    // 爆炸音效 + Explosion 包。1.12.2 布局（PacketPlayOutExplosion.b）：位置 f32×3
    // （字段虽声明 double 但按 float 写出！）、半径 f32、记录数 i32、每条记录 byte×3、
    // 玩家动量 f32×3。位置写成 f64 会把半径/记录数读串位——记录数是垃圾值时客户端
    // 按其分配内存直接 OOM。
    ByteWriter sound;
    net::writers::write_named_sound(sound, 231 /*entity.generic.explode*/,
                                    proto::sound_category::kBlocks, static_cast<std::int32_t>(x),
                                    static_cast<std::int32_t>(y), static_cast<std::int32_t>(z),
                                    4.0f, 0.7f);  // vanilla：volume 4.0，pitch (1±0.2)*0.7
    ByteWriter explosion;
    net::writers::write_explosion(explosion, x, y, z, power, records);

    const auto center = world::ChunkPos::from_world(static_cast<std::int32_t>(x),
                                                     static_cast<std::int32_t>(z));
    if (center) {
        hub_->broadcast_near(center->x, center->z, radius, 0, proto::play_cb::kSoundEffect,
                             sound.data());
        hub_->broadcast_near(center->x, center->z, radius, 0, proto::play_cb::kExplosion,
                             explosion.data());
    }

    // 实体伤害：impact = (1 - dist/(power*2)) * 曝光率（包围盒采样点对爆心的无遮挡比例），
    // damage = (impact² + impact)/2 * 7 * power*2 + 1（Explosion.a()）；击退 = 方向 × impact。
    auto blocked = [&](double ex, double ey, double ez, double w, double h) {
        unsigned unobstructed = 0;
        unsigned total = 0;
        for (double px = ex - w / 2; px < ex + w / 2; px += 0.5) {
            for (double py = ey; py < ey + h; py += 0.5) {
                for (double pz = ez - w / 2; pz < ez + w / 2; pz += 0.5) {
                    const double dx = px - x;
                    const double dy = py - y;
                    const double dz = pz - z;
                    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const int steps = std::max(1, static_cast<int>(std::ceil(dist / 0.5)));
                    bool clear = true;
                    for (int s = 1; s < steps && clear; ++s) {
                        const double t = static_cast<double>(s) / steps;
                        const auto sx = static_cast<std::int32_t>(std::floor(x + dx * t));
                        const auto sy = static_cast<std::int32_t>(std::floor(y + dy * t));
                        const auto sz = static_cast<std::int32_t>(std::floor(z + dz * t));
                        clear = world_->block_at(sx, sy, sz) == world::kStateAir;
                    }
                    if (clear) {
                        ++unobstructed;
                    }
                    ++total;
                }
            }
        }
        return total == 0 ? 0.0f : static_cast<float>(unobstructed) / static_cast<float>(total);
    };
    if (world_ != nullptr) {
        for (const auto& player : hub_->others(net::kNoExclude)) {
            const double dist = std::sqrt((player.x - x) * (player.x - x) + (player.y - y) * (player.y - y) + (player.z - z) * (player.z - z));
            if (dist > blast_radius) {
                continue;
            }
            const float impact = static_cast<float>(1.0 - dist / blast_radius) *
                                 blocked(player.x, player.y, player.z, 0.6, 1.8);
            if (impact <= 0.0f) {
                continue;
            }
            const double impact_d = static_cast<double>(impact);
            const double dmg = std::floor((impact_d * impact_d + impact_d) / 2.0 * 7.0 *
                                          blast_radius + 1.0);
            hub_->send_damage(player.entity_id, static_cast<float>(dmg), x, z);
        }
        for (const auto& mob : mobs_->snapshot()) {
            const double dist = std::sqrt((mob.pos.x - x) * (mob.pos.x - x) + (mob.pos.y - y) * (mob.pos.y - y) + (mob.pos.z - z) * (mob.pos.z - z));
            if (dist > blast_radius) {
                continue;
            }
            const auto species = world::mob_type(mob.type);
            if (!species) {
                continue;
            }
            const float impact = static_cast<float>(1.0 - dist / blast_radius) *
                                 blocked(mob.pos.x, mob.pos.y, mob.pos.z,
                                         static_cast<double>(species->width),
                                         static_cast<double>(species->height));
            if (impact <= 0.0f) {
                continue;
            }
            const double impact_d = static_cast<double>(impact);
            const double dmg = std::floor((impact_d * impact_d + impact_d) / 2.0 * 7.0 *
                                          blast_radius + 1.0);
            mobs_->damage(mob.entity_id, static_cast<float>(dmg), x, z, impact);
        }
    }
}

void Server::broadcast_system_message(std::string_view message) {
    // 以聊天框消息广播给所有在线玩家（position=0）
    ByteWriter chat;
    chat.string(proto::chat_text(message));
    chat.u8(0);
    hub_->broadcast_all(proto::play_cb::kChatMessage, chat.data());
}

bool Server::kill_player_by_name(std::string_view name) {
    const std::uint32_t target_id = hub_->player_id_by_name(name);
    if (target_id == 0) {
        return false;
    }
    return hub_->send_kill(target_id);
}

bool Server::modify_experience_level(std::string_view name, std::int32_t delta) {
    const std::uint32_t target_id = hub_->player_id_by_name(name);
    if (target_id == 0) {
        return false;
    }
    return hub_->send_experience_level(target_id, delta);
}

std::uint32_t Server::summon_mob(std::int32_t type, double x, double y, double z, float yaw) {
    if (mobs_ == nullptr || hub_ == nullptr) {
        return 0;
    }
    const auto id = mobs_->spawn(type, x, y, z, yaw);
    if (id == 0) {
        return 0;
    }
    const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(x),
                                                  static_cast<std::int32_t>(z));
    if (!cpos) {
        return id;
    }
    ByteWriter writer;
    net::writers::encode_spawn_mob(writer, id, type, x, y, z, yaw);
    hub_->broadcast_near(cpos->x, cpos->z, std::clamp(config_.view_distance, 2, 8), 0,
                         proto::play_cb::kSpawnMob, writer.data());
    // 骷髅持弓（与自然刷怪一致）
    if (type == 51) {
        ByteWriter equip;
        net::writers::encode_skeleton_bow(equip, id);
        hub_->broadcast_near(cpos->x, cpos->z, std::clamp(config_.view_distance, 2, 8), 0,
                             proto::play_cb::kEntityEquipment, equip.data());
    }
    return id;
}

bool Server::apply_potion_effect(std::string_view name, std::int32_t effect_id,
                                 std::int32_t duration, std::int32_t amplifier, bool ambient,
                                 bool particles) {
    const std::uint32_t target_id = hub_->player_id_by_name(name);
    if (target_id == 0) {
        return false;
    }
    return hub_->send_potion_effect(target_id, effect_id, duration, amplifier, ambient, particles,
                                    false);
}

bool Server::clear_potion_effects(std::string_view name) {
    const std::uint32_t target_id = hub_->player_id_by_name(name);
    if (target_id == 0) {
        return false;
    }
    return hub_->send_potion_effect(target_id, 0, 0, 0, false, true, true);
}

std::vector<std::string> Server::kill_all_players() {
    std::vector<std::string> killed;
    const auto names = hub_->all_player_names();
    for (const auto& name : names) {
        const auto id = hub_->player_id_by_name(name);
        if (id != 0) {
            hub_->send_kill(id);
            killed.push_back(name);
        }
    }
    return killed;
}

std::string Server::kill_nearest_player(double x, double y, double z) {
    const auto players = hub_->others(net::kNoExclude);
    double best_sq = 1e18;
    std::uint32_t best_id = 0;
    std::string best_name;
    for (const auto& p : players) {
        const double dx = p.x - x;
        const double dy = p.y - y;
        const double dz = p.z - z;
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_sq) {
            best_sq = d2;
            best_id = p.entity_id;
            best_name = p.name;
        }
    }
    if (best_id != 0) {
        hub_->send_kill(best_id);
        return best_name;
    }
    return {};
}

std::string Server::kill_random_player() {
    const auto names = hub_->all_player_names();
    if (names.empty()) return {};
    thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<std::size_t> dist(0, names.size() - 1);
    const auto& name = names[dist(rng)];
    const auto id = hub_->player_id_by_name(name);
    if (id != 0) {
        hub_->send_kill(id);
        return name;
    }
    return {};
}

void Server::kill_mob(std::uint32_t entity_id) {
    if (mobs_ != nullptr) {
        mobs_->remove(entity_id);
    }
    ByteWriter destroy;
    const std::uint32_t ids[] = {entity_id};
    net::writers::write_destroy_entities(destroy, ids);
    hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
}

std::vector<std::string> Server::kill_all_entities() {
    std::vector<std::string> killed;
    // 1. 所有玩家
    const auto player_kills = kill_all_players();
    killed.insert(killed.end(), player_kills.begin(), player_kills.end());
    // 2. 所有生物
    if (mobs_ != nullptr) {
        const auto mobs = mobs_->snapshot();
        if (!mobs.empty()) {
            ByteWriter destroy;
            std::vector<std::uint32_t> ids;
            ids.reserve(mobs.size());
            for (const auto& m : mobs) {
                ids.push_back(m.entity_id);
                const auto species = world::mob_type(m.type);
                if (species) {
                    killed.push_back(std::string{species->name});
                } else {
                    killed.push_back(std::format("entity#{}", m.entity_id));
                }
            }
            net::writers::write_destroy_entities(destroy, ids);
            hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
            for (const auto& m : mobs) {
                mobs_->remove(m.entity_id);
            }
        }
    }
    // 3. 所有掉落物
    if (item_drops_ != nullptr) {
        const auto drops = item_drops_->snapshot();
        if (!drops.empty()) {
            ByteWriter destroy;
            std::vector<std::uint32_t> ids;
            ids.reserve(drops.size());
            for (const auto& d : drops) {
                ids.push_back(d.entity_id);
                killed.push_back(std::format("item#{}", d.entity_id));
            }
            net::writers::write_destroy_entities(destroy, ids);
            hub_->broadcast_all(proto::play_cb::kDestroyEntities, destroy.data());
            for (const auto& d : drops) {
                item_drops_->reduce(d.entity_id, item::ItemStack::air());
            }
        }
    }
    return killed;
}

std::vector<net::Mob> Server::all_mobs() const {
    if (mobs_ != nullptr) {
        return mobs_->snapshot();
    }
    return {};
}

bool Server::set_player_gamemode(std::string_view name, std::string_view mode) {
    const auto parsed = proto::game_mode::parse(mode);
    if (!parsed.has_value()) {
        return false;
    }
    const std::uint32_t target_id = hub_->player_id_by_name(name);
    if (target_id == 0) {
        return false;
    }
    const std::uint8_t gm = *parsed;
    // 1.12.2 用 PlayerInfo(0x2E) action=2 (CHANGE_GAME_MODE 序数) 更新游戏模式；
    // 同时把切换指令投递给目标连接，使其行为判定与 PlayerAbilities 一并更新
    ByteWriter info;
    info.varint(proto::play_cb::kPlayerInfoUpdateGameType);
    info.varint(1);
    const auto uuid_opt = hub_->player_uuid_by_name(name);
    if (!uuid_opt) return false;
    info.bytes(ByteSpan{reinterpret_cast<const std::byte*>(uuid_opt->data()), uuid_opt->size()});
    info.varint(static_cast<std::int32_t>(gm));
    hub_->broadcast_all(proto::play_cb::kPlayerInfo, info.data());
    return hub_->send_gamemode(target_id, gm);
}

bool Server::op_player(std::string_view name) {
    const auto uuid_opt = hub_->player_uuid_by_name(name);
    if (!uuid_opt) {
        return false;
    }
    const std::string uuid_str = Uuid::from_bytes(*uuid_opt).dashed();
    return op_manager_->op_player(uuid_str, name);
}

bool Server::deop_player(std::string_view name) {
    const auto uuid_opt = hub_->player_uuid_by_name(name);
    if (!uuid_opt) {
        return false;
    }
    const std::string uuid_str = Uuid::from_bytes(*uuid_opt).dashed();
    return op_manager_->deop_player(uuid_str);
}

std::vector<std::string> Server::player_names() const {
    return hub_->all_player_names();
}

void Server::set_time_of_day(std::int64_t time) {
    time_of_day_ = time;
    if (hub_ != nullptr) {
        ByteWriter time_pkt;
        time_pkt.i64(world_age_);
        time_pkt.i64(time_of_day_);
        hub_->broadcast_all(proto::play_cb::kTimeUpdate, time_pkt.data());
    }
}

void Server::add_time(std::int64_t delta) {
    set_time_of_day(time_of_day_ + delta);
}

bool Server::teleport_player(std::string_view name, double x, double y, double z, float yaw, float pitch) {
    if (hub_ == nullptr) return false;
    const auto target_id = hub_->player_id_by_name(name);
    if (target_id == 0) return false;
    return hub_->send_teleport(target_id, x, y, z, yaw, pitch);
}

bool Server::give_player_item(std::string_view name, std::int16_t item_id, std::uint8_t count, std::int16_t damage) {
    if (hub_ == nullptr) return false;
    const auto target_id = hub_->player_id_by_name(name);
    if (target_id == 0) return false;
    return hub_->send_give(target_id, item_id, count, damage);
}

bool Server::clear_player_inventory(std::string_view name) {
    if (hub_ == nullptr) return false;
    const auto target_id = hub_->player_id_by_name(name);
    if (target_id == 0) return false;
    return hub_->send_clear(target_id);
}

}
