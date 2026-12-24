#include "cyane/item/crafting.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/item/item_stack.hpp"
#include "test_framework.hpp"

using cyane::item::CraftingRegistry;
using cyane::item::ItemStack;

namespace {
constexpr std::int16_t kLog = 17;
constexpr std::int16_t kPlanks = 5;
constexpr std::int16_t kStick = 280;
constexpr std::int16_t kCraftingTable = 58;
constexpr std::int16_t kFurnace = 61;
constexpr std::int16_t kTorch = 50;
constexpr std::int16_t kCoal = 263;
constexpr std::int16_t kCobblestone = 4;
constexpr std::int16_t kWool = 35;
constexpr std::int16_t kWhiteWool = 0;

// 与 assets/minecraft/recipes 同格式的子集
constexpr std::string_view kShapelessLog = R"json(
{"type":"crafting_shapeless","ingredients":[{"item":"minecraft:log"}],"result":{"item":"minecraft:planks","count":4}}
)json";

constexpr std::string_view kShapedSticks = R"json(
{"type":"crafting_shaped","pattern":["X","X"],"key":{"X":{"item":"minecraft:planks"}},
 "result":{"item":"minecraft:stick","count":4}}
)json";

constexpr std::string_view kShapedTable = R"json(
{"type":"crafting_shaped","pattern":["XX","XX"],"key":{"X":{"item":"minecraft:planks"}},
 "result":{"item":"minecraft:crafting_table"}}
)json";

constexpr std::string_view kShapedFurnace = R"json(
{"type":"crafting_shaped","pattern":["XXX","X X","XXX"],"key":{"X":{"item":"minecraft:cobblestone"}},
 "result":{"item":"minecraft:furnace"}}
)json";

constexpr std::string_view kShapedTorch = R"json(
{"type":"crafting_shaped","pattern":["C","S"],"key":{"C":{"item":"minecraft:coal"},"S":{"item":"minecraft:stick"}},
 "result":{"item":"minecraft:torch","count":4}}
)json";

// 带 data 的原料：只有 metadata 匹配才成立（Ingredient.apply 的 32767 通配）
constexpr std::string_view kShapedWhiteCarpet = R"json(
{"type":"crafting_shaped","pattern":["XX"],"key":{"X":{"item":"minecraft:wool","data":0}},
 "result":{"item":"minecraft:carpet","data":0,"count":3}}
)json";

[[nodiscard]] CraftingRegistry make_registry() {
    CraftingRegistry registry;
    for (const auto text : {kShapelessLog, kShapedSticks, kShapedTable, kShapedFurnace,
                            kShapedTorch, kShapedWhiteCarpet}) {
        const auto rc = registry.load_json(text);
        CYANE_CHECK(rc.has_value());
        if (!rc) {
            break;
        }
    }
    return registry;
}

[[nodiscard]] std::array<ItemStack, 9> grid_of(
    std::initializer_list<std::pair<int, ItemStack>> cells) {
    std::array<ItemStack, 9> grid{};
    for (const auto& [slot, stack] : cells) {
        grid[static_cast<std::size_t>(slot)] = stack;
    }
    return grid;
}

[[nodiscard]] ItemStack stack_of(std::int16_t id, std::int16_t damage = 0) {
    ItemStack s;
    s.id = id;
    s.count = 1;
    s.damage = damage;
    return s;
}
}  // namespace

CYANE_TEST(recipes_load_from_json) {
    const auto registry = make_registry();
    CYANE_CHECK_EQ(registry.size(), static_cast<std::size_t>(6));
}

CYANE_TEST(recipe_json_log_to_planks_shapeless) {
    const auto registry = make_registry();
    const auto grid = grid_of({{4, stack_of(kLog)}});
    const auto recipe = registry.find(grid, 3, 3);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kPlanks);
    CYANE_CHECK_EQ(static_cast<int>(recipe->result_count), 4);
}

CYANE_TEST(recipe_json_sticks_shaped_with_translation) {
    const auto registry = make_registry();
    // 竖直两块木板：左上、左下（图案可在网格内平移）
    const auto grid = grid_of({{0, stack_of(kPlanks)}, {3, stack_of(kPlanks)}});
    const auto recipe = registry.find(grid, 3, 3);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kStick);
    CYANE_CHECK_EQ(static_cast<int>(recipe->result_count), 4);
}

CYANE_TEST(recipe_json_shaped_rejects_wrong_orientation) {
    const auto registry = make_registry();
    // 横着两块木板不是木棍（竖直图案 + 镜像后仍是竖直）
    const auto grid = grid_of({{0, stack_of(kPlanks)}, {1, stack_of(kPlanks)}});
    const auto recipe = registry.find(grid, 3, 3);
    CYANE_CHECK(!recipe.has_value());
}

CYANE_TEST(recipe_json_crafting_table_2x2) {
    const auto registry = make_registry();
    const auto grid = grid_of({{0, stack_of(kPlanks)}, {1, stack_of(kPlanks)},
                               {3, stack_of(kPlanks)}, {4, stack_of(kPlanks)}});
    const auto recipe = registry.find(grid, 2, 2);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kCraftingTable);
}

CYANE_TEST(recipe_json_furnace_requires_ring) {
    const auto registry = make_registry();
    // 完整的 8 块圆石环 -> 熔炉
    const auto ring = grid_of({{0, stack_of(kCobblestone)}, {1, stack_of(kCobblestone)},
                               {2, stack_of(kCobblestone)}, {3, stack_of(kCobblestone)},
                               {5, stack_of(kCobblestone)}, {6, stack_of(kCobblestone)},
                               {7, stack_of(kCobblestone)}, {8, stack_of(kCobblestone)}});
    const auto recipe = registry.find(ring, 3, 3);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kFurnace);
    // 少一块 -> 不匹配
    auto missing = ring;
    missing[0] = ItemStack{};
    CYANE_CHECK(!registry.find(missing, 3, 3).has_value());
}

CYANE_TEST(recipe_json_torch_requires_coal_on_top) {
    const auto registry = make_registry();
    const auto good = grid_of({{0, stack_of(kCoal)}, {3, stack_of(kStick)}});
    const auto bad = grid_of({{0, stack_of(kStick)}, {3, stack_of(kCoal)}});
    const auto recipe = registry.find(good, 3, 3);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kTorch);
    CYANE_CHECK(!registry.find(bad, 3, 3).has_value());
}

CYANE_TEST(recipe_json_empty_grid_yields_nothing) {
    const auto registry = make_registry();
    const std::array<ItemStack, 9> grid{};
    CYANE_CHECK(!registry.find(grid, 3, 3).has_value());
}

CYANE_TEST(recipe_json_extra_items_fail_shaped) {
    const auto registry = make_registry();
    const auto grid = grid_of({{0, stack_of(kPlanks)}, {3, stack_of(kPlanks)},
                               {8, stack_of(kCobblestone)}});
    CYANE_CHECK(!registry.find(grid, 3, 3).has_value());
}

CYANE_TEST(recipe_json_ingredient_metadata_must_match) {
    const auto registry = make_registry();
    // data=0 的原料只接受白色羊毛
    const auto white = grid_of({{0, stack_of(kWool, kWhiteWool)},
                                {1, stack_of(kWool, kWhiteWool)}});
    CYANE_CHECK(registry.find(white, 3, 3).has_value());
    const auto red = grid_of({{0, stack_of(kWool, 14)}, {1, stack_of(kWool, 14)}});
    CYANE_CHECK(!registry.find(red, 3, 3).has_value());
}

CYANE_TEST(recipe_json_invalid_rejected) {
    CraftingRegistry registry;
    CYANE_CHECK(!registry.load_json(R"json({"type":"crafting_shaped"})json").has_value());
    CYANE_CHECK(!registry.load_json(R"json({"type":"nope"})json").has_value());
    CYANE_CHECK(!registry.load_json(R"json({"type":"crafting_shapeless","ingredients":[{"item":"minecraft:does_not_exist"}],"result":{"item":"minecraft:stick"}})json").has_value());
    CYANE_CHECK(!registry.load_json("not json").has_value());
}

CYANE_TEST(recipe_json_pattern_size_mismatch_rejected) {
    CraftingRegistry registry;
    // 4 行图案超出 3x3
    const auto rc = registry.load_json(
        R"json({"type":"crafting_shaped","pattern":["X","X","X","X"],"key":{"X":{"item":"minecraft:planks"}},"result":{"item":"minecraft:stick"}})json");
    CYANE_CHECK(!rc.has_value());
}

// 加载仓库内的真实资产（从原版 server.jar 提取的 432 条配方）
CYANE_TEST(recipes_load_from_vanilla_assets) {
    CraftingRegistry registry;
    const auto rc = registry.load_json_directory("assets/minecraft/recipes");
    CYANE_CHECK(rc.has_value());
    CYANE_CHECK_EQ(registry.size(), std::size_t{432});
    // 原版 CraftingManager：11 个动态配方后按 JSON 字典序注册
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:acacia_boat").value_or(-1), 11);
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:stick").value_or(-1), 393);
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:stone_pickaxe").value_or(-1), 400);
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:comparator").value_or(-1), 90);
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:repeater").value_or(-1), 370);
    CYANE_CHECK_EQ(registry.network_id_for("minecraft:wooden_door").value_or(-1), 425);
    CYANE_CHECK_EQ(registry.recipe_id_for_network(90).value_or(""), std::string{"minecraft:comparator"});
    CYANE_CHECK(!registry.network_id_for("minecraft:not_a_recipe").has_value());
}

CYANE_TEST(vanilla_stone_pickaxe_recipe_matches) {
    CraftingRegistry registry;
    const auto rc = registry.load_json_directory("assets/minecraft/recipes");
    CYANE_CHECK(rc.has_value());

    // 3 圆石在上排，两根木棍在下排中列
    constexpr std::int16_t kPickaxe = 274;  // stone_pickaxe
    const auto grid = grid_of({{0, stack_of(kCobblestone)},
                               {1, stack_of(kCobblestone)},
                               {2, stack_of(kCobblestone)},
                               {4, stack_of(kStick)},
                               {7, stack_of(kStick)}});
    const auto recipe = registry.find(grid, 3, 3);
    CYANE_CHECK(recipe.has_value());
    CYANE_CHECK_EQ(recipe->result_id, kPickaxe);
    CYANE_CHECK_EQ(recipe->id, std::string{"minecraft:stone_pickaxe"});
}
