#include <filesystem>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/game/advancement.hpp"
#include "cyane/item/crafting.hpp"
#include "cyane/net/advancement_codec.hpp"
#include "test_framework.hpp"

using namespace cyane::game::advancement;
namespace advancement_codec = cyane::net::advancement_codec;
using cyane::ByteReader;
using cyane::ByteWriter;

namespace {

std::filesystem::path vanilla_advancement_directory() {
#ifdef CYANE_FIXTURE_DIR
    const auto project_assets = std::filesystem::path{CYANE_FIXTURE_DIR}.parent_path().parent_path().parent_path() /
                                kVanillaAdvancementsDirectory;
    if (std::filesystem::is_directory(project_assets)) return project_assets;
#endif
    auto directory = std::filesystem::current_path();
    for (int depth = 0; depth < 5 && !directory.empty(); ++depth) {
        const auto candidate = directory / kVanillaAdvancementsDirectory;
        if (std::filesystem::is_directory(candidate)) return candidate;
        const auto parent = directory.parent_path();
        if (parent == directory) break;
        directory = parent;
    }
    return std::filesystem::path{kVanillaAdvancementsDirectory};
}

struct VanillaAdvancementFixture {
    AdvancementManager manager;
    AdvancementLoadReport report;

    VanillaAdvancementFixture() : report{manager.load_directory(vanilla_advancement_directory())} {}
};

const VanillaAdvancementFixture& vanilla_advancement_fixture() {
    static const VanillaAdvancementFixture fixture;
    return fixture;
}

CriterionDefinition criterion_from_conditions(std::string trigger, std::string_view json) {
    const auto value = JsonValue::parse(json);
    return CriterionDefinition{std::move(trigger), value.value_or(JsonValue::make_object({}))};
}

cyane::item::ItemStack stack_of(std::int16_t id, std::uint8_t count = 1) {
    return cyane::item::ItemStack{id, count, 0};
}

}  // namespace

CYANE_TEST(advancement_announcement_chat_component_matches_vanilla) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* task = fixture.manager.find("minecraft:story/mine_stone");
    CYANE_CHECK(task != nullptr);
    if (task != nullptr) {
        const auto json = detail::advancement_announcement_json(*task, "Tester");
        CYANE_CHECK(!json.empty());
        const auto parsed = JsonValue::parse(json);
        CYANE_CHECK(parsed.has_value());
        if (parsed) {
            CYANE_CHECK_EQ(parsed->get_string("translate"),
                           std::string_view{"chat.type.advancement.task"});
            const auto* with = parsed->get_array("with");
            CYANE_CHECK(with != nullptr && with->size() == 2);
            if (with != nullptr && with->size() == 2) {
                CYANE_CHECK_EQ((*with)[0].get_string("text"), std::string_view{"Tester"});
                CYANE_CHECK_EQ((*with)[1].get_string("translate"),
                               std::string_view{"advancements.story.mine_stone.title"});
            }
        }
    }

    const auto* challenge = fixture.manager.find("minecraft:husbandry/bred_all_animals");
    CYANE_CHECK(challenge != nullptr);
    if (challenge != nullptr) {
        const auto parsed = JsonValue::parse(detail::advancement_announcement_json(*challenge, "Tester"));
        CYANE_CHECK(parsed.has_value());
        if (parsed) {
            CYANE_CHECK_EQ(parsed->get_string("translate"),
                           std::string_view{"chat.type.advancement.challenge"});
        }
    }

    const auto* root = fixture.manager.find("minecraft:story/root");
    CYANE_CHECK(root != nullptr);
    if (root != nullptr) {
        CYANE_CHECK(detail::advancement_announcement_json(*root, "Tester").empty());
    }

    const auto silent = parse_definition_json(
        "minecraft:test/silent",
        R"({"display":{"icon":{"item":"minecraft:stone"},"title":"Plain Title","description":"d","announce_to_chat":false},"criteria":{"x":{"trigger":"minecraft:tick"}}})");
    CYANE_CHECK(silent);
    if (silent) {
        CYANE_CHECK(detail::advancement_announcement_json(*silent.definition, "Tester").empty());
    }
}

CYANE_TEST(advancement_recipe_unlocked_matches_crafting_registry_ids) {
    cyane::item::CraftingRegistry registry;
    const auto recipes_dir = vanilla_advancement_directory().parent_path() / "recipes";
    const auto rc = registry.load_json_directory(recipes_dir);
    CYANE_CHECK(rc.has_value());
    CYANE_CHECK(registry.size() > 400);

    std::array<cyane::item::ItemStack, 9> grid{};
    grid[0] = stack_of(4);   // cobblestone
    grid[1] = stack_of(4);
    grid[2] = stack_of(4);
    grid[4] = stack_of(280);  // stick
    grid[7] = stack_of(280);
    const auto recipe = registry.find(grid, 3, 3);
    CYANE_CHECK(recipe.has_value());
    if (!recipe) return;
    CYANE_CHECK_EQ(recipe->id, std::string{"minecraft:stone_pickaxe"});

    const auto& fixture = vanilla_advancement_fixture();
    const auto* unlocked = fixture.manager.find("minecraft:recipes/tools/stone_pickaxe");
    CYANE_CHECK(unlocked != nullptr);
    if (unlocked == nullptr) return;
    CYANE_CHECK_EQ(unlocked->rewards.recipes.size(), std::size_t{1});
    CYANE_CHECK_EQ(unlocked->rewards.recipes[0], std::string{"minecraft:stone_pickaxe"});
    const auto criterion = unlocked->criteria.find("has_the_recipe");
    CYANE_CHECK(criterion != unlocked->criteria.end());
    detail::EventContext event;
    event.recipe = recipe->id;
    CYANE_CHECK(detail::trigger_matches(criterion->second, event));
}

CYANE_TEST(recipe_book_unlock_rewards_map_to_vanilla_recipe_ids) {
    const auto& fixture = vanilla_advancement_fixture();
    CYANE_CHECK(fixture.report.errors.empty());
    cyane::item::CraftingRegistry registry;
    const auto loaded =
        registry.load_json_directory(vanilla_advancement_directory().parent_path() / "recipes");
    CYANE_CHECK(loaded.has_value());
    CYANE_CHECK_EQ(registry.size(), std::size_t{432});
    std::set<std::string> unique_recipes;
    for (const auto& [id, definition] : fixture.manager.all()) {
        (void)id;
        for (const auto& recipe : definition.rewards.recipes) {
            const auto network_id = registry.network_id_for(recipe);
            CYANE_CHECK(network_id.has_value());
            if (network_id) {
                CYANE_CHECK(*network_id >= 11);
                unique_recipes.insert(recipe);
            }
        }
    }
    CYANE_CHECK_EQ(unique_recipes.size(), std::size_t{432});
}

CYANE_TEST(advancement_tree_layout_matches_vanilla_node_shape) {
    const auto& fixture = vanilla_advancement_fixture();
    CYANE_CHECK(fixture.report.errors.empty());
    std::map<std::string, std::set<std::pair<float, float>>> positions_by_root;
    std::map<std::string, int> count_by_root;
    int display_count = 0;
    for (const auto& [id, definition] : fixture.manager.all()) {
        if (!definition.display) {
            continue;
        }
        ++display_count;
        CYANE_CHECK(std::isfinite(definition.display->x));
        CYANE_CHECK(std::isfinite(definition.display->y));
        const auto* root = &definition;
        while (root->parent) {
            const auto* parent = fixture.manager.find(*root->parent);
            if (parent == nullptr) break;
            root = parent;
        }
        positions_by_root[root->id].emplace(definition.display->x, definition.display->y);
        ++count_by_root[root->id];
    }
    CYANE_CHECK_EQ(display_count, 55);
    CYANE_CHECK_EQ(positions_by_root.size(), std::size_t{5});
    for (const auto& [root, positions] : positions_by_root) {
        CYANE_CHECK_EQ(positions.size(), static_cast<std::size_t>(count_by_root[root]));
    }
    const auto* story_root = fixture.manager.find("minecraft:story/root");
    CYANE_CHECK(story_root != nullptr && story_root->display.has_value());
    CYANE_CHECK_EQ(story_root->display->x, 0.0F);
    const auto* mine_stone = fixture.manager.find("minecraft:story/mine_stone");
    CYANE_CHECK(mine_stone != nullptr && mine_stone->display.has_value());
    CYANE_CHECK_EQ(mine_stone->display->x, 1.0F);
}

CYANE_TEST(advancement_info_wire_encoding_matches_vanilla_layout) {
    using namespace cyane::game::advancement;
    AdvancementDefinition definition;
    definition.id = "minecraft:test/adv";
    definition.parent = "minecraft:story/root";
    DisplayDefinition display;
    display.icon = ItemIcon{"minecraft:stone", 1, std::nullopt};
    display.title = *cyane::core::JsonValue::parse(R"("Title")");
    display.description = *cyane::core::JsonValue::parse(R"({"translate":"desc"})");
    display.background = "minecraft:textures/gui/advancements/backgrounds/stone.png";
    display.frame = FrameType::Goal;
    display.show_toast = true;
    display.hidden = false;
    display.x = 1.5F;
    display.y = 2.0F;
    definition.display = std::move(display);
    definition.criteria.emplace("a", CriterionDefinition{"minecraft:inventory_changed", *cyane::core::JsonValue::parse("{}")});
    definition.criteria.emplace("b", CriterionDefinition{"minecraft:inventory_changed", *cyane::core::JsonValue::parse("{}")});
    definition.requirements = {{"a"}, {"b"}};

    AdvancementProgress progress;
    progress.update(definition);
    CYANE_CHECK(progress.grant_criterion("a", "2026-12-25 02:00:00 +0800"));
    CYANE_CHECK_EQ(advancement_codec::timestamp_millis("2026-12-25 02:00:00 +0800"), 1798135200000LL);
    CYANE_CHECK_EQ(advancement_codec::timestamp_millis("not-a-date"), 0LL);

    ByteWriter definition_bytes;
    advancement_codec::write_definition(definition_bytes, definition);
    ByteReader def_reader{definition_bytes.data()};
    CYANE_CHECK(def_reader.boolean().value_or(false));
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{"minecraft:story/root"});
    CYANE_CHECK(def_reader.boolean().value_or(false));
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{R"({"text":"Title"})"});
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{R"({"translate":"desc"})"});
    CYANE_CHECK_EQ(def_reader.i16().value_or(-1), 1);
    CYANE_CHECK_EQ(def_reader.u8().value_or(0), 1);
    CYANE_CHECK_EQ(def_reader.i16().value_or(-1), 1);
    CYANE_CHECK_EQ(def_reader.u8().value_or(1), 0);
    CYANE_CHECK_EQ(def_reader.varint().value_or(-1), 2);  // Goal
    CYANE_CHECK_EQ(def_reader.i32().value_or(-1), 3);     // background | show_toast
    CYANE_CHECK_EQ(def_reader.string().value_or(""),
                   std::string{"minecraft:textures/gui/advancements/backgrounds/stone.png"});
    CYANE_CHECK_EQ(def_reader.f32().value_or(0.0F), 1.5F);
    CYANE_CHECK_EQ(def_reader.f32().value_or(0.0F), 2.0F);
    CYANE_CHECK_EQ(def_reader.varint().value_or(-1), 2);
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{"a"});
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{"b"});
    CYANE_CHECK_EQ(def_reader.varint().value_or(-1), 2);
    CYANE_CHECK_EQ(def_reader.varint().value_or(-1), 1);
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{"a"});
    CYANE_CHECK_EQ(def_reader.varint().value_or(-1), 1);
    CYANE_CHECK_EQ(def_reader.string().value_or(""), std::string{"b"});
    CYANE_CHECK(def_reader.empty());

    ByteWriter progress_bytes;
    advancement_codec::write_progress(progress_bytes, progress);
    ByteReader progress_reader{progress_bytes.data()};
    CYANE_CHECK_EQ(progress_reader.varint().value_or(-1), 2);
    CYANE_CHECK_EQ(progress_reader.string().value_or(""), std::string{"a"});
    CYANE_CHECK(progress_reader.boolean().value_or(false));
    CYANE_CHECK_EQ(progress_reader.i64().value_or(0), 1798135200000LL);
    CYANE_CHECK_EQ(progress_reader.string().value_or(""), std::string{"b"});
    CYANE_CHECK(!progress_reader.boolean().value_or(true));
    CYANE_CHECK(progress_reader.empty());

    const std::array<const AdvancementDefinition*, 0> no_added{};
    const std::array<std::string_view, 1> removed{"minecraft:removed/adv"};
    const std::array<advancement_codec::ProgressEntry, 1> updates{
        advancement_codec::ProgressEntry{&definition, &progress}};
    ByteWriter info_bytes;
    advancement_codec::write_info(info_bytes, false, no_added, removed, updates);
    ByteReader info_reader{info_bytes.data()};
    CYANE_CHECK(!info_reader.boolean().value_or(true));
    CYANE_CHECK_EQ(info_reader.varint().value_or(-1), 0);
    CYANE_CHECK_EQ(info_reader.varint().value_or(-1), 1);
    CYANE_CHECK_EQ(info_reader.string().value_or(""), std::string{"minecraft:removed/adv"});
    CYANE_CHECK_EQ(info_reader.varint().value_or(-1), 1);
    CYANE_CHECK_EQ(info_reader.string().value_or(""), std::string{"minecraft:test/adv"});
    CYANE_CHECK_EQ(info_reader.varint().value_or(-1), 2);
    CYANE_CHECK_EQ(info_reader.string().value_or(""), std::string{"a"});
    CYANE_CHECK(info_reader.boolean().value_or(false));
    CYANE_CHECK_EQ(info_reader.i64().value_or(0), 1798135200000LL);
    CYANE_CHECK_EQ(info_reader.string().value_or(""), std::string{"b"});
    CYANE_CHECK(!info_reader.boolean().value_or(true));
    CYANE_CHECK(info_reader.empty());
}

CYANE_TEST(advancement_vanilla_assets_load_and_parse_representative_definitions) {
    const auto& fixture = vanilla_advancement_fixture();
    CYANE_CHECK_EQ(fixture.report.loaded, std::size_t{488});
    CYANE_CHECK_EQ(fixture.manager.size(), std::size_t{488});
    CYANE_CHECK(fixture.report.errors.empty());
    CYANE_CHECK(fixture.report.unknown_triggers.empty());

    const auto* story_root = fixture.manager.find("minecraft:story/root");
    CYANE_CHECK(story_root != nullptr);
    if (story_root != nullptr) {
        CYANE_CHECK(!story_root->parent.has_value());
        CYANE_CHECK(story_root->display.has_value());
        CYANE_CHECK_EQ(story_root->display->icon.item, std::string{"minecraft:grass"});
        CYANE_CHECK_EQ(story_root->display->background.value_or(""),
                       std::string{"minecraft:textures/gui/advancements/backgrounds/stone.png"});
        CYANE_CHECK(!story_root->display->show_toast);
        CYANE_CHECK(!story_root->display->announce_to_chat);
        CYANE_CHECK_EQ(story_root->criteria.at("crafting_table").trigger,
                       std::string{"minecraft:inventory_changed"});
    }

    const auto* nether_root = fixture.manager.find("minecraft:nether/root");
    const auto* dragon = fixture.manager.find("minecraft:end/kill_dragon");
    const auto* husbandry_root = fixture.manager.find("minecraft:husbandry/root");
    const auto* bred_all_animals = fixture.manager.find("minecraft:husbandry/bred_all_animals");
    CYANE_CHECK(nether_root != nullptr && nether_root->display.has_value());
    CYANE_CHECK(dragon != nullptr && dragon->parent == std::optional<std::string>{"minecraft:end/root"});
    CYANE_CHECK(husbandry_root != nullptr && husbandry_root->display.has_value());
    CYANE_CHECK(bred_all_animals != nullptr);
    if (bred_all_animals != nullptr && bred_all_animals->display.has_value()) {
        CYANE_CHECK_EQ(bred_all_animals->display->frame, FrameType::Challenge);
        CYANE_CHECK_EQ(bred_all_animals->rewards.experience, 100);
    }
}

CYANE_TEST(advancement_requirements_apply_vanilla_or_within_and_between_groups) {
    const auto parsed = parse_definition_json(
        "minecraft:test/requirements",
        R"({"criteria":{"a":{"trigger":"minecraft:impossible"},"b":{"trigger":"minecraft:tick"},"c":{"trigger":"minecraft:location"}},"requirements":[["a","b"],["c"]]})");
    CYANE_CHECK(parsed);
    if (!parsed) return;

    AdvancementProgress progress;
    progress.update(*parsed.definition);
    CYANE_CHECK(!progress.is_done());
    CYANE_CHECK_EQ(progress.completed_requirement_count(), std::size_t{0});
    CYANE_CHECK(progress.grant_criterion("b", "2017-09-18 12:00:00 +0000"));
    CYANE_CHECK(progress.grant_criterion("c", "2017-09-18 12:00:01 +0000"));
    CYANE_CHECK(progress.is_done());
    CYANE_CHECK_EQ(progress.completed_requirement_count(), std::size_t{2});
    CYANE_CHECK_EQ(progress.percent(), 1.0F);
    CYANE_CHECK(!progress.grant_criterion("b", "2017-09-18 12:00:02 +0000"));
    CYANE_CHECK(!progress.grant_criterion("missing", "2017-09-18 12:00:02 +0000"));
    CYANE_CHECK(progress.revoke_criterion("b"));
    CYANE_CHECK(!progress.is_done());

    const auto default_requirements = parse_definition_json(
        "minecraft:test/default_requirements",
        R"({"criteria":{"first":{"trigger":"minecraft:tick"},"second":{"trigger":"minecraft:tick"}}})");
    CYANE_CHECK(default_requirements);
    if (!default_requirements) return;
    CYANE_CHECK_EQ(default_requirements.definition->requirements.size(), std::size_t{2});
    AdvancementProgress all_required;
    all_required.update(*default_requirements.definition);
    CYANE_CHECK(all_required.grant_criterion("first", "2017-09-18 12:00:00 +0000"));
    CYANE_CHECK(!all_required.is_done());
    CYANE_CHECK(all_required.grant_criterion("second", "2017-09-18 12:00:01 +0000"));
    CYANE_CHECK(all_required.is_done());
}

CYANE_TEST(advancement_unknown_triggers_are_rejected_and_reported) {
    const auto parsed = parse_definition_json(
        "minecraft:test/unknown_trigger",
        R"({"criteria":{"x":{"trigger":"minecraft:made_up_trigger"}}})");
    CYANE_CHECK(!parsed);
    CYANE_CHECK_EQ(parsed.unknown_trigger, std::string{"minecraft:made_up_trigger"});
    CYANE_CHECK(is_vanilla_trigger("impossible"));
    CYANE_CHECK(is_vanilla_trigger("minecraft:inventory_changed"));
    CYANE_CHECK(is_vanilla_trigger("minecraft:nether_travel"));
    CYANE_CHECK(!is_vanilla_trigger("minecraft:made_up_trigger"));
}

CYANE_TEST(advancement_player_progress_persists_in_vanilla_json_shape) {
    const auto& fixture = vanilla_advancement_fixture();
    CYANE_CHECK_EQ(fixture.report.loaded, std::size_t{488});
    const auto* definition = fixture.manager.find("minecraft:story/root");
    CYANE_CHECK(definition != nullptr);
    if (definition == nullptr) return;

    PlayerAdvancements player;
    CYANE_CHECK(player.grant_criterion(*definition, "crafting_table", "2017-09-18 12:00:00 +0000"));
    CYANE_CHECK(!player.grant_criterion(*definition, "crafting_table", "2017-09-18 12:00:01 +0000"));
    const auto saved = player.to_json();
    CYANE_CHECK(saved.find("\"minecraft:story/root\"") != std::string::npos);
    CYANE_CHECK(saved.find("\"criteria\"") != std::string::npos);
    CYANE_CHECK(saved.find("\"done\": true") != std::string::npos);

    PlayerAdvancements loaded;
    std::string error;
    CYANE_CHECK(loaded.load_json(saved, fixture.manager, &error));
    CYANE_CHECK(error.empty());
    const auto* progress = loaded.find_progress("minecraft:story/root");
    CYANE_CHECK(progress != nullptr);
    if (progress != nullptr) {
        CYANE_CHECK(progress->is_done());
        CYANE_CHECK(progress->is_obtained("crafting_table"));
        CYANE_CHECK_EQ(progress->criteria().at("crafting_table").value(),
                       std::string{"2017-09-18 12:00:00 +0000"});
    }

    std::vector<std::string> ignored;
    CYANE_CHECK(loaded.load_json(
        R"({"minecraft:story/root":{"criteria":{"crafting_table":"2017-09-18 12:00:00 +0000"},"done":true},"minecraft:removed/old":{"criteria":{},"done":false}})",
        fixture.manager, &error, &ignored));
    CYANE_CHECK_EQ(ignored.size(), std::size_t{1});
    if (!ignored.empty()) CYANE_CHECK_EQ(ignored.front(), std::string{"minecraft:removed/old"});
}

CYANE_TEST(advancement_registry_contains_the_exact_vanilla_trigger_set) {
    CYANE_CHECK_EQ(kVanillaTriggerIds.size(), std::size_t{28});
    for (const auto id : kVanillaTriggerIds) {
        CYANE_CHECK(is_vanilla_trigger(id));
    }
}

CYANE_TEST(advancement_partial_progress_text_and_percent_match_requirements) {
    const auto parsed = parse_definition_json(
        "minecraft:test/progress",
        R"({"criteria":{"a":{"trigger":"minecraft:tick"},"b":{"trigger":"minecraft:tick"},"c":{"trigger":"minecraft:tick"}},"requirements":[["a","b"],["c"]]})");
    CYANE_CHECK(parsed);
    if (!parsed) return;

    AdvancementProgress progress;
    progress.update(*parsed.definition);
    CYANE_CHECK_EQ(progress.percent(), 0.0F);
    CYANE_CHECK_EQ(progress.progress_text().value_or(""), std::string{"0/2"});
    CYANE_CHECK(progress.grant_criterion("b", "2017-09-18 12:00:00 +0000"));
    CYANE_CHECK_EQ(progress.percent(), 0.5F);
    CYANE_CHECK_EQ(progress.progress_text().value_or(""), std::string{"1/2"});
    CYANE_CHECK(progress.grant_criterion("c", "2017-09-18 12:00:01 +0000"));
    CYANE_CHECK_EQ(progress.percent(), 1.0F);
}

CYANE_TEST(advancement_inventory_matcher_uses_vanilla_41_slots_and_predicates) {
    using cyane::item::ItemStack;
    std::array<ItemStack, kVanillaPlayerInventorySlotCount> inventory{};
    inventory[0] = ItemStack{265, 1, 0};

    detail::EventContext event;
    event.inventory = inventory;
    const auto slots = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"slots":{"occupied":{"min":1},"empty":{"min":40}}})");
    CYANE_CHECK(detail::trigger_matches(slots, event));

    std::array<ItemStack, 46> window_slots{};
    auto invalid_size_event = event;
    invalid_size_event.inventory = window_slots;
    CYANE_CHECK(!detail::trigger_matches(slots, invalid_size_event));

    std::array<ItemStack, kVanillaPlayerInventorySlotCount> empty_inventory{};
    auto empty_event = event;
    empty_event.inventory = empty_inventory;
    const auto exact_slots = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"slots":{"occupied":0,"empty":41}})");
    CYANE_CHECK(detail::trigger_matches(exact_slots, empty_event));
    const auto any_item = criterion_from_conditions(
        "minecraft:inventory_changed", R"({"items":[{}]})");
    CYANE_CHECK(!detail::trigger_matches(any_item, empty_event));

    const auto full_slots = criterion_from_conditions(
        "minecraft:inventory_changed", R"({"slots":{"full":{"min":0}}})");
    CYANE_CHECK(!detail::trigger_matches(full_slots, event));

    const auto multiple_predicates = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"items":[{"item":"minecraft:iron_ingot","count":{"min":1}},{"item":"minecraft:iron_ingot","count":1}]})");
    std::array<ItemStack, kVanillaPlayerInventorySlotCount> one_ingot{};
    one_ingot[20] = ItemStack{265, 1, 0};
    auto ingot_event = event;
    ingot_event.inventory = one_ingot;
    CYANE_CHECK(detail::trigger_matches(multiple_predicates, ingot_event));

    const auto enchantment_predicate = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"items":[{"item":"minecraft:iron_ingot","enchantments":[]}]})");
    CYANE_CHECK(!detail::trigger_matches(enchantment_predicate, ingot_event));
    const auto unsupported_count = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"items":[{"item":"minecraft:iron_ingot","count":{"min":1,"exact":1}}]})");
    CYANE_CHECK(!detail::trigger_matches(unsupported_count, ingot_event));
    const auto nbt_predicate = criterion_from_conditions(
        "minecraft:inventory_changed",
        R"({"items":[{"item":"minecraft:iron_ingot","nbt":{"foo":1}}]})");
    CYANE_CHECK(!detail::trigger_matches(nbt_predicate, ingot_event));
}

CYANE_TEST(advancement_placed_block_matcher_fails_closed_and_checks_position) {
    using cyane::item::ItemStack;
    detail::EventContext event;
    event.dimension = 0;
    event.block = 59;
    event.x = 4;
    event.y = 64;
    event.z = -2;
    const ItemStack seed_stack{295, 1, 0};
    event.placed_item = &seed_stack;

    const auto placed = criterion_from_conditions(
        "minecraft:placed_block",
        R"({"block":"minecraft:wheat","item":{"item":"minecraft:wheat_seeds","count":1},"location":{"dimension":"overworld","position":{"x":{"min":4,"max":4},"y":{"min":64},"z":-2}}})");
    CYANE_CHECK(detail::trigger_matches(placed, event));

    auto outside = event;
    outside.x = 5;
    CYANE_CHECK(!detail::trigger_matches(placed, outside));

    const auto state_condition = criterion_from_conditions(
        "minecraft:placed_block", R"({"block":"minecraft:wheat","state":{"age":"0"}})");
    CYANE_CHECK(!detail::trigger_matches(state_condition, event));
    const auto biome_condition = criterion_from_conditions(
        "minecraft:placed_block", R"({"block":"minecraft:wheat","location":{"biome":"minecraft:plains"}})");
    CYANE_CHECK(!detail::trigger_matches(biome_condition, event));
}

CYANE_TEST(advancement_dimension_and_recipe_matchers_reject_unknown_values) {
    detail::EventContext event;
    event.from_dimension = 0;
    event.to_dimension = -1;
    const auto changed = criterion_from_conditions(
        "minecraft:changed_dimension", R"({"from":"overworld","to":"the_nether"})");
    CYANE_CHECK(detail::trigger_matches(changed, event));
    event.to_dimension = 8;
    CYANE_CHECK(!detail::trigger_matches(changed, event));

    event.recipe = "wooden_pickaxe";
    const auto recipe = criterion_from_conditions(
        "minecraft:recipe_unlocked", R"({"recipe":"minecraft:wooden_pickaxe"})");
    CYANE_CHECK(detail::trigger_matches(recipe, event));
    event.recipe = "minecraft:unknown_recipe";
    CYANE_CHECK(!detail::trigger_matches(recipe, event));
}
