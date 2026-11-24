#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

#include "cyane/item/furnace_table.hpp"
#include "cyane/item/item_stack.hpp"

namespace cyane::item {

// TileEntityFurnace.getItemBurnTime：分支顺序即优先级，逐项对齐。
[[nodiscard]] inline std::int32_t burn_time(const ItemStack& stack) noexcept {
    if (stack.empty()) {
        return 0;
    }
    const auto id = stack.id;

    // 1. 显式列出的燃料（WOODEN_SLAB / WOOL / CARPET / LADDER / WOODEN_BUTTON /
    //    COAL_BLOCK / STICK / SIGN / COAL / LAVA_BUCKET / SAPLING / BOWL / BLAZE_ROD）
    for (const auto& entry : kFuels) {
        if (entry.item_id == id) {
            return entry.burn_ticks;
        }
    }

    // 2. catch-all：材质为 WOOD 的方块物品 → 300
    if (std::ranges::find(kWoodMaterialBlocks, id) != kWoodMaterialBlocks.end()) {
        return 300;
    }

    // 3. 木质工具/剑/锄 → 200
    if (std::ranges::find(kWoodenToolItems, id) != kWoodenToolItems.end()) {
        return 200;
    }

    // 4. 弓与钓鱼竿 → 300
    if (std::ranges::find(kBowAndRodItems, id) != kBowAndRodItems.end()) {
        return 300;
    }

    // 5. 木门（铁门除外）→ 200
    if (std::ranges::find(kWoodenDoorItems, id) != kWoodenDoorItems.end()) {
        return 200;
    }

    // 6. 船 → 400
    if (std::ranges::find(kBoatItems, id) != kBoatItems.end()) {
        return 400;
    }

    return 0;
}

}  // namespace cyane::item
