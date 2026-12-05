#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "cyane/core/bytes.hpp"
#include "cyane/world/boss_info.hpp"

namespace cyane::net::writers {

// SPacketUpdateBossInfo.Operation 序号
enum class BossBarOperation : std::int32_t {
    add = 0,
    remove = 1,
    update_pct = 2,
    update_name = 3,
    update_style = 4,
    update_properties = 5,
};

// 原版 getFlags：darkenSky=1、playEndBossMusic=2、createFog=2（两者撞位，原版如此）
[[nodiscard]] constexpr std::uint8_t boss_bar_flags(const world::BossInfo& info) noexcept {
    std::uint8_t flags = 0;
    if (info.darken_sky()) {
        flags |= 1;
    }
    if (info.play_end_boss_music()) {
        flags |= 2;
    }
    if (info.create_fog()) {
        flags |= 2;
    }
    return flags;
}

// 原版 EntityDragon 用 TextComponentTranslation("entity.EnderDragon.name")，
// 客户端按语言文件翻译；这里写出等价的 translate 组件 JSON
inline void write_boss_bar_name(ByteWriter& out, std::string_view translate_key) {
    std::string json = "{\"translate\":\"";
    json += translate_key;
    json += "\"}";
    out.string(json);
}

// BossBar (0x0C)：UUID(16) | varint operation | 载荷（按 operation 分支）
//   ADD                : name(text component) | float percent | varint color | varint overlay | byte flags
//   REMOVE             : （无）
//   UPDATE_PCT         : float percent
//   UPDATE_NAME        : name
//   UPDATE_STYLE       : varint color | varint overlay
//   UPDATE_PROPERTIES  : byte flags
inline void write_boss_bar(ByteWriter& out, const std::array<std::uint8_t, 16>& uuid,
                           BossBarOperation operation, const world::BossInfo& info,
                           std::string_view translate_key = "entity.EnderDragon.name") {
    out.bytes(ByteSpan{reinterpret_cast<const std::byte*>(uuid.data()), uuid.size()});
    out.varint(static_cast<std::int32_t>(operation));
    switch (operation) {
        case BossBarOperation::add:
            write_boss_bar_name(out, translate_key);
            out.f32(info.percent());
            out.varint(static_cast<std::int32_t>(info.color()));
            out.varint(static_cast<std::int32_t>(info.overlay()));
            out.u8(boss_bar_flags(info));
            break;
        case BossBarOperation::remove:
            break;
        case BossBarOperation::update_pct:
            out.f32(info.percent());
            break;
        case BossBarOperation::update_name:
            write_boss_bar_name(out, translate_key);
            break;
        case BossBarOperation::update_style:
            out.varint(static_cast<std::int32_t>(info.color()));
            out.varint(static_cast<std::int32_t>(info.overlay()));
            break;
        case BossBarOperation::update_properties:
            out.u8(boss_bar_flags(info));
            break;
    }
}

}  // namespace cyane::net::writers
