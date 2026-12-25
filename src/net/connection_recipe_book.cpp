#include "cyane/net/connection.hpp"

#include <algorithm>
#include <array>

#include "cyane/game/game_rule_effects.hpp"
#include "cyane/net/packet_writers.hpp"

namespace cyane::net {

namespace {

[[nodiscard]] std::vector<std::int32_t> collect_network_ids(
    const item::CraftingRegistry& crafting, const std::set<std::string>& recipe_ids) {
    std::vector<std::int32_t> ids;
    ids.reserve(recipe_ids.size());
    for (const auto& id : recipe_ids) {
        if (const auto network_id = crafting.network_id_for(id); network_id) {
            ids.push_back(*network_id);
        }
    }
    std::ranges::sort(ids);
    return ids;
}

}  // namespace

void Connection::send_recipe_book_init() {
    if (context_.crafting == nullptr || state_ != proto::State::play) {
        return;
    }
    const auto recipes = collect_network_ids(*context_.crafting, unlocked_recipes_);
    std::set<std::string> displayed;
    for (const auto& id : displayed_recipes_) {
        if (unlocked_recipes_.contains(id)) {
            displayed.insert(id);
        }
    }
    const auto displayed_ids = collect_network_ids(*context_.crafting, displayed);
    if (recipes.empty() && displayed_ids.empty()) {
        return;
    }
    ByteWriter out;
    writers::write_recipe_book(out, writers::RecipeBookState::init, recipe_book_gui_open_,
                               recipe_book_filtering_, recipes, displayed_ids);
    send_packet(proto::play_cb::kUnlockRecipes, out.data());
}

std::vector<std::string> Connection::unlock_recipes(
    std::span<const std::string> recipe_ids) {
    std::vector<std::string> newly_unlocked;
    if (context_.crafting == nullptr || state_ != proto::State::play) {
        return newly_unlocked;
    }
    std::vector<std::int32_t> added;
    for (const auto& id : recipe_ids) {
        if (id.empty() || unlocked_recipes_.contains(id)) {
            continue;
        }
        const auto network_id = context_.crafting->network_id_for(id);
        if (!network_id) {
            continue;
        }
        unlocked_recipes_.insert(id);
        displayed_recipes_.insert(id);
        added.push_back(*network_id);
        newly_unlocked.push_back(id);
    }
    if (!added.empty()) {
        std::ranges::sort(added);
        ByteWriter out;
        writers::write_recipe_book(out, writers::RecipeBookState::add, recipe_book_gui_open_,
                                   recipe_book_filtering_, added);
        send_packet(proto::play_cb::kUnlockRecipes, out.data());
    }
    return newly_unlocked;
}

std::vector<std::string> Connection::lock_recipes(
    std::span<const std::string> recipe_ids) {
    std::vector<std::string> locked;
    if (context_.crafting == nullptr || state_ != proto::State::play) {
        return locked;
    }
    std::vector<std::int32_t> removed;
    for (const auto& id : recipe_ids) {
        if (!unlocked_recipes_.erase(id)) {
            continue;
        }
        displayed_recipes_.erase(id);
        locked.push_back(id);
        if (const auto network_id = context_.crafting->network_id_for(id); network_id) {
            removed.push_back(*network_id);
        }
    }
    if (!removed.empty()) {
        std::ranges::sort(removed);
        ByteWriter out;
        writers::write_recipe_book(out, writers::RecipeBookState::remove, recipe_book_gui_open_,
                                   recipe_book_filtering_, removed);
        send_packet(proto::play_cb::kUnlockRecipes, out.data());
    }
    return locked;
}

bool Connection::handle_play_recipe_info(ByteSpan payload) {
    ByteReader reader{payload};
    const auto purpose = reader.varint();
    if (!purpose) {
        return false;
    }
    if (*purpose == 0) {  // SHOWN：客户端已查看新配方动画
        const auto network_id = reader.i32();
        if (!network_id) {
            return false;
        }
        if (context_.crafting != nullptr) {
            if (const auto id = context_.crafting->recipe_id_for_network(*network_id); id) {
                displayed_recipes_.erase(*id);
            }
        }
        return true;
    }
    if (*purpose == 1) {  // SETTINGS：GUI 开关 / 仅可合成过滤
        const auto gui_open = reader.boolean();
        const auto filtering = reader.boolean();
        if (!gui_open || !filtering) {
            return false;
        }
        recipe_book_gui_open_ = *gui_open;
        recipe_book_filtering_ = *filtering;
        return true;
    }
    return true;
}

bool Connection::recipe_allowed(const item::Recipe& recipe) const {
    const bool limited = context_.game_rules != nullptr &&
                         context_.game_rules->get_bool("doLimitedCrafting");
    return game::game_rule_effects::crafting_output_allowed(
        true, false, limited, unlocked_recipes_.contains(recipe.id));
}

}  // namespace cyane::net
