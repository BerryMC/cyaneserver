#include "cyane/game/scoreboard.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "test_framework.hpp"

using namespace cyane;
using namespace cyane::game;

namespace nbt = cyane::world::nbt;

namespace {

template <typename Exception, typename Callable>
[[nodiscard]] bool throws(Callable&& callable) {
    try {
        callable();
    } catch (const Exception&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

[[nodiscard]] bool contains_name(const std::vector<std::string_view>& names, std::string_view wanted) {
    return std::ranges::find(names, wanted) != names.end();
}

[[nodiscard]] std::string_view nbt_text(const nbt::Value& compound, std::string_view key) {
    const nbt::Value* value = compound.find(key);
    if (value == nullptr) {
        return {};
    }
    return value->text().value_or(std::string_view{});
}

[[nodiscard]] std::int64_t nbt_scalar(const nbt::Value& compound, std::string_view key) {
    const nbt::Value* value = compound.find(key);
    return value != nullptr ? value->scalar().value_or(-1) : -1;
}

[[nodiscard]] nbt::Tag nbt_tag(const nbt::Value& compound, std::string_view key) {
    const nbt::Value* value = compound.find(key);
    return value != nullptr ? value->type : nbt::Tag::end;
}

[[nodiscard]] const nbt::List* nbt_list(const nbt::Value& compound, std::string_view key) {
    const nbt::Value* value = compound.find(key);
    return value != nullptr ? value->get_if<nbt::List>() : nullptr;
}

struct RecordingScoreboard final : Scoreboard {
    int objective_added{};
    int objective_removed{};
    int display_name_changed{};
    int score_updated{};
    int score_update_all{};
    int score_update_one{};
    int team_created{};
    int team_info_updated{};
    int team_removed{};
    std::string last_score_name;
    const ScoreObjective* last_objective{};

    void on_score_objective_added(ScoreObjective&) override { ++objective_added; }
    void on_objective_display_name_changed(ScoreObjective&) override { ++display_name_changed; }
    void on_score_objective_removed(ScoreObjective&) override { ++objective_removed; }
    void on_score_updated(Score&) override { ++score_updated; }
    void broadcast_score_update(std::string_view score_name) override {
        ++score_update_all;
        last_score_name = std::string{score_name};
    }
    void broadcast_score_update(std::string_view score_name, const ScoreObjective* objective) override {
        ++score_update_one;
        last_score_name = std::string{score_name};
        last_objective = objective;
    }
    void broadcast_team_created(ScorePlayerTeam&) override { ++team_created; }
    void broadcast_team_info_update(ScorePlayerTeam&) override { ++team_info_updated; }
    void broadcast_team_remove(ScorePlayerTeam&) override { ++team_removed; }
};

}  // namespace

CYANE_TEST(scoreboard_criteria_table) {
    // IScoreCriteria：普通 ScoreCriteria 可写
    CYANE_CHECK(!criteria_dummy().is_read_only());
    CYANE_CHECK(!criteria_trigger().is_read_only());
    CYANE_CHECK(!criteria_death_count().is_read_only());
    CYANE_CHECK(!criteria_player_kill_count().is_read_only());
    CYANE_CHECK(!criteria_total_kill_count().is_read_only());
    CYANE_CHECK(criteria_dummy().render_type() == RenderType::integer);
    CYANE_CHECK_EQ(criteria_dummy().name(), std::string_view{"dummy"});
    CYANE_CHECK_EQ(criteria_trigger().name(), std::string_view{"trigger"});
    CYANE_CHECK_EQ(criteria_death_count().name(), std::string_view{"deathCount"});
    CYANE_CHECK_EQ(criteria_player_kill_count().name(), std::string_view{"playerKillCount"});
    CYANE_CHECK_EQ(criteria_total_kill_count().name(), std::string_view{"totalKillCount"});

    // ScoreCriteriaHealth：只读 + hearts
    CYANE_CHECK(criteria_health().is_read_only());
    CYANE_CHECK(criteria_health().render_type() == RenderType::hearts);
    // ScoreCriteriaReadOnly：只读 + integer
    for (const Criteria* criteria : {&criteria_food(), &criteria_air(), &criteria_armor(), &criteria_xp(), &criteria_level()}) {
        CYANE_CHECK(criteria->is_read_only());
        CYANE_CHECK(criteria->render_type() == RenderType::integer);
    }
    CYANE_CHECK_EQ(criteria_food().name(), std::string_view{"food"});
    CYANE_CHECK_EQ(criteria_air().name(), std::string_view{"air"});
    CYANE_CHECK_EQ(criteria_armor().name(), std::string_view{"armor"});
    CYANE_CHECK_EQ(criteria_xp().name(), std::string_view{"xp"});
    CYANE_CHECK_EQ(criteria_level().name(), std::string_view{"level"});

    // ScoreCriteriaStat：名字即 StatBase.statId，可写
    const Criteria* stat = criteria_by_name("stat.mobKills");
    CYANE_CHECK(stat != nullptr);
    if (stat != nullptr) {
        CYANE_CHECK(!stat->is_read_only());
        CYANE_CHECK(stat->render_type() == RenderType::integer);
    }
    CYANE_CHECK(criteria_by_name("stat.notARealStat") == nullptr);
    CYANE_CHECK(criteria_by_name("") == nullptr);

    // ScoreCriteriaColored：teamkill.<color> / killedByTeam.<color>
    CYANE_CHECK_EQ(criteria_team_kill(12).name(), std::string_view{"teamkill.red"});
    CYANE_CHECK_EQ(criteria_killed_by_team(1).name(), std::string_view{"killedByTeam.dark_blue"});
    CYANE_CHECK(!criteria_team_kill(0).is_read_only());
    CYANE_CHECK(!criteria_killed_by_team(15).is_read_only());
    CYANE_CHECK(&criteria_team_kill(12) == criteria_by_name("teamkill.red"));
    CYANE_CHECK(&criteria_killed_by_team(15) == criteria_by_name("killedByTeam.white"));

    const auto names = criteria_names();
    CYANE_CHECK(contains_name(names, "dummy"));
    CYANE_CHECK(contains_name(names, "health"));
    CYANE_CHECK(contains_name(names, "stat.mobKills"));
    CYANE_CHECK(contains_name(names, "teamkill.black"));
    CYANE_CHECK(contains_name(names, "killedByTeam.white"));
    CYANE_CHECK(names.size() >= 93);  // 11 固定 + 16 + 16 + 50 stat.*
}

CYANE_TEST(scoreboard_criteria_registration) {
    CYANE_CHECK(criteria_by_name("stat.mineBlock.minecraft.stone") == nullptr);
    register_criteria(Criteria{"stat.mineBlock.minecraft.stone", false, RenderType::integer});
    const Criteria* registered = criteria_by_name("stat.mineBlock.minecraft.stone");
    CYANE_CHECK(registered != nullptr);
    // 原版 INSTANCES.put(name, this)：同名覆盖
    register_criteria(Criteria{"stat.mineBlock.minecraft.stone", true, RenderType::hearts});
    const Criteria* replaced = criteria_by_name("stat.mineBlock.minecraft.stone");
    CYANE_CHECK(replaced != nullptr);
    if (replaced != nullptr) {
        CYANE_CHECK(replaced != registered);
        CYANE_CHECK(replaced->is_read_only());
        CYANE_CHECK(replaced->render_type() == RenderType::hearts);
    }
}

CYANE_TEST(scoreboard_render_type_and_formatting) {
    CYANE_CHECK_EQ(render_type_name(RenderType::integer), std::string_view{"integer"});
    CYANE_CHECK_EQ(render_type_name(RenderType::hearts), std::string_view{"hearts"});
    CYANE_CHECK(render_type_by_name("hearts") == RenderType::hearts);
    CYANE_CHECK(render_type_by_name("integer") == RenderType::integer);
    CYANE_CHECK(render_type_by_name("bogus") == RenderType::integer);  // 原版 getByName 回落 INTEGER

    const TextFormattingInfo& dark_blue = text_formatting_info(TextFormatting::dark_blue);
    CYANE_CHECK_EQ(dark_blue.name, std::string_view{"DARK_BLUE"});
    CYANE_CHECK_EQ(dark_blue.friendly, std::string_view{"dark_blue"});
    CYANE_CHECK_EQ(dark_blue.code, '1');
    CYANE_CHECK_EQ(static_cast<int>(dark_blue.color_index), 1);
    CYANE_CHECK(!dark_blue.fancy);
    CYANE_CHECK_EQ(static_cast<int>(text_formatting_info(TextFormatting::reset).color_index), -1);
    CYANE_CHECK(text_formatting_info(TextFormatting::bold).fancy);

    // getValueByName：lowercaseAlpha 归一
    CYANE_CHECK(text_formatting_by_name("dark_blue") == TextFormatting::dark_blue);
    CYANE_CHECK(text_formatting_by_name("DARK_BLUE") == TextFormatting::dark_blue);
    CYANE_CHECK(text_formatting_by_name("darkblue") == TextFormatting::dark_blue);
    CYANE_CHECK(text_formatting_by_name("light_purple") == TextFormatting::light_purple);
    CYANE_CHECK(!text_formatting_by_name("nope").has_value());

    // fromColorIndex：负数 → RESET，越界 → null
    CYANE_CHECK(text_formatting_from_color_index(12) == TextFormatting::red);
    CYANE_CHECK(text_formatting_from_color_index(-1) == TextFormatting::reset);
    CYANE_CHECK(!text_formatting_from_color_index(16).has_value());

    // Team 枚举名与 id
    CYANE_CHECK_EQ(team_visibility_name(TeamVisibility::hide_for_other_teams), std::string_view{"hideForOtherTeams"});
    CYANE_CHECK_EQ(team_visibility_name(TeamVisibility::hide_for_own_team), std::string_view{"hideForOwnTeam"});
    CYANE_CHECK(team_visibility_by_name("never") == TeamVisibility::never);
    CYANE_CHECK(!team_visibility_by_name("Never").has_value());
    CYANE_CHECK_EQ(team_visibility_id(TeamVisibility::hide_for_own_team), 3);
    CYANE_CHECK_EQ(team_visibility_names().size(), std::size_t{4});
    CYANE_CHECK_EQ(collision_rule_name(CollisionRule::push_other_teams), std::string_view{"pushOtherTeams"});
    CYANE_CHECK_EQ(collision_rule_name(CollisionRule::push_own_team), std::string_view{"pushOwnTeam"});
    CYANE_CHECK(collision_rule_by_name("always") == CollisionRule::always);
    CYANE_CHECK(!collision_rule_by_name("bogus").has_value());
    CYANE_CHECK_EQ(collision_rule_id(CollisionRule::push_own_team), 3);
    CYANE_CHECK_EQ(collision_rule_names().size(), std::size_t{4});
}

CYANE_TEST(scoreboard_objectives) {
    Scoreboard board;
    CYANE_CHECK(board.get_objective("kills") == nullptr);

    ScoreObjective& kills = board.add_objective("kills", criteria_total_kill_count());
    CYANE_CHECK_EQ(kills.name(), std::string_view{"kills"});
    CYANE_CHECK_EQ(kills.display_name(), std::string_view{"kills"});  // 原版构造 displayName = name
    CYANE_CHECK(kills.criteria() == &criteria_total_kill_count());
    CYANE_CHECK(kills.render_type() == RenderType::integer);
    CYANE_CHECK(!kills.is_read_only());
    CYANE_CHECK(&kills.scoreboard() == &board);
    CYANE_CHECK(board.get_objective("kills") == &kills);

    // 同名拒绝（原版 IllegalArgumentException）
    CYANE_CHECK(throws<std::invalid_argument>([&] { (void)board.add_objective("kills", criteria_dummy()); }));
    // 名字超过 16 拒绝
    CYANE_CHECK(throws<std::invalid_argument>([&] { (void)board.add_objective("0123456789abcdefg", criteria_dummy()); }));
    // 16 字符合法
    ScoreObjective& longest = board.add_objective("0123456789abcdef", criteria_dummy());
    CYANE_CHECK(board.get_objective("0123456789abcdef") == &longest);

    kills.set_display_name("Total Kills");
    CYANE_CHECK_EQ(kills.display_name(), std::string_view{"Total Kills"});
    kills.set_render_type(RenderType::hearts);
    CYANE_CHECK(kills.render_type() == RenderType::hearts);

    ScoreObjective& health = board.add_objective("hp", criteria_health());
    CYANE_CHECK(health.is_read_only());
    CYANE_CHECK(health.render_type() == RenderType::hearts);

    // scoreObjectiveCriterias 索引
    const auto from_criteria = board.objectives_from_criteria(criteria_total_kill_count());
    CYANE_CHECK_EQ(from_criteria.size(), std::size_t{1});
    CYANE_CHECK(!from_criteria.empty() && from_criteria.front() == &kills);
    CYANE_CHECK(board.objectives_from_criteria(criteria_air()).empty());

    CYANE_CHECK_EQ(board.objectives().size(), std::size_t{3});
    const auto names = board.objective_names();
    CYANE_CHECK(contains_name(names, "kills"));
    CYANE_CHECK(contains_name(names, "hp"));
    CYANE_CHECK(contains_name(names, "0123456789abcdef"));

    // 原版 getObjectiveNames() 返回有分数的实体名（怪癖）
    CYANE_CHECK(board.get_objective_names().empty());
    (void)board.get_or_create_score("alice", &kills);
    CYANE_CHECK(contains_name(board.get_objective_names(), "alice"));
    CYANE_CHECK(!contains_name(board.get_objective_names(), "kills"));

    // removeObjective：清显示位、清 criteria 索引、清各实体分数，但保留外层实体键
    board.set_objective_in_display_slot(kDisplaySlotSidebar, &kills);
    board.remove_objective(kills);
    CYANE_CHECK(board.get_objective("kills") == nullptr);
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotSidebar) == nullptr);
    CYANE_CHECK(board.objectives_from_criteria(criteria_total_kill_count()).empty());
    CYANE_CHECK(board.scores_for_entity("alice").empty());
    CYANE_CHECK(board.scores().empty());
    CYANE_CHECK(contains_name(board.get_objective_names(), "alice"));
}

CYANE_TEST(scoreboard_scores) {
    Scoreboard board;
    ScoreObjective& points = board.add_objective("points", criteria_dummy());
    ScoreObjective& health = board.add_objective("health", criteria_health());

    CYANE_CHECK(board.get_score("alice", points) == nullptr);
    CYANE_CHECK(!board.entity_has_objective("alice", points));

    Score& alice = board.get_or_create_score("alice", &points);
    CYANE_CHECK_EQ(alice.score_points(), 0);
    CYANE_CHECK_EQ(alice.player_name(), std::string_view{"alice"});
    CYANE_CHECK(alice.objective() == &points);
    CYANE_CHECK(!alice.locked());
    CYANE_CHECK(board.entity_has_objective("alice", points));
    CYANE_CHECK(board.get_score("alice", points) == &alice);
    CYANE_CHECK(&board.get_or_create_score("alice", &points) == &alice);  // 幂等
    CYANE_CHECK(board.get_score("alice", health) == nullptr);              // 同名不同 objective 独立

    alice.set_score_points(7);
    CYANE_CHECK_EQ(alice.score_points(), 7);
    alice.increase_score(3);
    CYANE_CHECK_EQ(alice.score_points(), 10);
    alice.decrease_score(4);
    CYANE_CHECK_EQ(alice.score_points(), 6);
    alice.increment_score();
    CYANE_CHECK_EQ(alice.score_points(), 7);
    alice.set_locked(true);
    CYANE_CHECK(alice.locked());
    alice.set_locked(false);
    CYANE_CHECK(!alice.locked());

    // Java int 溢出回绕
    alice.set_score_points(2147483647);
    alice.increment_score();
    CYANE_CHECK_EQ(alice.score_points(), -2147483648);
    alice.set_score_points(0);

    // 只读 criteria：increase/decrease/increment 抛 IllegalStateException，set 不检查
    Score& bob_health = board.get_or_create_score("bob", &health);
    CYANE_CHECK(throws<std::logic_error>([&] { bob_health.increase_score(1); }));
    CYANE_CHECK(throws<std::logic_error>([&] { bob_health.decrease_score(1); }));
    CYANE_CHECK(throws<std::logic_error>([&] { bob_health.increment_score(); }));
    bob_health.set_score_points(20);
    CYANE_CHECK_EQ(bob_health.score_points(), 20);

    // 名字超过 40 拒绝
    CYANE_CHECK(throws<std::invalid_argument>([&] {
        (void)board.get_or_create_score("0123456789012345678901234567890123456789x", &points);
    }));
    Score& longest = board.get_or_create_score("0123456789012345678901234567890123456789", &points);
    CYANE_CHECK_EQ(longest.player_name().size(), std::size_t{40});

    CYANE_CHECK_EQ(board.scores().size(), std::size_t{3});
    CYANE_CHECK_EQ(board.scores_for_entity("alice").size(), std::size_t{1});
    CYANE_CHECK(board.scores_for_entity("nobody").empty());

    // removeObjectiveFromEntity(entity, objective)：只删一个
    board.get_or_create_score("alice", &health).set_score_points(5);
    board.remove_objective_from_entity("alice", &points);
    CYANE_CHECK(!board.entity_has_objective("alice", points));
    CYANE_CHECK(board.entity_has_objective("alice", health));
    CYANE_CHECK(board.get_score("alice", points) == nullptr);

    // objective 为空：清掉该实体全部
    board.remove_objective_from_entity("alice", nullptr);
    CYANE_CHECK(board.scores_for_entity("alice").empty());
    CYANE_CHECK(!contains_name(board.get_objective_names(), "alice"));
    board.remove_objective_from_entity("ghost", nullptr);  // 不存在的实体不广播
}

CYANE_TEST(scoreboard_sorted_scores) {
    Scoreboard board;
    ScoreObjective& objective = board.add_objective("points", criteria_dummy());
    board.get_or_create_score("bob", &objective).set_score_points(5);
    board.get_or_create_score("alice", &objective).set_score_points(9);
    board.get_or_create_score("carol", &objective).set_score_points(5);
    board.get_or_create_score("Dave", &objective).set_score_points(-3);
    // 别的 objective 不参与排序
    ScoreObjective& other = board.add_objective("other", criteria_dummy());
    board.get_or_create_score("alice", &other).set_score_points(100);

    // getSortedScores：分数升序；同分按 compareToIgnoreCase(b, a) → 名字降序
    const auto ascending = board.get_sorted_scores(objective);
    CYANE_CHECK_EQ(ascending.size(), std::size_t{4});
    if (ascending.size() == 4) {
        CYANE_CHECK_EQ(ascending[0]->player_name(), std::string_view{"Dave"});
        CYANE_CHECK_EQ(ascending[1]->player_name(), std::string_view{"carol"});
        CYANE_CHECK_EQ(ascending[2]->player_name(), std::string_view{"bob"});
        CYANE_CHECK_EQ(ascending[3]->player_name(), std::string_view{"alice"});
    }

    // 客户端显示顺序：倒序（高分在上）
    const auto display = board.get_display_scores(objective);
    CYANE_CHECK_EQ(display.size(), std::size_t{4});
    if (display.size() == 4) {
        CYANE_CHECK_EQ(display[0]->player_name(), std::string_view{"alice"});
        CYANE_CHECK_EQ(display[1]->player_name(), std::string_view{"bob"});
        CYANE_CHECK_EQ(display[2]->player_name(), std::string_view{"carol"});
        CYANE_CHECK_EQ(display[3]->player_name(), std::string_view{"Dave"});
    }

    ScoreObjective& empty = board.add_objective("empty", criteria_dummy());
    CYANE_CHECK(board.get_sorted_scores(empty).empty());
    CYANE_CHECK(board.get_display_scores(empty).empty());
}

CYANE_TEST(scoreboard_teams) {
    Scoreboard board;
    CYANE_CHECK(board.get_team("red") == nullptr);

    ScorePlayerTeam& red = board.create_team("red");
    CYANE_CHECK_EQ(red.name(), std::string_view{"red"});
    CYANE_CHECK_EQ(red.display_name(), std::string_view{"red"});
    CYANE_CHECK(red.prefix().empty());
    CYANE_CHECK(red.suffix().empty());
    CYANE_CHECK(red.allow_friendly_fire());
    CYANE_CHECK(red.see_friendly_invisibles());
    CYANE_CHECK(red.name_tag_visibility() == TeamVisibility::always);
    CYANE_CHECK(red.death_message_visibility() == TeamVisibility::always);
    CYANE_CHECK(red.collision_rule() == CollisionRule::always);
    CYANE_CHECK(red.color() == TextFormatting::reset);
    CYANE_CHECK_EQ(red.friendly_flags(), 3);
    CYANE_CHECK(red.members().empty());
    CYANE_CHECK(board.get_team("red") == &red);

    CYANE_CHECK(throws<std::invalid_argument>([&] { (void)board.create_team("red"); }));
    CYANE_CHECK(throws<std::invalid_argument>([&] { (void)board.create_team("0123456789abcdefg"); }));

    // 成员管理
    CYANE_CHECK(board.players_team("alice") == nullptr);
    CYANE_CHECK(board.add_player_to_team("alice", "red"));
    CYANE_CHECK(board.players_team("alice") == &red);
    CYANE_CHECK(red.members().contains("alice"));
    CYANE_CHECK(!board.add_player_to_team("alice", "blue"));  // 队伍不存在
    CYANE_CHECK(board.players_team("alice") == &red);

    ScorePlayerTeam& blue = board.create_team("blue");
    CYANE_CHECK(board.add_player_to_team("alice", "blue"));  // 换队先移出原队
    CYANE_CHECK(board.players_team("alice") == &blue);
    CYANE_CHECK(!red.members().contains("alice"));
    CYANE_CHECK(blue.members().contains("alice"));

    CYANE_CHECK(throws<std::logic_error>([&] { board.remove_player_from_team("alice", red); }));
    CYANE_CHECK(!board.remove_player_from_teams("nobody"));
    CYANE_CHECK(board.remove_player_from_teams("alice"));
    CYANE_CHECK(board.players_team("alice") == nullptr);
    CYANE_CHECK(blue.members().empty());

    // 字段
    red.set_display_name("Red Team");
    red.set_prefix("[R] ");
    red.set_suffix("!");
    red.set_allow_friendly_fire(false);
    red.set_see_friendly_invisibles(false);
    red.set_name_tag_visibility(TeamVisibility::hide_for_other_teams);
    red.set_death_message_visibility(TeamVisibility::never);
    red.set_collision_rule(CollisionRule::push_own_team);
    red.set_color(TextFormatting::red);
    CYANE_CHECK_EQ(red.display_name(), std::string_view{"Red Team"});
    CYANE_CHECK_EQ(red.prefix(), std::string_view{"[R] "});
    CYANE_CHECK_EQ(red.suffix(), std::string_view{"!"});
    CYANE_CHECK(!red.allow_friendly_fire());
    CYANE_CHECK(!red.see_friendly_invisibles());
    CYANE_CHECK_EQ(red.friendly_flags(), 0);
    CYANE_CHECK(red.name_tag_visibility() == TeamVisibility::hide_for_other_teams);
    CYANE_CHECK(red.death_message_visibility() == TeamVisibility::never);
    CYANE_CHECK(red.collision_rule() == CollisionRule::push_own_team);
    CYANE_CHECK(red.color() == TextFormatting::red);
    CYANE_CHECK_EQ(red.format_string("alice"), std::string_view{"[R] alice!"});
    CYANE_CHECK_EQ(ScorePlayerTeam::format_player_name(&red, "alice"), std::string_view{"[R] alice!"});
    CYANE_CHECK_EQ(ScorePlayerTeam::format_player_name(nullptr, "alice"), std::string_view{"alice"});
    red.set_friendly_flags(1);
    CYANE_CHECK(red.allow_friendly_fire());
    CYANE_CHECK(!red.see_friendly_invisibles());
    CYANE_CHECK(red.is_same_team(&red));
    CYANE_CHECK(!red.is_same_team(&blue));
    CYANE_CHECK(!red.is_same_team(nullptr));

    CYANE_CHECK(throws<std::invalid_argument>([&] {
        (void)board.add_player_to_team("0123456789012345678901234567890123456789x", "red");
    }));

    // removeTeam：清队伍归属
    CYANE_CHECK(board.add_player_to_team("bob", "blue"));
    CYANE_CHECK_EQ(board.teams().size(), std::size_t{2});
    CYANE_CHECK(contains_name(board.team_names(), "red"));
    CYANE_CHECK(contains_name(board.team_names(), "blue"));
    board.remove_team(blue);
    CYANE_CHECK(board.get_team("blue") == nullptr);
    CYANE_CHECK(board.players_team("bob") == nullptr);
    CYANE_CHECK_EQ(board.teams().size(), std::size_t{1});
}

CYANE_TEST(scoreboard_display_slots) {
    Scoreboard board;
    ScoreObjective& list_objective = board.add_objective("list_obj", criteria_dummy());
    ScoreObjective& sidebar_objective = board.add_objective("sidebar_obj", criteria_dummy());
    ScoreObjective& below_objective = board.add_objective("below_obj", criteria_dummy());

    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotList) == nullptr);
    board.set_objective_in_display_slot(kDisplaySlotList, &list_objective);
    board.set_objective_in_display_slot(kDisplaySlotSidebar, &sidebar_objective);
    board.set_objective_in_display_slot(kDisplaySlotBelowName, &below_objective);
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotList) == &list_objective);
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotSidebar) == &sidebar_objective);
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotBelowName) == &below_objective);
    CYANE_CHECK_EQ(board.objective_display_slot_count(sidebar_objective), 1);

    // 同一 objective 可占多个槽（sidebar.team.*）
    board.set_objective_in_display_slot(15, &sidebar_objective);  // sidebar.team.red
    CYANE_CHECK_EQ(board.objective_display_slot_count(sidebar_objective), 2);

    board.set_objective_in_display_slot(kDisplaySlotList, nullptr);
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotList) == nullptr);

    CYANE_CHECK(throws<std::out_of_range>([&] { board.set_objective_in_display_slot(19, &list_objective); }));
    CYANE_CHECK(throws<std::out_of_range>([&] { board.set_objective_in_display_slot(-1, &list_objective); }));
    CYANE_CHECK(board.get_objective_in_display_slot(19) == nullptr);
    CYANE_CHECK(board.get_objective_in_display_slot(-1) == nullptr);

    // Scoreboard.getObjectiveDisplaySlot / getObjectiveDisplaySlotNumber
    CYANE_CHECK(Scoreboard::objective_display_slot(0) == std::string_view{"list"});
    CYANE_CHECK(Scoreboard::objective_display_slot(1) == std::string_view{"sidebar"});
    CYANE_CHECK(Scoreboard::objective_display_slot(2) == std::string_view{"belowName"});
    CYANE_CHECK(Scoreboard::objective_display_slot(3) == std::string_view{"sidebar.team.black"});
    CYANE_CHECK(Scoreboard::objective_display_slot(15) == std::string_view{"sidebar.team.red"});
    CYANE_CHECK(Scoreboard::objective_display_slot(18) == std::string_view{"sidebar.team.white"});
    CYANE_CHECK(!Scoreboard::objective_display_slot(19).has_value());
    CYANE_CHECK(!Scoreboard::objective_display_slot(-1).has_value());

    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("list"), 0);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("LIST"), 0);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("Sidebar"), 1);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("belowname"), 2);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("sidebar.team.red"), 15);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("sidebar.team.dark_blue"), 4);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("sidebar.team.reset"), -1);
    CYANE_CHECK_EQ(Scoreboard::objective_display_slot_number("bogus"), -1);

    const auto slots = Scoreboard::display_slot_strings();
    CYANE_CHECK_EQ(slots.size(), std::size_t{19});
    CYANE_CHECK_EQ(slots[1], std::string_view{"sidebar"});
    CYANE_CHECK_EQ(slots[15], std::string_view{"sidebar.team.red"});
}

CYANE_TEST(scoreboard_hooks) {
    RecordingScoreboard board;
    ScoreObjective& objective = board.add_objective("points", criteria_dummy());
    CYANE_CHECK_EQ(board.objective_added, 1);
    objective.set_display_name("Points");
    CYANE_CHECK_EQ(board.display_name_changed, 1);
    objective.set_render_type(RenderType::hearts);  // 原版 setRenderType 也走 onObjectiveDisplayNameChanged
    CYANE_CHECK_EQ(board.display_name_changed, 2);

    // Score.setScorePoints：forceUpdate 首帧必报，之后只有变化才报
    Score& score = board.get_or_create_score("alice", &objective);
    CYANE_CHECK_EQ(board.score_updated, 0);
    score.set_score_points(0);
    CYANE_CHECK_EQ(board.score_updated, 1);
    score.set_score_points(0);
    CYANE_CHECK_EQ(board.score_updated, 1);
    score.set_score_points(3);
    CYANE_CHECK_EQ(board.score_updated, 2);
    score.increment_score();
    CYANE_CHECK_EQ(board.score_updated, 3);

    // removeObjectiveFromEntity：内层还有别的 objective → broadcastScoreUpdate(name, objective)
    ScoreObjective& second = board.add_objective("second", criteria_dummy());
    board.get_or_create_score("alice", &second).set_score_points(1);
    board.remove_objective_from_entity("alice", &second);
    CYANE_CHECK_EQ(board.score_update_one, 1);
    CYANE_CHECK_EQ(board.score_update_all, 0);
    CYANE_CHECK_EQ(board.last_score_name, std::string_view{"alice"});
    CYANE_CHECK(board.last_objective == &second);

    // 内层清空 → broadcastScoreUpdate(name)
    board.remove_objective_from_entity("alice", &objective);
    CYANE_CHECK_EQ(board.score_update_all, 1);
    CYANE_CHECK_EQ(board.last_score_name, std::string_view{"alice"});

    ScorePlayerTeam& team = board.create_team("red");
    CYANE_CHECK_EQ(board.team_created, 1);
    team.set_prefix("[R]");
    CYANE_CHECK_EQ(board.team_info_updated, 1);
    team.set_color(TextFormatting::red);  // 原版 setColor 不广播
    CYANE_CHECK_EQ(board.team_info_updated, 1);
    board.remove_team(team);
    CYANE_CHECK_EQ(board.team_removed, 1);

    board.remove_objective(objective);
    CYANE_CHECK_EQ(board.objective_removed, 1);
}

CYANE_TEST(scoreboard_remove_entity) {
    Scoreboard board;
    ScoreObjective& objective = board.add_objective("points", criteria_dummy());
    board.get_or_create_score("mob-uuid", &objective).set_score_points(4);
    (void)board.create_team("red");
    board.add_player_to_team("mob-uuid", "red");

    // 玩家或仍存活的实体不动
    board.remove_entity("mob-uuid", true, false);
    CYANE_CHECK(board.entity_has_objective("mob-uuid", objective));
    board.remove_entity("mob-uuid", false, true);
    CYANE_CHECK(board.entity_has_objective("mob-uuid", objective));

    board.remove_entity("mob-uuid", false, false);
    CYANE_CHECK(board.scores_for_entity("mob-uuid").empty());
    CYANE_CHECK(board.players_team("mob-uuid") == nullptr);
}

CYANE_TEST(scoreboard_nbt_field_names) {
    Scoreboard board;
    ScoreObjective& objective = board.add_objective("kills", criteria_total_kill_count());
    objective.set_display_name("Kills");
    board.get_or_create_score("alice", &objective).set_score_points(3);
    ScorePlayerTeam& team = board.create_team("red");
    team.set_color(TextFormatting::red);
    team.set_prefix("[R]");
    board.add_player_to_team("alice", "red");
    (void)board.create_team("plain");  // colorIndex < 0 → 不写 TeamColor
    board.set_objective_in_display_slot(kDisplaySlotSidebar, &objective);

    const nbt::Value root = ScoreboardSaveData{board}.write_to_nbt();

    const nbt::List* objectives = nbt_list(root, "Objectives");
    CYANE_CHECK(objectives != nullptr && objectives->size() == 1);
    if (objectives != nullptr && objectives->size() == 1) {
        const nbt::Value& entry = objectives->front();
        CYANE_CHECK_EQ(nbt_text(entry, "Name"), std::string_view{"kills"});
        CYANE_CHECK_EQ(nbt_text(entry, "CriteriaName"), std::string_view{"totalKillCount"});
        CYANE_CHECK_EQ(nbt_text(entry, "DisplayName"), std::string_view{"Kills"});
        CYANE_CHECK_EQ(nbt_text(entry, "RenderType"), std::string_view{"integer"});
    }

    const nbt::List* scores = nbt_list(root, "PlayerScores");
    CYANE_CHECK(scores != nullptr && scores->size() == 1);
    if (scores != nullptr && scores->size() == 1) {
        const nbt::Value& entry = scores->front();
        CYANE_CHECK_EQ(nbt_text(entry, "Name"), std::string_view{"alice"});
        CYANE_CHECK_EQ(nbt_text(entry, "Objective"), std::string_view{"kills"});
        CYANE_CHECK(nbt_tag(entry, "Score") == nbt::Tag::i32);
        CYANE_CHECK_EQ(nbt_scalar(entry, "Score"), 3);
        CYANE_CHECK(nbt_tag(entry, "Locked") == nbt::Tag::i8);
        CYANE_CHECK_EQ(nbt_scalar(entry, "Locked"), 0);
    }

    const nbt::List* teams = nbt_list(root, "Teams");
    CYANE_CHECK(teams != nullptr && teams->size() == 2);
    if (teams != nullptr && teams->size() == 2) {
        const nbt::Value* red = nullptr;
        const nbt::Value* plain = nullptr;
        for (const nbt::Value& entry : *teams) {
            if (nbt_text(entry, "Name") == "red") {
                red = &entry;
            } else if (nbt_text(entry, "Name") == "plain") {
                plain = &entry;
            }
        }
        CYANE_CHECK(red != nullptr);
        CYANE_CHECK(plain != nullptr);
        if (red != nullptr) {
            CYANE_CHECK_EQ(nbt_text(*red, "DisplayName"), std::string_view{"red"});
            CYANE_CHECK_EQ(nbt_text(*red, "TeamColor"), std::string_view{"red"});
            CYANE_CHECK_EQ(nbt_text(*red, "Prefix"), std::string_view{"[R]"});
            CYANE_CHECK_EQ(nbt_text(*red, "Suffix"), std::string_view{""});
            CYANE_CHECK(nbt_tag(*red, "AllowFriendlyFire") == nbt::Tag::i8);
            CYANE_CHECK_EQ(nbt_scalar(*red, "AllowFriendlyFire"), 1);
            CYANE_CHECK(nbt_tag(*red, "SeeFriendlyInvisibles") == nbt::Tag::i8);
            CYANE_CHECK_EQ(nbt_scalar(*red, "SeeFriendlyInvisibles"), 1);
            CYANE_CHECK_EQ(nbt_text(*red, "NameTagVisibility"), std::string_view{"always"});
            CYANE_CHECK_EQ(nbt_text(*red, "DeathMessageVisibility"), std::string_view{"always"});
            CYANE_CHECK_EQ(nbt_text(*red, "CollisionRule"), std::string_view{"always"});
            const nbt::List* players = nbt_list(*red, "Players");
            CYANE_CHECK(players != nullptr && players->size() == 1);
            if (players != nullptr && players->size() == 1) {
                CYANE_CHECK_EQ(players->front().text().value_or(""), std::string_view{"alice"});
            }
        }
        if (plain != nullptr) {
            CYANE_CHECK(plain->find("TeamColor") == nullptr);
        }
    }

    const nbt::Value* slots = root.find("DisplaySlots");
    CYANE_CHECK(slots != nullptr);
    if (slots != nullptr) {
        CYANE_CHECK_EQ(nbt_text(*slots, "slot_1"), std::string_view{"kills"});
        CYANE_CHECK(slots->find("slot_0") == nullptr);
        CYANE_CHECK(slots->find("slot_2") == nullptr);
    }
}

CYANE_TEST(scoreboard_nbt_round_trip) {
    Scoreboard source;
    ScoreObjective& kills = source.add_objective("kills", criteria_total_kill_count());
    kills.set_display_name("Kills");
    ScoreObjective& health = source.add_objective("hp", criteria_health());
    ScoreObjective& dummy = source.add_objective("dummy_obj", criteria_dummy());
    dummy.set_render_type(RenderType::hearts);

    source.get_or_create_score("alice", &kills).set_score_points(12);
    source.get_or_create_score("bob", &kills).set_score_points(-4);
    Score& locked = source.get_or_create_score("carol", &dummy);
    locked.set_score_points(7);
    locked.set_locked(true);
    source.get_or_create_score("alice", &health).set_score_points(20);

    ScorePlayerTeam& red = source.create_team("red");
    red.set_display_name("Red Team");
    red.set_prefix("[R] ");
    red.set_suffix("!");
    red.set_allow_friendly_fire(false);
    red.set_see_friendly_invisibles(false);
    red.set_name_tag_visibility(TeamVisibility::hide_for_other_teams);
    red.set_death_message_visibility(TeamVisibility::never);
    red.set_collision_rule(CollisionRule::push_own_team);
    red.set_color(TextFormatting::dark_red);
    source.add_player_to_team("alice", "red");
    source.add_player_to_team("bob", "red");
    (void)source.create_team("blue");
    source.add_player_to_team("carol", "blue");

    source.set_objective_in_display_slot(kDisplaySlotSidebar, &kills);
    source.set_objective_in_display_slot(kDisplaySlotList, &health);
    source.set_objective_in_display_slot(15, &dummy);

    const nbt::Value root = ScoreboardSaveData{source}.write_saved_data();
    const auto bytes = nbt::serialize("", root);
    CYANE_CHECK(bytes.has_value());
    if (!bytes.has_value()) {
        return;
    }
    const auto parsed = nbt::parse(ByteSpan{*bytes});
    CYANE_CHECK(parsed.has_value());
    if (!parsed.has_value()) {
        return;
    }

    Scoreboard restored;
    ScoreboardSaveData{restored}.read_saved_data(*parsed);

    const ScoreObjective* restored_kills = restored.get_objective("kills");
    const ScoreObjective* restored_health = restored.get_objective("hp");
    const ScoreObjective* restored_dummy = restored.get_objective("dummy_obj");
    CYANE_CHECK(restored_kills != nullptr);
    CYANE_CHECK(restored_health != nullptr);
    CYANE_CHECK(restored_dummy != nullptr);
    if (restored_kills == nullptr || restored_health == nullptr || restored_dummy == nullptr) {
        return;
    }
    CYANE_CHECK_EQ(restored_kills->display_name(), std::string_view{"Kills"});
    CYANE_CHECK(restored_kills->criteria() == &criteria_total_kill_count());
    CYANE_CHECK(restored_kills->render_type() == RenderType::integer);
    CYANE_CHECK(restored_health->criteria() == &criteria_health());
    CYANE_CHECK(restored_health->render_type() == RenderType::hearts);
    CYANE_CHECK(restored_health->is_read_only());
    CYANE_CHECK(restored_dummy->render_type() == RenderType::hearts);

    const Score* alice_kills = restored.get_score("alice", *restored_kills);
    CYANE_CHECK(alice_kills != nullptr);
    if (alice_kills != nullptr) {
        CYANE_CHECK_EQ(alice_kills->score_points(), 12);
        CYANE_CHECK(!alice_kills->locked());
    }
    const Score* bob_kills = restored.get_score("bob", *restored_kills);
    CYANE_CHECK(bob_kills != nullptr);
    if (bob_kills != nullptr) {
        CYANE_CHECK_EQ(bob_kills->score_points(), -4);
    }
    const Score* carol_dummy = restored.get_score("carol", *restored_dummy);
    CYANE_CHECK(carol_dummy != nullptr);
    if (carol_dummy != nullptr) {
        CYANE_CHECK_EQ(carol_dummy->score_points(), 7);
        CYANE_CHECK(carol_dummy->locked());
    }
    const Score* alice_health = restored.get_score("alice", *restored_health);
    CYANE_CHECK(alice_health != nullptr);
    if (alice_health != nullptr) {
        CYANE_CHECK_EQ(alice_health->score_points(), 20);
    }
    CYANE_CHECK_EQ(restored.scores().size(), std::size_t{4});

    const ScorePlayerTeam* restored_red = restored.get_team("red");
    CYANE_CHECK(restored_red != nullptr);
    if (restored_red != nullptr) {
        CYANE_CHECK_EQ(restored_red->display_name(), std::string_view{"Red Team"});
        CYANE_CHECK_EQ(restored_red->prefix(), std::string_view{"[R] "});
        CYANE_CHECK_EQ(restored_red->suffix(), std::string_view{"!"});
        CYANE_CHECK(!restored_red->allow_friendly_fire());
        CYANE_CHECK(!restored_red->see_friendly_invisibles());
        CYANE_CHECK(restored_red->name_tag_visibility() == TeamVisibility::hide_for_other_teams);
        CYANE_CHECK(restored_red->death_message_visibility() == TeamVisibility::never);
        CYANE_CHECK(restored_red->collision_rule() == CollisionRule::push_own_team);
        CYANE_CHECK(restored_red->color() == TextFormatting::dark_red);
        CYANE_CHECK_EQ(restored_red->members().size(), std::size_t{2});
        CYANE_CHECK(restored_red->members().contains("alice"));
        CYANE_CHECK(restored_red->members().contains("bob"));
        CYANE_CHECK(restored.players_team("alice") == restored_red);
        CYANE_CHECK(restored.players_team("bob") == restored_red);
    }
    const ScorePlayerTeam* restored_blue = restored.get_team("blue");
    CYANE_CHECK(restored_blue != nullptr);
    if (restored_blue != nullptr) {
        CYANE_CHECK_EQ(restored_blue->display_name(), std::string_view{"blue"});
        CYANE_CHECK(restored_blue->allow_friendly_fire());
        CYANE_CHECK(restored_blue->see_friendly_invisibles());
        CYANE_CHECK(restored_blue->color() == TextFormatting::reset);
        CYANE_CHECK(restored_blue->members().contains("carol"));
        CYANE_CHECK(restored.players_team("carol") == restored_blue);
    }

    CYANE_CHECK(restored.get_objective_in_display_slot(kDisplaySlotSidebar) == restored_kills);
    CYANE_CHECK(restored.get_objective_in_display_slot(kDisplaySlotList) == restored_health);
    CYANE_CHECK(restored.get_objective_in_display_slot(15) == restored_dummy);
    CYANE_CHECK(restored.get_objective_in_display_slot(kDisplaySlotBelowName) == nullptr);
}

CYANE_TEST(scoreboard_nbt_quirks) {
    // 未知 CriteriaName 的 objective 被跳过；Name/DisplayName/玩家名按原版截断
    nbt::Compound known;
    known.emplace_back("Name", nbt::make_string("0123456789abcdefXYZ"));
    known.emplace_back("CriteriaName", nbt::make_string("totalKillCount"));
    known.emplace_back("DisplayName", nbt::make_string(std::string(40, 'x')));
    known.emplace_back("RenderType", nbt::make_string("hearts"));
    nbt::Compound unknown;
    unknown.emplace_back("Name", nbt::make_string("ghost"));
    unknown.emplace_back("CriteriaName", nbt::make_string("not_a_criteria"));
    unknown.emplace_back("DisplayName", nbt::make_string("Ghost"));
    unknown.emplace_back("RenderType", nbt::make_string("integer"));

    nbt::Compound valid_score;
    valid_score.emplace_back("Name", nbt::make_string(std::string(50, 'p')));
    valid_score.emplace_back("Objective", nbt::make_string("0123456789abcdef"));
    valid_score.emplace_back("Score", nbt::make_i32(42));
    valid_score.emplace_back("Locked", nbt::make_i8(1));
    nbt::Compound orphan_score;  // objective 不存在 → 原版仍建 Score（objective 为 null）
    orphan_score.emplace_back("Name", nbt::make_string("orphan"));
    orphan_score.emplace_back("Objective", nbt::make_string("ghost"));
    orphan_score.emplace_back("Score", nbt::make_i32(9));

    nbt::Compound team_entry;
    team_entry.emplace_back("Name", nbt::make_string("0123456789abcdefXYZ"));
    team_entry.emplace_back("DisplayName", nbt::make_string(std::string(40, 'y')));
    team_entry.emplace_back("TeamColor", nbt::make_string("dark_blue"));
    team_entry.emplace_back("Prefix", nbt::make_string("[T]"));
    team_entry.emplace_back("Suffix", nbt::make_string(""));
    // hasKey(..., 99) 认任意数值标签，但 getBoolean 只读 byte → int 标签读出 false（原版行为）
    team_entry.emplace_back("AllowFriendlyFire", nbt::make_i32(1));
    team_entry.emplace_back("SeeFriendlyInvisibles", nbt::make_i8(0));
    team_entry.emplace_back("NameTagVisibility", nbt::make_string("bogus"));
    team_entry.emplace_back("DeathMessageVisibility", nbt::make_string("hideForOwnTeam"));
    team_entry.emplace_back("CollisionRule", nbt::make_string("pushOtherTeams"));
    team_entry.emplace_back("Players", nbt::make_list(nbt::List{nbt::make_string("alice")}));

    nbt::Compound root;
    root.emplace_back("Objectives", nbt::make_list(nbt::List{nbt::make_compound(std::move(known)),
                                                            nbt::make_compound(std::move(unknown))}));
    root.emplace_back("PlayerScores", nbt::make_list(nbt::List{nbt::make_compound(std::move(valid_score)),
                                                               nbt::make_compound(std::move(orphan_score))}));
    root.emplace_back("Teams", nbt::make_list(nbt::List{nbt::make_compound(std::move(team_entry))}));

    Scoreboard board;
    ScoreboardSaveData{board}.read_from_nbt(nbt::make_compound(std::move(root)));

    const ScoreObjective* objective = board.get_objective("0123456789abcdef");
    CYANE_CHECK(objective != nullptr);
    CYANE_CHECK(board.get_objective("ghost") == nullptr);
    if (objective != nullptr) {
        // 原版 readObjectives 只截 Name（16），DisplayName 原样保留（截 32 只发生在 readTeams）
        CYANE_CHECK_EQ(objective->display_name().size(), std::size_t{40});
        CYANE_CHECK(objective->render_type() == RenderType::hearts);
        const Score* score = board.get_score(std::string(40, 'p'), *objective);
        CYANE_CHECK(score != nullptr);
        if (score != nullptr) {
            CYANE_CHECK_EQ(score->player_name().size(), std::size_t{40});
            CYANE_CHECK_EQ(score->score_points(), 42);
            CYANE_CHECK(score->locked());
        }
    }
    // objective 为 null 的分数留在内存里，但写回时跳过
    CYANE_CHECK_EQ(board.scores().size(), std::size_t{2});
    const nbt::Value written = ScoreboardSaveData{board}.write_to_nbt();
    const nbt::List* written_scores = nbt_list(written, "PlayerScores");
    CYANE_CHECK(written_scores != nullptr && written_scores->size() == 1);
    CYANE_CHECK(written.find("DisplaySlots") == nullptr);  // 没有显示位就不写该键
    CYANE_CHECK(board.get_objective_in_display_slot(kDisplaySlotSidebar) == nullptr);

    const ScorePlayerTeam* team = board.get_team("0123456789abcdef");
    CYANE_CHECK(team != nullptr);
    if (team != nullptr) {
        CYANE_CHECK_EQ(team->display_name().size(), std::size_t{32});
        CYANE_CHECK(team->color() == TextFormatting::dark_blue);
        CYANE_CHECK_EQ(team->prefix(), std::string_view{"[T]"});
        CYANE_CHECK(!team->allow_friendly_fire());
        CYANE_CHECK(!team->see_friendly_invisibles());
        CYANE_CHECK(team->name_tag_visibility() == TeamVisibility::always);  // 未知名字保持默认
        CYANE_CHECK(team->death_message_visibility() == TeamVisibility::hide_for_own_team);
        CYANE_CHECK(team->collision_rule() == CollisionRule::push_other_teams);
        CYANE_CHECK(team->members().contains("alice"));
        CYANE_CHECK(board.players_team("alice") == team);
    }
}
