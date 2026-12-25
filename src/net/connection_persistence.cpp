#include "cyane/net/connection.hpp"

#include <atomic>
#include <deque>
#include <fstream>
#include <iterator>

#include "cyane/core/log.hpp"
#include "cyane/proto/packet_ids.hpp"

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
        recipe_book_gui_open_ = data.recipe_book_gui_open;
        recipe_book_filtering_ = data.recipe_book_filtering;
        unlocked_recipes_.clear();
        displayed_recipes_.clear();
        if (context_.crafting != nullptr) {
            for (const auto& id : data.recipe_book_recipes) {
                if (context_.crafting->network_id_for(id)) {
                    unlocked_recipes_.insert(id);
                }
            }
            for (const auto& id : data.recipe_book_displayed) {
                if (unlocked_recipes_.contains(id)) {
                    displayed_recipes_.insert(id);
                }
            }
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
        data.recipe_book_recipes.assign(unlocked_recipes_.begin(), unlocked_recipes_.end());
        data.recipe_book_displayed.assign(displayed_recipes_.begin(), displayed_recipes_.end());
        data.recipe_book_gui_open = recipe_book_gui_open_;
        data.recipe_book_filtering = recipe_book_filtering_;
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

void Connection::apply_advancement_rewards(
    const game::advancement::AdvancementDefinition& definition,
    std::deque<std::string>& pending_recipes) {
    // AdvancementRewards.apply：原版 1.12.2 资产只使用 experience / recipes
    if (definition.rewards.experience != 0) {
        add_experience(definition.rewards.experience);
    }
    if (!definition.rewards.recipes.empty()) {
        if (context_.crafting != nullptr) {
            for (auto& recipe : unlock_recipes(definition.rewards.recipes)) {
                pending_recipes.push_back(std::move(recipe));
            }
        } else {
            for (const auto& recipe : definition.rewards.recipes) {
                pending_recipes.push_back(recipe);
            }
        }
    }
    const auto announce =
        game::advancement::detail::advancement_announcement_json(definition, username_);
    if (!announce.empty() &&
        (context_.game_rules == nullptr ||
         context_.game_rules->get_bool("announceAdvancements"))) {
        ByteWriter chat;
        chat.string(announce);
        chat.u8(0);  // position：0 = 聊天框
        if (context_.hub != nullptr) {
            context_.hub->broadcast_all(proto::play_cb::kChatMessage, chat.data());
        } else {
            send_packet(proto::play_cb::kChatMessage, chat.data());
        }
    }
}

bool Connection::grant_advancement_criterion(
    const game::advancement::AdvancementDefinition& definition, std::string_view criterion,
    std::deque<std::string>& pending_recipes) {
    const auto* before = advancement_progress_.find_progress(definition.id);
    const bool was_done = before != nullptr && before->is_done();
    if (!advancement_progress_.grant_criterion(definition, criterion)) {
        const auto* progress = advancement_progress_.find_progress(definition.id);
        if (progress != nullptr && progress->is_done()) {
            ensure_advancement_visibility(definition.id);
        }
        return false;
    }
    advancement_progress_changed_.insert(definition.id);
    const auto* after = advancement_progress_.find_progress(definition.id);
    if (after != nullptr && after->is_done()) {
        if (!was_done) {
            apply_advancement_rewards(definition, pending_recipes);
        }
        ensure_advancement_visibility(definition.id);
    }
    return true;
}

bool Connection::revoke_advancement_criterion(
    const game::advancement::AdvancementDefinition& definition, std::string_view criterion) {
    if (!advancement_progress_.revoke_criterion(definition, criterion)) {
        return false;
    }
    advancement_progress_changed_.insert(definition.id);
    const auto* progress = advancement_progress_.find_progress(definition.id);
    if (progress == nullptr || !progress->has_progress()) {
        ensure_advancement_visibility(definition.id);
    }
    return true;
}

void Connection::grant_advancement_event(
    std::string_view trigger, const game::advancement::detail::EventContext& event,
    std::deque<std::string>& pending_recipes) {
    for (const auto& [id, definition] : context_.advancement_manager->all()) {
        (void)id;
        // 原版完成后会注销监听器，已完成的进度不再响应事件（可选 criteria 也如此）
        const auto* before = advancement_progress_.find_progress(definition.id);
        if (before != nullptr && before->is_done()) {
            continue;
        }
        for (const auto& [name, criterion] : definition.criteria) {
            if (criterion.trigger == trigger &&
                game::advancement::detail::trigger_matches(criterion, event)) {
                (void)grant_advancement_criterion(definition, name, pending_recipes);
            }
        }
    }
}

void Connection::resolve_pending_recipe_advancements(
    std::deque<std::string>& pending_recipes) {
    // 配方奖励会继续触发 recipe_unlocked（原版 unlockRecipes → RecipeBookServer）
    std::size_t guard = 0;
    while (!pending_recipes.empty() && guard++ < 4096) {
        std::string recipe = std::move(pending_recipes.front());
        pending_recipes.pop_front();
        game::advancement::detail::EventContext recipe_event;
        recipe_event.recipe = recipe;
        grant_advancement_event("minecraft:recipe_unlocked", recipe_event, pending_recipes);
    }
}

void Connection::trigger_advancements(
    std::string_view trigger, const game::advancement::detail::EventContext& event) {
    if (context_.advancement_manager == nullptr || state_ != proto::State::play) return;

    std::deque<std::string> pending_recipes;
    grant_advancement_event(trigger, event, pending_recipes);
    resolve_pending_recipe_advancements(pending_recipes);
    if (!advancement_info_initialized_) {
        initialize_advancement_info();
    } else {
        flush_advancement_info();
    }
}

}
