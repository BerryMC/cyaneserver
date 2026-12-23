#include <array>
#include <cstdint>
#include <limits>
#include <string_view>

#include "cyane/game/game_rule_effects.hpp"
#include "test_framework.hpp"

using namespace cyane::game::game_rule_effects;

CYANE_TEST(game_rule_metadata_matches_vanilla_1_12_2) {
    struct ExpectedRule {
        std::string_view name;
        RuleType type;
        std::string_view default_value;
    };
    static constexpr std::array expected{
        ExpectedRule{"doFireTick", RuleType::Boolean, "true"},
        ExpectedRule{"mobGriefing", RuleType::Boolean, "true"},
        ExpectedRule{"keepInventory", RuleType::Boolean, "false"},
        ExpectedRule{"doMobSpawning", RuleType::Boolean, "true"},
        ExpectedRule{"doMobLoot", RuleType::Boolean, "true"},
        ExpectedRule{"doTileDrops", RuleType::Boolean, "true"},
        ExpectedRule{"doEntityDrops", RuleType::Boolean, "true"},
        ExpectedRule{"commandBlockOutput", RuleType::Boolean, "true"},
        ExpectedRule{"naturalRegeneration", RuleType::Boolean, "true"},
        ExpectedRule{"doDaylightCycle", RuleType::Boolean, "true"},
        ExpectedRule{"logAdminCommands", RuleType::Boolean, "true"},
        ExpectedRule{"showDeathMessages", RuleType::Boolean, "true"},
        ExpectedRule{"randomTickSpeed", RuleType::Numerical, "3"},
        ExpectedRule{"sendCommandFeedback", RuleType::Boolean, "true"},
        ExpectedRule{"reducedDebugInfo", RuleType::Boolean, "false"},
        ExpectedRule{"spectatorsGenerateChunks", RuleType::Boolean, "true"},
        ExpectedRule{"spawnRadius", RuleType::Numerical, "10"},
        ExpectedRule{"disableElytraMovementCheck", RuleType::Boolean, "false"},
        ExpectedRule{"maxEntityCramming", RuleType::Numerical, "24"},
        ExpectedRule{"doWeatherCycle", RuleType::Boolean, "true"},
        ExpectedRule{"doLimitedCrafting", RuleType::Boolean, "false"},
        ExpectedRule{"maxCommandChainLength", RuleType::Numerical, "65536"},
        ExpectedRule{"announceAdvancements", RuleType::Boolean, "true"},
        ExpectedRule{"gameLoopFunction", RuleType::Function, "-"},
    };

    static_assert(kVanillaGameRuleCount == 24);
    CYANE_CHECK_EQ(kVanillaGameRuleCount, expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CYANE_CHECK_EQ(kVanillaGameRules[i].name, expected[i].name);
        CYANE_CHECK_EQ(kVanillaGameRules[i].type, expected[i].type);
        CYANE_CHECK_EQ(kVanillaGameRules[i].default_value, expected[i].default_value);
        CYANE_CHECK(!kVanillaGameRules[i].vanilla_call_sites.empty());
        CYANE_CHECK(find_rule_definition(expected[i].name) != nullptr);
    }

    CYANE_CHECK(is_boolean_rule("naturalRegeneration"));
    CYANE_CHECK(is_boolean_rule("announceAdvancements"));
    CYANE_CHECK(!is_boolean_rule("randomTickSpeed"));
    CYANE_CHECK(is_numerical_rule("maxCommandChainLength"));
    CYANE_CHECK(!is_numerical_rule("gameLoopFunction"));
    CYANE_CHECK(is_function_rule("gameLoopFunction"));
    CYANE_CHECK(!is_function_rule("commandBlockOutput"));
    CYANE_CHECK(find_rule_definition("notAVanillaRule") == nullptr);
}

CYANE_TEST(game_rule_metadata_marks_existing_and_unimplemented_wiring) {
    CYANE_CHECK_EQ(find_rule_definition("reducedDebugInfo")->project_wiring, ProjectWiring::Connected);
    CYANE_CHECK_EQ(find_rule_definition("doWeatherCycle")->project_wiring, ProjectWiring::Partial);
    CYANE_CHECK_EQ(find_rule_definition("doMobSpawning")->project_wiring, ProjectWiring::Partial);
    CYANE_CHECK_EQ(find_rule_definition("doTileDrops")->project_wiring, ProjectWiring::Partial);
    CYANE_CHECK_EQ(find_rule_definition("keepInventory")->project_wiring, ProjectWiring::Partial);
    CYANE_CHECK_EQ(find_rule_definition("mobGriefing")->project_wiring, ProjectWiring::Partial);
    CYANE_CHECK_EQ(find_rule_definition("doFireTick")->project_wiring, ProjectWiring::IntegrationRequired);
    CYANE_CHECK_EQ(find_rule_definition("naturalRegeneration")->project_wiring, ProjectWiring::DecisionOnly);
    CYANE_CHECK_EQ(find_rule_definition("showDeathMessages")->project_wiring, ProjectWiring::DecisionOnly);
    CYANE_CHECK(find_rule_definition("showDeathMessages")->wiring_note.find("Caller owns") != std::string_view::npos);
    CYANE_CHECK_EQ(find_rule_definition("gameLoopFunction")->project_wiring, ProjectWiring::DecisionOnly);
    CYANE_CHECK(find_rule_definition("doFireTick")->wiring_note.find("block state") != std::string_view::npos);
    CYANE_CHECK(find_rule_definition("announceAdvancements")->wiring_note.find("event") != std::string_view::npos);
}

CYANE_TEST(natural_regeneration_saturation_and_food_thresholds) {
    const auto before_saturation_tick = natural_regeneration_step(
        true, 20, 5.0F, true, 8, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(before_saturation_tick.branch, RegenerationBranch::Saturation);
    CYANE_CHECK_EQ(before_saturation_tick.next_food_timer, 9);
    CYANE_CHECK_EQ(before_saturation_tick.heal_amount, 0.0F);
    CYANE_CHECK_EQ(before_saturation_tick.exhaustion_to_add, 0.0F);

    const auto saturated = natural_regeneration_step(
        true, 20, 5.0F, true, 9, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(saturated.branch, RegenerationBranch::Saturation);
    CYANE_CHECK_EQ(saturated.next_food_timer, 0);
    CYANE_CHECK_NEAR(saturated.heal_amount, 5.0 / 6.0, 0.00001);
    CYANE_CHECK_EQ(saturated.exhaustion_to_add, 5.0F);

    const auto capped_saturation = natural_regeneration_step(
        true, 20, 9.0F, true, 9, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(capped_saturation.heal_amount, 1.0F);
    CYANE_CHECK_EQ(capped_saturation.exhaustion_to_add, 6.0F);

    const auto food_wait = natural_regeneration_step(
        true, 19, 0.0F, true, 78, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(food_wait.branch, RegenerationBranch::Food);
    CYANE_CHECK_EQ(food_wait.next_food_timer, 79);
    CYANE_CHECK_EQ(food_wait.heal_amount, 0.0F);

    const auto food_below_full_with_saturation = natural_regeneration_step(
        true, 19, 5.0F, true, 9, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(food_below_full_with_saturation.branch, RegenerationBranch::Food);
    CYANE_CHECK_EQ(food_below_full_with_saturation.next_food_timer, 10);
    CYANE_CHECK_EQ(food_below_full_with_saturation.heal_amount, 0.0F);

    const auto food_below_full_slow_heal = natural_regeneration_step(
        true, 19, 5.0F, true, 79, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(food_below_full_slow_heal.branch, RegenerationBranch::Food);
    CYANE_CHECK_EQ(food_below_full_slow_heal.next_food_timer, 0);
    CYANE_CHECK_EQ(food_below_full_slow_heal.heal_amount, 1.0F);
    CYANE_CHECK_EQ(food_below_full_slow_heal.exhaustion_to_add, 6.0F);

    const auto food_heal = natural_regeneration_step(
        true, 18, 0.0F, true, 79, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(food_heal.branch, RegenerationBranch::Food);
    CYANE_CHECK_EQ(food_heal.next_food_timer, 0);
    CYANE_CHECK_EQ(food_heal.heal_amount, 1.0F);
    CYANE_CHECK_EQ(food_heal.exhaustion_to_add, 6.0F);

    const auto full_health = natural_regeneration_step(
        true, 20, 0.0F, false, 17, 20.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(full_health.branch, RegenerationBranch::None);
    CYANE_CHECK_EQ(full_health.next_food_timer, 0);

    const auto disabled = natural_regeneration_step(
        false, 18, 0.0F, true, 33, 10.0F, cyane::world::EnumDifficulty::Normal);
    CYANE_CHECK_EQ(disabled.branch, RegenerationBranch::None);
    CYANE_CHECK_EQ(disabled.next_food_timer, 0);
}

CYANE_TEST(natural_regeneration_starvation_and_integer_timer_boundaries) {
    using cyane::world::EnumDifficulty;

    const auto normal_damage = natural_regeneration_step(
        false, 0, 0.0F, false, 79, 10.0F, EnumDifficulty::Normal);
    CYANE_CHECK_EQ(normal_damage.branch, RegenerationBranch::Starvation);
    CYANE_CHECK(normal_damage.apply_starvation_damage);
    CYANE_CHECK_EQ(normal_damage.next_food_timer, 0);

    const auto normal_floor = natural_regeneration_step(
        false, 0, 0.0F, false, 79, 1.0F, EnumDifficulty::Normal);
    CYANE_CHECK(!normal_floor.apply_starvation_damage);
    const auto easy_floor = natural_regeneration_step(
        false, 0, 0.0F, false, 79, 10.0F, EnumDifficulty::Easy);
    CYANE_CHECK(!easy_floor.apply_starvation_damage);
    const auto easy_above_ten = natural_regeneration_step(
        false, 0, 0.0F, false, 79, 10.01F, EnumDifficulty::Easy);
    CYANE_CHECK(easy_above_ten.apply_starvation_damage);
    const auto hard_floor = natural_regeneration_step(
        false, 0, 0.0F, false, 79, 0.0F, EnumDifficulty::Hard);
    CYANE_CHECK(hard_floor.apply_starvation_damage);

    const auto nonzero_food = natural_regeneration_step(
        true, -1, -1.0F, false, 0, 1.0F, EnumDifficulty::Peaceful);
    CYANE_CHECK_EQ(nonzero_food.branch, RegenerationBranch::Starvation);
    CYANE_CHECK(!nonzero_food.apply_starvation_damage);

    const auto overflow_timer = natural_regeneration_step(
        false, 0, 0.0F, false, std::numeric_limits<std::int32_t>::max(),
        20.0F, EnumDifficulty::Hard);
    CYANE_CHECK_EQ(overflow_timer.next_food_timer, std::numeric_limits<std::int32_t>::min());
    CYANE_CHECK(!overflow_timer.apply_starvation_damage);
}

CYANE_TEST(peaceful_natural_regeneration_uses_vanilla_tick_periods) {
    using cyane::world::EnumDifficulty;
    const auto both = peaceful_regeneration_step(true, EnumDifficulty::Peaceful, 20, 9.0F, 20.0F, 19);
    CYANE_CHECK(both.heal_one_health);
    CYANE_CHECK(both.add_one_food);

    const auto heal_only = peaceful_regeneration_step(true, EnumDifficulty::Peaceful, 40, 20.0F, 20.0F, 10);
    CYANE_CHECK(!heal_only.heal_one_health);
    CYANE_CHECK(heal_only.add_one_food);

    const auto neither = peaceful_regeneration_step(true, EnumDifficulty::Normal, 20, 9.0F, 20.0F, 19);
    CYANE_CHECK(!neither.heal_one_health);
    CYANE_CHECK(!neither.add_one_food);
    const auto disabled = peaceful_regeneration_step(false, EnumDifficulty::Peaceful, 20, 9.0F, 20.0F, 19);
    CYANE_CHECK(!disabled.heal_one_health);
    CYANE_CHECK(!disabled.add_one_food);
}

CYANE_TEST(daylight_cycle_and_sleep_skip_arithmetic) {
    CYANE_CHECK_EQ(daylight_time_after_tick(12000, true), std::int64_t{12001});
    CYANE_CHECK_EQ(daylight_time_after_tick(12000, false), std::int64_t{12000});
    CYANE_CHECK_EQ(daylight_time_after_tick(std::numeric_limits<std::int64_t>::max(), true),
                   std::numeric_limits<std::int64_t>::min());

    CYANE_CHECK(!sleep_skip_time(false, true, 12345).has_value());
    CYANE_CHECK(!sleep_skip_time(true, false, 12345).has_value());
    CYANE_CHECK_EQ(sleep_skip_time(true, true, 12345).value(), std::int64_t{24000});
    CYANE_CHECK_EQ(sleep_skip_time(true, true, 23999).value(), std::int64_t{24000});
    CYANE_CHECK_EQ(sleep_skip_time(true, true, -1).value(), std::int64_t{0});
}

CYANE_TEST(random_tick_speed_preserves_nonpositive_and_large_values) {
    CYANE_CHECK_EQ(random_tick_attempts(-1), std::size_t{0});
    CYANE_CHECK_EQ(random_tick_attempts(std::numeric_limits<std::int32_t>::min()), std::size_t{0});
    CYANE_CHECK_EQ(random_tick_attempts(0), std::size_t{0});
    CYANE_CHECK_EQ(random_tick_attempts(1), std::size_t{1});
    CYANE_CHECK_EQ(random_tick_attempts(3), std::size_t{3});
    CYANE_CHECK_EQ(random_tick_attempts(std::numeric_limits<std::int32_t>::max()),
                   static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()));
}

CYANE_TEST(entity_cramming_matches_neighbor_threshold_roll_and_damage) {
    CYANE_CHECK(!entity_cramming_roll_is_needed(24, 23));
    CYANE_CHECK(entity_cramming_roll_is_needed(24, 24));
    CYANE_CHECK(!entity_cramming_roll_is_needed(0, 100));
    CYANE_CHECK(!entity_cramming_roll_is_needed(-1, 100));

    CYANE_CHECK(!should_apply_entity_cramming(24, 24, 24, 1));
    CYANE_CHECK(!should_apply_entity_cramming(24, 23, 24, 0));
    CYANE_CHECK(!should_apply_entity_cramming(24, 24, 23, 0));
    CYANE_CHECK(!should_apply_entity_cramming(24, 24, 24, 4));
    CYANE_CHECK(should_apply_entity_cramming(24, 24, 24, 0));
    CYANE_CHECK_EQ(kEntityCrammingDamage, 6.0F);

    constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
    const auto max_count = static_cast<std::size_t>(maximum);
    CYANE_CHECK(entity_cramming_roll_is_needed(maximum, max_count));
    CYANE_CHECK(should_apply_entity_cramming(maximum, max_count, max_count, 0));
}

CYANE_TEST(mob_griefing_override_matches_forge_default_allow_deny) {
    CYANE_CHECK(mob_griefing_allowed(true));
    CYANE_CHECK(!mob_griefing_allowed(false));
    CYANE_CHECK(!mob_griefing_allowed(true, MobGriefingOverride::Deny));
    CYANE_CHECK(mob_griefing_allowed(false, MobGriefingOverride::Allow));
}

CYANE_TEST(weather_cycle_and_strength_boundary_decisions) {
    CYANE_CHECK(should_advance_weather_timers(true, false, true));
    CYANE_CHECK(!should_advance_weather_timers(false, false, true));
    CYANE_CHECK(!should_advance_weather_timers(true, true, true));
    CYANE_CHECK(!should_advance_weather_timers(true, false, false));
    CYANE_CHECK(should_reset_weather_after_sleep(true));
    CYANE_CHECK(!should_reset_weather_after_sleep(false));

    CYANE_CHECK_NEAR(weather_strength_after_tick(0.5F, true), 0.51, 0.000001);
    CYANE_CHECK_NEAR(weather_strength_after_tick(0.5F, false), 0.49, 0.000001);
    CYANE_CHECK_EQ(weather_strength_after_tick(1.0F, true), 1.0F);
    CYANE_CHECK_EQ(weather_strength_after_tick(0.0F, false), 0.0F);
    CYANE_CHECK_EQ(weather_strength_after_tick(-0.5F, false), 0.0F);
}

CYANE_TEST(advancement_announcement_requires_all_vanilla_predicates) {
    CYANE_CHECK(should_announce_advancement(true, true, true, true));
    CYANE_CHECK(!should_announce_advancement(false, true, true, true));
    CYANE_CHECK(!should_announce_advancement(true, false, true, true));
    CYANE_CHECK(!should_announce_advancement(true, true, false, true));
    CYANE_CHECK(!should_announce_advancement(true, true, true, false));
}

CYANE_TEST(command_feedback_and_admin_logging_follow_sender_flags) {
    CYANE_CHECK(command_block_base_feedback(false, false, false));
    CYANE_CHECK(command_block_base_feedback(false, true, false));
    CYANE_CHECK(!command_block_base_feedback(false, true, true));
    CYANE_CHECK(command_block_base_feedback(true, true, true));
    CYANE_CHECK(command_block_track_output_default(true));
    CYANE_CHECK(!command_block_track_output_default(false));

    CYANE_CHECK(should_send_command_result(true, false, false, 0, false));
    CYANE_CHECK(should_send_command_result(true, false, false, 2, false));
    CYANE_CHECK(!should_send_command_result(true, false, false, 1, false));
    CYANE_CHECK(should_send_command_result(false, false, false, 0, false) == false);
    CYANE_CHECK(!should_send_command_result(true, true, false, 0, false));
    CYANE_CHECK(should_send_command_result(false, true, true, 0, false));
    CYANE_CHECK(should_send_command_result(false, false, false, 1, true));

    CYANE_CHECK(should_log_admin_command(true, false));
    CYANE_CHECK(!should_log_admin_command(false, false));
    CYANE_CHECK(!should_log_admin_command(true, true));
}

CYANE_TEST(death_debug_inventory_and_experience_decisions) {
    CYANE_CHECK_EQ(reduced_debug_info_status(true), std::uint8_t{22});
    CYANE_CHECK_EQ(reduced_debug_info_status(false), std::uint8_t{23});

    CYANE_CHECK(should_drop_player_inventory(false, false));
    CYANE_CHECK(!should_drop_player_inventory(true, false));
    CYANE_CHECK(!should_drop_player_inventory(false, true));
    CYANE_CHECK(should_copy_player_inventory_on_respawn(true, false, false));
    CYANE_CHECK(should_copy_player_inventory_on_respawn(false, true, false));
    CYANE_CHECK(should_copy_player_inventory_on_respawn(false, false, true));
    CYANE_CHECK(!should_copy_player_inventory_on_respawn(false, false, false));
    CYANE_CHECK_EQ(player_experience_drop_points(true, false, 15), 0);
    CYANE_CHECK_EQ(player_experience_drop_points(false, true, 15), 0);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, 0), 0);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, 14), 98);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, 15), 100);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, std::numeric_limits<std::int32_t>::max()), 100);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, -1), -7);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, std::numeric_limits<std::int32_t>::min()),
                   std::numeric_limits<std::int32_t>::min());
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, 306'783'379), -2'147'483'643);
    CYANE_CHECK_EQ(player_experience_drop_points(false, false, 613'566'757), 3);
}

CYANE_TEST(mob_loot_and_experience_gates_match_vanilla_callers) {
    CYANE_CHECK(mob_loot_allowed(true, true));
    CYANE_CHECK(!mob_loot_allowed(false, true));
    CYANE_CHECK(!mob_loot_allowed(true, false));

    CYANE_CHECK(mob_experience_allowed(true, false, false, false));
    CYANE_CHECK(mob_experience_allowed(false, true, true, true));
    CYANE_CHECK(!mob_experience_allowed(false, false, true, true));
    CYANE_CHECK(!mob_experience_allowed(false, true, false, true));
    CYANE_CHECK(!mob_experience_allowed(false, true, true, false));

    CYANE_CHECK(block_item_drop_allowed(true, false, true, false));
    CYANE_CHECK(!block_item_drop_allowed(false, false, true, false));
    CYANE_CHECK(!block_item_drop_allowed(true, true, true, false));
    CYANE_CHECK(!block_item_drop_allowed(true, false, false, false));
    CYANE_CHECK(!block_item_drop_allowed(true, false, true, true));
    CYANE_CHECK(block_experience_drop_allowed(true, false));
    CYANE_CHECK(!block_experience_drop_allowed(false, false));
    CYANE_CHECK(!block_experience_drop_allowed(true, true));
    CYANE_CHECK(entity_drop_allowed(true, true));
    CYANE_CHECK(!entity_drop_allowed(false, true));
    CYANE_CHECK(!entity_drop_allowed(true, false));
}

CYANE_TEST(mob_spawn_and_spectator_chunk_gates) {
    CYANE_CHECK(should_run_world_mob_spawn_cycle(true, false));
    CYANE_CHECK(!should_run_world_mob_spawn_cycle(false, false));
    CYANE_CHECK(!should_run_world_mob_spawn_cycle(true, true));
    CYANE_CHECK(should_watch_chunk(true, false, false));
    CYANE_CHECK(should_watch_chunk(true, true, true));
    CYANE_CHECK(!should_watch_chunk(true, true, false));
    CYANE_CHECK(!should_watch_chunk(false, false, true));
}

CYANE_TEST(spawn_radius_clamps_and_randomizes_like_world_provider) {
    CYANE_CHECK_EQ(spawn_radius_value(true, -7), -7);
    CYANE_CHECK_EQ(spawn_radius_value(false, -7), 10);
    CYANE_CHECK_EQ(spawn_fuzz(-7), 0);
    CYANE_CHECK_EQ(spawn_fuzz(10), 10);

    const auto default_fuzz = player_randomized_spawn_fuzz(10, 20, false, false);
    CYANE_CHECK_EQ(default_fuzz.radius, 10);
    CYANE_CHECK(default_fuzz.randomize);
    const auto border_clamped = player_randomized_spawn_fuzz(10, 4, false, false);
    CYANE_CHECK_EQ(border_clamped.radius, 4);
    CYANE_CHECK(border_clamped.randomize);
    const auto edge_border = player_randomized_spawn_fuzz(10, 0, false, false);
    CYANE_CHECK_EQ(edge_border.radius, 0);
    CYANE_CHECK(!edge_border.randomize);
    const auto negative_border = player_randomized_spawn_fuzz(10, -1, false, false);
    CYANE_CHECK_EQ(negative_border.radius, 2);
    CYANE_CHECK(negative_border.randomize);
    const auto nether_fuzz = player_randomized_spawn_fuzz(10, 10, true, false);
    CYANE_CHECK_EQ(nether_fuzz.radius, 10);
    CYANE_CHECK(!nether_fuzz.randomize);
    const auto adventure_fuzz = player_randomized_spawn_fuzz(10, 10, false, true);
    CYANE_CHECK_EQ(adventure_fuzz.radius, 10);
    CYANE_CHECK(!adventure_fuzz.randomize);
    const auto negative_rule = player_randomized_spawn_fuzz(-1, 20, false, false);
    CYANE_CHECK_EQ(negative_rule.radius, 0);
    CYANE_CHECK(!negative_rule.randomize);

    CYANE_CHECK_EQ(spawn_fuzz_offset(4, 0), 2);
    CYANE_CHECK_EQ(spawn_fuzz_offset(4, 3), -1);
    CYANE_CHECK_EQ(spawn_fuzz_offset(0, 0), 0);
}

CYANE_TEST(elytra_movement_check_and_limited_crafting) {
    CYANE_CHECK(should_validate_elytra_movement(false, true, false));
    CYANE_CHECK(should_validate_elytra_movement(true, false, false));
    CYANE_CHECK(!should_validate_elytra_movement(true, true, false));
    CYANE_CHECK(!should_validate_elytra_movement(false, true, true));
    CYANE_CHECK(!should_validate_elytra_movement(true, false, true));

    CYANE_CHECK(crafting_output_allowed(true, false, false, false));
    CYANE_CHECK(crafting_output_allowed(true, true, true, false));
    CYANE_CHECK(crafting_output_allowed(true, false, true, true));
    CYANE_CHECK(!crafting_output_allowed(true, false, true, false));
    CYANE_CHECK(!crafting_output_allowed(false, true, false, true));
}

CYANE_TEST(command_block_and_function_chain_limits_are_distinct) {
    CYANE_CHECK_EQ(command_block_chain_budget(-1), std::size_t{0});
    CYANE_CHECK_EQ(command_block_chain_budget(0), std::size_t{0});
    CYANE_CHECK_EQ(command_block_chain_budget(1), std::size_t{1});
    CYANE_CHECK_EQ(command_block_chain_budget(65536), std::size_t{65536});
    CYANE_CHECK_EQ(command_block_chain_budget(std::numeric_limits<std::int32_t>::max()),
                   static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()));

    CYANE_CHECK(function_reentrant_queue_allowed(10, 9));
    CYANE_CHECK(!function_reentrant_queue_allowed(10, 10));
    CYANE_CHECK(!function_reentrant_queue_allowed(0, 0));
    CYANE_CHECK(!function_reentrant_queue_allowed(-1, 0));

    CYANE_CHECK_EQ(function_nested_enqueue_count(10, 3, 20).value(), std::uint64_t{7});
    CYANE_CHECK_EQ(function_nested_enqueue_count(10, 0, 8).value(), std::uint64_t{8});
    CYANE_CHECK_EQ(function_nested_enqueue_count(10, 10, 20).value(), std::uint64_t{0});
    CYANE_CHECK_EQ(function_nested_enqueue_count(-1, 0, 20).value(), std::uint64_t{0});
    CYANE_CHECK_EQ(function_nested_enqueue_count(10, 0, -1).value(), std::uint64_t{0});
    CYANE_CHECK_EQ(function_nested_enqueue_count(std::numeric_limits<std::int32_t>::max(), 0,
                                                  std::numeric_limits<std::int32_t>::max()).value(),
                   static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()));
    CYANE_CHECK_EQ(function_nested_enqueue_count(std::numeric_limits<std::int32_t>::min(), 1, 5).value(),
                   std::uint64_t{5});
    CYANE_CHECK(!function_nested_enqueue_count(std::numeric_limits<std::int32_t>::min(), 0,
                                                std::numeric_limits<std::int32_t>::max()).has_value());

    CYANE_CHECK(function_execution_budget_reached(0, 1));
    CYANE_CHECK(!function_execution_budget_reached(0, 0));
    CYANE_CHECK(!function_execution_budget_reached(-1, 0));
    CYANE_CHECK(function_execution_budget_reached(-1, 1));
    CYANE_CHECK(!function_execution_budget_reached(1, 0));
    CYANE_CHECK(function_execution_budget_reached(1, 1));

    CYANE_CHECK(!game_loop_function_id_changed("-", "-"));
    CYANE_CHECK(game_loop_function_id_changed("example:tick", "-"));
    CYANE_CHECK(!game_loop_function_id_changed("example:tick", "example:tick"));
}
