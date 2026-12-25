#include "cyane/net/connection.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include <format>
#include <functional>
#include <string>
#include <vector>

#include "cyane/core/log.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/proto/json.hpp"

namespace cyane::net {
namespace {

// ItemStack.getDisplayName 的英文近似：注册名下划线转空格并首字母大写
[[nodiscard]] std::string item_display_name(std::int16_t item_id) {
    std::string name{item::item_name_by_id(item_id)};
    if (name.empty()) {
        return std::format("item#{}", item_id);
    }
    bool upper = true;
    for (auto& ch : name) {
        if (ch == '_') {
            ch = ' ';
            upper = true;
        } else if (upper) {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            upper = false;
        }
    }
    return name;
}

}  // namespace

void Connection::send_command_feedback(const RemoteCommand& command, std::string_view message,
                                       bool error) {
    if (command.feedback_player != 0 && context_.hub != nullptr) {
        const std::string text = error ? "§c" + std::string{message} : std::string{message};
        ByteWriter chat;
        chat.string(proto::chat_text(text));
        chat.u8(0);
        context_.hub->send_to(command.feedback_player, proto::play_cb::kChatMessage, chat.data());
        return;
    }
    log::info("{}", message);
}

void Connection::execute_remote_command(const RemoteCommand& command) {
    if (state_ != proto::State::play) {
        return;
    }
    const auto feedback = [&](std::string_view message, bool error = false) {
        send_command_feedback(command, message, error);
    };
    const auto flush_advancements = [&] {
        if (!advancement_info_initialized_) {
            initialize_advancement_info();
        } else {
            flush_advancement_info();
        }
    };

    if (command.kind == RemoteCommand::Kind::recipe) {
        const bool give = command.action == "give";
        const bool take = command.action == "take";
        if (!give && !take) {
            return;
        }
        const auto* crafting = context_.crafting;
        if (command.target == "*") {
            if (give) {
                std::vector<std::string> ids;
                if (crafting != nullptr) {
                    for (const auto& recipe : crafting->recipes()) {
                        if (recipe.network_id >= 11) {
                            ids.push_back(recipe.id);
                        }
                    }
                }
                const auto newly = unlock_recipes(ids);
                std::deque<std::string> pending;
                for (const auto& id : newly) {
                    game::advancement::detail::EventContext event;
                    event.recipe = id;
                    grant_advancement_event("minecraft:recipe_unlocked", event, pending);
                }
                resolve_pending_recipe_advancements(pending);
                flush_advancements();
                feedback(std::format("Successfully given all recipes to {}", username_));
            } else {
                const std::vector<std::string> ids{unlocked_recipes_.begin(),
                                                   unlocked_recipes_.end()};
                (void)lock_recipes(ids);
                feedback(std::format("Successfully taken all recipes from {}", username_));
            }
            return;
        }

        const auto* recipe = crafting != nullptr ? crafting->find_by_id(command.target) : nullptr;
        if (recipe == nullptr) {
            if (item::is_dynamic_recipe_id(command.target)) {
                feedback(std::format("{} is an unsupported recipe", command.target), true);
            } else {
                feedback(std::format("{} is an unknown recipe", command.target), true);
            }
            return;
        }
        const std::string display_name = item_display_name(recipe->result_id);
        if (give) {
            if (unlocked_recipes_.contains(recipe->id)) {
                feedback(std::format("Player {} already has a recipe for {}", username_,
                                     display_name),
                         true);
                return;
            }
            const std::array<std::string, 1> one{recipe->id};
            const auto newly = unlock_recipes(one);
            std::deque<std::string> pending;
            for (const auto& id : newly) {
                game::advancement::detail::EventContext event;
                event.recipe = id;
                grant_advancement_event("minecraft:recipe_unlocked", event, pending);
            }
            resolve_pending_recipe_advancements(pending);
            flush_advancements();
            feedback(std::format("Successfully given {} the recipe for {}", username_,
                                 display_name));
        } else {
            if (!unlocked_recipes_.contains(recipe->id)) {
                feedback(std::format("Player {} doesn't have the recipe for {}", username_,
                                     display_name),
                         true);
                return;
            }
            const std::array<std::string, 1> one{recipe->id};
            (void)lock_recipes(one);
            feedback(std::format("Successfully removed the recipe for {} from {}", display_name,
                                 username_));
        }
        return;
    }

    if (context_.advancement_manager == nullptr) {
        return;
    }
    const auto* definition = context_.advancement_manager->find(command.target);
    if (definition == nullptr) {
        feedback(std::format("No advancement was found by the name '{}'", command.target), true);
        return;
    }

    if (command.action == "test") {
        const auto* progress = advancement_progress_.find_progress(definition->id);
        if (!command.criterion.empty()) {
            if (!definition->criteria.contains(command.criterion)) {
                feedback(std::format("The advancement '{}' does not contain the criterion '{}'",
                                     definition->id, command.criterion),
                         true);
                return;
            }
            if (progress == nullptr || !progress->is_obtained(command.criterion)) {
                feedback(std::format(
                             "Player {} has not completed criterion '{}' of advancement '{}'",
                             username_, command.criterion, definition->id),
                         true);
            } else {
                feedback(std::format(
                    "Player {} has completed criterion '{}' of advancement '{}'", username_,
                    command.criterion, definition->id));
            }
            return;
        }
        if (progress == nullptr || !progress->is_done()) {
            feedback(std::format("Player {} has not completed advancement '{}'", username_,
                                 definition->id),
                     true);
        } else {
            feedback(std::format("Player {} has completed advancement '{}'", username_,
                                 definition->id));
        }
        return;
    }

    const bool grant = command.action == "grant";
    const bool revoke = command.action == "revoke";
    if (!grant && !revoke) {
        return;
    }

    if (command.mode == "only" && !command.criterion.empty()) {
        if (!definition->criteria.contains(command.criterion)) {
            feedback(std::format("The advancement '{}' does not contain the criterion '{}'",
                                 definition->id, command.criterion),
                     true);
            return;
        }
        if (grant) {
            std::deque<std::string> pending;
            const bool changed =
                grant_advancement_criterion(*definition, command.criterion, pending);
            resolve_pending_recipe_advancements(pending);
            flush_advancements();
            if (!changed) {
                feedback(std::format(
                             "Couldn't grant the criterion '{}' of advancement '{}' to {} because "
                             "they already have it",
                             command.criterion, definition->id, username_),
                         true);
            } else {
                feedback(std::format("Granted the criterion '{}' of advancement '{}' to {}",
                                     command.criterion, definition->id, username_));
            }
        } else {
            const bool changed = revoke_advancement_criterion(*definition, command.criterion);
            flush_advancements();
            if (!changed) {
                feedback(std::format(
                             "Couldn't revoke the criterion '{}' of advancement '{}' from {} "
                             "because they haven't started it",
                             command.criterion, definition->id, username_),
                         true);
            } else {
                feedback(std::format("Revoked the criterion '{}' of advancement '{}' from {}",
                                     command.criterion, definition->id, username_));
            }
        }
        return;
    }

    std::vector<const game::advancement::AdvancementDefinition*> targets;
    if (command.mode == "everything") {
        targets.reserve(context_.advancement_manager->size());
        for (const auto& [id, candidate] : context_.advancement_manager->all()) {
            (void)id;
            targets.push_back(&candidate);
        }
    } else if (command.mode == "only" || command.mode == "until" || command.mode == "from" ||
               command.mode == "through") {
        const bool include_parents = command.mode == "until" || command.mode == "through";
        const bool include_children = command.mode == "from" || command.mode == "through";
        if (include_parents) {
            std::size_t guard = 0;
            const auto* parent = definition;
            while (parent->parent && guard++ < 1024) {
                parent = context_.advancement_manager->find(*parent->parent);
                if (parent == nullptr) {
                    break;
                }
                targets.push_back(parent);
            }
        }
        targets.push_back(definition);
        if (include_children) {
            std::function<void(const game::advancement::AdvancementDefinition&)> add_children =
                [&](const game::advancement::AdvancementDefinition& node) {
                    for (const auto& child_id :
                         context_.advancement_manager->children_of(node.id)) {
                        const auto* child = context_.advancement_manager->find(child_id);
                        if (child == nullptr) {
                            continue;
                        }
                        targets.push_back(child);
                        add_children(*child);
                    }
                };
            add_children(*definition);
        }
    } else {
        return;
    }

    int changed_count = 0;
    const auto fail = [&] {
        if (command.mode == "everything") {
            if (grant) {
                feedback(std::format(
                             "Couldn't grant any advancements to {} because they already have "
                             "them all",
                             username_),
                         true);
            } else {
                feedback(std::format(
                             "Couldn't revoke any advancements to {} because they haven't started "
                             "any",
                             username_),
                         true);
            }
            return;
        }
        if (command.mode == "only") {
            if (grant) {
                feedback(std::format(
                             "Couldn't grant the advancement '{}' to {} because they already have "
                             "it",
                             definition->id, username_),
                         true);
            } else {
                feedback(std::format(
                             "Couldn't revoke the advancement '{}' from {} because they haven't "
                             "started it",
                             definition->id, username_),
                         true);
            }
            return;
        }
        const std::string extra =
            command.mode == "until"
                ? " or its ancestors"
                : (command.mode == "from" ? " or its descendants"
                                          : ", its ancestors or its descendants");
        if (grant) {
            feedback(std::format(
                         "Couldn't grant the advancement '{}'{} to {} because they already have "
                         "them all",
                         definition->id, extra, username_),
                     true);
        } else {
            feedback(std::format(
                         "Couldn't revoke the advancement '{}'{} from {} because they haven't "
                         "started any",
                         definition->id, extra, username_),
                     true);
        }
    };

    if (grant) {
        std::deque<std::string> pending;
        for (const auto* candidate : targets) {
            const auto* progress = advancement_progress_.find_progress(candidate->id);
            if (progress != nullptr && progress->is_done()) {
                continue;
            }
            bool changed = false;
            for (const auto& [name, criterion] : candidate->criteria) {
                (void)criterion;
                if (progress != nullptr && progress->is_obtained(name)) {
                    continue;
                }
                if (grant_advancement_criterion(*candidate, name, pending)) {
                    changed = true;
                }
            }
            if (changed) {
                ++changed_count;
            }
        }
        resolve_pending_recipe_advancements(pending);
        flush_advancements();
    } else {
        for (const auto* candidate : targets) {
            const auto* progress = advancement_progress_.find_progress(candidate->id);
            if (progress == nullptr || !progress->has_progress()) {
                continue;
            }
            std::vector<std::string> completed;
            for (const auto& [name, timestamp] : progress->criteria()) {
                if (timestamp) {
                    completed.push_back(name);
                }
            }
            bool changed = false;
            for (const auto& name : completed) {
                if (revoke_advancement_criterion(*candidate, name)) {
                    changed = true;
                }
            }
            if (changed) {
                ++changed_count;
            }
        }
        flush_advancements();
    }

    if (changed_count == 0) {
        fail();
        return;
    }
    const std::string verb = grant ? "Granted" : "Revoked";
    if (command.mode == "only") {
        feedback(std::format("{} the entire advancement '{}' {} {}", verb, definition->id,
                             grant ? "to" : "from", username_));
    } else if (command.mode == "everything") {
        feedback(std::format("{} every advancement ({} total {}) {} {}", verb, changed_count,
                             grant ? "granted" : "revoked", grant ? "to" : "from", username_));
    } else {
        const std::string what =
            command.mode == "until"
                ? "and all ancestors"
                : (command.mode == "from"
                       ? "and all descendants"
                       : ", all ancestors and all descendants");
        feedback(std::format("{} '{}' {} ({} total {}) {} {}", verb, definition->id, what,
                             changed_count, grant ? "granted" : "revoked",
                             grant ? "to" : "from", username_));
    }
}

}  // namespace cyane::net
