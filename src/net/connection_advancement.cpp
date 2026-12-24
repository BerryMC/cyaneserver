#include "cyane/net/connection.hpp"

#include <string>
#include <vector>

#include "cyane/net/advancement_codec.hpp"

namespace cyane::net {

bool Connection::handle_play_advancement_tab(ByteSpan payload) {
    ByteReader reader{payload};
    const auto action = reader.varint();
    if (!action) {
        return false;
    }
    // CPacketSeenAdvancements.Action：0 = OPENED_TAB，1 = CLOSED_SCREEN（原版忽略关闭）
    if (*action != 0) {
        return true;
    }
    const auto tab = reader.string();
    if (!tab) {
        return false;
    }
    if (context_.advancement_manager == nullptr) {
        return true;
    }
    const auto* definition = context_.advancement_manager->find(*tab);
    if (definition == nullptr || definition->parent.has_value() ||
        !definition->display.has_value()) {
        return true;
    }
    if (selected_advancement_tab_ == definition->id) {
        return true;
    }
    selected_advancement_tab_ = definition->id;
    ByteWriter out;
    out.boolean(true);
    out.string(definition->id);
    send_packet(proto::play_cb::kSelectAdvancementTab, out.data());
    return true;
}

bool Connection::advancement_has_completed_descendant(std::string_view id) const {
    if (context_.advancement_manager == nullptr) {
        return false;
    }
    if (const auto* progress = advancement_progress_.find_progress(id);
        progress != nullptr && progress->is_done()) {
        return true;
    }
    for (const auto& child_id : context_.advancement_manager->children_of(id)) {
        if (advancement_has_completed_descendant(child_id)) {
            return true;
        }
    }
    return false;
}

bool Connection::advancement_should_be_visible(std::string_view id) const {
    if (context_.advancement_manager == nullptr) {
        return false;
    }
    const auto canonical = game::advancement::canonical_resource_location(id);
    if (!canonical) {
        return false;
    }
    std::string current = *canonical;
    for (int depth = 0; depth <= 2; ++depth) {
        const auto* definition = context_.advancement_manager->find(current);
        if (definition == nullptr) {
            return false;
        }
        if (depth == 0 && advancement_has_completed_descendant(current)) {
            return true;
        }
        if (!definition->display) {
            return false;
        }
        if (const auto* progress = advancement_progress_.find_progress(current);
            progress != nullptr && progress->is_done()) {
            return true;
        }
        if (definition->display->hidden) {
            return false;
        }
        if (!definition->parent) {
            return false;
        }
        current = *definition->parent;
    }
    return false;
}

void Connection::ensure_advancement_visibility(std::string_view id) {
    if (context_.advancement_manager == nullptr) {
        return;
    }
    const auto* definition = context_.advancement_manager->find(id);
    if (definition == nullptr) {
        return;
    }
    const bool should_show = advancement_should_be_visible(definition->id);
    const bool was_visible = visible_advancements_.contains(definition->id);
    if (should_show && !was_visible) {
        visible_advancements_.insert(definition->id);
        advancement_visibility_changed_.insert(definition->id);
        if (const auto* progress = advancement_progress_.find_progress(definition->id);
            progress != nullptr && (progress->has_progress() || progress->is_done())) {
            advancement_progress_changed_.insert(definition->id);
        }
    } else if (!should_show && was_visible) {
        visible_advancements_.erase(definition->id);
        advancement_visibility_changed_.insert(definition->id);
    }

    if (should_show != was_visible && definition->parent) {
        ensure_advancement_visibility(*definition->parent);
    }
    for (const auto& child_id :
         context_.advancement_manager->children_of(definition->id)) {
        ensure_advancement_visibility(child_id);
    }
}

void Connection::initialize_advancement_info() {
    if (context_.advancement_manager == nullptr) {
        return;
    }
    visible_advancements_.clear();
    advancement_visibility_changed_.clear();
    advancement_progress_changed_.clear();
    advancement_first_sync_ = true;
    advancement_info_initialized_ = true;
    for (const auto& [id, progress] : advancement_progress_.all_progress()) {
        if (progress.is_done()) {
            ensure_advancement_visibility(id);
        }
    }
    flush_advancement_info();
}

void Connection::flush_advancement_info() {
    if (context_.advancement_manager == nullptr) {
        return;
    }
    std::vector<const game::advancement::AdvancementDefinition*> added;
    std::vector<std::string_view> removed;
    std::vector<advancement_codec::ProgressEntry> updates;
    for (const auto& id : advancement_visibility_changed_) {
        const auto* definition = context_.advancement_manager->find(id);
        if (definition == nullptr) {
            continue;
        }
        if (visible_advancements_.contains(id)) {
            added.push_back(definition);
        } else {
            removed.push_back(id);
        }
    }
    for (const auto& id : advancement_progress_changed_) {
        if (!visible_advancements_.contains(id)) {
            continue;
        }
        const auto* definition = context_.advancement_manager->find(id);
        const auto* progress = advancement_progress_.find_progress(id);
        if (definition != nullptr && progress != nullptr) {
            updates.push_back(advancement_codec::ProgressEntry{definition, progress});
        }
    }
    const bool first_sync = advancement_first_sync_;
    advancement_first_sync_ = false;
    if (!added.empty() || !removed.empty() || !updates.empty()) {
        ByteWriter out;
        advancement_codec::write_info(out, first_sync, added, removed, updates);
        send_packet(proto::play_cb::kAdvancements, out.data());
    }
    advancement_visibility_changed_.clear();
    advancement_progress_changed_.clear();
}

}  // namespace cyane::net
