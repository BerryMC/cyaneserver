#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <filesystem>
#include <string>
#include <string_view>

#include "cyane/core/config.hpp"
#include "cyane/item/item_stack.hpp"

namespace cyane::item {

// CraftingManager.init 最先注册的 11 个动态特殊配方（网络 ID 0..10）
inline constexpr std::array<std::string_view, 11> kDynamicRecipeIds{
    "minecraft:armordye",          "minecraft:bookcloning",     "minecraft:mapcloning",
    "minecraft:mapextending",      "minecraft:fireworks",       "minecraft:repairitem",
    "minecraft:tippedarrow",       "minecraft:bannerduplicate", "minecraft:banneraddpattern",
    "minecraft:shielddecoration",  "minecraft:shulkerboxcoloring",
};

[[nodiscard]] inline bool is_dynamic_recipe_id(std::string_view id) noexcept {
    for (const auto dynamic : kDynamicRecipeIds) {
        if (dynamic == id) {
            return true;
        }
    }
    return false;
}

// 原料的一个可选物品。对应 vanilla ItemStack 的 metadata 语义：
// 未指定 data 时为 32767（通配），见 Ingredient.apply。
struct IngredientAlt {
    std::int16_t id{-1};
    std::int16_t data{32767};
};

// 配方槽位：指向 Recipe::alternatives 的一段（对应 vanilla Ingredient 的候选表）。
// count == 0 表示空位——该格必须为空（Ingredient.EMPTY）。
struct Ingredient {
    std::uint32_t offset{0};
    std::uint16_t count{0};

    [[nodiscard]] constexpr bool empty_slot() const noexcept { return count == 0; }
};

// 合成配方（1.12.2）。
// shaped：rows*cols 图案，在网格内平移对齐（含水平镜像），图案外格子必须为空。
// shapeless：成分多重集匹配，忽略位置。
struct Recipe {
    std::string id;  // 资源位置，如 minecraft:stone_pickaxe；用于 recipe_unlocked / 配方书
    // vanilla 客户端 IRecipe 注册表 ID（前 11 个为动态特殊配方，JSON 按字典序从 11 起）
    std::int32_t network_id{-1};
    std::size_t rows{0};  // shaped 为 1..3；shapeless 为 0
    std::size_t cols{0};
    std::array<Ingredient, 9> grid{};  // shaped: 图案；shapeless: 成分列表
    std::vector<IngredientAlt> alternatives;  // 各槽位的候选物品，被 grid 索引
    std::size_t ingredient_count{0};
    std::int16_t result_id{-1};
    std::uint8_t result_count{1};
    std::int16_t result_data{0};

    [[nodiscard]] bool shaped() const noexcept { return rows > 0; }

    // vanilla Ingredient.apply：槽位为空则要求堆叠为空；
    // 否则任一候选的 (id, metadata) 匹配成功即可（32767 为通配）
    [[nodiscard]] bool slot_matches(const Ingredient& slot, const ItemStack& stack) const noexcept {
        if (slot.empty_slot()) {
            return stack.empty();
        }
        if (stack.empty()) {
            return false;
        }
        for (std::uint16_t i = 0; i < slot.count; ++i) {
            const auto& alt = alternatives[slot.offset + i];
            if (alt.id == stack.id && (alt.data == 32767 || alt.data == stack.damage)) {
                return true;
            }
        }
        return false;
    }
};

// 配方注册表：从 Config 的 [[recipe]]/[[smelting]]/[[fuel]] 表格数组加载。
class CraftingRegistry {
public:
    CraftingRegistry() = default;

    // 从原版 assets/minecraft/recipes 目录加载全部 JSON 配方。
    // 与 vanilla CraftingManager 一致：按文件名字典序注册，先匹配到的生效。
    [[nodiscard]] cyane::Result<void> load_json_directory(const std::filesystem::path& dir);

    // 向内联字符串/内存解析单条配方（测试用）
    [[nodiscard]] cyane::Result<void> load_json(std::string_view text);


    [[nodiscard]] bool empty() const noexcept { return recipes_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return recipes_.size(); }
    [[nodiscard]] const std::vector<Recipe>& recipes() const noexcept { return recipes_; }
    [[nodiscard]] const Recipe* find_by_id(std::string_view recipe_id) const noexcept {
        for (const auto& recipe : recipes_) {
            if (recipe.id == recipe_id) {
                return &recipe;
            }
        }
        return nullptr;
    }

    // 3x3 网格匹配（rows/cols 为网格实际尺寸，2x2 合成格传 2,2）
    [[nodiscard]] std::optional<Recipe> find(const std::array<ItemStack, 9>& grid,
                                             std::size_t rows, std::size_t cols) const;

    // 2x2 玩家合成格（4 格映射到 3x3 左上角）
    [[nodiscard]] std::optional<Recipe> find_2x2(const std::array<ItemStack, 4>& cells) const;

    // recipe_unlocked / SPacketRecipeBook 的网络配方 ID（原版 CraftingManager.REGISTRY）
    [[nodiscard]] std::optional<std::int32_t> network_id_for(std::string_view recipe_id) const;
    [[nodiscard]] std::optional<std::string> recipe_id_for_network(std::int32_t network_id) const;

private:
    std::vector<Recipe> recipes_;
};

}
