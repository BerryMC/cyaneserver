#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cyane/world/nbt.hpp"

namespace cyane::game {

class Scoreboard;
class ScoreObjective;
class Score;
class ScorePlayerTeam;

// 异构查找：按 string_view 查 std::string 键，免去临时分配
struct TransparentStringHash {
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept {
        return std::hash<std::string_view>{}(text);
    }
};

template <typename T>
using StringMap = std::unordered_map<std::string, T, TransparentStringHash, std::equal_to<>>;

// ---------------------------------------------------------------- TextFormatting
// net.minecraft.util.text.TextFormatting：团队颜色与 sidebar.team.* 显示位依赖
enum class TextFormatting : std::uint8_t {
    black, dark_blue, dark_green, dark_aqua, dark_red, dark_purple, gold, gray,
    dark_gray, blue, green, aqua, red, light_purple, yellow, white,
    obfuscated, bold, strikethrough, underline, italic, reset,
};

struct TextFormattingInfo {
    std::string_view name;       // 枚举名：DARK_BLUE
    std::string_view friendly;   // getFriendlyName()：dark_blue
    std::string_view alpha_key;  // lowercaseAlpha(name)，getValueByName 的键：darkblue
    char code;                   // 格式码：'1'
    std::int8_t color_index;     // getColorIndex()，非颜色为 -1
    bool fancy;                  // isFancyStyling()
};

[[nodiscard]] const TextFormattingInfo& text_formatting_info(TextFormatting formatting) noexcept;
// getValueByName：lowercaseAlpha(friendlyName) 后查 NAME_MAPPING
[[nodiscard]] std::optional<TextFormatting> text_formatting_by_name(std::string_view friendly_name);
// fromColorIndex：负数返回 RESET，0-15 返回颜色，其余 nullopt
[[nodiscard]] std::optional<TextFormatting> text_formatting_from_color_index(int index) noexcept;

// ---------------------------------------------------------------- IScoreCriteria
enum class RenderType : std::uint8_t { integer, hearts };

[[nodiscard]] std::string_view render_type_name(RenderType type) noexcept;
// EnumRenderType.getByName：未知名字回落 INTEGER
[[nodiscard]] RenderType render_type_by_name(std::string_view name) noexcept;

class Criteria {
public:
    Criteria(std::string name, bool read_only, RenderType render_type) noexcept
        : name_{std::move(name)}, read_only_{read_only}, render_type_{render_type} {}

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] bool is_read_only() const noexcept { return read_only_; }
    [[nodiscard]] RenderType render_type() const noexcept { return render_type_; }

private:
    std::string name_;
    bool read_only_;
    RenderType render_type_;
};

// IScoreCriteria.INSTANCES
[[nodiscard]] const Criteria* criteria_by_name(std::string_view name) noexcept;
[[nodiscard]] std::vector<std::string_view> criteria_names();
// StatBase 构造时注册 stat.* criteria；语义同 INSTANCES.put(name, this)（同名覆盖）
void register_criteria(Criteria criteria);

// IScoreCriteria 静态字段（只读标志与渲染类型照抄原版类层次）
[[nodiscard]] const Criteria& criteria_dummy() noexcept;
[[nodiscard]] const Criteria& criteria_trigger() noexcept;
[[nodiscard]] const Criteria& criteria_death_count() noexcept;
[[nodiscard]] const Criteria& criteria_player_kill_count() noexcept;
[[nodiscard]] const Criteria& criteria_total_kill_count() noexcept;
[[nodiscard]] const Criteria& criteria_health() noexcept;
[[nodiscard]] const Criteria& criteria_food() noexcept;
[[nodiscard]] const Criteria& criteria_air() noexcept;
[[nodiscard]] const Criteria& criteria_armor() noexcept;
[[nodiscard]] const Criteria& criteria_xp() noexcept;
[[nodiscard]] const Criteria& criteria_level() noexcept;
// IScoreCriteria.TEAM_KILL[colorIndex] / KILLED_BY_TEAM[colorIndex]，colorIndex 取 0-15
[[nodiscard]] const Criteria& criteria_team_kill(int color_index) noexcept;
[[nodiscard]] const Criteria& criteria_killed_by_team(int color_index) noexcept;

// ---------------------------------------------------------------- Team 枚举
enum class TeamVisibility : std::uint8_t { always, never, hide_for_other_teams, hide_for_own_team };
enum class CollisionRule : std::uint8_t { always, never, push_other_teams, push_own_team };

[[nodiscard]] std::string_view team_visibility_name(TeamVisibility visibility) noexcept;
[[nodiscard]] std::optional<TeamVisibility> team_visibility_by_name(std::string_view name) noexcept;
[[nodiscard]] int team_visibility_id(TeamVisibility visibility) noexcept;
[[nodiscard]] std::span<const std::string_view> team_visibility_names() noexcept;

[[nodiscard]] std::string_view collision_rule_name(CollisionRule rule) noexcept;
[[nodiscard]] std::optional<CollisionRule> collision_rule_by_name(std::string_view name) noexcept;
[[nodiscard]] int collision_rule_id(CollisionRule rule) noexcept;
[[nodiscard]] std::span<const std::string_view> collision_rule_names() noexcept;

// ---------------------------------------------------------------- ScoreObjective
class ScoreObjective {
public:
    ScoreObjective(Scoreboard& scoreboard, std::string name, const Criteria& criteria);
    ScoreObjective(const ScoreObjective&) = delete;
    ScoreObjective& operator=(const ScoreObjective&) = delete;

    [[nodiscard]] Scoreboard& scoreboard() const noexcept { return scoreboard_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const Criteria* criteria() const noexcept { return criteria_; }
    // 1.12.2 SPacketScoreboardObjective 直接写这个字符串（客户端包成 TextComponentString）
    [[nodiscard]] const std::string& display_name() const noexcept { return display_name_; }
    void set_display_name(std::string display_name);
    [[nodiscard]] RenderType render_type() const noexcept { return render_type_; }
    void set_render_type(RenderType type);
    [[nodiscard]] bool is_read_only() const noexcept { return criteria_->is_read_only(); }

private:
    Scoreboard& scoreboard_;
    std::string name_;
    const Criteria* criteria_;
    RenderType render_type_;
    std::string display_name_;
};

// ---------------------------------------------------------------- Score
class Score {
public:
    Score(Scoreboard& scoreboard, const ScoreObjective* objective, std::string player_name);
    Score(const Score&) = delete;
    Score& operator=(const Score&) = delete;

    // 只读 criteria 抛 std::logic_error（原版 IllegalStateException）；set_score_points 不检查
    void increase_score(int amount);
    void decrease_score(int amount);
    void increment_score();
    [[nodiscard]] int score_points() const noexcept { return score_points_; }
    void set_score_points(int points);
    [[nodiscard]] const ScoreObjective* objective() const noexcept { return objective_; }
    [[nodiscard]] const std::string& player_name() const noexcept { return player_name_; }
    [[nodiscard]] Scoreboard& scoreboard() const noexcept { return scoreboard_; }
    [[nodiscard]] bool locked() const noexcept { return locked_; }
    void set_locked(bool locked) noexcept { locked_ = locked; }

private:
    Scoreboard& scoreboard_;
    const ScoreObjective* objective_;
    std::string player_name_;
    int score_points_{0};
    bool locked_{false};
    bool force_update_{true};
};

// Score.SCORE_COMPARATOR：分数升序，同分按名字忽略大小写降序
[[nodiscard]] bool score_less(const Score& lhs, const Score& rhs) noexcept;

// ---------------------------------------------------------------- ScorePlayerTeam
class ScorePlayerTeam {
public:
    ScorePlayerTeam(Scoreboard& scoreboard, std::string name);
    ScorePlayerTeam(const ScorePlayerTeam&) = delete;
    ScorePlayerTeam& operator=(const ScorePlayerTeam&) = delete;

    [[nodiscard]] Scoreboard& scoreboard() const noexcept { return scoreboard_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const std::string& display_name() const noexcept { return display_name_; }
    void set_display_name(std::string display_name);
    // getMembershipCollection()：原版返回可变集合
    [[nodiscard]] std::unordered_set<std::string>& members() noexcept { return members_; }
    [[nodiscard]] const std::unordered_set<std::string>& members() const noexcept { return members_; }
    [[nodiscard]] const std::string& prefix() const noexcept { return prefix_; }
    void set_prefix(std::string prefix);
    [[nodiscard]] const std::string& suffix() const noexcept { return suffix_; }
    void set_suffix(std::string suffix);
    [[nodiscard]] std::string format_string(std::string_view input) const;
    [[nodiscard]] static std::string format_player_name(const ScorePlayerTeam* team, std::string_view input);

    [[nodiscard]] bool allow_friendly_fire() const noexcept { return allow_friendly_fire_; }
    void set_allow_friendly_fire(bool friendly_fire);
    [[nodiscard]] bool see_friendly_invisibles() const noexcept { return see_friendly_invisibles_; }
    void set_see_friendly_invisibles(bool friendly_invisibles);
    [[nodiscard]] TeamVisibility name_tag_visibility() const noexcept { return name_tag_visibility_; }
    void set_name_tag_visibility(TeamVisibility visibility);
    [[nodiscard]] TeamVisibility death_message_visibility() const noexcept { return death_message_visibility_; }
    void set_death_message_visibility(TeamVisibility visibility);
    [[nodiscard]] CollisionRule collision_rule() const noexcept { return collision_rule_; }
    void set_collision_rule(CollisionRule rule);
    [[nodiscard]] int friendly_flags() const noexcept;
    void set_friendly_flags(int flags);
    [[nodiscard]] TextFormatting color() const noexcept { return color_; }
    // 原版 setColor 不触发 broadcastTeamInfoUpdate
    void set_color(TextFormatting color) noexcept { color_ = color; }
    // Team.isSameTeam
    [[nodiscard]] bool is_same_team(const ScorePlayerTeam* other) const noexcept { return other == this; }

private:
    Scoreboard& scoreboard_;
    std::string name_;
    std::unordered_set<std::string> members_;
    std::string display_name_;
    std::string prefix_;
    std::string suffix_;
    bool allow_friendly_fire_{true};
    bool see_friendly_invisibles_{true};
    TeamVisibility name_tag_visibility_{TeamVisibility::always};
    TeamVisibility death_message_visibility_{TeamVisibility::always};
    TextFormatting color_{TextFormatting::reset};
    CollisionRule collision_rule_{CollisionRule::always};
};

// ---------------------------------------------------------------- Scoreboard
// Scoreboard.java + ServerScoreboard.java 的可重写钩子；派生类负责发包（不含网络封包）
inline constexpr int kDisplaySlotList = 0;
inline constexpr int kDisplaySlotSidebar = 1;
inline constexpr int kDisplaySlotBelowName = 2;
inline constexpr int kDisplaySlotCount = 19;  // 0-2 固定槽 + 3-18 sidebar.team.<color>
inline constexpr std::size_t kDisplaySlotArraySize = static_cast<std::size_t>(kDisplaySlotCount);

class Scoreboard {
public:
    Scoreboard() = default;
    Scoreboard(const Scoreboard&) = delete;
    Scoreboard& operator=(const Scoreboard&) = delete;
    virtual ~Scoreboard() = default;

    // ---- objectives ----
    [[nodiscard]] ScoreObjective* get_objective(std::string_view name) noexcept;
    [[nodiscard]] const ScoreObjective* get_objective(std::string_view name) const noexcept;
    // addScoreObjective：名字超过 16 或同名已存在 → std::invalid_argument（原版 IllegalArgumentException）
    [[nodiscard]] ScoreObjective& add_objective(std::string_view name, const Criteria& criteria);
    void remove_objective(ScoreObjective& objective);
    [[nodiscard]] std::vector<ScoreObjective*> objectives() const;
    [[nodiscard]] std::vector<const ScoreObjective*> objectives_from_criteria(const Criteria& criteria) const;
    [[nodiscard]] std::vector<std::string_view> objective_names() const;
    // 原版 getObjectiveNames() 返回 entitiesScoreObjectives.keySet()（实体名集合，原版怪癖）
    [[nodiscard]] std::vector<std::string_view> get_objective_names() const;

    // ---- scores ----
    [[nodiscard]] bool entity_has_objective(std::string_view name, const ScoreObjective& objective) const noexcept;
    [[nodiscard]] Score* get_score(std::string_view name, const ScoreObjective& objective) noexcept;
    [[nodiscard]] const Score* get_score(std::string_view name, const ScoreObjective& objective) const noexcept;
    // getOrCreateScore：名字超过 40 → std::invalid_argument；objective 允许为空（存档里 objective 已丢失）
    [[nodiscard]] Score& get_or_create_score(std::string_view name, const ScoreObjective* objective);
    // removeObjectiveFromEntity：objective 为空则清掉该实体全部分数
    void remove_objective_from_entity(std::string_view name, const ScoreObjective* objective);
    [[nodiscard]] std::vector<const Score*> scores() const;
    [[nodiscard]] std::vector<const Score*> scores_for_entity(std::string_view name) const;
    // getSortedScores：SCORE_COMPARATOR 升序
    [[nodiscard]] std::vector<const Score*> get_sorted_scores(const ScoreObjective& objective) const;
    // 客户端显示顺序（GuiIngame.renderScoreboard 自下而上绘制 → 高分在上）
    [[nodiscard]] std::vector<const Score*> get_display_scores(const ScoreObjective& objective) const;

    // ---- teams ----
    [[nodiscard]] ScorePlayerTeam* get_team(std::string_view name) noexcept;
    [[nodiscard]] const ScorePlayerTeam* get_team(std::string_view name) const noexcept;
    // createTeam：名字超过 16 或同名已存在 → std::invalid_argument
    [[nodiscard]] ScorePlayerTeam& create_team(std::string_view name);
    void remove_team(ScorePlayerTeam& team);
    [[nodiscard]] std::vector<std::string_view> team_names() const;
    [[nodiscard]] std::vector<ScorePlayerTeam*> teams() const;
    [[nodiscard]] ScorePlayerTeam* players_team(std::string_view username) noexcept;
    [[nodiscard]] const ScorePlayerTeam* players_team(std::string_view username) const noexcept;
    // addPlayerToTeam：名字超过 40 → std::invalid_argument；队伍不存在返回 false
    virtual bool add_player_to_team(std::string_view player, std::string_view new_team);
    // 原版调用点（addPlayerToTeam / removeEntity）会忽略返回值
    bool remove_player_from_teams(std::string_view player_name);
    // removePlayerFromTeam：玩家不在该队 → std::logic_error（原版 IllegalStateException）
    virtual void remove_player_from_team(std::string_view username, ScorePlayerTeam& player_team);

    // ---- display slots ----
    // setObjectiveInDisplaySlot：槽位越界 → std::out_of_range（原版 ArrayIndexOutOfBoundsException）
    virtual void set_objective_in_display_slot(int slot, const ScoreObjective* objective);
    [[nodiscard]] const ScoreObjective* get_objective_in_display_slot(int slot) const noexcept;
    [[nodiscard]] int objective_display_slot_count(const ScoreObjective& objective) const noexcept;

    // ---- 原版可重写钩子（ServerScoreboard 发包 + markSaveDataDirty）----
    virtual void on_score_objective_added(ScoreObjective& objective) { (void)objective; }
    virtual void on_objective_display_name_changed(ScoreObjective& objective) { (void)objective; }
    virtual void on_score_objective_removed(ScoreObjective& objective) { (void)objective; }
    virtual void on_score_updated(Score& score) { (void)score; }
    virtual void broadcast_score_update(std::string_view score_name) { (void)score_name; }
    virtual void broadcast_score_update(std::string_view score_name, const ScoreObjective* objective) {
        (void)score_name;
        (void)objective;
    }
    virtual void broadcast_team_created(ScorePlayerTeam& team) { (void)team; }
    virtual void broadcast_team_info_update(ScorePlayerTeam& team) { (void)team; }
    virtual void broadcast_team_remove(ScorePlayerTeam& team) { (void)team; }

    // removeEntity：非玩家且已死亡的实体清掉分数与队伍归属
    void remove_entity(std::string_view entity_name, bool is_player, bool is_alive);

    // ---- 静态显示位名（原版 Scoreboard 静态方法）----
    [[nodiscard]] static std::optional<std::string_view> objective_display_slot(int id) noexcept;
    [[nodiscard]] static int objective_display_slot_number(std::string_view name) noexcept;
    [[nodiscard]] static std::span<const std::string_view> display_slot_strings() noexcept;

private:
    StringMap<std::unique_ptr<ScoreObjective>> objectives_;
    std::unordered_map<const Criteria*, std::vector<ScoreObjective*>> criteria_objectives_;
    // entitiesScoreObjectives：实体名 → (objective 指针 → Score)；键允许为空指针（原版 null key）
    StringMap<std::unordered_map<const ScoreObjective*, std::unique_ptr<Score>>> entity_scores_;
    std::array<const ScoreObjective*, kDisplaySlotCount> display_slots_{};
    StringMap<std::unique_ptr<ScorePlayerTeam>> teams_;
    StringMap<ScorePlayerTeam*> team_memberships_;
};

// ---------------------------------------------------------------- ScoreboardSaveData
// 原版 <world>/data/scoreboard.dat：根 compound 的 data 子 compound（MapStorage 布局）
class ScoreboardSaveData {
public:
    explicit ScoreboardSaveData(Scoreboard& scoreboard) noexcept : scoreboard_{scoreboard} {}

    // writeToNBT：Objectives / PlayerScores / Teams / DisplaySlots
    [[nodiscard]] world::nbt::Value write_to_nbt() const;
    // readFromNBT：顺序为 Objectives → PlayerScores → DisplaySlots → Teams
    void read_from_nbt(const world::nbt::Value& compound);
    // MapStorage 外层：{"data": <write_to_nbt()>}
    [[nodiscard]] world::nbt::Value write_saved_data() const;
    void read_saved_data(const world::nbt::Value& root);

private:
    void read_objectives(const world::nbt::List& list);
    void read_scores(const world::nbt::List& list);
    void read_teams(const world::nbt::List& list);
    void read_display_config(const world::nbt::Value& compound);
    void load_team_players(ScorePlayerTeam& team, const world::nbt::List& list);
    [[nodiscard]] world::nbt::List objectives_to_nbt() const;
    [[nodiscard]] world::nbt::List scores_to_nbt() const;
    [[nodiscard]] world::nbt::List teams_to_nbt() const;
    void fill_in_display_slots(world::nbt::Compound& compound) const;

    Scoreboard& scoreboard_;
};

}  // namespace cyane::game
