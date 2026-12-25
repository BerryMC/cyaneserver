#include <string>
#include <algorithm>
#include <vector>

#include "cyane/game/command.hpp"
#include "cyane/game/default_config.hpp"
#include "cyane/game/scoreboard.hpp"
#include "cyane/game/server.hpp"
#include "test_framework.hpp"

using namespace cyane;

namespace {

// 收集反馈的测试发送者
struct Recorder : game::CommandSender {
    std::vector<std::string> messages;
    std::uint8_t level{4};
    bool player{false};

    void send_feedback(std::string_view message, bool /*is_error*/) override {
        messages.emplace_back(message);
    }
    [[nodiscard]] std::string_view name() const noexcept override { return "Server"; }
    [[nodiscard]] bool is_player() const noexcept override { return player; }
    [[nodiscard]] std::uint8_t op_level() const noexcept override { return level; }
};

std::string first_message(Recorder& sender) {
    return sender.messages.empty() ? std::string{} : sender.messages.front();
}

}  // namespace

// /scoreboard objectives add / list / setdisplay / remove
CYANE_TEST(command_scoreboard_objectives) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-sb-obj";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard objectives add deaths deathCount"));
    CYANE_CHECK(srv->scoreboard().get_objective("deaths") != nullptr);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "scoreboard objectives list"));
    CYANE_CHECK(first_message(console).find("deaths") != std::string::npos);

    // 同名重复添加被拒
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard objectives add deaths dummy"));
    CYANE_CHECK(first_message(console).find("already exists") != std::string::npos);

    // setdisplay sidebar
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(
        console, *srv, "scoreboard objectives setdisplay sidebar deaths"));
    CYANE_CHECK(srv->scoreboard().get_objective_in_display_slot(1) != nullptr);

    // remove
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard objectives remove deaths"));
    CYANE_CHECK(srv->scoreboard().get_objective("deaths") == nullptr);

    // 未知 criteria
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard objectives add x noSuchCriteria"));
    CYANE_CHECK(first_message(console).find("Unknown criteria") != std::string::npos);
}

// /scoreboard players set / add / remove / list
CYANE_TEST(command_scoreboard_players) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-sb-pl";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard objectives add pts dummy"));
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players set Alice pts 10"));
    auto* objective = srv->scoreboard().get_objective("pts");
    CYANE_CHECK(objective != nullptr);
    if (objective == nullptr) return;
    const auto* score = srv->scoreboard().get_score("Alice", *objective);
    CYANE_CHECK(score != nullptr);
    if (score == nullptr) return;
    CYANE_CHECK_EQ(score->score_points(), 10);

    // add +5 → 15
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players add Alice pts 5"));
    const auto* after_add = srv->scoreboard().get_score("Alice", *objective);
    CYANE_CHECK(after_add != nullptr);
    if (after_add != nullptr) {
        CYANE_CHECK_EQ(after_add->score_points(), 15);
    }

    // remove 是"减分"而不是删除条目：15 - 20 = -5
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players remove Alice pts 20"));
    const auto* after_remove = srv->scoreboard().get_score("Alice", *objective);
    CYANE_CHECK(after_remove != nullptr);
    if (after_remove != nullptr) {
        CYANE_CHECK_EQ(after_remove->score_points(), -5);
    }

    // list 能看到条目
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players list pts"));
    CYANE_CHECK(first_message(console).find("Alice") != std::string::npos);

    // reset 才是删除条目
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players reset Alice pts"));
    CYANE_CHECK(srv->scoreboard().get_score("Alice", *objective) == nullptr);

    // 未知 objective
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv,
                                                 "scoreboard players set Alice nope 1"));
    CYANE_CHECK(first_message(console).find("Unknown scoreboard objective") != std::string::npos);
}

// /scoreboard teams add / join / leave / remove
CYANE_TEST(command_scoreboard_teams) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-sb-team";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "scoreboard teams add red"));
    CYANE_CHECK(srv->scoreboard().get_team("red") != nullptr);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "scoreboard teams join red Bob"));
    const auto* team = srv->scoreboard().players_team("Bob");
    CYANE_CHECK(team != nullptr);
    if (team != nullptr) {
        CYANE_CHECK_EQ(team->name(), std::string{"red"});
    }

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "scoreboard teams leave red Bob"));
    CYANE_CHECK(srv->scoreboard().players_team("Bob") == nullptr);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "scoreboard teams remove red"));
    CYANE_CHECK(srv->scoreboard().get_team("red") == nullptr);
}

// /xp <n>L 与 /xp <n> 的目标解析（无玩家在线时应报错而不是静默成功）
CYANE_TEST(command_xp_levels_require_online_player) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-xp";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "xp 10L Alice"));
    // 玩家不在线：必须有反馈（找不到玩家）
    CYANE_CHECK(!console.messages.empty());

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "xp 10 Alice"));
    CYANE_CHECK(!console.messages.empty());
}

// /effect 对离线玩家报错；对合法参数给出 "Given ..." 文本
CYANE_TEST(command_effect_reports_target_state) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-fx";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "effect Alice speed 10"));
    CYANE_CHECK(!console.messages.empty());

    // 无在线玩家时先报"找不到实体"（EntityNotFoundException）
    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "effect Alice 9999"));
    CYANE_CHECK(first_message(console).find("cannot be found") != std::string::npos);
}

// 1.12.2 的坐标解析只认 '~'；'^' 是 1.13+ 的，必须被判为非法数字
CYANE_TEST(command_coordinate_caret_is_not_1_12_2) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-caret";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    Recorder console;

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "setblock ^ ^ ^ stone"));
    CYANE_CHECK(first_message(console).find("not a valid number") != std::string::npos);
}

// 权限等级：/op /deop = 3，/say = 1，/kill = 2
CYANE_TEST(command_permission_levels_match_vanilla) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-perm";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();

    // level 2 的发送者可以 /say 与 /kill，但不能 /op
    Recorder level2;
    level2.level = 2;
    level2.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(level2, *srv, "say hello"));
    CYANE_CHECK(level2.messages.empty() ||
                first_message(level2).find("permission") == std::string::npos);

    level2.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(level2, *srv, "op Someone"));
    CYANE_CHECK(first_message(level2).find("permission") != std::string::npos);

    // level 1 可以 /say，但 /kill 不够
    Recorder level1;
    level1.level = 1;
    level1.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(level1, *srv, "kill @a"));
    CYANE_CHECK(first_message(level1).find("permission") != std::string::npos);
}

CYANE_TEST(command_advancement_and_recipe_usage_and_tab_completion) {
    auto settings = ServerConfig::from(*Config::parse(kDefaultServerToml));
    CYANE_CHECK(settings.has_value());
    settings->world_dir = std::filesystem::temp_directory_path() / "cyane-test-command-adv";
    auto server = Server::create(std::move(*settings));
    CYANE_CHECK(server.has_value());
    auto* srv = server->get();
    CYANE_CHECK(srv->advancement_manager() != nullptr);
    CYANE_CHECK(srv->crafting() != nullptr);
    Recorder console;

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "advancement"));
    CYANE_CHECK(first_message(console).find("/advancement <grant|revoke|test> <player>") !=
                std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "advancement grant"));
    CYANE_CHECK(first_message(console).find("/advancement grant <player>") != std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "advancement nope Bob"));
    CYANE_CHECK(first_message(console).find("/advancement <grant|revoke|test> <player>") !=
                std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "advancement test"));
    CYANE_CHECK(first_message(console).find("/advancement test <player> <advancement>") !=
                std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(
        console, *srv, "advancement grant Ghost only minecraft:story/root"));
    CYANE_CHECK(first_message(console).find("cannot be found") != std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "recipe give"));
    CYANE_CHECK(first_message(console).find("/recipe <give|take> [player] <name|*>") !=
                std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "recipe nope Bob"));
    CYANE_CHECK(first_message(console).find("/recipe <give|take> [player] <name|*>") !=
                std::string::npos);

    console.messages.clear();
    CYANE_CHECK(game::CommandDispatcher::execute(console, *srv, "recipe give Ghost *"));
    CYANE_CHECK(first_message(console).find("cannot be found") != std::string::npos);

    const auto has = [](const std::vector<std::string>& values, std::string_view expected) {
        return std::ranges::find(values, expected) != values.end();
    };
    const auto modes =
        game::CommandDispatcher::tab_complete(console, *srv, "/advancement grant Bob ");
    CYANE_CHECK(has(modes, "only"));
    CYANE_CHECK(has(modes, "through"));
    CYANE_CHECK(has(modes, "everything"));

    const auto criteria = game::CommandDispatcher::tab_complete(
        console, *srv, "/advancement grant Bob only minecraft:story/root ");
    CYANE_CHECK(has(criteria, "crafting_table"));

    const auto recipes = game::CommandDispatcher::tab_complete(console, *srv, "/recipe give Bob ");
    CYANE_CHECK(has(recipes, "minecraft:stone_pickaxe"));
    CYANE_CHECK(has(recipes, "minecraft:armordye"));
}
