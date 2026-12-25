#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "cyane/core/bytes.hpp"
#include "cyane/item/crafting.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/net/recipe_placement.hpp"
#include "cyane/net/recipe_placement_packet.hpp"
#include "test_framework.hpp"

using cyane::item::CraftingRegistry;
using cyane::item::ItemStack;
using cyane::item::Recipe;
using cyane::net::recipe_placement::Input;
using cyane::net::recipe_placement::Outcome;
using cyane::net::recipe_placement::Plan;

namespace {

constexpr std::int16_t kStone = 1;
constexpr std::int16_t kCobblestone = 4;
constexpr std::int16_t kPlanks = 5;
constexpr std::int16_t kLog = 17;
constexpr std::int16_t kWool = 35;
constexpr std::int16_t kCoal = 263;
constexpr std::int16_t kStick = 280;

constexpr std::string_view kSticksJson = R"json(
{"type":"crafting_shaped","pattern":["X","X"],
 "key":{"X":[{"item":"minecraft:planks","data":0},{"item":"minecraft:planks","data":1},
            {"item":"minecraft:planks","data":2},{"item":"minecraft:planks","data":3},
            {"item":"minecraft:planks","data":4},{"item":"minecraft:planks","data":5}]},
 "result":{"item":"minecraft:stick","count":4}}
)json";

constexpr std::string_view kPlanksJson = R"json(
{"type":"crafting_shapeless","ingredients":[{"item":"minecraft:log","data":0}],
 "result":{"item":"minecraft:planks","count":4}}
)json";

constexpr std::string_view kTableJson = R"json(
{"type":"crafting_shaped","pattern":["XX","XX"],
 "key":{"X":[{"item":"minecraft:planks","data":0},{"item":"minecraft:planks","data":1},
            {"item":"minecraft:planks","data":2},{"item":"minecraft:planks","data":3},
            {"item":"minecraft:planks","data":4},{"item":"minecraft:planks","data":5}]},
 "result":{"item":"minecraft:crafting_table"}}
)json";

// 非对称 3×3：镜像后 X/# 位置互换，用于镜像匹配与“清格后重摆原序”测试。
constexpr std::string_view kAxeJson = R"json(
{"type":"crafting_shaped","pattern":["XX","X#"," #"],
 "key":{"X":{"item":"minecraft:cobblestone"},"#":{"item":"minecraft:stick"}},
 "result":{"item":"minecraft:stone_axe"}}
)json";

constexpr std::string_view kMixJson = R"json(
{"type":"crafting_shapeless","ingredients":[{"item":"minecraft:planks","data":0},{"item":"minecraft:stick"},{"item":"minecraft:coal"}],
 "result":{"item":"minecraft:bread"}}
)json";

constexpr std::string_view kChestJson = R"json(
{"type":"crafting_shaped","pattern":["###","# #","###"],
 "key":{"#":[{"item":"minecraft:planks","data":0},{"item":"minecraft:planks","data":1},
             {"item":"minecraft:planks","data":2},{"item":"minecraft:planks","data":3},
             {"item":"minecraft:planks","data":4},{"item":"minecraft:planks","data":5}]},
 "result":{"item":"minecraft:chest"}}
)json";

constexpr std::string_view kCarpetJson = R"json(
{"type":"crafting_shaped","pattern":["XX"],
 "key":{"X":{"item":"minecraft:wool","data":0}},
 "result":{"item":"minecraft:carpet","data":0,"count":3}}
)json";

constexpr std::size_t kSticks = 0;
constexpr std::size_t kPlanksRecipe = 1;
constexpr std::size_t kAxe = 3;
constexpr std::size_t kMix = 4;
constexpr std::size_t kChestRecipe = 5;
constexpr std::size_t kCarpetRecipe = 6;

[[nodiscard]] const CraftingRegistry& test_registry() {
    static const CraftingRegistry registry = [] {
        CraftingRegistry built;
        for (const auto text : {kSticksJson, kPlanksJson, kTableJson, kAxeJson, kMixJson, kChestJson,
                                kCarpetJson}) {
            const auto rc = built.load_json(text);
            CYANE_CHECK(rc.has_value());
        }
        return built;
    }();
    return registry;
}

[[nodiscard]] const Recipe& recipe_at(std::size_t index) {
    return test_registry().recipes().at(index);
}

[[nodiscard]] Input input_for(const Recipe& recipe, std::uint8_t grid_size) {
    Input input;
    input.recipe = &recipe;
    input.grid_size = grid_size;
    return input;
}

void put_inv(Input& input, std::size_t index, std::int16_t id, std::uint8_t count,
             std::int16_t damage = 0) {
    input.inventory[index] = ItemStack{id, count, damage};
}

void put_grid(Input& input, std::size_t row, std::size_t col, std::int16_t id, std::uint8_t count,
              std::int16_t damage = 0) {
    const auto size = static_cast<std::size_t>(input.grid_size);
    input.grid[row * size + col] = ItemStack{id, count, damage};
}

[[nodiscard]] int count_in(const std::array<ItemStack, 9>& grid,
                           const std::array<ItemStack, 36>& inventory, std::int16_t id,
                           std::int16_t damage = -1) {
    int total = 0;
    const auto add = [&](const ItemStack& stack) {
        if (!stack.empty() && stack.id == id && (damage < 0 || stack.damage == damage)) {
            total += static_cast<int>(stack.count);
        }
    };
    for (const auto& stack : grid) {
        add(stack);
    }
    for (const auto& stack : inventory) {
        add(stack);
    }
    return total;
}

[[nodiscard]] int count_in(const Input& input, std::int16_t id, std::int16_t damage = -1) {
    return count_in(input.grid, input.inventory, id, damage);
}

[[nodiscard]] int count_in(const Plan& plan, std::int16_t id, std::int16_t damage = -1) {
    return count_in(plan.grid, plan.inventory, id, damage);
}

[[nodiscard]] int grid_count(const Plan& plan, std::size_t row, std::size_t col,
                             std::uint8_t grid_size) {
    return static_cast<int>(plan.grid[row * static_cast<std::size_t>(grid_size) + col].count);
}

[[nodiscard]] int grid_id(const Plan& plan, std::size_t row, std::size_t col,
                          std::uint8_t grid_size) {
    return static_cast<int>(plan.grid[row * static_cast<std::size_t>(grid_size) + col].id);
}

[[nodiscard]] int grid_damage(const Plan& plan, std::size_t row, std::size_t col,
                              std::uint8_t grid_size) {
    return static_cast<int>(plan.grid[row * static_cast<std::size_t>(grid_size) + col].damage);
}

[[nodiscard]] int outcome_of(const Plan& plan) { return static_cast<int>(plan.outcome); }

[[nodiscard]] int inv_count(const Plan& plan, std::size_t index) {
    return static_cast<int>(plan.inventory[index].count);
}

}  // namespace

CYANE_TEST(recipe_placement_fit_and_match) {
    const auto& sticks = recipe_at(kSticks);
    const auto& axe = recipe_at(kAxe);
    const auto& chest = recipe_at(kChestRecipe);
    const auto& carpet = recipe_at(kCarpetRecipe);

    CYANE_CHECK(cyane::net::recipe_placement::recipe_fits(sticks, 2));
    CYANE_CHECK(cyane::net::recipe_placement::recipe_fits(sticks, 3));
    CYANE_CHECK(!cyane::net::recipe_placement::recipe_fits(axe, 2));
    CYANE_CHECK(cyane::net::recipe_placement::recipe_fits(axe, 3));
    CYANE_CHECK(!cyane::net::recipe_placement::recipe_fits(chest, 2));
    CYANE_CHECK(cyane::net::recipe_placement::recipe_fits(chest, 3));

    // 2×2：左上与平移到右列都匹配；图案外多出物品则不匹配。
    std::array<ItemStack, 4> g2{};
    g2[0] = ItemStack{kPlanks, 1, 0};
    g2[2] = ItemStack{kPlanks, 1, 0};
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(sticks, g2, 2));
    g2 = {};
    g2[1] = ItemStack{kPlanks, 1, 0};
    g2[3] = ItemStack{kPlanks, 1, 0};
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(sticks, g2, 2));
    g2[0] = ItemStack{kCobblestone, 1, 0};
    CYANE_CHECK(!cyane::net::recipe_placement::recipe_matches(sticks, g2, 2));

    // 3×3 斧：原序、水平镜像、右移一列都应匹配；错位不匹配。
    std::array<ItemStack, 9> g3{};
    const auto set3 = [&g3](std::size_t row, std::size_t col, std::int16_t id) {
        g3[row * 3 + col] = ItemStack{id, 1, 0};
    };
    set3(0, 0, kCobblestone);
    set3(0, 1, kCobblestone);
    set3(1, 0, kCobblestone);
    set3(1, 1, kStick);
    set3(2, 1, kStick);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(axe, g3, 3));

    g3 = {};
    set3(0, 0, kCobblestone);
    set3(0, 1, kCobblestone);
    set3(1, 0, kStick);
    set3(1, 1, kCobblestone);
    set3(2, 0, kStick);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(axe, g3, 3));

    g3 = {};
    set3(0, 1, kCobblestone);
    set3(0, 2, kCobblestone);
    set3(1, 1, kCobblestone);
    set3(1, 2, kStick);
    set3(2, 2, kStick);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(axe, g3, 3));

    g3 = {};
    set3(0, 0, kCobblestone);
    set3(0, 1, kCobblestone);
    set3(1, 0, kCobblestone);
    set3(1, 1, kStick);
    set3(2, 0, kStick);
    CYANE_CHECK(!cyane::net::recipe_placement::recipe_matches(axe, g3, 3));

    // 3×3 木棍平移到右下。
    std::array<ItemStack, 9> g3s{};
    g3s[1 * 3 + 1] = ItemStack{kPlanks, 1, 0};
    g3s[2 * 3 + 1] = ItemStack{kPlanks, 1, 0};
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(sticks, g3s, 3));

    // 指定 data 的原料只接受白羊毛（data=0），红色羊毛不匹配。
    std::array<ItemStack, 4> gc{};
    gc[0] = ItemStack{kWool, 1, 0};
    gc[1] = ItemStack{kWool, 1, 0};
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(carpet, gc, 2));
    gc[1] = ItemStack{kWool, 1, 14};
    CYANE_CHECK(!cyane::net::recipe_placement::recipe_matches(carpet, gc, 2));
}

CYANE_TEST(recipe_placement_shaped_2x2_cross_slot) {
    auto input = input_for(recipe_at(kSticks), 2);
    put_inv(input, 0, kPlanks, 1, 0);   // 热区栏第一格只有 1 块
    put_inv(input, 12, kPlanks, 5, 0);  // 主背包第 4 行
    const auto plan = cyane::net::recipe_placement::plan(input);

    CYANE_CHECK_EQ(outcome_of(plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(plan.crafts, 1u);
    // 2×2 木棍原序：左上 (0,0) 与左下 (1,0) 各 1 块。
    CYANE_CHECK_EQ(grid_id(plan, 0, 0, 2), kPlanks);
    CYANE_CHECK_EQ(grid_count(plan, 0, 0, 2), 1);
    CYANE_CHECK_EQ(grid_id(plan, 1, 0, 2), kPlanks);
    CYANE_CHECK_EQ(grid_count(plan, 1, 0, 2), 1);
    CYANE_CHECK_EQ(grid_count(plan, 0, 1, 2), 0);
    CYANE_CHECK_EQ(grid_count(plan, 1, 1, 2), 0);
    // 从 index 0 取 1 后转从 index 12 取 1（findSlotMatchingUnusedItem 顺序）。
    CYANE_CHECK_EQ(inv_count(plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(plan, 12), 4);
    CYANE_CHECK_EQ(count_in(plan, kPlanks), count_in(input, kPlanks));
    // 变化槽位：网格 0、网格 2、背包 0、背包 12。
    CYANE_CHECK_EQ(plan.changes.size(), std::size_t{4});
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[0].area),
                   static_cast<int>(cyane::net::recipe_placement::SlotChange::Area::grid));
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[0].index), 0);
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[1].index), 2);
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[2].index), 0);
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[3].index), 12);
}

CYANE_TEST(recipe_placement_shaped_3x3_translation_and_make_all) {
    const auto& sticks = recipe_at(kSticks);
    Input translated = input_for(sticks, 3);
    // 图案平移到 (row1,col2)-(row2,col2)：匹配应识别平移。
    put_grid(translated, 1, 2, kPlanks, 1, 0);
    put_grid(translated, 2, 2, kPlanks, 1, 0);
    put_inv(translated, 0, kPlanks, 4, 0);

    auto one_more = translated;
    const auto placed = cyane::net::recipe_placement::plan(one_more);
    CYANE_CHECK_EQ(outcome_of(placed), static_cast<int>(Outcome::placed));
    // 网格已匹配且不是 makeAll：最少格 1 → 摆 2 份，清格后按原序对齐左上。
    CYANE_CHECK_EQ(placed.crafts, 2u);
    CYANE_CHECK_EQ(grid_count(placed, 0, 0, 3), 2);
    CYANE_CHECK_EQ(grid_count(placed, 1, 0, 3), 2);
    CYANE_CHECK_EQ(grid_count(placed, 1, 2, 3), 0);
    CYANE_CHECK_EQ(grid_count(placed, 2, 2, 3), 0);
    CYANE_CHECK_EQ(inv_count(placed, 0), 2);
    CYANE_CHECK_EQ(count_in(placed, kPlanks), count_in(translated, kPlanks));

    auto make_all = translated;
    make_all.make_all = true;
    const auto filled = cyane::net::recipe_placement::plan(make_all);
    CYANE_CHECK_EQ(outcome_of(filled), static_cast<int>(Outcome::placed));
    // 共 6 块木板 → 3 份；makeAll 一次摆满 3 份（每格 3）。
    CYANE_CHECK_EQ(filled.crafts, 3u);
    CYANE_CHECK_EQ(grid_count(filled, 0, 0, 3), 3);
    CYANE_CHECK_EQ(grid_count(filled, 1, 0, 3), 3);
    CYANE_CHECK_EQ(grid_count(filled, 1, 2, 3), 0);
    CYANE_CHECK_EQ(inv_count(filled, 0), 0);
    CYANE_CHECK_EQ(count_in(filled, kPlanks), 6);
}

CYANE_TEST(recipe_placement_grid_already_matched_and_make_all) {
    const auto& sticks = recipe_at(kSticks);
    Input base = input_for(sticks, 2);
    put_grid(base, 0, 0, kPlanks, 1, 0);
    put_grid(base, 1, 0, kPlanks, 1, 0);

    // 网格已有 1 份、背包 10 块：普通点击在现有份数上再加一份。
    auto more = base;
    put_inv(more, 0, kPlanks, 10, 0);
    const auto placed = cyane::net::recipe_placement::plan(more);
    CYANE_CHECK_EQ(outcome_of(placed), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(placed.crafts, 2u);
    CYANE_CHECK_EQ(grid_count(placed, 0, 0, 2), 2);
    CYANE_CHECK_EQ(grid_count(placed, 1, 0, 2), 2);
    CYANE_CHECK_EQ(inv_count(placed, 0), 8);
    CYANE_CHECK_EQ(count_in(placed, kPlanks), 12);

    // 网格已是最多可合成份数：无任何改动。
    auto enough = base;
    const auto unchanged = cyane::net::recipe_placement::plan(enough);
    CYANE_CHECK_EQ(outcome_of(unchanged), static_cast<int>(Outcome::unchanged));
    CYANE_CHECK(unchanged.changes.empty());
    CYANE_CHECK_EQ(grid_count(unchanged, 0, 0, 2), 1);
    CYANE_CHECK_EQ(grid_count(unchanged, 1, 0, 2), 1);
    CYANE_CHECK_EQ(unchanged.crafts, 0u);

    // 背包 1 块（总数 3，不够再摆一份）：同样保持不变。
    auto short_one = base;
    put_inv(short_one, 0, kPlanks, 1, 0);
    const auto unchanged_short = cyane::net::recipe_placement::plan(short_one);
    CYANE_CHECK_EQ(outcome_of(unchanged_short), static_cast<int>(Outcome::unchanged));
    CYANE_CHECK(unchanged_short.changes.empty());

    // 背包 4 块：makeAll 摆 3 份，普通点击只摆 2 份。
    auto make_all = base;
    put_inv(make_all, 0, kPlanks, 4, 0);
    make_all.make_all = true;
    const auto filled = cyane::net::recipe_placement::plan(make_all);
    CYANE_CHECK_EQ(outcome_of(filled), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(filled.crafts, 3u);
    CYANE_CHECK_EQ(grid_count(filled, 0, 0, 2), 3);
    CYANE_CHECK_EQ(grid_count(filled, 1, 0, 2), 3);
    CYANE_CHECK_EQ(inv_count(filled, 0), 0);
    CYANE_CHECK_EQ(count_in(filled, kPlanks), 6);

    auto normal = base;
    put_inv(normal, 0, kPlanks, 4, 0);
    const auto normal_plan = cyane::net::recipe_placement::plan(normal);
    CYANE_CHECK_EQ(outcome_of(normal_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(normal_plan.crafts, 2u);
    CYANE_CHECK_EQ(inv_count(normal_plan, 0), 2);
}

CYANE_TEST(recipe_placement_mirrored_grid_then_canonical) {
    const auto& axe = recipe_at(kAxe);
    // 镜像斧：row0 X X；row1 # X；row2 # (空)
    Input mirrored = input_for(axe, 3);
    put_grid(mirrored, 0, 0, kCobblestone, 1, 0);
    put_grid(mirrored, 0, 1, kCobblestone, 1, 0);
    put_grid(mirrored, 1, 0, kStick, 1, 0);
    put_grid(mirrored, 1, 1, kCobblestone, 1, 0);
    put_grid(mirrored, 2, 0, kStick, 1, 0);

    // 仅网格内材料刚好 1 份：匹配（含镜像）后判定已足够，不动网格、不发幽灵。
    const auto unchanged = cyane::net::recipe_placement::plan(mirrored);
    CYANE_CHECK_EQ(outcome_of(unchanged), static_cast<int>(Outcome::unchanged));
    CYANE_CHECK(unchanged.changes.empty());
    CYANE_CHECK_EQ(grid_id(unchanged, 0, 0, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(unchanged, 1, 0, 3), kStick);
    CYANE_CHECK_EQ(grid_id(unchanged, 2, 0, 3), kStick);

    // 背包再补 3 圆石 + 2 木棍（共 2 份）：清空镜像网格并按原序（非镜像）重摆 2 份。
    auto with_extra = mirrored;
    put_inv(with_extra, 0, kCobblestone, 3, 0);
    put_inv(with_extra, 1, kStick, 2, 0);
    const auto placed = cyane::net::recipe_placement::plan(with_extra);
    CYANE_CHECK_EQ(outcome_of(placed), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(placed.crafts, 2u);
    // 原序 ["XX","X#"," #"]：0,1,3 圆石；4,7 木棍；2,5,6,8 空。
    CYANE_CHECK_EQ(grid_id(placed, 0, 0, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(placed, 0, 1, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(placed, 1, 0, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(placed, 1, 1, 3), kStick);
    CYANE_CHECK_EQ(grid_id(placed, 2, 1, 3), kStick);
    CYANE_CHECK(placed.grid[6].empty());
    CYANE_CHECK_EQ(grid_count(placed, 0, 0, 3), 2);
    CYANE_CHECK_EQ(grid_count(placed, 1, 1, 3), 2);
    CYANE_CHECK_EQ(grid_count(placed, 2, 1, 3), 2);
    CYANE_CHECK_EQ(grid_count(placed, 2, 0, 3), 0);
    CYANE_CHECK_EQ(count_in(placed, kCobblestone), 6);
    CYANE_CHECK_EQ(count_in(placed, kStick), 4);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(
        axe, std::span<const ItemStack>{placed.grid.data(), 9}, 3));
}

CYANE_TEST(recipe_placement_shapeless_mix_2x2_make_all) {
    const auto& mix = recipe_at(kMix);
    auto input = input_for(mix, 2);
    put_inv(input, 0, kPlanks, 2, 0);
    put_inv(input, 1, kStick, 2, 0);
    put_inv(input, 20, kCoal, 2, 0);
    input.make_all = true;
    const auto plan = cyane::net::recipe_placement::plan(input);

    CYANE_CHECK_EQ(outcome_of(plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(plan.crafts, 2u);
    // shapeless 按 ingredients 顺序依次填入行优先槽位。
    CYANE_CHECK_EQ(grid_id(plan, 0, 0, 2), kPlanks);
    CYANE_CHECK_EQ(grid_count(plan, 0, 0, 2), 2);
    CYANE_CHECK_EQ(grid_id(plan, 0, 1, 2), kStick);
    CYANE_CHECK_EQ(grid_count(plan, 0, 1, 2), 2);
    CYANE_CHECK_EQ(grid_id(plan, 1, 0, 2), kCoal);
    CYANE_CHECK_EQ(grid_count(plan, 1, 0, 2), 2);
    CYANE_CHECK_EQ(grid_count(plan, 1, 1, 2), 0);
    CYANE_CHECK_EQ(inv_count(plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(plan, 1), 0);
    CYANE_CHECK_EQ(inv_count(plan, 20), 0);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(
        mix, std::span<const ItemStack>{plan.grid.data(), 4}, 2));

    // 材料不齐只够 1 份：makeAll 摆 1 份。
    auto short_input = input_for(mix, 2);
    put_inv(short_input, 0, kPlanks, 2, 0);
    put_inv(short_input, 1, kStick, 1, 0);
    put_inv(short_input, 20, kCoal, 3, 0);
    short_input.make_all = true;
    const auto one = cyane::net::recipe_placement::plan(short_input);
    CYANE_CHECK_EQ(outcome_of(one), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(one.crafts, 1u);
    CYANE_CHECK_EQ(inv_count(one, 0), 1);
    CYANE_CHECK_EQ(inv_count(one, 1), 0);
    CYANE_CHECK_EQ(inv_count(one, 20), 2);
}

CYANE_TEST(recipe_placement_alternatives_and_metadata) {
    const auto& sticks = recipe_at(kSticks);

    // 同类不同 data 作为候选：4 块 oak + 1 块 birch 只能摆 2 份（每格需同一类型 2 块）。
    auto two = input_for(sticks, 2);
    put_inv(two, 0, kPlanks, 4, 0);
    put_inv(two, 1, kPlanks, 1, 1);
    two.make_all = true;
    const auto two_plan = cyane::net::recipe_placement::plan(two);
    CYANE_CHECK_EQ(outcome_of(two_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(two_plan.crafts, 2u);
    CYANE_CHECK_EQ(grid_id(two_plan, 0, 0, 2), kPlanks);
    CYANE_CHECK_EQ(grid_damage(two_plan, 0, 0, 2), 0);
    CYANE_CHECK_EQ(grid_count(two_plan, 0, 0, 2), 2);
    CYANE_CHECK_EQ(grid_damage(two_plan, 1, 0, 2), 0);
    CYANE_CHECK_EQ(grid_count(two_plan, 1, 0, 2), 2);
    CYANE_CHECK_EQ(inv_count(two_plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(two_plan, 1), 1);

    // 2+1+1 块不同 data：每格需同类，最大只能 1 份（原版 RecipeItemHelper 语义）。
    auto mixed = input_for(sticks, 2);
    put_inv(mixed, 0, kPlanks, 2, 0);
    put_inv(mixed, 1, kPlanks, 1, 1);
    put_inv(mixed, 2, kPlanks, 1, 2);
    mixed.make_all = true;
    const auto mixed_plan = cyane::net::recipe_placement::plan(mixed);
    CYANE_CHECK_EQ(outcome_of(mixed_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(mixed_plan.crafts, 1u);
    CYANE_CHECK_EQ(grid_damage(mixed_plan, 0, 0, 2), 0);
    CYANE_CHECK_EQ(grid_count(mixed_plan, 0, 0, 2), 1);
    CYANE_CHECK_EQ(grid_damage(mixed_plan, 1, 0, 2), 0);
    CYANE_CHECK_EQ(grid_count(mixed_plan, 1, 0, 2), 1);
    CYANE_CHECK_EQ(inv_count(mixed_plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(mixed_plan, 1), 1);
    CYANE_CHECK_EQ(inv_count(mixed_plan, 2), 1);

    // 单一类型库存充足：makeAll 摆 5 份。
    auto same = input_for(sticks, 2);
    put_inv(same, 3, kPlanks, 10, 0);
    same.make_all = true;
    const auto same_plan = cyane::net::recipe_placement::plan(same);
    CYANE_CHECK_EQ(outcome_of(same_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(same_plan.crafts, 5u);
    CYANE_CHECK_EQ(grid_count(same_plan, 0, 0, 2), 5);
    CYANE_CHECK_EQ(grid_count(same_plan, 1, 0, 2), 5);
    CYANE_CHECK_EQ(inv_count(same_plan, 3), 0);

    // 指定 data 的原料：红色羊毛不计入、不被取用。
    const auto& carpet = recipe_at(kCarpetRecipe);
    auto wool = input_for(carpet, 2);
    put_inv(wool, 0, kWool, 2, 14);
    put_inv(wool, 1, kWool, 1, 0);
    put_inv(wool, 2, kWool, 1, 0);
    wool.make_all = true;
    const auto carpet_plan = cyane::net::recipe_placement::plan(wool);
    CYANE_CHECK_EQ(outcome_of(carpet_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(carpet_plan.crafts, 1u);
    CYANE_CHECK_EQ(grid_id(carpet_plan, 0, 0, 2), kWool);
    CYANE_CHECK_EQ(grid_damage(carpet_plan, 0, 0, 2), 0);
    CYANE_CHECK_EQ(grid_id(carpet_plan, 0, 1, 2), kWool);
    CYANE_CHECK_EQ(grid_damage(carpet_plan, 0, 1, 2), 0);
    CYANE_CHECK_EQ(inv_count(carpet_plan, 0), 2);

    // 只有红羊毛：材料不足 → 幽灵。
    auto red_only = input_for(carpet, 2);
    put_inv(red_only, 0, kWool, 2, 14);
    const auto ghost = cyane::net::recipe_placement::plan(red_only);
    CYANE_CHECK_EQ(outcome_of(ghost), static_cast<int>(Outcome::ghost));
    CYANE_CHECK_EQ(inv_count(ghost, 0), 2);
}

CYANE_TEST(recipe_placement_make_all_caps_at_stack_limit) {
    const auto& sticks = recipe_at(kSticks);
    auto sticks_input = input_for(sticks, 2);
    put_inv(sticks_input, 0, kPlanks, 64, 0);
    put_inv(sticks_input, 1, kPlanks, 64, 0);
    put_inv(sticks_input, 2, kPlanks, 2, 0);
    sticks_input.make_all = true;
    const auto sticks_plan = cyane::net::recipe_placement::plan(sticks_input);
    // 共 130 块 → 最多 65 份，但每格上限 64 → 摆 64 份，余 2 块留在背包。
    CYANE_CHECK_EQ(outcome_of(sticks_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(sticks_plan.crafts, 64u);
    CYANE_CHECK_EQ(grid_count(sticks_plan, 0, 0, 2), 64);
    CYANE_CHECK_EQ(grid_count(sticks_plan, 1, 0, 2), 64);
    CYANE_CHECK_EQ(inv_count(sticks_plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(sticks_plan, 1), 0);
    CYANE_CHECK_EQ(inv_count(sticks_plan, 2), 2);
    CYANE_CHECK_EQ(count_in(sticks_plan, kPlanks), 130);

    // 单材料配方：100 原木 → 每格上限 64，余 36。
    const auto& planks = recipe_at(kPlanksRecipe);
    auto log_input = input_for(planks, 2);
    put_inv(log_input, 0, kLog, 100, 0);
    log_input.make_all = true;
    const auto log_plan = cyane::net::recipe_placement::plan(log_input);
    CYANE_CHECK_EQ(outcome_of(log_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(log_plan.crafts, 64u);
    CYANE_CHECK_EQ(grid_id(log_plan, 0, 0, 2), kLog);
    CYANE_CHECK_EQ(grid_count(log_plan, 0, 0, 2), 64);
    CYANE_CHECK_EQ(inv_count(log_plan, 0), 36);
    CYANE_CHECK_EQ(count_in(log_plan, kLog), 100);
}

CYANE_TEST(recipe_placement_missing_materials_ghost) {
    const auto& sticks = recipe_at(kSticks);
    auto input = input_for(sticks, 2);
    put_grid(input, 0, 0, kCobblestone, 1, 0);
    put_grid(input, 1, 0, kPlanks, 1, 0);  // 只有 1 块木板，不够 1 份
    put_inv(input, 0, kCobblestone, 5, 0);
    put_inv(input, 5, kStick, 63, 0);
    const auto plan = cyane::net::recipe_placement::plan(input);

    CYANE_CHECK_EQ(outcome_of(plan), static_cast<int>(Outcome::ghost));
    CYANE_CHECK_EQ(plan.crafts, 0u);
    CYANE_CHECK_EQ(grid_count(plan, 0, 0, 2), 0);
    CYANE_CHECK_EQ(grid_count(plan, 1, 0, 2), 0);
    // 网格材料退回背包：圆石叠进选中热区栏 index 0，木板进第一个空槽 index 1。
    CYANE_CHECK_EQ(inv_count(plan, 0), 6);
    CYANE_CHECK_EQ(inv_count(plan, 1), 1);
    CYANE_CHECK_EQ(inv_count(plan, 5), 63);
    CYANE_CHECK_EQ(count_in(plan, kCobblestone), 6);
    CYANE_CHECK_EQ(count_in(plan, kPlanks), 1);
    CYANE_CHECK(plan.overflow.empty());
    // 变化槽位：两个网格清空 + index 0 增到 6 + index 1 放入木板。
    CYANE_CHECK_EQ(plan.changes.size(), std::size_t{4});
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[0].area),
                   static_cast<int>(cyane::net::recipe_placement::SlotChange::Area::grid));
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[1].area),
                   static_cast<int>(cyane::net::recipe_placement::SlotChange::Area::grid));
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[2].area),
                   static_cast<int>(cyane::net::recipe_placement::SlotChange::Area::inventory));
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[2].index), 0);
    CYANE_CHECK_EQ(static_cast<int>(plan.changes[3].index), 1);

    // 背包完全空且网格空：同样是幽灵，但没有槽位变化。
    auto empty = input_for(sticks, 2);
    const auto empty_plan = cyane::net::recipe_placement::plan(empty);
    CYANE_CHECK_EQ(outcome_of(empty_plan), static_cast<int>(Outcome::ghost));
    CYANE_CHECK(empty_plan.changes.empty());
    CYANE_CHECK(empty_plan.overflow.empty());
}

CYANE_TEST(recipe_placement_clear_to_inventory_rules) {
    const auto& sticks = recipe_at(kSticks);
    // 选中的热区栏优先合并；其后的扫描按 hotbar→主背包顺序。
    auto selected = input_for(sticks, 2);
    selected.selected_hotbar = 5;
    put_grid(selected, 0, 0, kPlanks, 1, 0);
    put_inv(selected, 0, kPlanks, 60, 0);
    put_inv(selected, 5, kPlanks, 1, 0);
    const auto selected_plan = cyane::net::recipe_placement::plan(selected);
    CYANE_CHECK_EQ(outcome_of(selected_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(inv_count(selected_plan, 0), 58);
    CYANE_CHECK_EQ(inv_count(selected_plan, 5), 2);
    CYANE_CHECK_EQ(grid_count(selected_plan, 0, 0, 2), 1);
    CYANE_CHECK_EQ(grid_count(selected_plan, 1, 0, 2), 1);
    CYANE_CHECK_EQ(count_in(selected_plan, kPlanks), 62);

    auto fallback = input_for(sticks, 2);
    fallback.selected_hotbar = 4;  // 选中格为空，退回扫描 hotbar 首格
    put_grid(fallback, 0, 0, kPlanks, 1, 0);
    put_inv(fallback, 0, kPlanks, 60, 0);
    put_inv(fallback, 5, kPlanks, 1, 0);
    const auto fallback_plan = cyane::net::recipe_placement::plan(fallback);
    CYANE_CHECK_EQ(outcome_of(fallback_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(inv_count(fallback_plan, 0), 59);
    CYANE_CHECK_EQ(inv_count(fallback_plan, 5), 1);
    CYANE_CHECK_EQ(count_in(fallback_plan, kPlanks), 62);

    // 满堆不合并、按第一个空槽（热区栏优先）放置；同时测试幽灵路径回退。
    auto capped = input_for(sticks, 2);
    put_grid(capped, 0, 0, kCobblestone, 1, 0);
    put_grid(capped, 0, 1, kStick, 1, 0);
    put_inv(capped, 9, kCobblestone, 64, 0);
    put_inv(capped, 10, kStick, 63, 0);
    const auto capped_plan = cyane::net::recipe_placement::plan(capped);
    CYANE_CHECK_EQ(outcome_of(capped_plan), static_cast<int>(Outcome::ghost));
    CYANE_CHECK_EQ(inv_count(capped_plan, 0), 1);   // 第一个空槽（热区栏 index 0）
    CYANE_CHECK_EQ(inv_count(capped_plan, 9), 64);  // 满堆不合并
    CYANE_CHECK_EQ(inv_count(capped_plan, 10), 64); // 63 + 1
    CYANE_CHECK_EQ(count_in(capped_plan, kCobblestone), 65);
    CYANE_CHECK_EQ(count_in(capped_plan, kStick), 64);
}

CYANE_TEST(recipe_placement_inventory_full_blocked_and_creative_overflow) {
    const auto& sticks = recipe_at(kSticks);
    auto full = input_for(sticks, 2);
    put_grid(full, 0, 0, kCobblestone, 1, 0);
    for (std::size_t index = 0; index < 36; ++index) {
        put_inv(full, index, kStone, 64, 0);
    }

    // 网格材料无法退回：原版不做任何改动，也不发幽灵。
    const auto blocked = cyane::net::recipe_placement::plan(full);
    CYANE_CHECK_EQ(outcome_of(blocked), static_cast<int>(Outcome::blocked));
    CYANE_CHECK(blocked.changes.empty());
    CYANE_CHECK(blocked.overflow.empty());
    CYANE_CHECK_EQ(grid_count(blocked, 0, 0, 2), 1);
    CYANE_CHECK_EQ(inv_count(blocked, 0), 64);

    // 创造模式跳过清格前检查：缺料时清格，放不下的余量由调用方掉落。
    auto creative = full;
    creative.creative = true;
    const auto overflowed = cyane::net::recipe_placement::plan(creative);
    CYANE_CHECK_EQ(outcome_of(overflowed), static_cast<int>(Outcome::ghost));
    CYANE_CHECK_EQ(overflowed.overflow.size(), std::size_t{1});
    CYANE_CHECK_EQ(static_cast<int>(overflowed.overflow[0].id), kCobblestone);
    CYANE_CHECK_EQ(grid_count(overflowed, 0, 0, 2), 0);
    CYANE_CHECK_EQ(inv_count(overflowed, 0), 64);
    CYANE_CHECK_EQ(overflowed.changes.size(), std::size_t{1});
}

CYANE_TEST(recipe_placement_ghost_packet_payload) {
    cyane::ByteWriter out;
    cyane::net::recipe_placement::write_ghost_recipe_payload(out, 4, 393);
    CYANE_CHECK_EQ(out.data().size(), std::size_t{3});
    // byte windowId | varint recipeId；393 = 0x189 → 0x89 0x03
    CYANE_CHECK_EQ(static_cast<int>(std::to_integer<std::uint8_t>(out.data()[0])), 4);
    CYANE_CHECK_EQ(static_cast<int>(std::to_integer<std::uint8_t>(out.data()[1])), 0x89);
    CYANE_CHECK_EQ(static_cast<int>(std::to_integer<std::uint8_t>(out.data()[2])), 0x03);

    cyane::ByteWriter small;
    cyane::net::recipe_placement::write_ghost_recipe_payload(small, 0, 11);
    CYANE_CHECK_EQ(small.data().size(), std::size_t{2});
    CYANE_CHECK_EQ(static_cast<int>(std::to_integer<std::uint8_t>(small.data()[0])), 0);
    CYANE_CHECK_EQ(static_cast<int>(std::to_integer<std::uint8_t>(small.data()[1])), 11);
}

CYANE_TEST(recipe_placement_vanilla_assets) {
    CraftingRegistry registry;
    const auto loaded = registry.load_json_directory("assets/minecraft/recipes");
    CYANE_CHECK(loaded.has_value());
    if (!loaded) {
        return;
    }

    // 石镐：上排 3 圆石、中/下排中列木棍。
    const auto* pickaxe = registry.find_by_id("minecraft:stone_pickaxe");
    CYANE_CHECK(pickaxe != nullptr);
    if (pickaxe == nullptr) {
        return;
    }
    auto pick_input = input_for(*pickaxe, 3);
    put_inv(pick_input, 0, kCobblestone, 2, 0);
    put_inv(pick_input, 10, kCobblestone, 1, 0);
    put_inv(pick_input, 20, kStick, 2, 0);
    const auto pick_plan = cyane::net::recipe_placement::plan(pick_input);
    CYANE_CHECK_EQ(outcome_of(pick_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(pick_plan.crafts, 1u);
    CYANE_CHECK_EQ(grid_id(pick_plan, 0, 0, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(pick_plan, 0, 1, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(pick_plan, 0, 2, 3), kCobblestone);
    CYANE_CHECK_EQ(grid_id(pick_plan, 1, 1, 3), kStick);
    CYANE_CHECK_EQ(grid_id(pick_plan, 2, 1, 3), kStick);
    CYANE_CHECK_EQ(grid_count(pick_plan, 0, 0, 3), 1);
    CYANE_CHECK_EQ(grid_count(pick_plan, 2, 1, 3), 1);
    CYANE_CHECK_EQ(grid_count(pick_plan, 1, 0, 3), 0);
    CYANE_CHECK_EQ(grid_count(pick_plan, 2, 0, 3), 0);
    CYANE_CHECK_EQ(inv_count(pick_plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(pick_plan, 10), 0);
    CYANE_CHECK_EQ(inv_count(pick_plan, 20), 0);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(
        *pickaxe, std::span<const ItemStack>{pick_plan.grid.data(), 9}, 3));

    // 箱子：8 块木板（oak/birch 各 4）可混合满足 8 个候选原料槽，中间留空。
    const auto* chest = registry.find_by_id("minecraft:chest");
    CYANE_CHECK(chest != nullptr);
    if (chest == nullptr) {
        return;
    }
    auto chest_input = input_for(*chest, 3);
    put_inv(chest_input, 0, kPlanks, 4, 0);
    put_inv(chest_input, 1, kPlanks, 4, 1);
    const auto chest_plan = cyane::net::recipe_placement::plan(chest_input);
    CYANE_CHECK_EQ(outcome_of(chest_plan), static_cast<int>(Outcome::placed));
    CYANE_CHECK_EQ(chest_plan.crafts, 1u);
    int non_empty = 0;
    for (std::size_t cell = 0; cell < 9; ++cell) {
        if (!chest_plan.grid[cell].empty()) {
            ++non_empty;
        }
    }
    CYANE_CHECK_EQ(non_empty, 8);
    CYANE_CHECK_EQ(grid_count(chest_plan, 1, 1, 3), 0);
    CYANE_CHECK_EQ(count_in(chest_plan, kPlanks), 8);
    CYANE_CHECK_EQ(inv_count(chest_plan, 0), 0);
    CYANE_CHECK_EQ(inv_count(chest_plan, 1), 0);
    CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(
        *chest, std::span<const ItemStack>{chest_plan.grid.data(), 9}, 3));

    // 真实资产的斧配方也是非对称图案，验证镜像匹配。
    const auto* stone_axe = registry.find_by_id("minecraft:stone_axe");
    CYANE_CHECK(stone_axe != nullptr);
    if (stone_axe != nullptr) {
        std::array<ItemStack, 9> mirror{};
        mirror[0] = ItemStack{kCobblestone, 1, 0};
        mirror[1] = ItemStack{kCobblestone, 1, 0};
        mirror[3] = ItemStack{kStick, 1, 0};
        mirror[4] = ItemStack{kCobblestone, 1, 0};
        mirror[6] = ItemStack{kStick, 1, 0};
        CYANE_CHECK(cyane::net::recipe_placement::recipe_matches(*stone_axe, mirror, 3));
    }
}
