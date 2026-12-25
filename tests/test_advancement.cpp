#include <filesystem>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

detail::EntityContext entity_of(std::string_view type, double x = 0.0, double y = 0.0,
                                double z = 0.0, std::int32_t dimension = 0) {
    detail::EntityContext entity;
    entity.type = type;
    entity.location.x = x;
    entity.location.y = y;
    entity.location.z = z;
    entity.location.has_position = true;
    entity.location.dimension = dimension;
    entity.location.has_dimension = true;
    return entity;
}

detail::LocationContext location_of(double x, double y, double z, std::int32_t dimension = 0) {
    detail::LocationContext location;
    location.x = x;
    location.y = y;
    location.z = z;
    location.has_position = true;
    location.dimension = dimension;
    location.has_dimension = true;
    return location;
}

const CriterionDefinition* asset_criterion(const VanillaAdvancementFixture& fixture,
                                           std::string_view advancement,
                                           std::string_view name) {
    const auto* definition = fixture.manager.find(advancement);
    if (definition == nullptr) return nullptr;
    const auto found = definition->criteria.find(std::string{name});
    return found == definition->criteria.end() ? nullptr : &found->second;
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

CYANE_TEST(advancement_enter_block_matcher_checks_block_and_state_properties) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* gateway =
        asset_criterion(fixture, "minecraft:end/enter_end_gateway", "entered_end_gateway");
    const auto* water =
        asset_criterion(fixture, "minecraft:recipes/transportation/boat", "entered_water");
    CYANE_CHECK(gateway != nullptr && water != nullptr);
    if (gateway == nullptr || water == nullptr) return;

    detail::EventContext event;
    event.block = 209;
    event.dimension = 1;
    event.x = 12;
    event.y = 64;
    event.z = -3;
    CYANE_CHECK(detail::trigger_matches(*gateway, event));
    event.block = 8;
    CYANE_CHECK(!detail::trigger_matches(*gateway, event));
    event.block = -1;
    CYANE_CHECK(!detail::trigger_matches(*gateway, event));

    // 1.12.2 注册表：8 = flowing_water、9 = water；条件 "minecraft:water" 只匹配 9
    event.block = 9;
    CYANE_CHECK(detail::trigger_matches(*water, event));
    event.block = 8;  // flowing_water 是独立方块，water 条件不匹配
    CYANE_CHECK(!detail::trigger_matches(*water, event));

    const auto wheat_state = criterion_from_conditions(
        "minecraft:enter_block", R"({"block":"minecraft:wheat","state":{"age":"0"}})");
    std::array<detail::BlockProperty, 1> age_zero{{{"age", "0"}}};
    std::array<detail::BlockProperty, 1> age_one{{{"age", "1"}}};
    event.block = 59;
    event.block_properties = age_zero;
    CYANE_CHECK(detail::trigger_matches(wheat_state, event));
    event.block_properties = age_one;
    CYANE_CHECK(!detail::trigger_matches(wheat_state, event));
    event.block_properties = {};
    CYANE_CHECK(!detail::trigger_matches(wheat_state, event));

    const auto empty_state = criterion_from_conditions(
        "minecraft:enter_block", R"({"block":"minecraft:wheat","state":{}})");
    CYANE_CHECK(detail::trigger_matches(empty_state, event));
    const auto state_without_block =
        criterion_from_conditions("minecraft:enter_block", R"({"state":{"age":"0"}})");
    CYANE_CHECK(!detail::trigger_matches(state_without_block, event));
    const auto unknown_property = criterion_from_conditions(
        "minecraft:enter_block",
        R"({"block":"minecraft:wheat","state":{"age":"0","stage":"1"}})");
    event.block_properties = age_zero;
    CYANE_CHECK(!detail::trigger_matches(unknown_property, event));
    const auto non_string_property = criterion_from_conditions(
        "minecraft:enter_block", R"({"block":"minecraft:wheat","state":{"age":0}})");
    CYANE_CHECK(!detail::trigger_matches(non_string_property, event));
    const auto unknown_block =
        criterion_from_conditions("minecraft:enter_block", R"({"block":"minecraft:not_a_block"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_block, event));
    const auto unknown_field = criterion_from_conditions(
        "minecraft:enter_block",
        R"({"block":"minecraft:wheat","location":{"dimension":"overworld"}})");
    CYANE_CHECK(!detail::trigger_matches(unknown_field, event));

    const auto any_block = criterion_from_conditions("minecraft:enter_block", "{}");
    CYANE_CHECK(detail::trigger_matches(any_block, event));
    event.block = -1;
    CYANE_CHECK(!detail::trigger_matches(any_block, event));
}

CYANE_TEST(advancement_consume_item_and_used_totem_item_predicates) {
    using cyane::item::ItemStack;
    const auto& fixture = vanilla_advancement_fixture();
    const auto* root = asset_criterion(fixture, "minecraft:husbandry/root", "consumed_item");
    const auto* apple_condition =
        asset_criterion(fixture, "minecraft:husbandry/balanced_diet", "apple");
    const auto* golden =
        asset_criterion(fixture, "minecraft:husbandry/balanced_diet", "golden_apple");
    const auto* enchanted_golden =
        asset_criterion(fixture, "minecraft:husbandry/balanced_diet", "enchanted_golden_apple");
    const auto* totem =
        asset_criterion(fixture, "minecraft:adventure/totem_of_undying", "used_totem");
    CYANE_CHECK(root != nullptr && apple_condition != nullptr && golden != nullptr &&
                enchanted_golden != nullptr && totem != nullptr);
    if (root == nullptr || apple_condition == nullptr || golden == nullptr ||
        enchanted_golden == nullptr || totem == nullptr) {
        return;
    }

    const ItemStack apple{260, 1, 0};
    const ItemStack bread{297, 1, 0};
    detail::EventContext event;
    CYANE_CHECK(!detail::trigger_matches(*root, event));
    event.item = &apple;
    CYANE_CHECK(detail::trigger_matches(*root, event));
    CYANE_CHECK(detail::trigger_matches(*apple_condition, event));
    event.item = &bread;
    CYANE_CHECK(!detail::trigger_matches(*apple_condition, event));

    const ItemStack golden_apple{322, 1, 0};
    const ItemStack enchanted_golden_apple{322, 1, 1};
    event.item = &golden_apple;
    CYANE_CHECK(detail::trigger_matches(*golden, event));
    CYANE_CHECK(!detail::trigger_matches(*enchanted_golden, event));
    event.item = &enchanted_golden_apple;
    CYANE_CHECK(!detail::trigger_matches(*golden, event));
    CYANE_CHECK(detail::trigger_matches(*enchanted_golden, event));

    const ItemStack totem_stack{449, 1, 0};
    event.item = &totem_stack;
    CYANE_CHECK(detail::trigger_matches(*totem, event));
    event.item = &apple;
    CYANE_CHECK(!detail::trigger_matches(*totem, event));
    event.item = nullptr;
    CYANE_CHECK(!detail::trigger_matches(*totem, event));

    event.item = &apple;
    const auto exact = criterion_from_conditions(
        "minecraft:consume_item", R"({"item":{"item":"minecraft:apple","count":1}})");
    CYANE_CHECK(detail::trigger_matches(exact, event));
    const auto unknown_item = criterion_from_conditions(
        "minecraft:consume_item", R"({"item":{"item":"minecraft:not_an_item"}})");
    CYANE_CHECK(!detail::trigger_matches(unknown_item, event));
    const auto unknown_field = criterion_from_conditions(
        "minecraft:consume_item",
        R"({"item":{"item":"minecraft:apple"},"biome":"minecraft:plains"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_field, event));
    const auto unsupported_predicate = criterion_from_conditions(
        "minecraft:consume_item", R"({"item":{"item":"minecraft:apple","enchantments":[]}})");
    CYANE_CHECK(!detail::trigger_matches(unsupported_predicate, event));
    const auto null_item_condition =
        criterion_from_conditions("minecraft:consume_item", R"({"item":null})");
    CYANE_CHECK(detail::trigger_matches(null_item_condition, event));
}

CYANE_TEST(advancement_item_durability_changed_matches_vanilla_durability_and_delta) {
    using cyane::item::ItemStack;
    const auto& fixture = vanilla_advancement_fixture();
    const auto* broke_hoe =
        asset_criterion(fixture, "minecraft:husbandry/break_diamond_hoe", "broke_hoe");
    CYANE_CHECK(broke_hoe != nullptr);
    if (broke_hoe == nullptr) return;

    detail::EventContext event;
    const ItemStack nearly_broken{293, 1, 1561};  // diamond_hoe maxDamage = 1561
    event.item = &nearly_broken;
    CYANE_CHECK(!detail::trigger_matches(*broke_hoe, event));  // 缺 new_item_damage
    event.new_item_damage = 1562;                              // durability = 1561 - 1562 = -1
    CYANE_CHECK(detail::trigger_matches(*broke_hoe, event));
    event.new_item_damage = 1561;  // durability = 0
    CYANE_CHECK(!detail::trigger_matches(*broke_hoe, event));

    const ItemStack iron_hoe{292, 1, 250};
    event.item = &iron_hoe;
    event.new_item_damage = 251;
    CYANE_CHECK(!detail::trigger_matches(*broke_hoe, event));

    const auto delta_exact = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:diamond_hoe"},"delta":-2})");
    const ItemStack before{293, 1, 100};
    event.item = &before;
    event.new_item_damage = 102;
    CYANE_CHECK(detail::trigger_matches(delta_exact, event));
    event.new_item_damage = 103;
    CYANE_CHECK(!detail::trigger_matches(delta_exact, event));

    const auto durability_range = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:diamond_hoe"},"durability":{"min":0,"max":10}})");
    event.new_item_damage = 1561;
    CYANE_CHECK(detail::trigger_matches(durability_range, event));
    event.new_item_damage = 1562;
    CYANE_CHECK(!detail::trigger_matches(durability_range, event));

    const ItemStack apple{260, 1, 0};
    event.item = &apple;
    event.new_item_damage = 0;
    const auto non_damageable = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:apple"},"durability":0})");
    CYANE_CHECK(!detail::trigger_matches(non_damageable, event));

    event.item = &before;
    event.new_item_damage = 102;
    const auto item_data = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:diamond_hoe","data":100},"delta":-2})");
    CYANE_CHECK(detail::trigger_matches(item_data, event));
    event.new_item_damage = 100;
    CYANE_CHECK(!detail::trigger_matches(item_data, event));  // delta = 0

    const auto delta_null = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:diamond_hoe"},"delta":null})");
    event.new_item_damage = 102;
    CYANE_CHECK(detail::trigger_matches(delta_null, event));
    const auto unknown_field = criterion_from_conditions(
        "minecraft:item_durability_changed",
        R"({"item":{"item":"minecraft:diamond_hoe"},"delta":-2,"level":1})");
    CYANE_CHECK(!detail::trigger_matches(unknown_field, event));
    event.new_item_damage.reset();
    CYANE_CHECK(!detail::trigger_matches(delta_exact, event));
    event.item = nullptr;
    CYANE_CHECK(!detail::trigger_matches(delta_exact, event));
}

CYANE_TEST(advancement_enchanted_brewed_beacon_trade_and_cure_matchers) {
    using cyane::item::ItemStack;
    const auto& fixture = vanilla_advancement_fixture();
    const auto* enchanted = asset_criterion(fixture, "minecraft:story/enchant_item", "enchanted_item");
    const auto* brewed = asset_criterion(fixture, "minecraft:nether/brew_potion", "potion");
    const auto* beacon = asset_criterion(fixture, "minecraft:nether/create_beacon", "beacon");
    const auto* full_beacon =
        asset_criterion(fixture, "minecraft:nether/create_full_beacon", "beacon");
    const auto* traded = asset_criterion(fixture, "minecraft:adventure/trade", "traded");
    const auto* cured =
        asset_criterion(fixture, "minecraft:story/cure_zombie_villager", "cured_zombie");
    CYANE_CHECK(enchanted != nullptr && brewed != nullptr && beacon != nullptr &&
                full_beacon != nullptr && traded != nullptr && cured != nullptr);
    if (enchanted == nullptr || brewed == nullptr || beacon == nullptr || full_beacon == nullptr ||
        traded == nullptr || cured == nullptr) {
        return;
    }

    detail::EventContext event;
    const ItemStack sword{276, 1, 0};
    event.item = &sword;
    CYANE_CHECK(!detail::trigger_matches(*enchanted, event));  // 缺 enchant_levels
    event.enchant_levels = 30;
    CYANE_CHECK(detail::trigger_matches(*enchanted, event));
    const auto enchanted_levels = criterion_from_conditions(
        "minecraft:enchanted_item",
        R"({"item":{"item":"minecraft:diamond_sword"},"levels":{"min":20}})");
    event.enchant_levels = 20;
    CYANE_CHECK(detail::trigger_matches(enchanted_levels, event));
    event.enchant_levels = 19;
    CYANE_CHECK(!detail::trigger_matches(enchanted_levels, event));
    event.enchant_levels = 30;
    const ItemStack apple{260, 1, 0};
    event.item = &apple;
    CYANE_CHECK(!detail::trigger_matches(enchanted_levels, event));
    const auto unknown_enchant_field = criterion_from_conditions(
        "minecraft:enchanted_item", R"({"item":{"item":"minecraft:diamond_sword"},"levels":1,"xp":1})");
    CYANE_CHECK(!detail::trigger_matches(unknown_enchant_field, event));

    event.potion = "minecraft:swiftness";
    CYANE_CHECK(detail::trigger_matches(*brewed, event));
    event.potion = {};
    CYANE_CHECK(!detail::trigger_matches(*brewed, event));
    event.potion = "minecraft:not_a_potion";
    CYANE_CHECK(!detail::trigger_matches(*brewed, event));
    event.potion = "minecraft:awkward";
    const auto swiftness =
        criterion_from_conditions("minecraft:brewed_potion", R"({"potion":"minecraft:swiftness"})");
    CYANE_CHECK(!detail::trigger_matches(swiftness, event));
    event.potion = "swiftness";
    CYANE_CHECK(detail::trigger_matches(swiftness, event));
    const auto unknown_potion = criterion_from_conditions(
        "minecraft:brewed_potion", R"({"potion":"minecraft:not_a_potion"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_potion, event));
    const auto unknown_potion_field = criterion_from_conditions(
        "minecraft:brewed_potion", R"({"potion":"minecraft:swiftness","effect":"speed"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_potion_field, event));
    const auto null_potion =
        criterion_from_conditions("minecraft:brewed_potion", R"({"potion":null})");
    CYANE_CHECK(!detail::trigger_matches(null_potion, event));

    event.beacon_level = 1;
    CYANE_CHECK(detail::trigger_matches(*beacon, event));
    CYANE_CHECK(!detail::trigger_matches(*full_beacon, event));
    event.beacon_level = 4;
    CYANE_CHECK(detail::trigger_matches(*beacon, event));
    CYANE_CHECK(detail::trigger_matches(*full_beacon, event));
    event.beacon_level = 0;
    CYANE_CHECK(!detail::trigger_matches(*beacon, event));
    event.beacon_level.reset();
    CYANE_CHECK(!detail::trigger_matches(*beacon, event));
    const auto level_range = criterion_from_conditions(
        "minecraft:construct_beacon", R"({"level":{"min":2,"max":3}})");
    event.beacon_level = 2;
    CYANE_CHECK(detail::trigger_matches(level_range, event));
    event.beacon_level = 4;
    CYANE_CHECK(!detail::trigger_matches(level_range, event));
    const auto unknown_beacon_field = criterion_from_conditions(
        "minecraft:construct_beacon", R"({"level":1,"radius":2})");
    CYANE_CHECK(!detail::trigger_matches(unknown_beacon_field, event));

    detail::EventContext trade_event;
    const ItemStack emerald{388, 1, 0};
    trade_event.item = &emerald;
    trade_event.villager = entity_of("minecraft:villager");
    CYANE_CHECK(detail::trigger_matches(*traded, trade_event));
    trade_event.villager.reset();
    CYANE_CHECK(!detail::trigger_matches(*traded, trade_event));
    trade_event.villager = entity_of("minecraft:villager");
    trade_event.item = nullptr;
    CYANE_CHECK(!detail::trigger_matches(*traded, trade_event));
    const auto trade_condition = criterion_from_conditions(
        "minecraft:villager_trade",
        R"({"villager":{"type":"minecraft:villager"},"item":{"item":"minecraft:emerald"}})");
    trade_event.item = &emerald;
    CYANE_CHECK(detail::trigger_matches(trade_condition, trade_event));
    trade_event.villager = entity_of("minecraft:zombie");
    CYANE_CHECK(!detail::trigger_matches(trade_condition, trade_event));
    trade_event.villager = entity_of("minecraft:villager");
    trade_event.item = &apple;
    CYANE_CHECK(!detail::trigger_matches(trade_condition, trade_event));
    const auto unknown_trade_field = criterion_from_conditions(
        "minecraft:villager_trade", R"({"item":{"item":"minecraft:emerald"},"profession":0})");
    trade_event.item = &emerald;
    CYANE_CHECK(!detail::trigger_matches(unknown_trade_field, trade_event));

    detail::EventContext cure_event;
    cure_event.zombie = entity_of("minecraft:zombie_villager");
    cure_event.villager = entity_of("minecraft:villager");
    CYANE_CHECK(detail::trigger_matches(*cured, cure_event));
    cure_event.villager.reset();
    CYANE_CHECK(!detail::trigger_matches(*cured, cure_event));
    cure_event.villager = entity_of("minecraft:villager");
    const auto cure_condition = criterion_from_conditions(
        "minecraft:cured_zombie_villager",
        R"({"zombie":{"type":"minecraft:zombie_villager"},"villager":{"type":"minecraft:villager"}})");
    CYANE_CHECK(detail::trigger_matches(cure_condition, cure_event));
    cure_event.zombie = entity_of("minecraft:zombie");
    CYANE_CHECK(!detail::trigger_matches(cure_condition, cure_event));
    const auto unknown_cure_field = criterion_from_conditions(
        "minecraft:cured_zombie_villager", R"({"zombie":{"type":"minecraft:zombie_villager"},"gold":1})");
    cure_event.zombie = entity_of("minecraft:zombie_villager");
    CYANE_CHECK(!detail::trigger_matches(unknown_cure_field, cure_event));
}

CYANE_TEST(advancement_bred_animals_tame_and_summoned_entity_predicates) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* bred_horse =
        asset_criterion(fixture, "minecraft:husbandry/bred_all_animals", "bred_horse");
    const auto* tame =
        asset_criterion(fixture, "minecraft:husbandry/tame_an_animal", "tamed_animal");
    const auto* wither = asset_criterion(fixture, "minecraft:nether/summon_wither", "summoned");
    const auto* golem =
        asset_criterion(fixture, "minecraft:adventure/summon_iron_golem", "summoned_golem");
    const auto* dragon =
        asset_criterion(fixture, "minecraft:end/respawn_dragon", "summoned_dragon");
    CYANE_CHECK(bred_horse != nullptr && tame != nullptr && wither != nullptr &&
                golem != nullptr && dragon != nullptr);
    if (bred_horse == nullptr || tame == nullptr || wither == nullptr || golem == nullptr ||
        dragon == nullptr) {
        return;
    }

    detail::EventContext event;
    event.parent = entity_of("minecraft:horse");
    event.partner = entity_of("minecraft:donkey");
    event.child = entity_of("minecraft:horse");
    CYANE_CHECK(detail::trigger_matches(*bred_horse, event));
    event.parent = entity_of("minecraft:cow");
    event.partner = entity_of("minecraft:donkey");
    CYANE_CHECK(!detail::trigger_matches(*bred_horse, event));
    event.partner = entity_of("minecraft:horse");
    CYANE_CHECK(detail::trigger_matches(*bred_horse, event));
    event.child.reset();
    CYANE_CHECK(!detail::trigger_matches(*bred_horse, event));

    const auto bred_pair = criterion_from_conditions(
        "minecraft:bred_animals",
        R"({"parent":{"type":"minecraft:cow"},"partner":{"type":"minecraft:mooshroom"},"child":{"type":"minecraft:cow"}})");
    event.parent = entity_of("minecraft:cow");
    event.partner = entity_of("minecraft:mooshroom");
    event.child = entity_of("minecraft:cow");
    CYANE_CHECK(detail::trigger_matches(bred_pair, event));
    event.parent = entity_of("minecraft:mooshroom");
    event.partner = entity_of("minecraft:cow");
    CYANE_CHECK(detail::trigger_matches(bred_pair, event));
    event.parent = entity_of("minecraft:cow");
    event.partner = entity_of("minecraft:cow");
    CYANE_CHECK(!detail::trigger_matches(bred_pair, event));
    event.partner = entity_of("minecraft:mooshroom");
    event.child = entity_of("minecraft:sheep");
    CYANE_CHECK(!detail::trigger_matches(bred_pair, event));
    const auto unknown_bred_field = criterion_from_conditions(
        "minecraft:bred_animals", R"({"parent":{"type":"minecraft:cow"},"owner":"me"})");
    event.parent = entity_of("minecraft:cow");
    event.partner = entity_of("minecraft:mooshroom");
    event.child = entity_of("minecraft:cow");
    CYANE_CHECK(!detail::trigger_matches(unknown_bred_field, event));

    event.entity = entity_of("minecraft:wolf");
    CYANE_CHECK(detail::trigger_matches(*tame, event));
    event.entity.reset();
    CYANE_CHECK(!detail::trigger_matches(*tame, event));
    const auto tame_wolf = criterion_from_conditions(
        "minecraft:tame_animal", R"({"entity":{"type":"minecraft:wolf"}})");
    event.entity = entity_of("minecraft:wolf");
    CYANE_CHECK(detail::trigger_matches(tame_wolf, event));
    event.entity = entity_of("minecraft:ocelot");
    CYANE_CHECK(!detail::trigger_matches(tame_wolf, event));

    event.entity = entity_of("minecraft:wither");
    CYANE_CHECK(detail::trigger_matches(*wither, event));
    event.entity = entity_of("minecraft:villager_golem");
    CYANE_CHECK(detail::trigger_matches(*golem, event));
    event.entity = entity_of("minecraft:ender_dragon");
    CYANE_CHECK(detail::trigger_matches(*dragon, event));
    event.entity = entity_of("minecraft:zombie");
    CYANE_CHECK(!detail::trigger_matches(*wither, event));
    event.entity.reset();
    CYANE_CHECK(!detail::trigger_matches(*wither, event));

    event.x = 0;
    event.y = 64;
    event.z = 0;
    const auto summoned_distance = criterion_from_conditions(
        "minecraft:summoned_entity",
        R"({"entity":{"type":"minecraft:wither","distance":{"horizontal":{"min":10}}}})");
    event.entity = entity_of("minecraft:wither", 20, 64, 0);
    CYANE_CHECK(detail::trigger_matches(summoned_distance, event));
    event.entity = entity_of("minecraft:wither", 5, 64, 0);
    CYANE_CHECK(!detail::trigger_matches(summoned_distance, event));
    detail::EntityContext unknown_position;
    unknown_position.type = "minecraft:wither";
    event.entity = unknown_position;
    CYANE_CHECK(!detail::trigger_matches(summoned_distance, event));
    const auto unknown_summon_field = criterion_from_conditions(
        "minecraft:summoned_entity",
        R"({"entity":{"type":"minecraft:wither"},"source":"pumpkin"})");
    event.entity = entity_of("minecraft:wither");
    CYANE_CHECK(!detail::trigger_matches(unknown_summon_field, event));
    const auto nbt_summon = criterion_from_conditions(
        "minecraft:summoned_entity", R"({"entity":{"type":"minecraft:wither","nbt":"{}"}})");
    CYANE_CHECK(!detail::trigger_matches(nbt_summon, event));

    const auto distance_axes = criterion_from_conditions(
        "minecraft:summoned_entity",
        R"({"entity":{"type":"minecraft:wither","distance":{"x":{"max":2},"y":{"min":0,"max":1},"z":{"max":2},"absolute":{"max":3}}}})");
    event.entity = entity_of("minecraft:wither", 1.5, 64.5, 1.0);
    CYANE_CHECK(detail::trigger_matches(distance_axes, event));
    event.entity = entity_of("minecraft:wither", 2.5, 64.5, 1.0);
    CYANE_CHECK(!detail::trigger_matches(distance_axes, event));

    const auto summoned_location = criterion_from_conditions(
        "minecraft:summoned_entity",
        R"({"entity":{"type":"minecraft:wither","location":{"dimension":"the_end","position":{"x":{"min":100}}}}})");
    event.entity = entity_of("minecraft:wither", 120, 64, 0, 1);
    CYANE_CHECK(detail::trigger_matches(summoned_location, event));
    event.entity = entity_of("minecraft:wither", 80, 64, 0, 1);
    CYANE_CHECK(!detail::trigger_matches(summoned_location, event));

    const auto summoned_effect = criterion_from_conditions(
        "minecraft:summoned_entity",
        R"({"entity":{"type":"minecraft:wither","effects":{"minecraft:wither":{"amplifier":{"min":1}}}}})");
    std::array<detail::EffectContext, 1> wither_effect{};
    wither_effect[0].id = "minecraft:wither";
    wither_effect[0].amplifier = 1;
    wither_effect[0].duration = 600;
    detail::EntityContext withered = entity_of("minecraft:wither");
    withered.effects = wither_effect;
    withered.has_effects = true;
    event.entity = withered;
    CYANE_CHECK(detail::trigger_matches(summoned_effect, event));
    wither_effect[0].amplifier = 0;
    event.entity = withered;
    CYANE_CHECK(!detail::trigger_matches(summoned_effect, event));
    withered.has_effects = false;
    event.entity = withered;
    CYANE_CHECK(!detail::trigger_matches(summoned_effect, event));
}

CYANE_TEST(advancement_killed_triggers_match_vanilla_combat_predicates) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* kill_mob =
        asset_criterion(fixture, "minecraft:adventure/kill_a_mob", "cave_spider");
    const auto* sniper =
        asset_criterion(fixture, "minecraft:adventure/sniper_duel", "killed_skeleton");
    const auto* return_to_sender =
        asset_criterion(fixture, "minecraft:nether/return_to_sender", "killed_ghast");
    const auto* uneasy =
        asset_criterion(fixture, "minecraft:nether/uneasy_alliance", "killed_ghast");
    const auto* killed_by =
        asset_criterion(fixture, "minecraft:adventure/root", "killed_by_something");
    const auto* killed_something =
        asset_criterion(fixture, "minecraft:adventure/root", "killed_something");
    CYANE_CHECK(kill_mob != nullptr && sniper != nullptr && return_to_sender != nullptr &&
                uneasy != nullptr && killed_by != nullptr && killed_something != nullptr);
    if (kill_mob == nullptr || sniper == nullptr || return_to_sender == nullptr ||
        uneasy == nullptr || killed_by == nullptr || killed_something == nullptr) {
        return;
    }

    detail::EventContext event;
    event.entity = entity_of("minecraft:cave_spider");
    event.killing_blow = detail::DamageSourceContext{};
    CYANE_CHECK(detail::trigger_matches(*kill_mob, event));
    CYANE_CHECK(detail::trigger_matches(*killed_something, event));
    CYANE_CHECK(detail::trigger_matches(*killed_by, event));
    event.entity = entity_of("minecraft:zombie");
    CYANE_CHECK(!detail::trigger_matches(*kill_mob, event));
    event.entity = entity_of("minecraft:cave_spider");
    event.killing_blow.reset();
    CYANE_CHECK(!detail::trigger_matches(*kill_mob, event));
    event.killing_blow = detail::DamageSourceContext{};
    event.entity.reset();
    CYANE_CHECK(!detail::trigger_matches(*kill_mob, event));

    event.x = 0;
    event.y = 64;
    event.z = 0;
    event.entity = entity_of("minecraft:skeleton", 100, 64, 0);
    detail::DamageSourceContext blow;
    blow.is_projectile = true;
    event.killing_blow = blow;
    CYANE_CHECK(detail::trigger_matches(*sniper, event));
    event.entity = entity_of("minecraft:skeleton", 49, 64, 0);
    CYANE_CHECK(!detail::trigger_matches(*sniper, event));
    event.entity = entity_of("minecraft:skeleton", 51, 64, 0);
    CYANE_CHECK(detail::trigger_matches(*sniper, event));
    event.entity = entity_of("minecraft:skeleton", 100, 64, 0);
    blow.is_projectile = false;
    event.killing_blow = blow;
    CYANE_CHECK(!detail::trigger_matches(*sniper, event));
    blow.is_projectile.reset();
    event.killing_blow = blow;
    CYANE_CHECK(!detail::trigger_matches(*sniper, event));

    event.entity = entity_of("minecraft:ghast", 10, 64, 0);
    detail::DamageSourceContext fireball;
    fireball.is_projectile = true;
    fireball.direct_entity = entity_of("minecraft:fireball");
    event.killing_blow = fireball;
    CYANE_CHECK(detail::trigger_matches(*return_to_sender, event));
    fireball.direct_entity = entity_of("minecraft:arrow");
    event.killing_blow = fireball;
    CYANE_CHECK(!detail::trigger_matches(*return_to_sender, event));
    fireball.direct_entity.reset();
    event.killing_blow = fireball;
    CYANE_CHECK(!detail::trigger_matches(*return_to_sender, event));

    event.entity = entity_of("minecraft:ghast", 0, 64, 0, 0);
    event.killing_blow = detail::DamageSourceContext{};
    CYANE_CHECK(detail::trigger_matches(*uneasy, event));
    event.entity = entity_of("minecraft:ghast", 0, 64, 0, -1);
    CYANE_CHECK(!detail::trigger_matches(*uneasy, event));

    const auto blast = criterion_from_conditions(
        "minecraft:player_killed_entity",
        R"({"entity":{"type":"minecraft:creeper"},"killing_blow":{"is_explosion":true,"bypasses_armor":true,"bypasses_invulnerability":true,"bypasses_magic":true,"is_fire":true,"is_magic":true,"source_entity":{"type":"minecraft:creeper"}}})");
    event.entity = entity_of("minecraft:creeper", 5, 64, 0);
    detail::DamageSourceContext blast_source;
    blast_source.is_explosion = true;
    blast_source.bypasses_armor = true;
    blast_source.bypasses_invulnerability = true;
    blast_source.bypasses_magic = true;
    blast_source.is_fire = true;
    blast_source.is_magic = true;
    blast_source.source_entity = entity_of("minecraft:creeper");
    event.killing_blow = blast_source;
    CYANE_CHECK(detail::trigger_matches(blast, event));
    blast_source.is_explosion = false;
    event.killing_blow = blast_source;
    CYANE_CHECK(!detail::trigger_matches(blast, event));
    blast_source.is_explosion = true;
    blast_source.source_entity = entity_of("minecraft:zombie");
    event.killing_blow = blast_source;
    CYANE_CHECK(!detail::trigger_matches(blast, event));

    const auto killed_by_zombie = criterion_from_conditions(
        "minecraft:entity_killed_player", R"({"entity":{"type":"minecraft:zombie"}})");
    event.entity = entity_of("minecraft:zombie", 3, 64, 0);
    event.killing_blow = blast_source;
    CYANE_CHECK(detail::trigger_matches(killed_by_zombie, event));
    event.entity = entity_of("minecraft:skeleton", 3, 64, 0);
    CYANE_CHECK(!detail::trigger_matches(killed_by_zombie, event));

    const auto unknown_entity_field = criterion_from_conditions(
        "minecraft:player_killed_entity", R"({"entity":{"type":"minecraft:zombie","foo":1}})");
    event.entity = entity_of("minecraft:zombie", 3, 64, 0);
    CYANE_CHECK(!detail::trigger_matches(unknown_entity_field, event));
    const auto unknown_blow_field = criterion_from_conditions(
        "minecraft:player_killed_entity", R"({"killing_blow":{"is_melee":true}})");
    CYANE_CHECK(!detail::trigger_matches(unknown_blow_field, event));
    const auto nbt_predicate = criterion_from_conditions(
        "minecraft:player_killed_entity", R"({"entity":{"type":"minecraft:zombie","nbt":"{}"}})");
    CYANE_CHECK(!detail::trigger_matches(nbt_predicate, event));
}

CYANE_TEST(advancement_hurt_triggers_match_vanilla_combat_predicates) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* shoot_arrow =
        asset_criterion(fixture, "minecraft:adventure/shoot_arrow", "shot_arrow");
    const auto* deflect =
        asset_criterion(fixture, "minecraft:story/deflect_arrow", "deflected_projectile");
    CYANE_CHECK(shoot_arrow != nullptr && deflect != nullptr);
    if (shoot_arrow == nullptr || deflect == nullptr) return;

    detail::EventContext event;
    detail::DamageContext damage;
    damage.type.is_projectile = true;
    damage.type.direct_entity = entity_of("minecraft:arrow");
    event.damage = damage;
    event.entity = entity_of("minecraft:zombie", 4, 64, 0);
    CYANE_CHECK(detail::trigger_matches(*shoot_arrow, event));

    damage.type.direct_entity = entity_of("minecraft:snowball");
    event.damage = damage;
    CYANE_CHECK(!detail::trigger_matches(*shoot_arrow, event));
    damage.type.is_projectile = false;
    damage.type.direct_entity = entity_of("minecraft:arrow");
    event.damage = damage;
    CYANE_CHECK(!detail::trigger_matches(*shoot_arrow, event));

    event.entity.reset();
    CYANE_CHECK(!detail::trigger_matches(*shoot_arrow, event));
    event.entity = entity_of("minecraft:zombie");
    event.damage.reset();
    CYANE_CHECK(!detail::trigger_matches(*shoot_arrow, event));

    detail::DamageContext blocked_damage;
    blocked_damage.type.is_projectile = true;
    blocked_damage.blocked = true;
    event.damage = blocked_damage;
    CYANE_CHECK(detail::trigger_matches(*deflect, event));
    blocked_damage.blocked = false;
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(*deflect, event));
    blocked_damage.blocked.reset();
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(*deflect, event));

    const auto full_damage = criterion_from_conditions(
        "minecraft:entity_hurt_player",
        R"({"damage":{"dealt":{"min":5,"max":8},"taken":{"max":2},"blocked":true,"source_entity":{"type":"minecraft:zombie"}}})");
    blocked_damage.blocked = true;
    blocked_damage.dealt = 6.0F;
    blocked_damage.taken = 2.0F;
    blocked_damage.source_entity = entity_of("minecraft:zombie");
    event.damage = blocked_damage;
    CYANE_CHECK(detail::trigger_matches(full_damage, event));
    blocked_damage.taken = 3.0F;
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(full_damage, event));
    blocked_damage.taken = 2.0F;
    blocked_damage.source_entity = entity_of("minecraft:skeleton");
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(full_damage, event));

    const auto hurt_entity = criterion_from_conditions(
        "minecraft:player_hurt_entity",
        R"({"entity":{"type":"minecraft:zombie"},"damage":{"dealt":{"min":3}}})");
    event.entity = entity_of("minecraft:zombie");
    blocked_damage.source_entity.reset();
    blocked_damage.dealt = 4.0F;
    event.damage = blocked_damage;
    CYANE_CHECK(detail::trigger_matches(hurt_entity, event));
    blocked_damage.dealt = 2.0F;
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(hurt_entity, event));
    event.entity = entity_of("minecraft:skeleton");
    blocked_damage.dealt = 4.0F;
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(hurt_entity, event));

    const auto unknown_damage_field = criterion_from_conditions(
        "minecraft:entity_hurt_player", R"({"damage":{"dealt":1,"amount":2}})");
    event.damage = blocked_damage;
    CYANE_CHECK(!detail::trigger_matches(unknown_damage_field, event));
    const auto unknown_source_field = criterion_from_conditions(
        "minecraft:entity_hurt_player",
        R"({"damage":{"type":{"is_projectile":true,"is_melee":true}}})");
    CYANE_CHECK(!detail::trigger_matches(unknown_source_field, event));
    const auto null_damage =
        criterion_from_conditions("minecraft:entity_hurt_player", R"({"damage":null})");
    CYANE_CHECK(detail::trigger_matches(null_damage, event));
}

CYANE_TEST(advancement_effects_changed_matches_vanilla_mob_effects_predicate) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* all_potions =
        asset_criterion(fixture, "minecraft:nether/all_potions", "all_effects");
    const auto* all_effects =
        asset_criterion(fixture, "minecraft:nether/all_effects", "all_effects");
    CYANE_CHECK(all_potions != nullptr && all_effects != nullptr);
    if (all_potions == nullptr || all_effects == nullptr) return;

    const auto build_effects = [](const CriterionDefinition& criterion,
                                  std::vector<detail::EffectContext>& storage) {
        const auto* map = criterion.conditions.get_object("effects");
        CYANE_CHECK(map != nullptr);
        if (map == nullptr) return;
        for (const auto& [key, unused] : map->as_object()) {
            (void)unused;
            detail::EffectContext effect;
            effect.id = key;
            effect.amplifier = 1;
            effect.duration = 200;
            effect.ambient = false;
            effect.visible = true;
            storage.push_back(effect);
        }
    };

    std::vector<detail::EffectContext> potion_effects;
    build_effects(*all_potions, potion_effects);
    detail::EventContext event;
    event.has_effects = true;
    event.effects = potion_effects;
    CYANE_CHECK_EQ(potion_effects.size(), std::size_t{11});
    CYANE_CHECK(detail::trigger_matches(*all_potions, event));
    CYANE_CHECK(!detail::trigger_matches(*all_effects, event));

    std::vector<detail::EffectContext> full_effects;
    build_effects(*all_effects, full_effects);
    CYANE_CHECK_EQ(full_effects.size(), std::size_t{20});
    event.effects = full_effects;
    CYANE_CHECK(detail::trigger_matches(*all_effects, event));
    CYANE_CHECK(detail::trigger_matches(*all_potions, event));
    // 去掉仅 all_effects 需要的 wither；JsonValue 对象是 unordered_map，不能依赖遍历顺序
    std::size_t wither_index = full_effects.size();
    for (std::size_t i = 0; i < full_effects.size(); ++i) {
        if (full_effects[i].id == "minecraft:wither") wither_index = i;
    }
    CYANE_CHECK(wither_index < full_effects.size());
    if (wither_index < full_effects.size()) {
        full_effects.erase(full_effects.begin() + static_cast<std::ptrdiff_t>(wither_index));
    }
    event.effects = full_effects;
    CYANE_CHECK(!detail::trigger_matches(*all_effects, event));
    CYANE_CHECK(detail::trigger_matches(*all_potions, event));

    const auto speed_condition = criterion_from_conditions(
        "minecraft:effects_changed",
        R"({"effects":{"minecraft:speed":{"amplifier":{"min":1},"duration":{"min":100},"ambient":false,"visible":true}}})");
    std::array<detail::EffectContext, 1> one{};
    one[0].id = "minecraft:speed";
    one[0].amplifier = 1;
    one[0].duration = 100;
    one[0].ambient = false;
    one[0].visible = true;
    event.effects = one;
    event.has_effects = true;
    CYANE_CHECK(detail::trigger_matches(speed_condition, event));
    one[0].amplifier = 0;
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    one[0].amplifier = 1;
    one[0].duration = 99;
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    one[0].duration = 100;
    one[0].ambient = true;
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    one[0].ambient = false;
    one[0].visible = false;
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    one[0].visible = true;
    one[0].id = "minecraft:slowness";
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    one[0].id = "minecraft:speed";
    event.effects = one;
    event.has_effects = false;
    CYANE_CHECK(!detail::trigger_matches(speed_condition, event));
    event.has_effects = true;

    const auto unknown_effect = criterion_from_conditions(
        "minecraft:effects_changed", R"({"effects":{"minecraft:made_up":{}}})");
    one[0].id = "minecraft:made_up";
    event.effects = one;
    CYANE_CHECK(!detail::trigger_matches(unknown_effect, event));
    one[0].id = "minecraft:speed";
    event.effects = one;
    const auto unknown_effect_field = criterion_from_conditions(
        "minecraft:effects_changed",
        R"({"effects":{"minecraft:speed":{"amplifier":1,"icon":true}}})");
    CYANE_CHECK(!detail::trigger_matches(unknown_effect_field, event));
    const auto unknown_effects_field = criterion_from_conditions(
        "minecraft:effects_changed",
        R"({"effects":{"minecraft:speed":{}},"biome":"minecraft:plains"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_effects_field, event));
}

CYANE_TEST(advancement_levitation_nether_travel_and_ender_eye_predicates) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* levitate = asset_criterion(fixture, "minecraft:end/levitate", "levitated");
    const auto* fast_travel =
        asset_criterion(fixture, "minecraft:nether/fast_travel", "travelled");
    CYANE_CHECK(levitate != nullptr && fast_travel != nullptr);
    if (levitate == nullptr || fast_travel == nullptr) return;

    detail::EventContext event;
    event.has_position = true;
    event.origin = location_of(0, 64, 0, 0);
    event.x = 0;
    event.y = 114;
    event.z = 0;
    event.duration = 40;
    CYANE_CHECK(detail::trigger_matches(*levitate, event));
    event.y = 113;
    CYANE_CHECK(!detail::trigger_matches(*levitate, event));
    event.y = 114;
    event.origin.reset();
    CYANE_CHECK(!detail::trigger_matches(*levitate, event));
    event.origin = location_of(0, 64, 0, 0);
    event.duration.reset();
    CYANE_CHECK(!detail::trigger_matches(*levitate, event));
    event.duration = 40;
    event.has_position = false;
    CYANE_CHECK(!detail::trigger_matches(*levitate, event));
    event.has_position = true;
    const auto levitate_duration = criterion_from_conditions(
        "minecraft:levitation", R"({"distance":{"y":{"min":50}},"duration":{"min":40}})");
    CYANE_CHECK(detail::trigger_matches(levitate_duration, event));
    event.duration = 39;
    CYANE_CHECK(!detail::trigger_matches(levitate_duration, event));
    const auto unknown_levitate_field = criterion_from_conditions(
        "minecraft:levitation", R"({"distance":{"y":{"min":50}},"duration":1,"x":1})");
    CYANE_CHECK(!detail::trigger_matches(unknown_levitate_field, event));

    detail::EventContext travel;
    travel.has_position = true;
    travel.origin = location_of(0, 64, 0, 0);
    travel.x = 7100;
    travel.y = 64;
    travel.z = 0;
    CYANE_CHECK(detail::trigger_matches(*fast_travel, travel));
    travel.x = 6999;
    CYANE_CHECK(!detail::trigger_matches(*fast_travel, travel));
    travel.x = 7100;
    travel.origin.reset();
    CYANE_CHECK(!detail::trigger_matches(*fast_travel, travel));
    travel.origin = location_of(0, 64, 0, 0);

    const auto nether_full = criterion_from_conditions(
        "minecraft:nether_travel",
        R"({"entered":{"biome":"minecraft:plains","position":{"x":{"max":10}}},"exited":{"dimension":"overworld","position":{"x":{"min":7000}}},"distance":{"horizontal":{"min":7000}}})");
    travel.origin = location_of(0, 64, 0, 0);
    travel.origin->biome = "minecraft:plains";
    travel.x = 7100;
    travel.dimension = 0;
    CYANE_CHECK(detail::trigger_matches(nether_full, travel));
    travel.origin->biome = "minecraft:desert";
    CYANE_CHECK(!detail::trigger_matches(nether_full, travel));
    travel.origin->biome = "minecraft:plains";
    travel.x = 6500;
    CYANE_CHECK(!detail::trigger_matches(nether_full, travel));
    const auto unknown_travel_field = criterion_from_conditions(
        "minecraft:nether_travel",
        R"({"distance":{"horizontal":{"min":7000}},"from":"overworld"})");
    travel.x = 7100;
    CYANE_CHECK(!detail::trigger_matches(unknown_travel_field, travel));

    detail::EventContext eye;
    eye.has_position = true;
    eye.origin = location_of(10, 64, 10, 0);
    eye.x = 0;
    eye.y = 64;
    eye.z = 0;
    const auto eye_range = criterion_from_conditions(
        "minecraft:used_ender_eye", R"({"distance":{"min":10,"max":15}})");
    CYANE_CHECK(detail::trigger_matches(eye_range, eye));
    const auto eye_far =
        criterion_from_conditions("minecraft:used_ender_eye", R"({"distance":{"min":15}})");
    CYANE_CHECK(!detail::trigger_matches(eye_far, eye));
    const auto eye_any = criterion_from_conditions("minecraft:used_ender_eye", "{}");
    CYANE_CHECK(detail::trigger_matches(eye_any, eye));
    eye.origin.reset();
    CYANE_CHECK(!detail::trigger_matches(eye_any, eye));
    eye.origin = location_of(10, 64, 10, 0);
    const auto unknown_eye_field = criterion_from_conditions(
        "minecraft:used_ender_eye", R"({"distance":10,"target":"stronghold"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_eye_field, eye));
}

CYANE_TEST(advancement_location_and_slept_in_bed_predicates) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* desert =
        asset_criterion(fixture, "minecraft:adventure/adventuring_time", "desert");
    const auto* fortress = asset_criterion(fixture, "minecraft:nether/find_fortress", "fortress");
    const auto* end_city = asset_criterion(fixture, "minecraft:end/find_end_city", "in_city");
    const auto* slept = asset_criterion(fixture, "minecraft:adventure/sleep_in_bed", "slept_in_bed");
    CYANE_CHECK(desert != nullptr && fortress != nullptr && end_city != nullptr &&
                slept != nullptr);
    if (desert == nullptr || fortress == nullptr || end_city == nullptr || slept == nullptr) {
        return;
    }

    detail::EventContext event;
    CYANE_CHECK(!detail::trigger_matches(*desert, event));  // 未提供玩家位置
    event.has_position = true;
    event.x = 30;
    event.y = 70;
    event.z = -40;
    event.dimension = 0;
    event.biome = "minecraft:desert";
    CYANE_CHECK(detail::trigger_matches(*desert, event));
    event.biome = "minecraft:plains";
    CYANE_CHECK(!detail::trigger_matches(*desert, event));
    event.biome = {};
    CYANE_CHECK(!detail::trigger_matches(*desert, event));

    std::array<std::string_view, 1> features{"Fortress"};
    event.features = features;
    CYANE_CHECK(detail::trigger_matches(*fortress, event));
    features[0] = "Stronghold";
    event.features = features;
    CYANE_CHECK(!detail::trigger_matches(*fortress, event));
    event.features = {};
    CYANE_CHECK(!detail::trigger_matches(*fortress, event));
    std::array<std::string_view, 1> city{"EndCity"};
    event.features = city;
    CYANE_CHECK(detail::trigger_matches(*end_city, event));

    const auto located = criterion_from_conditions(
        "minecraft:location",
        R"({"dimension":"the_nether","position":{"x":{"min":10,"max":20},"y":{"min":60},"z":0}})");
    event.features = {};
    event.dimension = -1;
    event.x = 15;
    event.y = 64;
    event.z = 0;
    CYANE_CHECK(detail::trigger_matches(located, event));
    event.x = 25;
    CYANE_CHECK(!detail::trigger_matches(located, event));
    event.x = 15;
    event.dimension = 0;
    CYANE_CHECK(!detail::trigger_matches(located, event));
    event.dimension = -1;
    const auto location_any = criterion_from_conditions("minecraft:location", "{}");
    CYANE_CHECK(detail::trigger_matches(location_any, event));
    event.has_position = false;
    CYANE_CHECK(!detail::trigger_matches(location_any, event));
    event.has_position = true;
    const auto unknown_location_field = criterion_from_conditions(
        "minecraft:location", R"({"biome":"minecraft:plains","structure":"Fortress"})");
    CYANE_CHECK(!detail::trigger_matches(unknown_location_field, event));
    const auto bad_position =
        criterion_from_conditions("minecraft:location", R"({"position":null})");
    CYANE_CHECK(!detail::trigger_matches(bad_position, event));
    const auto bad_feature = criterion_from_conditions("minecraft:location", R"({"feature":1})");
    CYANE_CHECK(!detail::trigger_matches(bad_feature, event));
    event.biome = "minecraft:plains";
    const auto bare_biome =
        criterion_from_conditions("minecraft:location", R"({"biome":"plains"})");
    CYANE_CHECK(detail::trigger_matches(bare_biome, event));
    event.biome = {};

    detail::EventContext sleep_event;
    CYANE_CHECK(!detail::trigger_matches(*slept, sleep_event));
    sleep_event.has_position = true;
    sleep_event.x = 5;
    sleep_event.y = 64;
    sleep_event.z = 5;
    sleep_event.dimension = 0;
    CYANE_CHECK(detail::trigger_matches(*slept, sleep_event));
    const auto sleep_high = criterion_from_conditions(
        "minecraft:slept_in_bed", R"({"position":{"y":{"min":60}}})");
    CYANE_CHECK(detail::trigger_matches(sleep_high, sleep_event));
    sleep_event.y = 59;
    CYANE_CHECK(!detail::trigger_matches(sleep_high, sleep_event));
}

CYANE_TEST(advancement_tick_impossible_unknown_and_schema_boundaries) {
    const auto& fixture = vanilla_advancement_fixture();
    const auto* impossible = asset_criterion(fixture, "minecraft:recipes/root", "impossible");
    CYANE_CHECK(impossible != nullptr);
    if (impossible == nullptr) return;

    detail::EventContext event;
    event.has_position = true;
    event.x = 1;
    event.y = 2;
    event.z = 3;
    CYANE_CHECK(!detail::trigger_matches(*impossible, event));

    const auto tick = criterion_from_conditions("minecraft:tick", "{}");
    CYANE_CHECK(detail::trigger_matches(tick, event));
    const auto tick_with_fields =
        criterion_from_conditions("minecraft:tick", R"({"biome":"minecraft:plains"})");
    CYANE_CHECK(!detail::trigger_matches(tick_with_fields, event));
    const auto unknown_trigger = criterion_from_conditions("minecraft:made_up_trigger", "{}");
    CYANE_CHECK(!detail::trigger_matches(unknown_trigger, event));

    const auto* entered_end = asset_criterion(fixture, "minecraft:end/root", "entered_end");
    CYANE_CHECK(entered_end != nullptr);
    if (entered_end != nullptr) {
        detail::EventContext dimension_event;
        dimension_event.from_dimension = 0;
        dimension_event.to_dimension = 1;
        CYANE_CHECK(detail::trigger_matches(*entered_end, dimension_event));
        dimension_event.to_dimension = -1;
        CYANE_CHECK(!detail::trigger_matches(*entered_end, dimension_event));
    }

    const auto array_conditions = JsonValue::parse("[]");
    CYANE_CHECK(array_conditions.has_value());
    if (array_conditions) {
        const CriterionDefinition malformed{"minecraft:tick", *array_conditions};
        CYANE_CHECK(!detail::trigger_matches(malformed, event));
    }
}

CYANE_TEST(advancement_real_inventory_and_placed_block_conditions) {
    using cyane::item::ItemStack;
    const auto& fixture = vanilla_advancement_fixture();
    const auto* skull_condition =
        asset_criterion(fixture, "minecraft:nether/get_wither_skull", "wither_skull");
    const auto* table_condition =
        asset_criterion(fixture, "minecraft:story/root", "crafting_table");
    CYANE_CHECK(skull_condition != nullptr && table_condition != nullptr);
    if (skull_condition == nullptr || table_condition == nullptr) return;

    std::array<ItemStack, kVanillaPlayerInventorySlotCount> inventory{};
    inventory[0] = ItemStack{397, 1, 1};
    detail::EventContext event;
    event.inventory = inventory;
    CYANE_CHECK(detail::trigger_matches(*skull_condition, event));
    CYANE_CHECK(!detail::trigger_matches(*table_condition, event));
    inventory[1] = ItemStack{58, 1, 0};
    event.inventory = inventory;
    CYANE_CHECK(detail::trigger_matches(*table_condition, event));

    detail::EventContext placed;
    placed.block = 59;
    placed.dimension = 0;
    placed.x = 4;
    placed.y = 64;
    placed.z = -2;
    const ItemStack seeds{295, 1, 0};
    placed.placed_item = &seeds;
    const auto placed_state = criterion_from_conditions(
        "minecraft:placed_block", R"({"block":"minecraft:wheat","state":{"age":"0"}})");
    CYANE_CHECK(!detail::trigger_matches(placed_state, placed));
    std::array<detail::BlockProperty, 1> age_zero{{{"age", "0"}}};
    placed.block_properties = age_zero;
    CYANE_CHECK(detail::trigger_matches(placed_state, placed));
    const auto placed_unknown_state = criterion_from_conditions(
        "minecraft:placed_block",
        R"({"block":"minecraft:wheat","state":{"age":"0","stage":"1"}})");
    CYANE_CHECK(!detail::trigger_matches(placed_unknown_state, placed));
    const auto placed_empty_state = criterion_from_conditions(
        "minecraft:placed_block", R"({"block":"minecraft:wheat","state":{}})");
    placed.block_properties = {};
    CYANE_CHECK(detail::trigger_matches(placed_empty_state, placed));
}
