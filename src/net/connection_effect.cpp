#include "cyane/net/connection.hpp"

#include <algorithm>

#include "cyane/net/packet_writers.hpp"
#include "cyane/proto/packet_ids.hpp"

namespace cyane::net {

void Connection::apply_potion_effect(const item::potion::PotionEffect& effect) {
    // EntityLivingBase.addPotionEffect：同 id 时保留等级更高/时长更长的那个
    for (auto& active : active_effects_) {
        if (active.id != effect.id) {
            continue;
        }
        const bool better =
            effect.amplifier > active.amplifier ||
            (effect.amplifier == active.amplifier && effect.duration > active.duration);
        if (!better) {
            return;
        }
        active = effect;
        ByteWriter packet;
        writers::write_entity_effect(packet, static_cast<std::int32_t>(player_id_), static_cast<std::uint8_t>(active.id),
                                     static_cast<std::uint8_t>(active.amplifier),
                                     active.duration, active.ambient, active.show_particles);
        send_packet(proto::play_cb::kEntityEffect, packet.data());
        return;
    }
    active_effects_.push_back(effect);
    ByteWriter packet;
    writers::write_entity_effect(packet, static_cast<std::int32_t>(player_id_), static_cast<std::uint8_t>(effect.id),
                                 static_cast<std::uint8_t>(effect.amplifier), effect.duration,
                                 effect.ambient, effect.show_particles);
    send_packet(proto::play_cb::kEntityEffect, packet.data());
}

void Connection::remove_potion_effect(std::int32_t effect_id) {
    const auto before = active_effects_.size();
    std::erase_if(active_effects_,
                  [effect_id](const item::potion::PotionEffect& effect) { return effect.id == effect_id; });
    if (active_effects_.size() == before) {
        return;
    }
    ByteWriter packet;
    writers::write_remove_entity_effect(packet, static_cast<std::int32_t>(player_id_),
                                        static_cast<std::uint8_t>(effect_id));
    send_packet(proto::play_cb::kRemoveEntityEffect, packet.data());
}

void Connection::clear_potion_effects() {
    // 逐个下发移除包（客户端按 id 删条目，没有"清空"包）
    const auto effects = active_effects_;
    for (const auto& effect : effects) {
        remove_potion_effect(effect.id);
    }
    active_effects_.clear();
}

bool Connection::is_potion_active(std::int32_t effect_id) const {
    return std::any_of(active_effects_.begin(), active_effects_.end(),
                       [effect_id](const item::potion::PotionEffect& effect) {
                           return effect.id == effect_id;
                       });
}

}  // namespace cyane::net
