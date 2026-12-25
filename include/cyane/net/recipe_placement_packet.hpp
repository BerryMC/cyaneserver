#pragma once

#include <cstdint>

#include "cyane/core/bytes.hpp"

namespace cyane::net::recipe_placement {

// PlaceGhostRecipe (play_cb 0x2B)：byte windowId | varint recipeId
// 对应 SPacketPlaceGhostRecipe.writePacketData（recipeId 为 CraftingManager 注册表 ID，
// 与 CPacketPlaceRecipe / 配方书网络 ID 相同）。
inline void write_ghost_recipe_payload(ByteWriter& out, std::uint8_t window_id,
                                       std::int32_t recipe_network_id) {
    out.u8(window_id);
    out.varint(recipe_network_id);
}

}
