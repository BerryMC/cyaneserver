#include "cyane/net/connection.hpp"

#include <atomic>
#include <fstream>
#include <iterator>

#include "cyane/core/log.hpp"

namespace cyane::net {

// 登录时恢复玩家数据：位置、朝向、游戏模式、血量与 46 格背包
void Connection::load_player_data() {
    if (uuid_.is_null()) return;

    if (context_.player_data_store != nullptr) {
        // player_pos_ 已由 spawn_point()（含地表探测）预置，作为新玩家默认位置传入
        const auto data = context_.player_data_store->load_or_default(
            uuid_.dashed(), username_, context_.game_mode, player_pos_.x, player_pos_.y, player_pos_.z);
        player_pos_.x = data.x;
        player_pos_.y = data.y;
        player_pos_.z = data.z;
        player_pos_.yaw = data.yaw;
        player_pos_.pitch = data.pitch;
        health_ = data.health;
        dead_ = false;
        if (data.game_mode != context_.game_mode) {
            context_.game_mode = data.game_mode;
            if (context_.hub != nullptr) {
                context_.hub->update_game_mode(player_id_, data.game_mode);
            }
        }
        for (std::size_t index = 0; index < inventory_.slots().size(); ++index) {
            inventory_.slots()[index] = data.inventory[index];
        }
        log::debug("{}: restored player data from {}", username_, uuid_.dashed());
    }

    if (context_.advancement_manager == nullptr || context_.advancement_data_dir.empty()) return;
    const auto path = context_.advancement_data_dir / (uuid_.dashed() + ".json");
    std::ifstream input{path, std::ios::binary};
    if (!input) return;
    const std::string contents{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    std::string error;
    std::vector<std::string> ignored;
    if (!advancement_progress_.load_json(contents, *context_.advancement_manager, &error, &ignored)) {
        log::warn("{}: cannot load advancement progress from {}: {}", username_, path.string(), error);
        return;
    }
    for (const auto& id : ignored) {
        log::warn("{}: ignored removed advancement {} in {}", username_, id, path.string());
    }
    log::debug("{}: restored advancement progress from {}", username_, path.string());
}

// 断开时把玩家数据落盘
void Connection::save_player_data() {
    if (state_ != proto::State::play || uuid_.is_null()) return;

    if (context_.player_data_store != nullptr) {
        game::PlayerData data;
        data.username = username_;
        data.uuid_with_dashes = uuid_.dashed();
        data.x = player_pos_.x;
        data.y = player_pos_.y;
        data.z = player_pos_.z;
        data.yaw = player_pos_.yaw;
        data.pitch = player_pos_.pitch;
        data.game_mode = context_.game_mode;
        data.health = health_;
        data.selected_slot = selected_slot_;
        data.inventory = inventory_.slots();
        if (const auto saved = context_.player_data_store->save(data); !saved) {
            log::warn("{}: cannot save player data: {}", username_, saved.error().message);
        }
    }

    if (context_.advancement_manager == nullptr || context_.advancement_data_dir.empty()) return;
    static std::atomic<std::uint64_t> temporary_id{0};
    const auto path = context_.advancement_data_dir / (uuid_.dashed() + ".json");
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        log::warn("{}: cannot create advancement directory {}: {}", username_,
                  path.parent_path().string(), error.message());
        return;
    }
    auto temporary = path;
    temporary += "." + std::to_string(temporary_id.fetch_add(1, std::memory_order_relaxed)) + ".tmp";
    {
        std::ofstream output{temporary, std::ios::binary | std::ios::trunc};
        if (!output) {
            log::warn("{}: cannot open temporary advancement file {}", username_, temporary.string());
            return;
        }
        const auto serialized = advancement_progress_.to_json();
        output.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        output.flush();
        if (!output) {
            log::warn("{}: cannot write advancement progress to {}", username_, temporary.string());
            output.close();
            std::filesystem::remove(temporary, error);
            return;
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        log::warn("{}: cannot atomically save advancement progress to {}: {}", username_,
                  path.string(), error.message());
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
    }
}

void Connection::trigger_advancements(
    std::string_view trigger, const game::advancement::detail::EventContext& event) {
    if (context_.advancement_manager == nullptr || state_ != proto::State::play) return;
    for (const auto& [id, definition] : context_.advancement_manager->all()) {
        (void)id;
        for (const auto& [name, criterion] : definition.criteria) {
            if (criterion.trigger == trigger &&
                game::advancement::detail::trigger_matches(criterion, event)) {
                (void)advancement_progress_.grant_criterion(definition, name);
            }
        }
    }
}

}
