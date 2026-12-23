#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

#include "cyane/world/difficulty.hpp"

namespace cyane::game::game_rule_effects {

enum class RuleType : std::uint8_t { Boolean, Numerical, Function };
enum class ProjectWiring : std::uint8_t { Connected, Partial, DecisionOnly, IntegrationRequired };

struct RuleDefinition {
    std::string_view name;
    RuleType type;
    std::string_view default_value;
    std::string_view vanilla_call_sites;
    ProjectWiring project_wiring;
    std::string_view wiring_note;
};

inline constexpr std::array<RuleDefinition, 24> kVanillaGameRules{{
    {"doFireTick", RuleType::Boolean, "true",
     "BlockFire.updateTick; BlockStaticLiquid.updateTick; EntityLightningBolt.<init>/onUpdate",
     ProjectWiring::IntegrationRequired, "Requires world, block state, loaded-area, and fire-placement checks."},
    {"mobGriefing", RuleType::Boolean, "true",
     "ForgeEventFactory.getMobGriefingEvent; EntityCreeper.explode; EntityEnderman.AIPlaceBlock/AITakeBlock; "
     "EntitySilverfish.AIHideInStone.shouldExecute/AISummonSilverfish.updateTask; "
     "EntityDragon.destroyBlocksInAABB; "
     "EntityWither.attackEntityFrom/onLivingUpdate; EntityAIEatGrass.updateTask; EntityAIHarvestFarmland.shouldExecute; "
     "EntityRabbit.AIRaidFarm.shouldExecute; EntityEvoker.AIWololoSpell.shouldExecute; "
     "EntityLiving.onLivingUpdate; EntitySnowman.onLivingUpdate; Entity.canTrample; EntityAIBreakDoor.shouldExecute; "
     "EntityWitherSkull.onImpact; EntitySmallFireball.onImpact; EntityLargeFireball.onImpact",
     ProjectWiring::Partial, "Only the creeper explosion flag is currently wired in the project."},
    {"keepInventory", RuleType::Boolean, "false",
     "EntityPlayer.onDeath/getExperiencePoints; EntityPlayerMP.onDeath/copyFrom",
     ProjectWiring::Partial, "Player death inventory drops are wired; XP drops and respawn-copy semantics are separate."},
    {"doMobSpawning", RuleType::Boolean, "true",
     "WorldServer.tick; WorldServer.updateBlocks; BlockPortal.randomTick; EntityZombie.attackEntityFrom; "
     "EntityEnderPearl.onUpdate",
     ProjectWiring::Partial, "The natural mob-spawn cycle is wired; the other spawn gates are not."},
    {"doMobLoot", RuleType::Boolean, "true",
     "EntityLivingBase.onDeath/onDeathUpdate; EntityCreeper.onDeath/canDropSkulls; EntityAIMate.spawnBaby; "
     "EntityDragon.onDeathUpdate",
     ProjectWiring::Partial, "Mob loot and XP are gated in the current death path; vanilla caller-specific gates remain."},
    {"doTileDrops", RuleType::Boolean, "true",
     "Block.spawnAsEntity; Block.dropXpOnBlockBreak; BlockSilverfish.dropBlockAsItemWithChance",
     ProjectWiring::Partial, "Player block-break item drops are wired; other block-drop paths need their own checks."},
    {"doEntityDrops", RuleType::Boolean, "true",
     "EntityPainting.onBroken; EntityItemFrame.dropItemOrSelf; EntityFallingBlock.onUpdate; "
     "EntityMinecart.killMinecart; EntityMinecartContainer.killMinecart; EntityMinecartChest.killMinecart; "
     "EntityMinecartHopper.killMinecart; EntityMinecartFurnace.killMinecart; EntityMinecartTNT.killMinecart; "
     "EntityBoat.attackEntityFrom/updateMotion",
     ProjectWiring::DecisionOnly, "Pure gate provided; entity removal/drop spawning stays with each caller."},
    {"commandBlockOutput", RuleType::Boolean, "true",
     "CommandBlockBaseLogic.sendCommandFeedback; CommandExecuteAt.execute; AdvancementRewards.apply",
     ProjectWiring::DecisionOnly, "Pure feedback decisions provided; command-block/sender state is integration-owned."},
    {"naturalRegeneration", RuleType::Boolean, "true",
     "FoodStats.onUpdate; EntityPlayer.onLivingUpdate",
     ProjectWiring::DecisionOnly, "Pure food/Peaceful healing decisions provided; player and food state changes remain in callers."},
    {"doDaylightCycle", RuleType::Boolean, "true",
     "WorldServer.tick/wakeAllPlayers; WorldClient.tick; MinecraftServer.sendTimeUpdates; PlayerList.sendPacketToAllPlayersInDimension",
     ProjectWiring::Partial, "The normal server time increment is wired; sleep-skip and client update behavior are not."},
    {"logAdminCommands", RuleType::Boolean, "true",
     "ServerCommandManager.notifyListener",
     ProjectWiring::DecisionOnly, "Pure server-sender/log decision provided; logging and broadcast remain integration work."},
    {"showDeathMessages", RuleType::Boolean, "true",
     "EntityPlayerMP.onDeath; EntityTameable.onDeath",
      ProjectWiring::DecisionOnly, "Caller owns the rule check, team visibility, eligible recipients, and message delivery."},
    {"randomTickSpeed", RuleType::Numerical, "3",
     "WorldServer.updateBlocks",
     ProjectWiring::DecisionOnly, "Pure non-negative attempt count provided; chunk sections and RNG remain world-tick work."},
    {"sendCommandFeedback", RuleType::Boolean, "true",
     "MinecraftServer.sendCommandFeedback; ServerCommandManager.notifyListener; CommandGameMode.execute; "
     "BlockCommandBlock.onBlockPlacedBy",
     ProjectWiring::DecisionOnly, "Pure feedback decisions provided; sender type and command-block tracking are caller state."},
    {"reducedDebugInfo", RuleType::Boolean, "false",
     "PlayerList.initializeConnectionToPlayer; CommandGameRule.notifyGameRuleChange",
     ProjectWiring::Connected, "Join-game value and rule-change status are already wired."},
    {"spectatorsGenerateChunks", RuleType::Boolean, "true",
     "PlayerChunkMap.isPlayerWatchingChunk; NetHandlerPlayServer.processClientStatus",
     ProjectWiring::DecisionOnly, "Pure chunk-watch predicate provided; chunk loading is owned by PlayerChunkMap."},
    {"spawnRadius", RuleType::Numerical, "10",
     "MinecraftServer.getSpawnRadius; WorldType.getSpawnFuzz; WorldProvider.getRandomizedSpawnPoint",
     ProjectWiring::DecisionOnly, "Pure radius/border decisions provided; the EntityPlayerMP constructor's extra fuzz block is disabled."},
    {"disableElytraMovementCheck", RuleType::Boolean, "false",
     "NetHandlerPlayServer.processPlayer",
     ProjectWiring::DecisionOnly, "Pure moved-too-quickly gate provided; collision and teleport validation remain in the packet handler."},
    {"maxEntityCramming", RuleType::Numerical, "24",
     "EntityLivingBase.collideWithNearbyEntities",
     ProjectWiring::DecisionOnly, "Pure count/roll decision provided; entity query, RNG, and damage application remain caller work."},
    {"doWeatherCycle", RuleType::Boolean, "true",
     "World.updateWeatherBody; WorldServer.wakeAllPlayers",
     ProjectWiring::Partial, "Server weather timer changes are already gated; sleep reset and weather state are caller-owned."},
    {"doLimitedCrafting", RuleType::Boolean, "false",
     "Container.slotChangedCraftingGrid",
     ProjectWiring::DecisionOnly, "Pure recipe-output gate provided; recipe-book and inventory state remain caller-owned."},
    {"maxCommandChainLength", RuleType::Numerical, "65536",
     "BlockCommandBlock.executeChain; FunctionManager.getMaxCommandChainLength/execute; "
     "FunctionObject.FunctionEntry.execute",
     ProjectWiring::DecisionOnly, "Separate command-block and function-queue decisions provided; execution remains caller-owned."},
    {"announceAdvancements", RuleType::Boolean, "true",
     "PlayerAdvancements.grantCriterion",
     ProjectWiring::DecisionOnly, "Pure announce predicate provided; advancement completion/display and chat broadcast are event state."},
    {"gameLoopFunction", RuleType::Function, "-",
     "FunctionManager.update",
     ProjectWiring::DecisionOnly, "Pure id-change decision provided; resource-location parsing, lookup, and execution need FunctionManager; project stores this as String."},
}};

inline constexpr std::size_t kVanillaGameRuleCount = kVanillaGameRules.size();

[[nodiscard]] constexpr const RuleDefinition* find_rule_definition(std::string_view name) noexcept {
    for (const auto& rule : kVanillaGameRules) {
        if (rule.name == name) return &rule;
    }
    return nullptr;
}

[[nodiscard]] constexpr bool is_boolean_rule(std::string_view name) noexcept {
    const auto* rule = find_rule_definition(name);
    return rule != nullptr && rule->type == RuleType::Boolean;
}

[[nodiscard]] constexpr bool is_numerical_rule(std::string_view name) noexcept {
    const auto* rule = find_rule_definition(name);
    return rule != nullptr && rule->type == RuleType::Numerical;
}

[[nodiscard]] constexpr bool is_function_rule(std::string_view name) noexcept {
    const auto* rule = find_rule_definition(name);
    return rule != nullptr && rule->type == RuleType::Function;
}

[[nodiscard]] constexpr std::int32_t java_int_increment(std::int32_t value) noexcept {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(value) + std::uint32_t{1});
}

[[nodiscard]] constexpr std::int32_t java_int_subtract(std::int32_t left, std::int32_t right) noexcept {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(left) -
                                      std::bit_cast<std::uint32_t>(right));
}

[[nodiscard]] constexpr std::int32_t java_int_multiply(std::int32_t left, std::int32_t right) noexcept {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(left) *
                                      std::bit_cast<std::uint32_t>(right));
}

[[nodiscard]] constexpr std::int64_t java_long_add(std::int64_t value, std::int64_t delta) noexcept {
    return std::bit_cast<std::int64_t>(std::bit_cast<std::uint64_t>(value) +
                                      std::bit_cast<std::uint64_t>(delta));
}

[[nodiscard]] constexpr std::int64_t java_long_subtract(std::int64_t left, std::int64_t right) noexcept {
    return std::bit_cast<std::int64_t>(std::bit_cast<std::uint64_t>(left) -
                                      std::bit_cast<std::uint64_t>(right));
}

enum class RegenerationBranch : std::uint8_t { None, Saturation, Food, Starvation };

struct FoodTickDecision {
    RegenerationBranch branch{RegenerationBranch::None};
    std::int32_t next_food_timer{};
    float heal_amount{};
    float exhaustion_to_add{};
    bool apply_starvation_damage{};
};

[[nodiscard]] constexpr FoodTickDecision natural_regeneration_step(
    bool enabled, std::int32_t food_level, float saturation, bool should_heal,
    std::int32_t food_timer, float health, world::EnumDifficulty difficulty) noexcept {
    const bool saturation_regeneration = enabled && saturation > 0.0F && should_heal && food_level >= 20;
    const bool food_regeneration = enabled && food_level >= 18 && should_heal;
    const bool starvation = food_level <= 0;

    if (saturation_regeneration || food_regeneration || starvation) {
        const auto timer = java_int_increment(food_timer);
        const auto threshold = saturation_regeneration ? 10 : 80;
        if (timer >= threshold) {
            FoodTickDecision result{.branch = saturation_regeneration ? RegenerationBranch::Saturation
                                                                    : food_regeneration ? RegenerationBranch::Food
                                                                                        : RegenerationBranch::Starvation,
                                   .next_food_timer = 0};
            if (saturation_regeneration) {
                result.heal_amount = std::min(saturation, 6.0F) / 6.0F;
                result.exhaustion_to_add = std::min(saturation, 6.0F);
            } else if (food_regeneration) {
                result.heal_amount = 1.0F;
                result.exhaustion_to_add = 6.0F;
            } else {
                result.apply_starvation_damage = health > 10.0F || difficulty == world::EnumDifficulty::Hard ||
                                                 (health > 1.0F && difficulty == world::EnumDifficulty::Normal);
            }
            return result;
        }
        return {.branch = saturation_regeneration ? RegenerationBranch::Saturation
                                                  : food_regeneration ? RegenerationBranch::Food
                                                                      : RegenerationBranch::Starvation,
                .next_food_timer = timer};
    }

    return {.branch = RegenerationBranch::None, .next_food_timer = 0};
}

struct PeacefulRegenerationDecision {
    bool heal_one_health{};
    bool add_one_food{};
};

[[nodiscard]] constexpr PeacefulRegenerationDecision peaceful_regeneration_step(
    bool natural_regeneration, world::EnumDifficulty difficulty, std::int32_t ticks_existed,
    float health, float max_health, std::int32_t food_level) noexcept {
    if (!natural_regeneration || difficulty != world::EnumDifficulty::Peaceful) return {};
    return {.heal_one_health = health < max_health && ticks_existed % 20 == 0,
            .add_one_food = food_level < 20 && ticks_existed % 10 == 0};
}

[[nodiscard]] constexpr std::int64_t daylight_time_after_tick(std::int64_t world_time,
                                                               bool daylight_cycle) noexcept {
    return daylight_cycle ? java_long_add(world_time, 1) : world_time;
}

[[nodiscard]] constexpr std::optional<std::int64_t> sleep_skip_time(bool daylight_cycle,
                                                                     bool all_players_asleep,
                                                                     std::int64_t world_time) noexcept {
    if (!daylight_cycle || !all_players_asleep) return std::nullopt;
    const auto next_day = java_long_add(world_time, 24000);
    return java_long_subtract(next_day, next_day % 24000);
}

[[nodiscard]] constexpr std::size_t random_tick_attempts(std::int32_t random_tick_speed) noexcept {
    return random_tick_speed > 0 ? static_cast<std::size_t>(random_tick_speed) : 0;
}

[[nodiscard]] constexpr bool entity_cramming_roll_is_needed(std::int32_t max_entity_cramming,
                                                              std::size_t colliding_neighbors) noexcept {
    return max_entity_cramming > 0 && colliding_neighbors >= static_cast<std::size_t>(max_entity_cramming);
}

inline constexpr float kEntityCrammingDamage = 6.0F;

[[nodiscard]] constexpr bool should_apply_entity_cramming(std::int32_t max_entity_cramming,
                                                           std::size_t colliding_neighbors,
                                                           std::size_t non_riding_neighbors,
                                                           std::uint32_t next_int_4) noexcept {
    return next_int_4 < 4 && entity_cramming_roll_is_needed(max_entity_cramming, colliding_neighbors) &&
           next_int_4 == 0 && non_riding_neighbors >= static_cast<std::size_t>(max_entity_cramming);
}

enum class MobGriefingOverride : std::uint8_t { Default, Deny, Allow };

[[nodiscard]] constexpr bool mob_griefing_allowed(bool mob_griefing,
                                                   MobGriefingOverride event_override =
                                                       MobGriefingOverride::Default) noexcept {
    switch (event_override) {
        case MobGriefingOverride::Default: return mob_griefing;
        case MobGriefingOverride::Deny: return false;
        case MobGriefingOverride::Allow: return true;
    }
    return mob_griefing;
}

[[nodiscard]] constexpr bool should_advance_weather_timers(bool do_weather_cycle, bool is_remote,
                                                            bool has_sky_light) noexcept {
    return do_weather_cycle && !is_remote && has_sky_light;
}

[[nodiscard]] constexpr bool should_reset_weather_after_sleep(bool do_weather_cycle) noexcept {
    return do_weather_cycle;
}

[[nodiscard]] constexpr float weather_strength_after_tick(float current_strength, bool active) noexcept {
    const double delta = active ? 0.01 : -0.01;
    return static_cast<float>(std::clamp(static_cast<double>(current_strength) + delta, 0.0, 1.0));
}

[[nodiscard]] constexpr bool should_announce_advancement(bool announce_advancements,
                                                          bool newly_completed,
                                                          bool has_display,
                                                          bool display_announces_to_chat) noexcept {
    return announce_advancements && newly_completed && has_display && display_announces_to_chat;
}

[[nodiscard]] constexpr bool command_block_base_feedback(bool command_block_output,
                                                          bool server_available,
                                                          bool anvil_file_set) noexcept {
    return !server_available || !anvil_file_set || command_block_output;
}

[[nodiscard]] constexpr bool command_block_track_output_default(bool send_command_feedback) noexcept {
    return send_command_feedback;
}

[[nodiscard]] constexpr bool should_send_command_result(bool send_command_feedback,
                                                         bool is_command_block,
                                                         bool command_block_tracks_output,
                                                         std::int32_t flags,
                                                         bool is_server_sender) noexcept {
    const bool sender_feedback = is_command_block ? command_block_tracks_output : send_command_feedback;
    return (((flags & 1) != 1) && sender_feedback) || is_server_sender;
}

[[nodiscard]] constexpr bool should_log_admin_command(bool log_admin_commands,
                                                        bool is_server_sender) noexcept {
    return log_admin_commands && !is_server_sender;
}

[[nodiscard]] constexpr std::uint8_t reduced_debug_info_status(bool reduced_debug_info) noexcept {
    return reduced_debug_info ? std::uint8_t{22} : std::uint8_t{23};
}

[[nodiscard]] constexpr bool should_drop_player_inventory(bool keep_inventory,
                                                            bool is_spectator) noexcept {
    return !keep_inventory && !is_spectator;
}

[[nodiscard]] constexpr bool should_copy_player_inventory_on_respawn(bool keep_everything,
                                                                      bool keep_inventory,
                                                                      bool source_is_spectator) noexcept {
    return keep_everything || keep_inventory || source_is_spectator;
}

[[nodiscard]] constexpr std::int32_t player_experience_drop_points(bool keep_inventory,
                                                                    bool is_spectator,
                                                                    std::int32_t experience_level) noexcept {
    if (keep_inventory || is_spectator) return 0;
    const auto points = java_int_multiply(experience_level, 7);
    return points > 100 ? 100 : points;
}

[[nodiscard]] constexpr bool mob_loot_allowed(bool can_drop_loot, bool do_mob_loot) noexcept {
    return can_drop_loot && do_mob_loot;
}

[[nodiscard]] constexpr bool mob_experience_allowed(bool is_player, bool recently_hit,
                                                     bool can_drop_loot, bool do_mob_loot) noexcept {
    return is_player || (recently_hit && can_drop_loot && do_mob_loot);
}

[[nodiscard]] constexpr bool block_item_drop_allowed(bool do_tile_drops, bool is_remote,
                                                      bool stack_nonempty,
                                                      bool restoring_block_snapshots) noexcept {
    return !is_remote && stack_nonempty && do_tile_drops && !restoring_block_snapshots;
}

[[nodiscard]] constexpr bool block_experience_drop_allowed(bool do_tile_drops,
                                                             bool is_remote) noexcept {
    return !is_remote && do_tile_drops;
}

[[nodiscard]] constexpr bool entity_drop_allowed(bool do_entity_drops,
                                                 bool caller_allows_drop) noexcept {
    return do_entity_drops && caller_allows_drop;
}

[[nodiscard]] constexpr bool should_run_world_mob_spawn_cycle(bool do_mob_spawning,
                                                               bool debug_all_block_states) noexcept {
    return do_mob_spawning && !debug_all_block_states;
}

[[nodiscard]] constexpr bool should_watch_chunk(bool player_present, bool is_spectator,
                                                 bool spectators_generate_chunks) noexcept {
    return player_present && (!is_spectator || spectators_generate_chunks);
}

[[nodiscard]] constexpr std::int32_t spawn_radius_value(bool world_present,
                                                         std::int32_t rule_value) noexcept {
    return world_present ? rule_value : 10;
}

[[nodiscard]] constexpr std::int32_t spawn_fuzz(std::int32_t server_spawn_radius) noexcept {
    return std::max(0, server_spawn_radius);
}

struct RandomizedSpawnFuzz {
    std::int32_t radius{};
    bool randomize{};
};

[[nodiscard]] constexpr RandomizedSpawnFuzz player_randomized_spawn_fuzz(
    std::int32_t server_spawn_radius, std::int32_t border_distance,
    bool is_nether, bool is_adventure) noexcept {
    auto fuzz = spawn_fuzz(server_spawn_radius);
    if (border_distance < fuzz) fuzz = border_distance;
    if (is_nether || is_adventure || fuzz == 0) return {.radius = fuzz, .randomize = false};
    return {.radius = std::max(2, fuzz), .randomize = true};
}

[[nodiscard]] constexpr std::int32_t spawn_fuzz_offset(std::int32_t fuzz,
                                                        std::int32_t random_value) noexcept {
    return fuzz > 0 ? java_int_subtract(fuzz / 2, random_value) : 0;
}

[[nodiscard]] constexpr bool should_validate_elytra_movement(bool disable_elytra_movement_check,
                                                              bool is_elytra_flying,
                                                              bool invulnerable_dimension_change) noexcept {
    return !invulnerable_dimension_change && (!disable_elytra_movement_check || !is_elytra_flying);
}

[[nodiscard]] constexpr bool crafting_output_allowed(bool recipe_exists, bool recipe_is_dynamic,
                                                       bool do_limited_crafting,
                                                       bool recipe_unlocked) noexcept {
    return recipe_exists && (recipe_is_dynamic || !do_limited_crafting || recipe_unlocked);
}

[[nodiscard]] constexpr std::size_t command_block_chain_budget(std::int32_t max_command_chain_length) noexcept {
    return max_command_chain_length > 0 ? static_cast<std::size_t>(max_command_chain_length) : 0;
}

[[nodiscard]] constexpr bool function_reentrant_queue_allowed(std::int32_t max_command_chain_length,
                                                                std::int32_t pending_commands) noexcept {
    return pending_commands < max_command_chain_length;
}

[[nodiscard]] constexpr std::optional<std::uint64_t> function_nested_enqueue_count(
    std::int32_t max_command_chain_length, std::int32_t pending_commands,
    std::int32_t function_entries) noexcept {
    const auto room = java_int_subtract(max_command_chain_length, pending_commands);
    const auto requested = std::min(room, function_entries);
    // FunctionEntry wraps k=j-1 to INT_MAX when requested is INT_MIN, then indexes past the array.
    if (requested == std::numeric_limits<std::int32_t>::min()) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(std::max(requested, 0));
}

[[nodiscard]] constexpr bool function_execution_budget_reached(std::int32_t max_command_chain_length,
                                                                std::int32_t executed_commands) noexcept {
    return executed_commands > 0 && executed_commands >= max_command_chain_length;
}

[[nodiscard]] constexpr bool game_loop_function_id_changed(std::string_view configured_id,
                                                             std::string_view cached_id) noexcept {
    return configured_id != cached_id;
}

}  // namespace cyane::game::game_rule_effects
