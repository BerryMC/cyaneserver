#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "cyane/core/bytes.hpp"
#include "cyane/game/advancement.hpp"

namespace cyane::net::advancement_codec {

using game::advancement::AdvancementDefinition;
using game::advancement::AdvancementProgress;
using game::advancement::detail::chat_component_json;

struct ProgressEntry {
    const AdvancementDefinition* definition{nullptr};
    const AdvancementProgress* progress{nullptr};
};

[[nodiscard]] inline std::int64_t timestamp_millis(std::string_view value) noexcept {
    if (!game::advancement::is_vanilla_timestamp(value)) {
        return 0;
    }
    using game::advancement::detail::decimal;
    const int year = decimal(value, 0, 4);
    const int month = decimal(value, 5, 2);
    const int day = decimal(value, 8, 2);
    const int hour = decimal(value, 11, 2);
    const int minute = decimal(value, 14, 2);
    const int second = decimal(value, 17, 2);
    const int offset_hour = decimal(value, 21, 2);
    const int offset_minute = decimal(value, 23, 2);
    const int offset_sign = value[20] == '-' ? -1 : 1;
    const int adjusted_year = year - (month <= 2 ? 1 : 0);
    const int era = (adjusted_year >= 0 ? adjusted_year : adjusted_year - 399) / 400;
    const unsigned year_of_era = static_cast<unsigned>(adjusted_year - era * 400);
    const unsigned day_of_year = static_cast<unsigned>(
        (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    const unsigned day_of_era =
        year_of_era * 365U + year_of_era / 4U - year_of_era / 100U + day_of_year;
    const std::int64_t days =
        static_cast<std::int64_t>(era) * 146097LL + static_cast<std::int64_t>(day_of_era) - 719468LL;
    const std::int64_t seconds =
        days * 86400LL + static_cast<std::int64_t>(hour) * 3600LL +
        static_cast<std::int64_t>(minute) * 60LL + second -
        static_cast<std::int64_t>(offset_sign) *
            (static_cast<std::int64_t>(offset_hour) * 3600LL +
             static_cast<std::int64_t>(offset_minute) * 60LL);
    return seconds * 1000LL;
}

inline void write_icon(ByteWriter& out, const game::advancement::ItemIcon& icon) {
    const auto item_id = game::advancement::detail::item_id(icon.item);
    if (!item_id) {
        out.i16(-1);
        return;
    }
    out.i16(static_cast<std::int16_t>(*item_id));
    out.u8(1);
    out.i16(static_cast<std::int16_t>(icon.data));
    out.u8(0);  // 1.12.2 原版进度图标不使用 NBT
}

inline void write_definition(ByteWriter& out, const AdvancementDefinition& definition) {
    out.boolean(definition.parent.has_value());
    if (definition.parent) {
        out.string(*definition.parent);
    }
    out.boolean(definition.display.has_value());
    if (definition.display) {
        const auto& display = *definition.display;
        out.string(chat_component_json(display.title));
        out.string(chat_component_json(display.description));
        write_icon(out, display.icon);
        out.varint(static_cast<std::int32_t>(display.frame));
        std::int32_t flags = 0;
        if (display.background) flags |= 1;
        if (display.show_toast) flags |= 2;
        if (display.hidden) flags |= 4;
        out.i32(flags);
        if (display.background) {
            out.string(*display.background);
        }
        out.f32(display.x);
        out.f32(display.y);
    }
    out.varint(static_cast<std::int32_t>(definition.criteria.size()));
    for (const auto& [name, criterion] : definition.criteria) {
        (void)criterion;
        out.string(name);
    }
    out.varint(static_cast<std::int32_t>(definition.requirements.size()));
    for (const auto& group : definition.requirements) {
        out.varint(static_cast<std::int32_t>(group.size()));
        for (const auto& name : group) {
            out.string(name);
        }
    }
}

inline void write_progress(ByteWriter& out, const AdvancementProgress& progress) {
    out.varint(static_cast<std::int32_t>(progress.criteria().size()));
    for (const auto& [name, timestamp] : progress.criteria()) {
        out.string(name);
        out.boolean(timestamp.has_value());
        if (timestamp) {
            out.i64(timestamp_millis(*timestamp));
        }
    }
}

// SPacketAdvancementInfo (0x4D)：bool firstSync | adds | removes | progressUpdates
inline void write_info(ByteWriter& out, bool first_sync,
                       std::span<const AdvancementDefinition* const> added,
                       std::span<const std::string_view> removed,
                       std::span<const ProgressEntry> updates) {
    out.boolean(first_sync);
    out.varint(static_cast<std::int32_t>(added.size()));
    for (const auto* definition : added) {
        out.string(definition->id);
        write_definition(out, *definition);
    }
    out.varint(static_cast<std::int32_t>(removed.size()));
    for (const auto id : removed) {
        out.string(id);
    }
    out.varint(static_cast<std::int32_t>(updates.size()));
    for (const auto& update : updates) {
        out.string(update.definition->id);
        write_progress(out, *update.progress);
    }
}

}  // namespace cyane::net::advancement_codec
