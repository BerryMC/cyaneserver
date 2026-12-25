#include "cyane/net/recipe_placement.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "cyane/item/item_tools.hpp"

namespace cyane::net::recipe_placement {
namespace {

using item::ItemStack;
using item::kMaxStack;

constexpr std::size_t kHotbarSlots = 9;

struct StockType {
    std::int16_t id{};
    std::int16_t damage{};
    std::uint32_t count{};
};

// 配方槽位在合成格中的落点；shaped 按图案行优先对齐左上角（同 func_194323_a），
// shapeless 按成分顺序依次填入行优先槽位。
struct Placement {
    std::size_t pattern_index{};
    std::size_t cell{};
    bool empty{};
};

[[nodiscard]] bool same_stack(const ItemStack& lhs, const ItemStack& rhs) noexcept {
    if (lhs.empty() || rhs.empty()) {
        return lhs.empty() && rhs.empty();
    }
    return lhs.count == rhs.count && lhs.stacks_with(rhs);
}

// RecipeItemHelper.accountStack：损坏、附魔、自定义名称的物品不计入可合成数量；
// 另外原版 unpack 出的模板不带 NBT，findSlotMatchingUnusedItem 也不会命中带 NBT 的堆叠，
// 这里一并排除，保证可合成判定与后续实际取料一致。
[[nodiscard]] bool countable(const ItemStack& stack) noexcept {
    if (stack.empty()) {
        return false;
    }
    if (item::max_damage(stack.id) > 0 && stack.damage > 0) {
        return false;
    }
    return stack.extra == nullptr || stack.extra->empty();
}

void add_stock(std::vector<StockType>& types, const ItemStack& stack) {
    if (!countable(stack)) {
        return;
    }
    for (auto& type : types) {
        if (type.id == stack.id && type.damage == stack.damage) {
            type.count += stack.count;
            return;
        }
    }
    types.push_back(StockType{stack.id, stack.damage, stack.count});
}

[[nodiscard]] std::vector<Placement> build_placements(const item::Recipe& recipe,
                                                      std::size_t grid_size) {
    std::vector<Placement> placements;
    if (recipe.shaped()) {
        placements.reserve(recipe.rows * recipe.cols);
        for (std::size_t row = 0; row < recipe.rows; ++row) {
            for (std::size_t col = 0; col < recipe.cols; ++col) {
                const std::size_t pattern = row * recipe.cols + col;
                placements.push_back(Placement{pattern, row * grid_size + col,
                                               recipe.grid[pattern].empty_slot()});
            }
        }
    } else {
        placements.reserve(recipe.ingredient_count);
        for (std::size_t i = 0; i < recipe.ingredient_count; ++i) {
            placements.push_back(Placement{i, i, recipe.grid[i].empty_slot()});
        }
    }
    return placements;
}

[[nodiscard]] bool ingredient_matches(const item::Recipe& recipe, std::size_t pattern_index,
                                      const StockType& type) {
    const ItemStack probe{type.id, 1, type.damage, nullptr};
    return recipe.slot_matches(recipe.grid[pattern_index], probe);
}

// RecipeItemHelper.RecipePicker.tryPick 等价实现：每个非空成分槽位选一个候选物品类型，
// amount 次合成要求该类型提供 amount 件材料；返回每个成分槽位选中的类型下标。
// 同一类型按 floor(库存/amount) 可同时供给多个成分槽位，即二分图 b-匹配。
[[nodiscard]] std::optional<std::vector<std::size_t>> pick_types(
    const item::Recipe& recipe, const std::vector<Placement>& placements,
    const std::vector<StockType>& types, std::uint32_t amount) {
    std::vector<std::size_t> ingredients;
    ingredients.reserve(placements.size());
    for (std::size_t i = 0; i < placements.size(); ++i) {
        if (!placements[i].empty) {
            ingredients.push_back(i);
        }
    }
    const std::size_t count = ingredients.size();
    if (count == 0) {
        return std::vector<std::size_t>{};
    }
    if (amount == 0) {
        return std::vector<std::size_t>{};
    }

    std::vector<std::size_t> unit_types;
    for (std::size_t type_index = 0; type_index < types.size(); ++type_index) {
        const std::size_t capacity = std::min<std::size_t>(
            count, static_cast<std::size_t>(types[type_index].count / amount));
        for (std::size_t unit = 0; unit < capacity; ++unit) {
            unit_types.push_back(type_index);
        }
    }
    if (unit_types.size() < count) {
        return std::nullopt;
    }

    const auto matches = [&](std::size_t ingredient, std::size_t type_index) {
        return ingredient_matches(recipe, placements[ingredients[ingredient]].pattern_index,
                                  types[type_index]);
    };

    std::vector<int> unit_owner(unit_types.size(), -1);
    std::vector<char> seen;
    const auto augment = [&](auto&& self, std::size_t ingredient) -> bool {
        for (std::size_t unit = 0; unit < unit_types.size(); ++unit) {
            if (seen[unit] != 0 || !matches(ingredient, unit_types[unit])) {
                continue;
            }
            seen[unit] = 1;
            if (unit_owner[unit] < 0 ||
                self(self, static_cast<std::size_t>(unit_owner[unit]))) {
                unit_owner[unit] = static_cast<int>(ingredient);
                return true;
            }
        }
        return false;
    };
    for (std::size_t ingredient = 0; ingredient < count; ++ingredient) {
        seen.assign(unit_types.size(), 0);
        if (!augment(augment, ingredient)) {
            return std::nullopt;
        }
    }

    std::vector<std::size_t> chosen(count, 0);
    for (std::size_t unit = 0; unit < unit_types.size(); ++unit) {
        if (unit_owner[unit] >= 0) {
            chosen[static_cast<std::size_t>(unit_owner[unit])] = unit_types[unit];
        }
    }
    return chosen;
}

// RecipeItemHelper.getBiggestCraftableStack 等价实现：二分最大可合成次数。
// 上界取原版 getMinIngredientCount：各成分在所有候选类型中最大库存的最小值。
[[nodiscard]] std::uint32_t biggest_craftable(const item::Recipe& recipe,
                                              const std::vector<Placement>& placements,
                                              const std::vector<StockType>& types) {
    std::uint32_t upper = std::numeric_limits<std::uint32_t>::max();
    bool any = false;
    for (const auto& placement : placements) {
        if (placement.empty) {
            continue;
        }
        any = true;
        std::uint32_t best = 0;
        for (const auto& type : types) {
            if (ingredient_matches(recipe, placement.pattern_index, type)) {
                best = std::max(best, type.count);
            }
        }
        upper = std::min(upper, best);
        if (upper == 0) {
            break;
        }
    }
    if (!any) {
        return 0;
    }

    std::uint32_t low = 0;
    std::uint32_t high = upper;
    while (low < high) {
        const std::uint32_t mid = low + (high - low + 1) / 2;
        if (pick_types(recipe, placements, types, mid).has_value()) {
            low = mid;
        } else {
            high = mid - 1;
        }
    }
    return low;
}

using Inventory = std::array<ItemStack, kInventorySlots>;
using Grid = std::array<ItemStack, kGridSlots>;

// InventoryPlayer.storeItemStack：先当前选中热区栏，再按 hotbar→主背包顺序找可合并堆叠。
[[nodiscard]] int merge_target(const Inventory& inv, std::uint8_t selected_hotbar,
                               const ItemStack& stack) {
    const auto can_merge = [&](std::size_t index) {
        return !inv[index].empty() && inv[index].stacks_with(stack) &&
               inv[index].count < kMaxStack;
    };
    const std::size_t selected = static_cast<std::size_t>(selected_hotbar) % kHotbarSlots;
    if (can_merge(selected)) {
        return static_cast<int>(selected);
    }
    for (std::size_t index = 0; index < kInventorySlots; ++index) {
        if (can_merge(index)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

[[nodiscard]] int first_empty(const Inventory& inv) {
    for (std::size_t index = 0; index < kInventorySlots; ++index) {
        if (inv[index].empty()) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

// ServerRecipeBookHelper.func_194326_a：逐件把网格物品退回背包，放不下的收进 overflow。
void clear_grid(Grid& grid, std::size_t grid_size, Inventory& inv, std::uint8_t selected_hotbar,
                std::vector<ItemStack>& overflow) {
    for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
        while (!grid[cell].empty()) {
            auto& source = grid[cell];
            ItemStack one = source;
            one.count = 1;
            --source.count;
            if (source.count == 0) {
                source = ItemStack::air();
            }
            int target = merge_target(inv, selected_hotbar, one);
            if (target < 0) {
                target = first_empty(inv);
            }
            if (target < 0) {
                overflow.push_back(std::move(one));
                continue;
            }
            const auto index = static_cast<std::size_t>(target);
            if (inv[index].empty()) {
                inv[index] = std::move(one);
            } else {
                ++inv[index].count;
            }
        }
    }
}

// InventoryPlayer.findSlotMatchingUnusedItem：热区栏到主背包顺序找第一格可用材料。
[[nodiscard]] int material_source(const Inventory& inv, const StockType& type) {
    for (std::size_t index = 0; index < kInventorySlots; ++index) {
        const auto& stack = inv[index];
        if (stack.empty() || stack.id != type.id || stack.damage != type.damage) {
            continue;
        }
        if (!countable(stack)) {
            continue;
        }
        return static_cast<int>(index);
    }
    return -1;
}

void place_materials(Grid& grid, Inventory& inv, const std::vector<Placement>& placements,
                     const std::vector<std::size_t>& ingredient_positions,
                     const std::vector<std::size_t>& chosen,
                     const std::vector<StockType>& types, std::uint32_t target) {
    for (std::size_t i = 0; i < ingredient_positions.size(); ++i) {
        const auto& placement = placements[ingredient_positions[i]];
        const auto& type = types[chosen[i]];
        for (std::uint32_t n = 0; n < target; ++n) {
            const int source = material_source(inv, type);
            if (source < 0) {
                return;
            }
            auto& stack = inv[static_cast<std::size_t>(source)];
            if (--stack.count == 0) {
                stack = ItemStack::air();
            }
            auto& dest = grid[placement.cell];
            if (dest.empty()) {
                dest = ItemStack{type.id, 1, type.damage, nullptr};
            } else if (dest.id == type.id && dest.damage == type.damage) {
                ++dest.count;
            } else {
                return;
            }
        }
    }
}

void fill_changes(Plan& out, const Input& input, std::size_t grid_size) {
    out.changes.clear();
    for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
        if (!same_stack(input.grid[cell], out.grid[cell])) {
            out.changes.push_back(
                SlotChange{SlotChange::Area::grid, static_cast<std::uint8_t>(cell), out.grid[cell]});
        }
    }
    for (std::size_t index = 0; index < kInventorySlots; ++index) {
        if (!same_stack(input.inventory[index], out.inventory[index])) {
            out.changes.push_back(SlotChange{SlotChange::Area::inventory,
                                             static_cast<std::uint8_t>(index),
                                             out.inventory[index]});
        }
    }
}

[[nodiscard]] bool slot_matches_recipe(const item::Recipe& recipe,
                                       std::span<const ItemStack> grid,
                                       std::size_t grid_size) noexcept {
    if (recipe.shaped()) {
        for (std::size_t off_row = 0; off_row + recipe.rows <= grid_size; ++off_row) {
            for (std::size_t off_col = 0; off_col + recipe.cols <= grid_size; ++off_col) {
                for (const bool mirrored : {false, true}) {
                    bool ok = true;
                    for (std::size_t row = 0; row < grid_size && ok; ++row) {
                        for (std::size_t col = 0; col < grid_size && ok; ++col) {
                            const auto& stack = grid[row * grid_size + col];
                            const bool inside = row >= off_row && row < off_row + recipe.rows &&
                                                col >= off_col && col < off_col + recipe.cols;
                            if (!inside) {
                                ok = stack.empty();
                                continue;
                            }
                            const std::size_t local_row = row - off_row;
                            std::size_t local_col = col - off_col;
                            if (mirrored) {
                                local_col = recipe.cols - 1 - local_col;
                            }
                            ok = recipe.slot_matches(
                                recipe.grid[local_row * recipe.cols + local_col], stack);
                        }
                    }
                    if (ok) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    std::array<const ItemStack*, kGridSlots> stacks{};
    std::size_t non_empty = 0;
    for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
        if (!grid[cell].empty()) {
            stacks[non_empty++] = &grid[cell];
        }
    }
    if (non_empty != recipe.ingredient_count) {
        return false;
    }
    if (non_empty == 0) {
        return true;
    }

    std::array<int, kGridSlots> owner{};
    owner.fill(-1);
    std::array<bool, kGridSlots> seen{};
    const auto match_item = [&](auto&& self, std::size_t item_index) -> bool {
        for (std::size_t ingredient = 0; ingredient < recipe.ingredient_count; ++ingredient) {
            if (seen[ingredient]) {
                continue;
            }
            if (!recipe.slot_matches(recipe.grid[ingredient], *stacks[item_index])) {
                continue;
            }
            seen[ingredient] = true;
            if (owner[ingredient] < 0 ||
                self(self, static_cast<std::size_t>(owner[ingredient]))) {
                owner[ingredient] = static_cast<int>(item_index);
                return true;
            }
        }
        return false;
    };
    for (std::size_t item = 0; item < non_empty; ++item) {
        seen.fill(false);
        if (!match_item(match_item, item)) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool recipe_fits(const item::Recipe& recipe, std::uint8_t grid_size) noexcept {
    if (grid_size != 2 && grid_size != 3) {
        return false;
    }
    if (recipe.shaped()) {
        return recipe.rows > 0 && recipe.cols > 0 && recipe.rows <= grid_size &&
               recipe.cols <= grid_size;
    }
    return recipe.ingredient_count <= static_cast<std::size_t>(grid_size) * grid_size;
}

bool recipe_matches(const item::Recipe& recipe, std::span<const ItemStack> grid,
                    std::uint8_t grid_size) noexcept {
    if (grid_size != 2 && grid_size != 3) {
        return false;
    }
    const std::size_t size = grid_size;
    if (grid.size() < size * size) {
        return false;
    }
    if (recipe.shaped() && (recipe.rows == 0 || recipe.cols == 0 || recipe.rows > size ||
                            recipe.cols > size)) {
        return false;
    }
    if (!recipe.shaped() && recipe.ingredient_count > kGridSlots) {
        return false;
    }
    return slot_matches_recipe(recipe, grid.first(size * size), size);
}

Plan plan(const Input& input) {
    Plan out;
    out.grid = input.grid;
    out.inventory = input.inventory;
    if (input.recipe == nullptr || !recipe_fits(*input.recipe, input.grid_size)) {
        return out;
    }
    const auto& recipe = *input.recipe;
    const std::size_t grid_size = input.grid_size;
    const auto placements = build_placements(recipe, grid_size);

    std::vector<std::size_t> ingredient_positions;
    ingredient_positions.reserve(placements.size());
    for (std::size_t i = 0; i < placements.size(); ++i) {
        if (!placements[i].empty) {
            ingredient_positions.push_back(i);
        }
    }

    // 原版先确认网格物品能退回背包（创造模式例外），再统计背包 + 现网格材料。
    Grid cleared_grid = input.grid;
    Inventory cleared_inv = input.inventory;
    std::vector<ItemStack> cleared_overflow;
    clear_grid(cleared_grid, grid_size, cleared_inv, input.selected_hotbar, cleared_overflow);
    if (!cleared_overflow.empty() && !input.creative) {
        out.outcome = Outcome::blocked;
        return out;
    }

    std::vector<StockType> types;
    types.reserve(kInventorySlots + kGridSlots);
    for (const auto& stack : input.inventory) {
        add_stock(types, stack);
    }
    for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
        add_stock(types, input.grid[cell]);
    }
    std::ranges::sort(types, [](const StockType& lhs, const StockType& rhs) {
        return lhs.id != rhs.id ? lhs.id < rhs.id : lhs.damage < rhs.damage;
    });

    if (!pick_types(recipe, placements, types, 1).has_value()) {
        // func_194326_a + SPacketPlaceGhostRecipe
        out.outcome = Outcome::ghost;
        out.grid = std::move(cleared_grid);
        out.inventory = std::move(cleared_inv);
        out.overflow = std::move(cleared_overflow);
        fill_changes(out, input, grid_size);
        return out;
    }

    const bool matching =
        recipe_matches(recipe, std::span<const ItemStack>{input.grid.data(), grid_size * grid_size},
                       input.grid_size);
    const std::uint32_t max_craftable = biggest_craftable(recipe, placements, types);
    if (max_craftable == 0) {
        return out;
    }

    if (matching) {
        bool enough = true;
        for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
            const auto& stack = input.grid[cell];
            if (!stack.empty() &&
                std::min<std::uint32_t>(max_craftable, kMaxStack) > stack.count) {
                enough = false;
                break;
            }
        }
        if (enough) {
            return out;
        }
    }

    std::uint32_t amount = 1;
    if (input.make_all) {
        amount = max_craftable;
    } else if (matching) {
        // func_194324_a：网格已匹配时，在现有最少材料数的基础上再摆一份（上限 64）。
        amount = kMaxStack;
        for (std::size_t cell = 0; cell < grid_size * grid_size; ++cell) {
            const auto& stack = input.grid[cell];
            if (!stack.empty() && amount > stack.count) {
                amount = stack.count;
            }
        }
        if (amount < kMaxStack) {
            ++amount;
        }
    }

    auto chosen = pick_types(recipe, placements, types, amount);
    if (!chosen) {
        return out;
    }
    const std::uint32_t target = std::min<std::uint32_t>(amount, kMaxStack);
    if (target != amount) {
        chosen = pick_types(recipe, placements, types, target);
        if (!chosen) {
            return out;
        }
    }
    if (target == 0) {
        return out;
    }

    Grid grid = cleared_grid;
    Inventory inv = cleared_inv;
    place_materials(grid, inv, placements, ingredient_positions, *chosen, types, target);

    out.outcome = Outcome::placed;
    out.grid = std::move(grid);
    out.inventory = std::move(inv);
    out.overflow = std::move(cleared_overflow);
    out.crafts = target;
    fill_changes(out, input, grid_size);
    return out;
}

}  // namespace cyane::net::recipe_placement
