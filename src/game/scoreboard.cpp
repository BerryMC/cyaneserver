#include "cyane/game/scoreboard.hpp"

#include <algorithm>
#include <cctype>
#include <deque>
#include <mutex>
#include <utility>

namespace cyane::game {

namespace {

using world::nbt::Compound;
using world::nbt::List;
using world::nbt::Tag;
using world::nbt::Value;

// 顺序 = 原版 TextFormatting 枚举声明顺序
constexpr std::array<TextFormattingInfo, 22> kTextFormattings{{
    {"BLACK", "black", "black", '0', 0, false},
    {"DARK_BLUE", "dark_blue", "darkblue", '1', 1, false},
    {"DARK_GREEN", "dark_green", "darkgreen", '2', 2, false},
    {"DARK_AQUA", "dark_aqua", "darkaqua", '3', 3, false},
    {"DARK_RED", "dark_red", "darkred", '4', 4, false},
    {"DARK_PURPLE", "dark_purple", "darkpurple", '5', 5, false},
    {"GOLD", "gold", "gold", '6', 6, false},
    {"GRAY", "gray", "gray", '7', 7, false},
    {"DARK_GRAY", "dark_gray", "darkgray", '8', 8, false},
    {"BLUE", "blue", "blue", '9', 9, false},
    {"GREEN", "green", "green", 'a', 10, false},
    {"AQUA", "aqua", "aqua", 'b', 11, false},
    {"RED", "red", "red", 'c', 12, false},
    {"LIGHT_PURPLE", "light_purple", "lightpurple", 'd', 13, false},
    {"YELLOW", "yellow", "yellow", 'e', 14, false},
    {"WHITE", "white", "white", 'f', 15, false},
    {"OBFUSCATED", "obfuscated", "obfuscated", 'k', -1, true},
    {"BOLD", "bold", "bold", 'l', -1, true},
    {"STRIKETHROUGH", "strikethrough", "strikethrough", 'm', -1, true},
    {"UNDERLINE", "underline", "underline", 'n', -1, true},
    {"ITALIC", "italic", "italic", 'o', -1, true},
    {"RESET", "reset", "reset", 'r', -1, false},
}};

static_assert(std::to_underlying(TextFormatting::reset) == kTextFormattings.size() - 1);

// String.CASE_INSENSITIVE_ORDER.compare：先 toUpperCase 再 toLowerCase 逐字符比，最后比长度
[[nodiscard]] int case_insensitive_compare(std::string_view lhs, std::string_view rhs) noexcept {
    const std::size_t count = std::min(lhs.size(), rhs.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto left = static_cast<unsigned char>(lhs[i]);
        const auto right = static_cast<unsigned char>(rhs[i]);
        if (left == right) {
            continue;
        }
        const int upper_left = std::toupper(left);
        const int upper_right = std::toupper(right);
        if (upper_left == upper_right) {
            continue;
        }
        const int lower_left = std::tolower(upper_left);
        const int lower_right = std::tolower(upper_right);
        if (lower_left != lower_right) {
            return lower_left - lower_right;
        }
    }
    return static_cast<int>(lhs.size()) - static_cast<int>(rhs.size());
}

[[nodiscard]] bool iequals(std::string_view lhs, std::string_view rhs) noexcept {
    return case_insensitive_compare(lhs, rhs) == 0;
}

// lowercaseAlpha(input) == key，无分配
[[nodiscard]] bool alpha_key_equals(std::string_view input, std::string_view key) noexcept {
    std::size_t index = 0;
    for (const char raw : input) {
        const int lower = std::tolower(static_cast<unsigned char>(raw));
        if (lower < 'a' || lower > 'z') {
            continue;
        }
        if (index >= key.size() || key[index] != static_cast<char>(lower)) {
            return false;
        }
        ++index;
    }
    return index == key.size();
}

constexpr std::array<std::string_view, 4> kTeamVisibilityNames{
    "always", "never", "hideForOtherTeams", "hideForOwnTeam"};
constexpr std::array<std::string_view, 4> kCollisionRuleNames{
    "always", "never", "pushOtherTeams", "pushOwnTeam"};

// StatList 的静态 stat.*：StatBase 构造时注册 ScoreCriteriaStat（名字即 statId）
constexpr std::array<std::string_view, 50> kBasicStatIds{{
    "stat.leaveGame", "stat.playOneMinute", "stat.timeSinceDeath", "stat.sneakTime",
    "stat.walkOneCm", "stat.crouchOneCm", "stat.sprintOneCm", "stat.swimOneCm",
    "stat.fallOneCm", "stat.climbOneCm", "stat.flyOneCm", "stat.diveOneCm",
    "stat.minecartOneCm", "stat.boatOneCm", "stat.pigOneCm", "stat.horseOneCm",
    "stat.aviateOneCm", "stat.jump", "stat.drop", "stat.damageDealt",
    "stat.damageTaken", "stat.deaths", "stat.mobKills", "stat.animalsBred",
    "stat.playerKills", "stat.fishCaught", "stat.talkedToVillager", "stat.tradedWithVillager",
    "stat.cakeSlicesEaten", "stat.cauldronFilled", "stat.cauldronUsed", "stat.armorCleaned",
    "stat.bannerCleaned", "stat.brewingstandInteraction", "stat.beaconInteraction",
    "stat.dropperInspected", "stat.hopperInspected", "stat.dispenserInspected",
    "stat.noteblockPlayed", "stat.noteblockTuned", "stat.flowerPotted",
    "stat.trappedChestTriggered", "stat.enderchestOpened", "stat.itemEnchanted",
    "stat.recordPlayed", "stat.furnaceInteraction", "stat.workbenchInteraction",
    "stat.chestOpened", "stat.sleepInBed", "stat.shulkerBoxOpened",
}};

struct CriteriaStore {
    std::deque<Criteria> storage;  // deque：追加不失效已发出的指针
    StringMap<const Criteria*> by_name;

    void add(Criteria criteria) {
        std::string name = criteria.name();
        storage.push_back(std::move(criteria));
        by_name[std::move(name)] = &storage.back();
    }
};

[[nodiscard]] CriteriaStore build_criteria_store() {
    CriteriaStore store;
    // IScoreCriteria 静态字段：普通 ScoreCriteria 可写，ScoreCriteriaHealth/ReadOnly 只读
    store.add(Criteria{"dummy", false, RenderType::integer});
    store.add(Criteria{"trigger", false, RenderType::integer});
    store.add(Criteria{"deathCount", false, RenderType::integer});
    store.add(Criteria{"playerKillCount", false, RenderType::integer});
    store.add(Criteria{"totalKillCount", false, RenderType::integer});
    store.add(Criteria{"health", true, RenderType::hearts});
    store.add(Criteria{"food", true, RenderType::integer});
    store.add(Criteria{"air", true, RenderType::integer});
    store.add(Criteria{"armor", true, RenderType::integer});
    store.add(Criteria{"xp", true, RenderType::integer});
    store.add(Criteria{"level", true, RenderType::integer});
    for (const auto& info : kTextFormattings) {
        if (info.color_index < 0) {
            continue;
        }
        store.add(Criteria{std::string{"teamkill."} + std::string{info.friendly}, false, RenderType::integer});
    }
    for (const auto& info : kTextFormattings) {
        if (info.color_index < 0) {
            continue;
        }
        store.add(Criteria{std::string{"killedByTeam."} + std::string{info.friendly}, false, RenderType::integer});
    }
    for (const std::string_view stat_id : kBasicStatIds) {
        store.add(Criteria{std::string{stat_id}, false, RenderType::integer});
    }
    return store;
}

CriteriaStore& criteria_store() noexcept {
    static CriteriaStore store = build_criteria_store();
    return store;
}

std::mutex& criteria_mutex() noexcept {
    static std::mutex mutex;
    return mutex;
}

struct BuiltinCriteria {
    const Criteria* dummy{};
    const Criteria* trigger{};
    const Criteria* death_count{};
    const Criteria* player_kill_count{};
    const Criteria* total_kill_count{};
    const Criteria* health{};
    const Criteria* food{};
    const Criteria* air{};
    const Criteria* armor{};
    const Criteria* xp{};
    const Criteria* level{};
    std::array<const Criteria*, 16> team_kill{};
    std::array<const Criteria*, 16> killed_by_team{};
};

const BuiltinCriteria& builtin_criteria() noexcept {
    static const BuiltinCriteria instance = [] {
        BuiltinCriteria out;
        out.dummy = criteria_by_name("dummy");
        out.trigger = criteria_by_name("trigger");
        out.death_count = criteria_by_name("deathCount");
        out.player_kill_count = criteria_by_name("playerKillCount");
        out.total_kill_count = criteria_by_name("totalKillCount");
        out.health = criteria_by_name("health");
        out.food = criteria_by_name("food");
        out.air = criteria_by_name("air");
        out.armor = criteria_by_name("armor");
        out.xp = criteria_by_name("xp");
        out.level = criteria_by_name("level");
        for (int color = 0; color < 16; ++color) {
            const auto formatting = text_formatting_from_color_index(color).value_or(TextFormatting::reset);
            const std::string friendly{text_formatting_info(formatting).friendly};
            out.team_kill[static_cast<std::size_t>(color)] = criteria_by_name("teamkill." + friendly);
            out.killed_by_team[static_cast<std::size_t>(color)] = criteria_by_name("killedByTeam." + friendly);
        }
        return out;
    }();
    return instance;
}

// getObjectiveDisplaySlot(i) 的 19 个名字（3-18 = sidebar.team.<color>）
const std::array<std::string, kDisplaySlotArraySize>& slot_names() {
    static const std::array<std::string, kDisplaySlotArraySize> names = [] {
        std::array<std::string, kDisplaySlotArraySize> out{};
        out[0] = "list";
        out[1] = "sidebar";
        out[2] = "belowName";
        for (int id = 3; id < kDisplaySlotCount; ++id) {
            const auto formatting = text_formatting_from_color_index(id - 3);
            if (formatting && *formatting != TextFormatting::reset) {
                out[static_cast<std::size_t>(id)] =
                    std::string{"sidebar.team."} + std::string{text_formatting_info(*formatting).friendly};
            }
        }
        return out;
    }();
    return names;
}

[[nodiscard]] bool is_numeric_tag(Tag tag) noexcept {
    switch (tag) {
        case Tag::i8:
        case Tag::i16:
        case Tag::i32:
        case Tag::i64:
        case Tag::f32:
        case Tag::f64:
            return true;
        default:
            return false;
    }
}

// NBTTagCompound.getString：非字符串标签返回 ""
[[nodiscard]] std::string string_or_empty(const Value& compound, std::string_view key) {
    const Value* value = compound.find(key);
    if (value == nullptr) {
        return {};
    }
    const auto text = value->text();
    return text ? std::string{*text} : std::string{};
}

// NBTTagCompound.getInteger：只认 TAG_Int，否则 0
[[nodiscard]] std::int32_t int_or_zero(const Value& compound, std::string_view key) noexcept {
    const Value* value = compound.find(key);
    if (value == nullptr || !value->is(Tag::i32)) {
        return 0;
    }
    return static_cast<std::int32_t>(value->scalar().value_or(0));
}

// NBTTagCompound.getBoolean：getByte(key) != 0
[[nodiscard]] bool bool_or_false(const Value& compound, std::string_view key) noexcept {
    const Value* value = compound.find(key);
    if (value == nullptr || !value->is(Tag::i8)) {
        return false;
    }
    return value->scalar().value_or(0) != 0;
}

// hasKey(key, 99)：任意数值标签
[[nodiscard]] bool has_numeric(const Value& compound, std::string_view key) noexcept {
    const Value* value = compound.find(key);
    return value != nullptr && is_numeric_tag(value->type);
}

// hasKey(key, 8)
[[nodiscard]] bool has_string(const Value& compound, std::string_view key) noexcept {
    const Value* value = compound.find(key);
    return value != nullptr && value->is(Tag::string);
}

// getTagList(key, type)：不是列表、或非空且元素类型不符 → 空列表
[[nodiscard]] const List& tag_list(const Value& compound, std::string_view key, Tag element) noexcept {
    static const List empty;
    const Value* value = compound.find(key);
    if (value == nullptr) {
        return empty;
    }
    const List* list = value->get_if<List>();
    if (list == nullptr) {
        return empty;
    }
    if (!list->empty() && list->front().type != element) {
        return empty;
    }
    return *list;
}

}  // namespace

// ---------------------------------------------------------------- TextFormatting
const TextFormattingInfo& text_formatting_info(TextFormatting formatting) noexcept {
    return kTextFormattings[static_cast<std::size_t>(formatting)];
}

std::optional<TextFormatting> text_formatting_by_name(std::string_view friendly_name) {
    for (std::size_t i = 0; i < kTextFormattings.size(); ++i) {
        if (alpha_key_equals(friendly_name, kTextFormattings[i].alpha_key)) {
            return static_cast<TextFormatting>(i);
        }
    }
    return std::nullopt;
}

std::optional<TextFormatting> text_formatting_from_color_index(int index) noexcept {
    if (index < 0) {
        return TextFormatting::reset;
    }
    for (std::size_t i = 0; i < kTextFormattings.size(); ++i) {
        if (kTextFormattings[i].color_index == index) {
            return static_cast<TextFormatting>(i);
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- Criteria
std::string_view render_type_name(RenderType type) noexcept {
    return type == RenderType::hearts ? std::string_view{"hearts"} : std::string_view{"integer"};
}

RenderType render_type_by_name(std::string_view name) noexcept {
    return name == "hearts" ? RenderType::hearts : RenderType::integer;
}

const Criteria* criteria_by_name(std::string_view name) noexcept {
    const std::lock_guard<std::mutex> lock{criteria_mutex()};
    const CriteriaStore& store = criteria_store();
    const auto it = store.by_name.find(name);
    return it != store.by_name.end() ? it->second : nullptr;
}

std::vector<std::string_view> criteria_names() {
    const std::lock_guard<std::mutex> lock{criteria_mutex()};
    const CriteriaStore& store = criteria_store();
    std::vector<std::string_view> out;
    out.reserve(store.by_name.size());
    for (const auto& [name, criteria] : store.by_name) {
        out.push_back(name);
    }
    return out;
}

void register_criteria(Criteria criteria) {
    const std::lock_guard<std::mutex> lock{criteria_mutex()};
    criteria_store().add(std::move(criteria));
}

const Criteria& criteria_dummy() noexcept { return *builtin_criteria().dummy; }
const Criteria& criteria_trigger() noexcept { return *builtin_criteria().trigger; }
const Criteria& criteria_death_count() noexcept { return *builtin_criteria().death_count; }
const Criteria& criteria_player_kill_count() noexcept { return *builtin_criteria().player_kill_count; }
const Criteria& criteria_total_kill_count() noexcept { return *builtin_criteria().total_kill_count; }
const Criteria& criteria_health() noexcept { return *builtin_criteria().health; }
const Criteria& criteria_food() noexcept { return *builtin_criteria().food; }
const Criteria& criteria_air() noexcept { return *builtin_criteria().air; }
const Criteria& criteria_armor() noexcept { return *builtin_criteria().armor; }
const Criteria& criteria_xp() noexcept { return *builtin_criteria().xp; }
const Criteria& criteria_level() noexcept { return *builtin_criteria().level; }

// 原版按数组下标取（越界即 AIOOBE），这里夹到 0-15 避免 UB
const Criteria& criteria_team_kill(int color_index) noexcept {
    return *builtin_criteria().team_kill[static_cast<std::size_t>(std::clamp(color_index, 0, 15))];
}

const Criteria& criteria_killed_by_team(int color_index) noexcept {
    return *builtin_criteria().killed_by_team[static_cast<std::size_t>(std::clamp(color_index, 0, 15))];
}

// ---------------------------------------------------------------- Team 枚举
std::string_view team_visibility_name(TeamVisibility visibility) noexcept {
    return kTeamVisibilityNames[static_cast<std::size_t>(visibility)];
}

std::optional<TeamVisibility> team_visibility_by_name(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kTeamVisibilityNames.size(); ++i) {
        if (kTeamVisibilityNames[i] == name) {
            return static_cast<TeamVisibility>(i);
        }
    }
    return std::nullopt;
}

int team_visibility_id(TeamVisibility visibility) noexcept {
    return static_cast<int>(visibility);
}

std::span<const std::string_view> team_visibility_names() noexcept {
    return kTeamVisibilityNames;
}

std::string_view collision_rule_name(CollisionRule rule) noexcept {
    return kCollisionRuleNames[static_cast<std::size_t>(rule)];
}

std::optional<CollisionRule> collision_rule_by_name(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kCollisionRuleNames.size(); ++i) {
        if (kCollisionRuleNames[i] == name) {
            return static_cast<CollisionRule>(i);
        }
    }
    return std::nullopt;
}

int collision_rule_id(CollisionRule rule) noexcept {
    return static_cast<int>(rule);
}

std::span<const std::string_view> collision_rule_names() noexcept {
    return kCollisionRuleNames;
}

// ---------------------------------------------------------------- ScoreObjective
ScoreObjective::ScoreObjective(Scoreboard& scoreboard, std::string name, const Criteria& criteria)
    : scoreboard_{scoreboard},
      name_{std::move(name)},
      criteria_{&criteria},
      render_type_{criteria.render_type()},
      display_name_{name_} {}

void ScoreObjective::set_display_name(std::string display_name) {
    display_name_ = std::move(display_name);
    scoreboard_.on_objective_display_name_changed(*this);
}

void ScoreObjective::set_render_type(RenderType type) {
    render_type_ = type;
    scoreboard_.on_objective_display_name_changed(*this);
}

// ---------------------------------------------------------------- Score
Score::Score(Scoreboard& scoreboard, const ScoreObjective* objective, std::string player_name)
    : scoreboard_{scoreboard}, objective_{objective}, player_name_{std::move(player_name)} {}

void Score::increase_score(int amount) {
    if (objective_ != nullptr && objective_->is_read_only()) {
        throw std::logic_error{"Cannot modify read-only score"};
    }
    // Java int 溢出回绕：用无符号运算避免 UB
    set_score_points(static_cast<int>(static_cast<std::uint32_t>(score_points_) + static_cast<std::uint32_t>(amount)));
}

void Score::decrease_score(int amount) {
    if (objective_ != nullptr && objective_->is_read_only()) {
        throw std::logic_error{"Cannot modify read-only score"};
    }
    set_score_points(static_cast<int>(static_cast<std::uint32_t>(score_points_) - static_cast<std::uint32_t>(amount)));
}

void Score::increment_score() {
    increase_score(1);
}

void Score::set_score_points(int points) {
    const int previous = score_points_;
    score_points_ = points;
    if (previous != points || force_update_) {
        force_update_ = false;
        scoreboard_.on_score_updated(*this);
    }
}

bool score_less(const Score& lhs, const Score& rhs) noexcept {
    if (lhs.score_points() > rhs.score_points()) {
        return false;
    }
    if (lhs.score_points() < rhs.score_points()) {
        return true;
    }
    return case_insensitive_compare(rhs.player_name(), lhs.player_name()) < 0;
}

// ---------------------------------------------------------------- ScorePlayerTeam
ScorePlayerTeam::ScorePlayerTeam(Scoreboard& scoreboard, std::string name)
    : scoreboard_{scoreboard}, name_{std::move(name)}, display_name_{name_} {}

void ScorePlayerTeam::set_display_name(std::string display_name) {
    display_name_ = std::move(display_name);
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_prefix(std::string prefix) {
    prefix_ = std::move(prefix);
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_suffix(std::string suffix) {
    suffix_ = std::move(suffix);
    scoreboard_.broadcast_team_info_update(*this);
}

std::string ScorePlayerTeam::format_string(std::string_view input) const {
    std::string out;
    out.reserve(prefix_.size() + input.size() + suffix_.size());
    out.append(prefix_).append(input).append(suffix_);
    return out;
}

std::string ScorePlayerTeam::format_player_name(const ScorePlayerTeam* team, std::string_view input) {
    return team == nullptr ? std::string{input} : team->format_string(input);
}

void ScorePlayerTeam::set_allow_friendly_fire(bool friendly_fire) {
    allow_friendly_fire_ = friendly_fire;
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_see_friendly_invisibles(bool friendly_invisibles) {
    see_friendly_invisibles_ = friendly_invisibles;
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_name_tag_visibility(TeamVisibility visibility) {
    name_tag_visibility_ = visibility;
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_death_message_visibility(TeamVisibility visibility) {
    death_message_visibility_ = visibility;
    scoreboard_.broadcast_team_info_update(*this);
}

void ScorePlayerTeam::set_collision_rule(CollisionRule rule) {
    collision_rule_ = rule;
    scoreboard_.broadcast_team_info_update(*this);
}

int ScorePlayerTeam::friendly_flags() const noexcept {
    int flags = 0;
    if (allow_friendly_fire_) {
        flags |= 1;
    }
    if (see_friendly_invisibles_) {
        flags |= 2;
    }
    return flags;
}

void ScorePlayerTeam::set_friendly_flags(int flags) {
    set_allow_friendly_fire((flags & 1) > 0);
    set_see_friendly_invisibles((flags & 2) > 0);
}

// ---------------------------------------------------------------- Scoreboard
ScoreObjective* Scoreboard::get_objective(std::string_view name) noexcept {
    const auto it = objectives_.find(name);
    return it != objectives_.end() ? it->second.get() : nullptr;
}

const ScoreObjective* Scoreboard::get_objective(std::string_view name) const noexcept {
    const auto it = objectives_.find(name);
    return it != objectives_.end() ? it->second.get() : nullptr;
}

ScoreObjective& Scoreboard::add_objective(std::string_view name, const Criteria& criteria) {
    if (name.size() > 16) {
        throw std::invalid_argument{"The objective name '" + std::string{name} + "' is too long!"};
    }
    if (get_objective(name) != nullptr) {
        throw std::invalid_argument{"An objective with the name '" + std::string{name} + "' already exists!"};
    }
    auto objective = std::make_unique<ScoreObjective>(*this, std::string{name}, criteria);
    ScoreObjective* raw = objective.get();
    criteria_objectives_[&criteria].push_back(raw);
    objectives_.emplace(std::string{name}, std::move(objective));
    on_score_objective_added(*raw);
    return *raw;
}

void Scoreboard::remove_objective(ScoreObjective& objective) {
    // 原版由 GC 持有已移除的对象，后续仍要读它；这里把所有权挪到局部变量，函数结束才析构
    std::unique_ptr<ScoreObjective> owned;
    if (const auto it = objectives_.find(objective.name()); it != objectives_.end()) {
        owned = std::move(it->second);
        objectives_.erase(it);
    }
    for (int slot = 0; slot < kDisplaySlotCount; ++slot) {
        if (get_objective_in_display_slot(slot) == &objective) {
            set_objective_in_display_slot(slot, nullptr);
        }
    }
    if (const auto it = criteria_objectives_.find(objective.criteria()); it != criteria_objectives_.end()) {
        std::erase(it->second, &objective);
    }
    // 原版只删内层条目，外层实体键保留（getObjectiveNames 仍会列出这些实体）
    for (auto& [entity, scores] : entity_scores_) {
        scores.erase(&objective);
    }
    on_score_objective_removed(objective);
}

std::vector<ScoreObjective*> Scoreboard::objectives() const {
    std::vector<ScoreObjective*> out;
    out.reserve(objectives_.size());
    for (const auto& [name, objective] : objectives_) {
        out.push_back(objective.get());
    }
    return out;
}

std::vector<const ScoreObjective*> Scoreboard::objectives_from_criteria(const Criteria& criteria) const {
    std::vector<const ScoreObjective*> out;
    const auto it = criteria_objectives_.find(&criteria);
    if (it == criteria_objectives_.end()) {
        return out;
    }
    out.reserve(it->second.size());
    for (const ScoreObjective* objective : it->second) {
        out.push_back(objective);
    }
    return out;
}

std::vector<std::string_view> Scoreboard::objective_names() const {
    std::vector<std::string_view> out;
    out.reserve(objectives_.size());
    for (const auto& [name, objective] : objectives_) {
        out.push_back(name);
    }
    return out;
}

std::vector<std::string_view> Scoreboard::get_objective_names() const {
    std::vector<std::string_view> out;
    out.reserve(entity_scores_.size());
    for (const auto& [entity, scores] : entity_scores_) {
        out.push_back(entity);
    }
    return out;
}

bool Scoreboard::entity_has_objective(std::string_view name, const ScoreObjective& objective) const noexcept {
    const auto entity = entity_scores_.find(name);
    return entity != entity_scores_.end() && entity->second.contains(&objective);
}

Score* Scoreboard::get_score(std::string_view name, const ScoreObjective& objective) noexcept {
    const auto entity = entity_scores_.find(name);
    if (entity == entity_scores_.end()) {
        return nullptr;
    }
    const auto it = entity->second.find(&objective);
    return it != entity->second.end() ? it->second.get() : nullptr;
}

const Score* Scoreboard::get_score(std::string_view name, const ScoreObjective& objective) const noexcept {
    const auto entity = entity_scores_.find(name);
    if (entity == entity_scores_.end()) {
        return nullptr;
    }
    const auto it = entity->second.find(&objective);
    return it != entity->second.end() ? it->second.get() : nullptr;
}

Score& Scoreboard::get_or_create_score(std::string_view name, const ScoreObjective* objective) {
    if (name.size() > 40) {
        throw std::invalid_argument{"The player name '" + std::string{name} + "' is too long!"};
    }
    auto& scores = entity_scores_[std::string{name}];
    if (const auto it = scores.find(objective); it != scores.end()) {
        return *it->second;
    }
    auto score = std::make_unique<Score>(*this, objective, std::string{name});
    Score* raw = score.get();
    scores.emplace(objective, std::move(score));
    return *raw;
}

void Scoreboard::remove_objective_from_entity(std::string_view name, const ScoreObjective* objective) {
    if (objective == nullptr) {
        const auto entity = entity_scores_.find(name);
        if (entity != entity_scores_.end()) {
            entity_scores_.erase(entity);
            broadcast_score_update(name);
        }
        return;
    }
    const auto entity = entity_scores_.find(name);
    if (entity == entity_scores_.end()) {
        return;
    }
    const bool removed = entity->second.erase(objective) > 0;
    if (entity->second.size() < 1) {
        entity_scores_.erase(entity);
        broadcast_score_update(name);
    } else if (removed) {
        broadcast_score_update(name, objective);
    }
}

std::vector<const Score*> Scoreboard::scores() const {
    std::vector<const Score*> out;
    for (const auto& [entity, scores] : entity_scores_) {
        for (const auto& [objective, score] : scores) {
            out.push_back(score.get());
        }
    }
    return out;
}

std::vector<const Score*> Scoreboard::scores_for_entity(std::string_view name) const {
    std::vector<const Score*> out;
    const auto entity = entity_scores_.find(name);
    if (entity == entity_scores_.end()) {
        return out;
    }
    out.reserve(entity->second.size());
    for (const auto& [objective, score] : entity->second) {
        out.push_back(score.get());
    }
    return out;
}

std::vector<const Score*> Scoreboard::get_sorted_scores(const ScoreObjective& objective) const {
    std::vector<const Score*> out;
    for (const auto& [entity, scores] : entity_scores_) {
        if (const auto it = scores.find(&objective); it != scores.end()) {
            out.push_back(it->second.get());
        }
    }
    std::ranges::sort(out, [](const Score* lhs, const Score* rhs) { return score_less(*lhs, *rhs); });
    return out;
}

std::vector<const Score*> Scoreboard::get_display_scores(const ScoreObjective& objective) const {
    std::vector<const Score*> out = get_sorted_scores(objective);
    std::ranges::reverse(out);
    return out;
}

ScorePlayerTeam* Scoreboard::get_team(std::string_view name) noexcept {
    const auto it = teams_.find(name);
    return it != teams_.end() ? it->second.get() : nullptr;
}

const ScorePlayerTeam* Scoreboard::get_team(std::string_view name) const noexcept {
    const auto it = teams_.find(name);
    return it != teams_.end() ? it->second.get() : nullptr;
}

ScorePlayerTeam& Scoreboard::create_team(std::string_view name) {
    if (name.size() > 16) {
        throw std::invalid_argument{"The team name '" + std::string{name} + "' is too long!"};
    }
    if (get_team(name) != nullptr) {
        throw std::invalid_argument{"A team with the name '" + std::string{name} + "' already exists!"};
    }
    auto team = std::make_unique<ScorePlayerTeam>(*this, std::string{name});
    ScorePlayerTeam* raw = team.get();
    teams_.emplace(std::string{name}, std::move(team));
    broadcast_team_created(*raw);
    return *raw;
}

void Scoreboard::remove_team(ScorePlayerTeam& team) {
    // 同 remove_objective：移除后仍要读成员集合并广播
    std::unique_ptr<ScorePlayerTeam> owned;
    if (const auto it = teams_.find(team.name()); it != teams_.end()) {
        owned = std::move(it->second);
        teams_.erase(it);
    }
    for (const auto& member : team.members()) {
        if (const auto it = team_memberships_.find(member); it != team_memberships_.end()) {
            team_memberships_.erase(it);
        }
    }
    broadcast_team_remove(team);
}

std::vector<std::string_view> Scoreboard::team_names() const {
    std::vector<std::string_view> out;
    out.reserve(teams_.size());
    for (const auto& [name, team] : teams_) {
        out.push_back(name);
    }
    return out;
}

std::vector<ScorePlayerTeam*> Scoreboard::teams() const {
    std::vector<ScorePlayerTeam*> out;
    out.reserve(teams_.size());
    for (const auto& [name, team] : teams_) {
        out.push_back(team.get());
    }
    return out;
}

ScorePlayerTeam* Scoreboard::players_team(std::string_view username) noexcept {
    const auto it = team_memberships_.find(username);
    return it != team_memberships_.end() ? it->second : nullptr;
}

const ScorePlayerTeam* Scoreboard::players_team(std::string_view username) const noexcept {
    const auto it = team_memberships_.find(username);
    return it != team_memberships_.end() ? it->second : nullptr;
}

bool Scoreboard::add_player_to_team(std::string_view player, std::string_view new_team) {
    if (player.size() > 40) {
        throw std::invalid_argument{"The player name '" + std::string{player} + "' is too long!"};
    }
    ScorePlayerTeam* team = get_team(new_team);
    if (team == nullptr) {
        return false;
    }
    if (players_team(player) != nullptr) {
        remove_player_from_teams(player);
    }
    team_memberships_[std::string{player}] = team;
    team->members().insert(std::string{player});
    return true;
}

bool Scoreboard::remove_player_from_teams(std::string_view player_name) {
    ScorePlayerTeam* team = players_team(player_name);
    if (team == nullptr) {
        return false;
    }
    remove_player_from_team(player_name, *team);
    return true;
}

void Scoreboard::remove_player_from_team(std::string_view username, ScorePlayerTeam& player_team) {
    if (players_team(username) != &player_team) {
        throw std::logic_error{"Player is either on another team or not on any team. Cannot remove from team '" +
                               player_team.name() + "'."};
    }
    if (const auto it = team_memberships_.find(username); it != team_memberships_.end()) {
        team_memberships_.erase(it);
    }
    player_team.members().erase(std::string{username});
}

void Scoreboard::set_objective_in_display_slot(int slot, const ScoreObjective* objective) {
    if (slot < 0 || slot >= kDisplaySlotCount) {
        throw std::out_of_range{"scoreboard display slot out of range"};
    }
    display_slots_[static_cast<std::size_t>(slot)] = objective;
}

const ScoreObjective* Scoreboard::get_objective_in_display_slot(int slot) const noexcept {
    if (slot < 0 || slot >= kDisplaySlotCount) {
        return nullptr;
    }
    return display_slots_[static_cast<std::size_t>(slot)];
}

int Scoreboard::objective_display_slot_count(const ScoreObjective& objective) const noexcept {
    int count = 0;
    for (const ScoreObjective* slot_objective : display_slots_) {
        if (slot_objective == &objective) {
            ++count;
        }
    }
    return count;
}

void Scoreboard::remove_entity(std::string_view entity_name, bool is_player, bool is_alive) {
    if (!is_player && !is_alive) {
        remove_objective_from_entity(entity_name, nullptr);
        remove_player_from_teams(entity_name);
    }
}

std::optional<std::string_view> Scoreboard::objective_display_slot(int id) noexcept {
    if (id < 0 || id >= kDisplaySlotCount) {
        return std::nullopt;
    }
    return std::string_view{slot_names()[static_cast<std::size_t>(id)]};
}

int Scoreboard::objective_display_slot_number(std::string_view name) noexcept {
    if (iequals(name, "list")) {
        return 0;
    }
    if (iequals(name, "sidebar")) {
        return 1;
    }
    if (iequals(name, "belowName")) {
        return 2;
    }
    constexpr std::string_view kTeamPrefix{"sidebar.team."};
    if (name.starts_with(kTeamPrefix)) {
        const auto formatting = text_formatting_by_name(name.substr(kTeamPrefix.size()));
        if (formatting) {
            const int color_index = text_formatting_info(*formatting).color_index;
            if (color_index >= 0) {
                return color_index + 3;
            }
        }
    }
    return -1;
}

std::span<const std::string_view> Scoreboard::display_slot_strings() noexcept {
    static const std::array<std::string_view, kDisplaySlotArraySize> views = [] {
        std::array<std::string_view, kDisplaySlotArraySize> out{};
        const auto& names = slot_names();
        for (std::size_t i = 0; i < names.size(); ++i) {
            out[i] = names[i];
        }
        return out;
    }();
    return views;
}

// ---------------------------------------------------------------- ScoreboardSaveData
Value ScoreboardSaveData::write_to_nbt() const {
    Compound compound;
    compound.emplace_back("Objectives", world::nbt::make_list(objectives_to_nbt()));
    compound.emplace_back("PlayerScores", world::nbt::make_list(scores_to_nbt()));
    compound.emplace_back("Teams", world::nbt::make_list(teams_to_nbt()));
    fill_in_display_slots(compound);
    return world::nbt::make_compound(std::move(compound));
}

void ScoreboardSaveData::read_from_nbt(const Value& compound) {
    read_objectives(tag_list(compound, "Objectives", Tag::compound));
    read_scores(tag_list(compound, "PlayerScores", Tag::compound));
    if (const Value* slots = compound.find("DisplaySlots"); slots != nullptr && slots->is(Tag::compound)) {
        read_display_config(*slots);
    }
    read_teams(tag_list(compound, "Teams", Tag::compound));
}

Value ScoreboardSaveData::write_saved_data() const {
    Compound root;
    root.emplace_back("data", write_to_nbt());
    return world::nbt::make_compound(std::move(root));
}

void ScoreboardSaveData::read_saved_data(const Value& root) {
    const Value* data = root.find("data");
    if (data == nullptr || !data->is(Tag::compound)) {
        return;
    }
    read_from_nbt(*data);
}

void ScoreboardSaveData::read_objectives(const List& list) {
    for (const Value& entry : list) {
        if (!entry.is(Tag::compound)) {
            continue;
        }
        const Criteria* criteria = criteria_by_name(string_or_empty(entry, "CriteriaName"));
        if (criteria == nullptr) {
            continue;
        }
        std::string name = string_or_empty(entry, "Name");
        if (name.size() > 16) {
            name.resize(16);
        }
        ScoreObjective& objective = scoreboard_.add_objective(name, *criteria);
        objective.set_display_name(string_or_empty(entry, "DisplayName"));
        objective.set_render_type(render_type_by_name(string_or_empty(entry, "RenderType")));
    }
}

void ScoreboardSaveData::read_scores(const List& list) {
    for (const Value& entry : list) {
        if (!entry.is(Tag::compound)) {
            continue;
        }
        // 目标不存在时原版仍建 Score（objective 为 null），写回时跳过
        const ScoreObjective* objective = scoreboard_.get_objective(string_or_empty(entry, "Objective"));
        std::string name = string_or_empty(entry, "Name");
        if (name.size() > 40) {
            name.resize(40);
        }
        Score& score = scoreboard_.get_or_create_score(name, objective);
        score.set_score_points(int_or_zero(entry, "Score"));
        if (entry.find("Locked") != nullptr) {
            score.set_locked(bool_or_false(entry, "Locked"));
        }
    }
}

void ScoreboardSaveData::read_teams(const List& list) {
    for (const Value& entry : list) {
        if (!entry.is(Tag::compound)) {
            continue;
        }
        std::string name = string_or_empty(entry, "Name");
        if (name.size() > 16) {
            name.resize(16);
        }
        ScorePlayerTeam& team = scoreboard_.create_team(name);
        std::string display_name = string_or_empty(entry, "DisplayName");
        if (display_name.size() > 32) {
            display_name.resize(32);
        }
        team.set_display_name(std::move(display_name));
        // 原版 getValueByName 返回 null 时把 color 置空（后续写盘 NPE），这里保持默认 RESET
        if (has_string(entry, "TeamColor")) {
            if (const auto formatting = text_formatting_by_name(string_or_empty(entry, "TeamColor"))) {
                team.set_color(*formatting);
            }
        }
        team.set_prefix(string_or_empty(entry, "Prefix"));
        team.set_suffix(string_or_empty(entry, "Suffix"));
        if (has_numeric(entry, "AllowFriendlyFire")) {
            team.set_allow_friendly_fire(bool_or_false(entry, "AllowFriendlyFire"));
        }
        if (has_numeric(entry, "SeeFriendlyInvisibles")) {
            team.set_see_friendly_invisibles(bool_or_false(entry, "SeeFriendlyInvisibles"));
        }
        if (has_string(entry, "NameTagVisibility")) {
            if (const auto visibility = team_visibility_by_name(string_or_empty(entry, "NameTagVisibility"))) {
                team.set_name_tag_visibility(*visibility);
            }
        }
        if (has_string(entry, "DeathMessageVisibility")) {
            if (const auto visibility = team_visibility_by_name(string_or_empty(entry, "DeathMessageVisibility"))) {
                team.set_death_message_visibility(*visibility);
            }
        }
        if (has_string(entry, "CollisionRule")) {
            if (const auto rule = collision_rule_by_name(string_or_empty(entry, "CollisionRule"))) {
                team.set_collision_rule(*rule);
            }
        }
        load_team_players(team, tag_list(entry, "Players", Tag::string));
    }
}

void ScoreboardSaveData::load_team_players(ScorePlayerTeam& team, const List& list) {
    for (const Value& entry : list) {
        const auto name = entry.text();
        if (!name) {
            continue;
        }
        scoreboard_.add_player_to_team(*name, team.name());
    }
}

void ScoreboardSaveData::read_display_config(const Value& compound) {
    for (int slot = 0; slot < kDisplaySlotCount; ++slot) {
        const std::string key = "slot_" + std::to_string(slot);
        if (!has_string(compound, key)) {
            continue;
        }
        scoreboard_.set_objective_in_display_slot(slot, scoreboard_.get_objective(string_or_empty(compound, key)));
    }
}

List ScoreboardSaveData::objectives_to_nbt() const {
    List list;
    for (const ScoreObjective* objective : scoreboard_.objectives()) {
        Compound compound;
        compound.emplace_back("Name", world::nbt::make_string(objective->name()));
        compound.emplace_back("CriteriaName", world::nbt::make_string(objective->criteria()->name()));
        compound.emplace_back("DisplayName", world::nbt::make_string(objective->display_name()));
        compound.emplace_back("RenderType",
                              world::nbt::make_string(std::string{render_type_name(objective->render_type())}));
        list.push_back(world::nbt::make_compound(std::move(compound)));
    }
    return list;
}

List ScoreboardSaveData::scores_to_nbt() const {
    List list;
    for (const Score* score : scoreboard_.scores()) {
        if (score->objective() == nullptr) {
            continue;
        }
        Compound compound;
        compound.emplace_back("Name", world::nbt::make_string(score->player_name()));
        compound.emplace_back("Objective", world::nbt::make_string(score->objective()->name()));
        compound.emplace_back("Score", world::nbt::make_i32(score->score_points()));
        compound.emplace_back("Locked", world::nbt::make_i8(score->locked() ? std::int8_t{1} : std::int8_t{0}));
        list.push_back(world::nbt::make_compound(std::move(compound)));
    }
    return list;
}

List ScoreboardSaveData::teams_to_nbt() const {
    List list;
    for (const ScorePlayerTeam* team : scoreboard_.teams()) {
        Compound compound;
        compound.emplace_back("Name", world::nbt::make_string(team->name()));
        compound.emplace_back("DisplayName", world::nbt::make_string(team->display_name()));
        const TextFormattingInfo& color = text_formatting_info(team->color());
        if (color.color_index >= 0) {
            compound.emplace_back("TeamColor", world::nbt::make_string(std::string{color.friendly}));
        }
        compound.emplace_back("Prefix", world::nbt::make_string(team->prefix()));
        compound.emplace_back("Suffix", world::nbt::make_string(team->suffix()));
        compound.emplace_back("AllowFriendlyFire",
                              world::nbt::make_i8(team->allow_friendly_fire() ? std::int8_t{1} : std::int8_t{0}));
        compound.emplace_back("SeeFriendlyInvisibles",
                              world::nbt::make_i8(team->see_friendly_invisibles() ? std::int8_t{1} : std::int8_t{0}));
        compound.emplace_back("NameTagVisibility",
                              world::nbt::make_string(std::string{team_visibility_name(team->name_tag_visibility())}));
        compound.emplace_back(
            "DeathMessageVisibility",
            world::nbt::make_string(std::string{team_visibility_name(team->death_message_visibility())}));
        compound.emplace_back("CollisionRule",
                              world::nbt::make_string(std::string{collision_rule_name(team->collision_rule())}));
        List players;
        for (const auto& member : team->members()) {
            players.push_back(world::nbt::make_string(member));
        }
        compound.emplace_back("Players", world::nbt::make_list(std::move(players)));
        list.push_back(world::nbt::make_compound(std::move(compound)));
    }
    return list;
}

void ScoreboardSaveData::fill_in_display_slots(Compound& compound) const {
    Compound slots;
    bool any = false;
    for (int slot = 0; slot < kDisplaySlotCount; ++slot) {
        const ScoreObjective* objective = scoreboard_.get_objective_in_display_slot(slot);
        if (objective == nullptr) {
            continue;
        }
        slots.emplace_back("slot_" + std::to_string(slot), world::nbt::make_string(objective->name()));
        any = true;
    }
    if (any) {
        compound.emplace_back("DisplaySlots", world::nbt::make_compound(std::move(slots)));
    }
}

}  // namespace cyane::game
