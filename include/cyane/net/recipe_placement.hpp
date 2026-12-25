#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "cyane/item/crafting.hpp"
#include "cyane/item/item_stack.hpp"

namespace cyane::net::recipe_placement {

// 1.12.2 InventoryPlayer.mainInventory：0..8 热区栏、9..35 主背包。
// 与窗口槽位的换算由调用方负责（windowId=0 与工作台窗口的玩家槽编号不同）。
inline constexpr std::size_t kInventorySlots = 36;
inline constexpr std::size_t kGridSlots = 9;

struct Input {
    const item::Recipe* recipe{nullptr};
    std::uint8_t grid_size{0};  // 2 = 玩家 2×2 合成格，3 = 工作台 3×3
    std::array<item::ItemStack, kGridSlots> grid{};             // 行优先，前 grid_size² 格有效
    std::array<item::ItemStack, kInventorySlots> inventory{};   // vanilla mainInventory 顺序
    std::uint8_t selected_hotbar{0};  // 当前选中热区栏（storeItemStack 优先合并目标）
    bool creative{false};
    bool make_all{false};
};

// 网格材料会先清空再按配方重摆；每个变化槽位给出最终内容。
struct SlotChange {
    enum class Area : std::uint8_t { grid, inventory };
    Area area{Area::grid};
    std::uint8_t index{0};
    item::ItemStack stack{};
};

enum class Outcome : std::uint8_t {
    unchanged,  // 无需改动（网格已足够，或没有可摆的额外合成）
    placed,     // 已摆入材料，调用方需刷新结果槽
    ghost,      // 材料不足：已清空网格并退回背包，调用方发送 SPacketPlaceGhostRecipe
    blocked,    // 网格材料无法退回背包（非创造模式），未做任何改动
};

struct Plan {
    Outcome outcome{Outcome::unchanged};
    std::vector<SlotChange> changes;
    std::array<item::ItemStack, kGridSlots> grid{};
    std::array<item::ItemStack, kInventorySlots> inventory{};
    // 创造模式清格时背包放不下的余量（原版直接丢弃；调用方改为掉落）
    std::vector<item::ItemStack> overflow;
    std::uint32_t crafts{0};  // 每个非空材料格摆放数量（ServerRecipeBookHelper 的 j1）
};

// IRecipe.canFit：配方能否放进 grid_size × grid_size 的合成格。
[[nodiscard]] bool recipe_fits(const item::Recipe& recipe, std::uint8_t grid_size) noexcept;

// IRecipe.matches 等价判定：shaped 在网格内平移并尝试水平镜像，shapeless 忽略位置。
[[nodiscard]] bool recipe_matches(const item::Recipe& recipe,
                                  std::span<const item::ItemStack> grid,
                                  std::uint8_t grid_size) noexcept;

// ServerRecipeBookHelper.func_194327_a 的纯逻辑实现。
[[nodiscard]] Plan plan(const Input& input);

}
