#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cyane/core/json_parse.hpp"
#include "cyane/proto/json.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/item/potion.hpp"
#include "cyane/world/block_states.hpp"

namespace cyane::game::advancement {

using core::JsonValue;
using Requirements = std::vector<std::vector<std::string>>;
using ItemStack = item::ItemStack;

inline constexpr std::string_view kVanillaAdvancementsDirectory = "assets/minecraft/advancements";
inline constexpr std::size_t kVanillaPlayerInventorySlotCount = 41;

inline constexpr std::array<std::string_view, 28> kVanillaTriggerIds{
    "minecraft:impossible",
    "minecraft:player_killed_entity",
    "minecraft:entity_killed_player",
    "minecraft:enter_block",
    "minecraft:inventory_changed",
    "minecraft:recipe_unlocked",
    "minecraft:player_hurt_entity",
    "minecraft:entity_hurt_player",
    "minecraft:enchanted_item",
    "minecraft:brewed_potion",
    "minecraft:construct_beacon",
    "minecraft:used_ender_eye",
    "minecraft:summoned_entity",
    "minecraft:bred_animals",
    "minecraft:location",
    "minecraft:slept_in_bed",
    "minecraft:cured_zombie_villager",
    "minecraft:villager_trade",
    "minecraft:item_durability_changed",
    "minecraft:levitation",
    "minecraft:changed_dimension",
    "minecraft:tick",
    "minecraft:tame_animal",
    "minecraft:placed_block",
    "minecraft:consume_item",
    "minecraft:effects_changed",
    "minecraft:used_totem",
    "minecraft:nether_travel",
};

enum class FrameType : std::uint8_t { Task, Challenge, Goal };

[[nodiscard]] inline std::string_view frame_name(FrameType frame) noexcept {
    switch (frame) {
        case FrameType::Task: return "task";
        case FrameType::Challenge: return "challenge";
        case FrameType::Goal: return "goal";
    }
    return "task";
}

struct ItemIcon {
    std::string item;
    std::int32_t data{};
    std::optional<JsonValue> nbt;
};

struct DisplayDefinition {
    ItemIcon icon;
    JsonValue title;
    JsonValue description;
    std::optional<std::string> background;
    FrameType frame{FrameType::Task};
    bool show_toast{true};
    bool announce_to_chat{true};
    bool hidden{false};
    // AdvancementTreeNode.layout 计算出的树坐标（服务端发送给客户端）
    float x{0.0F};
    float y{0.0F};
};

struct CriterionDefinition {
    std::string trigger;
    JsonValue conditions{JsonValue::make_object({})};
};

struct AdvancementRewards {
    std::int32_t experience{};
    std::vector<std::string> loot;
    std::vector<std::string> recipes;
    std::optional<std::string> function;
};

struct AdvancementDefinition {
    std::string id;
    std::optional<std::string> parent;
    std::optional<DisplayDefinition> display;
    std::map<std::string, CriterionDefinition> criteria;
    Requirements requirements;
    AdvancementRewards rewards;
};

struct AdvancementParseResult {
    std::optional<AdvancementDefinition> definition;
    std::string error;
    std::string unknown_trigger;

    [[nodiscard]] explicit operator bool() const noexcept { return definition.has_value(); }
};

namespace detail {

[[nodiscard]] inline std::string serialize_json_value(const JsonValue& value) {
    switch (value.type()) {
        case JsonValue::Type::String:
            return proto::json_string(value.as_string());
        case JsonValue::Type::Number:
            return std::format("{}", value.as_number());
        case JsonValue::Type::Bool:
            return value.as_bool() ? "true" : "false";
        case JsonValue::Type::Null:
            return "null";
        case JsonValue::Type::Array: {
            std::string out{"["};
            bool first = true;
            for (const auto& item : value.as_array()) {
                if (!first) out.push_back(',');
                first = false;
                out += serialize_json_value(item);
            }
            out.push_back(']');
            return out;
        }
        case JsonValue::Type::Object: {
            std::vector<std::string_view> keys;
            keys.reserve(value.as_object().size());
            for (const auto& [key, unused] : value.as_object()) {
                (void)unused;
                keys.push_back(key);
            }
            std::ranges::sort(keys);
            std::string out{"{"};
            bool first = true;
            for (const auto key : keys) {
                if (!first) out.push_back(',');
                first = false;
                proto::append_json_string(out, key);
                out.push_back(':');
                out += serialize_json_value(*value.find(key));
            }
            out.push_back('}');
            return out;
        }
    }
    return "null";
}

[[nodiscard]] inline std::string chat_component_json(const JsonValue& value) {
    if (value.is_string()) {
        return std::string{"{\"text\":"} + proto::json_string(value.as_string()) + "}";
    }
    return serialize_json_value(value);
}

// 对应 PlayerAdvancements.grantCriterion 的公告：chat.type.advancement.<frame>
[[nodiscard]] inline std::string advancement_announcement_json(
    const AdvancementDefinition& definition, std::string_view player_name) {
    if (!definition.display.has_value() || !definition.display->announce_to_chat) {
        return {};
    }
    std::string out{"{\"translate\":"};
    proto::append_json_string(
        out, std::string{"chat.type.advancement."} + std::string{frame_name(definition.display->frame)});
    out += ",\"with\":[{\"text\":";
    proto::append_json_string(out, player_name);
    out += "},";
    out += chat_component_json(definition.display->title);
    out += "]}";
    return out;
}

[[nodiscard]] inline bool is_namespace_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}

[[nodiscard]] inline bool is_path_char(char c) noexcept {
    return is_namespace_char(c) || c == '/';
}

[[nodiscard]] inline std::optional<std::string> resource_location(std::string_view value) {
    if (value.empty()) return std::nullopt;
    const auto colon = value.find(':');
    std::string name_space = colon == std::string_view::npos ? "minecraft" : std::string{value.substr(0, colon)};
    std::string path = colon == std::string_view::npos ? std::string{value} : std::string{value.substr(colon + 1)};
    if (name_space.empty() || path.empty()) return std::nullopt;
    std::ranges::transform(name_space, name_space.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    std::ranges::transform(path, path.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    for (const char c : name_space) {
        if (!is_namespace_char(c)) return std::nullopt;
    }
    for (const char c : path) {
        if (!is_path_char(c)) return std::nullopt;
    }
    std::string result;
    result.reserve(name_space.size() + path.size() + 1);
    result.append(name_space);
    result.push_back(':');
    result.append(path);
    return result;
}

[[nodiscard]] inline bool known_trigger(std::string_view id) noexcept {
    for (const auto trigger : kVanillaTriggerIds) {
        if (trigger == id) return true;
    }
    return false;
}

[[nodiscard]] inline std::optional<std::int32_t> int32_value(const JsonValue& value) noexcept {
    if (!value.is_number()) return std::nullopt;
    const double number = value.as_number();
    if (!std::isfinite(number) || std::trunc(number) != number ||
        number < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
        number > static_cast<double>(std::numeric_limits<std::int32_t>::max())) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(number);
}

[[nodiscard]] inline bool optional_bool(const JsonValue& object, std::string_view key, bool fallback,
                                        bool& output) noexcept {
    const auto* value = object.find(key);
    if (value == nullptr) {
        output = fallback;
        return true;
    }
    if (!value->is_bool()) return false;
    output = value->as_bool();
    return true;
}

[[nodiscard]] inline bool read_string_array(const JsonValue& object, std::string_view key,
                                            std::vector<std::string>& output, bool resource_ids,
                                            std::string& error) {
    const auto* value = object.find(key);
    if (value == nullptr) return true;
    if (!value->is_array()) {
        error = "'" + std::string{key} + "' must be an array";
        return false;
    }
    for (std::size_t i = 0; i < value->as_array().size(); ++i) {
        const auto& entry = value->as_array()[i];
        if (!entry.is_string()) {
            error = "'" + std::string{key} + "[" + std::to_string(i) + "]' must be a string";
            return false;
        }
        const auto text = entry.as_string();
        if (resource_ids) {
            auto id = resource_location(text);
            if (!id) {
                error = "invalid resource location '" + std::string{text} + "'";
                return false;
            }
            output.push_back(std::move(*id));
        } else {
            output.emplace_back(text);
        }
    }
    return true;
}

[[nodiscard]] inline std::optional<FrameType> parse_frame(std::string_view name) noexcept {
    if (name == "task") return FrameType::Task;
    if (name == "challenge") return FrameType::Challenge;
    if (name == "goal") return FrameType::Goal;
    return std::nullopt;
}

inline void append_quoted(std::string& output, std::string_view value) {
    proto::append_json_string(output, value);
}

[[nodiscard]] inline bool all_digits(std::string_view value, std::size_t begin, std::size_t length) noexcept {
    for (std::size_t i = begin; i < begin + length; ++i) {
        if (value[i] < '0' || value[i] > '9') return false;
    }
    return true;
}

[[nodiscard]] inline int decimal(std::string_view value, std::size_t begin, std::size_t length) noexcept {
    int number = 0;
    for (std::size_t i = begin; i < begin + length; ++i) number = number * 10 + (value[i] - '0');
    return number;
}

struct BoundRange {
    bool has_min{};
    bool has_max{};
    float min{};
    float max{};
};

[[nodiscard]] inline std::optional<BoundRange> parse_bound_range(const JsonValue* bound) noexcept {
    if (bound == nullptr || bound->is_null()) return BoundRange{};
    const auto read_number = [](const JsonValue* entry) -> std::optional<float> {
        if (entry == nullptr || !entry->is_number()) return std::nullopt;
        const double number_value = entry->as_number();
        if (!std::isfinite(number_value)) return std::nullopt;
        return static_cast<float>(number_value);
    };
    if (bound->is_number()) {
        const auto value = read_number(bound);
        if (!value) return std::nullopt;
        return BoundRange{true, true, *value, *value};
    }
    if (!bound->is_object()) return std::nullopt;
    for (const auto& [key, unused] : bound->as_object()) {
        (void)unused;
        if (key != "min" && key != "max") return std::nullopt;
    }
    BoundRange range;
    if (const auto* minimum = bound->find("min"); minimum != nullptr) {
        const auto value = read_number(minimum);
        if (!value) return std::nullopt;
        range.has_min = true;
        range.min = *value;
    }
    if (const auto* maximum = bound->find("max"); maximum != nullptr) {
        const auto value = read_number(maximum);
        if (!value) return std::nullopt;
        range.has_max = true;
        range.max = *value;
    }
    return range;
}

[[nodiscard]] inline bool range_test(const BoundRange& range, float value) noexcept {
    if (range.has_min && range.min > value) return false;
    if (range.has_max && range.max < value) return false;
    return true;
}

// MinMaxBounds.testSquare：距离比较把上下界各自平方后与平方距离比较
[[nodiscard]] inline bool square_range_test(const BoundRange& range, double value) noexcept {
    if (range.has_min && static_cast<double>(range.min * range.min) > value) return false;
    if (range.has_max && static_cast<double>(range.max * range.max) < value) return false;
    return true;
}

[[nodiscard]] inline bool bound_test(const JsonValue* bound, float value) noexcept {
    const auto range = parse_bound_range(bound);
    return range.has_value() && range_test(*range, value);
}

[[nodiscard]] inline std::optional<std::int32_t> item_id(std::string_view name) noexcept {
    const auto canonical = resource_location(name);
    if (!canonical || !canonical->starts_with("minecraft:")) return std::nullopt;
    const auto id = item::item_id_by_name(std::string_view{*canonical}.substr(10));
    return id < 0 ? std::nullopt : std::optional<std::int32_t>{id};
}

[[nodiscard]] inline std::optional<std::int32_t> block_id(std::string_view name) noexcept {
    const auto canonical = resource_location(name);
    if (!canonical || !canonical->starts_with("minecraft:")) return std::nullopt;
    const auto path = std::string_view{*canonical}.substr(10);
    for (const auto& entry : world::block_states::kBlockNames) {
        if (entry.name == path) return entry.id;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::string_view dimension_name(std::int32_t dimension) noexcept {
    switch (dimension) {
        case -1: return "the_nether";
        case 0: return "overworld";
        case 1: return "the_end";
        default: return {};
    }
}

[[nodiscard]] inline bool item_predicate_matches(const JsonValue& predicate, const ItemStack& stack) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    if (const auto* name = predicate.find("item"); name != nullptr) {
        if (!name->is_string()) return false;
        const auto id = item_id(name->as_string());
        if (!id || stack.id != *id) return false;
    }
    if (const auto* data = predicate.find("data"); data != nullptr) {
        const auto number = int32_value(*data);
        if (!number || stack.damage != *number) return false;
    }
    if (!bound_test(predicate.find("count"), static_cast<float>(stack.count))) return false;
    if (const auto* durability = predicate.find("durability"); durability != nullptr && !durability->is_null()) {
        const int max_damage = item::max_damage(stack.id);
        if (max_damage <= 0) return false;
        if (const auto* tag = item::tag_compound(stack); tag != nullptr) {
            if (const auto* unbreakable = tag->find("Unbreakable"); unbreakable != nullptr) {
                if (const auto* value = unbreakable->get_if<std::int8_t>(); value != nullptr && *value != 0) {
                    return false;
                }
            }
        }
        if (!bound_test(durability, static_cast<float>(max_damage - stack.damage))) return false;
    }
    for (const auto& [key, unused] : predicate.as_object()) {
        (void)unused;
        if (key != "item" && key != "data" && key != "count" && key != "durability") return false;
    }
    return true;
}

struct BlockProperty {
    std::string_view name;
    std::string_view value;
};

struct EffectContext {
    std::string_view id{};
    std::int32_t amplifier{};
    std::int32_t duration{};
    bool ambient{};
    bool visible{true};
};

struct LocationContext {
    double x{};
    double y{};
    double z{};
    bool has_position{};
    std::int32_t dimension{};
    bool has_dimension{};
    std::string_view biome{};
    std::span<const std::string_view> features{};
};

struct EntityContext {
    std::string_view type{};
    LocationContext location{};
    std::span<const EffectContext> effects{};
    bool has_effects{};
};

struct DamageSourceContext {
    std::optional<bool> is_projectile{};
    std::optional<bool> is_explosion{};
    std::optional<bool> bypasses_armor{};
    std::optional<bool> bypasses_invulnerability{};
    std::optional<bool> bypasses_magic{};
    std::optional<bool> is_fire{};
    std::optional<bool> is_magic{};
    std::optional<EntityContext> direct_entity{};
    std::optional<EntityContext> source_entity{};
};

struct DamageContext {
    DamageSourceContext type{};
    std::optional<float> dealt{};
    std::optional<float> taken{};
    std::optional<bool> blocked{};
    std::optional<EntityContext> source_entity{};
};

struct EventContext {
    std::span<const ItemStack> inventory{};
    std::string_view recipe{};
    std::int32_t from_dimension{};
    std::int32_t to_dimension{};
    std::int32_t dimension{};
    std::int32_t block{-1};
    double x{};
    double y{};
    double z{};
    const ItemStack* placed_item{};
    // 玩家当前位置是否已知（location / slept_in_bed / levitation / nether_travel 要求）
    bool has_position{};
    std::span<const BlockProperty> block_properties{};
    std::string_view biome{};
    std::span<const std::string_view> features{};
    // 物品类触发器：消耗/使用/附魔/耐久变化前的物品堆
    const ItemStack* item{};
    // item_durability_changed：变化后的 itemDamage（ItemStack.attemptDamageItem 实扣后的新值）
    std::optional<std::int32_t> new_item_damage{};
    // enchanted_item：附魔花费的等级数（ContainerEnchantment 的 i）；item 为附魔后的物品堆
    std::optional<std::int32_t> enchant_levels{};
    // brewed_potion：酿造完成的药水类型（canonical resource location）
    std::string_view potion{};
    // construct_beacon：信标等级
    std::optional<std::int32_t> beacon_level{};
    // levitation 起点 / nether_travel 进入下界时的位置（含 biome/features/dimension 上下文）/
    // used_ender_eye 目标位置；三个触发器都要求 has_position 为真
    std::optional<LocationContext> origin{};
    // levitation：已悬浮 tick 数
    std::optional<std::int32_t> duration{};
    // 实体类触发器：player_killed_entity=被击杀者；entity_killed_player=击杀者；
    // summoned_entity/tame_animal=对应实体；player_hurt_entity=被伤害实体
    std::optional<EntityContext> entity{};
    // bred_animals：两只亲本与幼崽
    std::optional<EntityContext> parent{};
    std::optional<EntityContext> partner{};
    std::optional<EntityContext> child{};
    // cured_zombie_villager：僵尸村民与治愈后的村民
    std::optional<EntityContext> zombie{};
    std::optional<EntityContext> villager{};
    // player_killed_entity / entity_killed_player：击杀伤害来源
    std::optional<DamageSourceContext> killing_blow{};
    // player_hurt_entity / entity_hurt_player：伤害事件
    std::optional<DamageContext> damage{};
    // effects_changed：玩家当前药水效果（EntityPlayer.activePotionsMap）
    std::span<const EffectContext> effects{};
    bool has_effects{};
};

[[nodiscard]] inline bool canonical_equal(std::string_view left, std::string_view right) {
    const auto canonical_left = resource_location(left);
    const auto canonical_right = resource_location(right);
    return canonical_left.has_value() && canonical_right.has_value() &&
           *canonical_left == *canonical_right;
}

// Potion.REGISTRY / PotionType.REGISTRY 的校验：未知效果/药水在条件解析期即非法
[[nodiscard]] inline bool known_effect_id(std::string_view id) {
    const auto canonical = resource_location(id);
    return canonical.has_value() && canonical->starts_with("minecraft:") &&
           item::potion::mob_effect_by_name(std::string_view{*canonical}.substr(10)) != nullptr;
}

[[nodiscard]] inline bool known_potion_id(std::string_view id) {
    const auto canonical = resource_location(id);
    return canonical.has_value() && canonical->starts_with("minecraft:") &&
           item::potion::find_potion_type(std::string_view{*canonical}.substr(10)) != nullptr;
}

[[nodiscard]] inline LocationContext event_location(const EventContext& event) noexcept {
    return LocationContext{.x = event.x,
                           .y = event.y,
                           .z = event.z,
                           .has_position = true,
                           .dimension = event.dimension,
                           .has_dimension = true,
                           .biome = event.biome,
                           .features = event.features};
}

// LocationPredicate.test：先 position，再 dimension，再 biome，最后 feature
[[nodiscard]] inline bool location_predicate_matches(const JsonValue& predicate,
                                                     const LocationContext& location) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    for (const auto& [key, unused] : predicate.as_object()) {
        (void)unused;
        if (key != "position" && key != "dimension" && key != "biome" && key != "feature") {
            return false;
        }
    }
    if (const auto* position = predicate.find("position"); position != nullptr) {
        if (!position->is_object()) return false;
        for (const auto& [key, unused] : position->as_object()) {
            (void)unused;
            if (key != "x" && key != "y" && key != "z") return false;
        }
        if (!location.has_position) return false;
        if (!bound_test(position->find("x"), static_cast<float>(location.x)) ||
            !bound_test(position->find("y"), static_cast<float>(location.y)) ||
            !bound_test(position->find("z"), static_cast<float>(location.z))) {
            return false;
        }
    }
    if (const auto* dimension = predicate.find("dimension"); dimension != nullptr) {
        if (!dimension->is_string() || !location.has_dimension) return false;
        const auto actual = dimension_name(location.dimension);
        if (actual.empty() || actual != dimension->as_string()) return false;
    }
    if (const auto* biome = predicate.find("biome"); biome != nullptr) {
        if (!biome->is_string() || !canonical_equal(location.biome, biome->as_string())) return false;
    }
    if (const auto* feature = predicate.find("feature"); feature != nullptr) {
        if (!feature->is_string()) return false;
        const auto name = feature->as_string();
        if (std::ranges::none_of(
                location.features, [name](std::string_view value) { return value == name; })) {
            return false;
        }
    }
    return true;
}

// DistancePredicate.test：x/y/z 用绝对值；horizontal/absolute 走 MinMaxBounds.testSquare
[[nodiscard]] inline bool distance_predicate_matches(const JsonValue& predicate, double x1,
                                                     double y1, double z1, double x2,
                                                     double y2, double z2) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    for (const auto& [key, unused] : predicate.as_object()) {
        (void)unused;
        if (key != "x" && key != "y" && key != "z" && key != "horizontal" &&
            key != "absolute") {
            return false;
        }
    }
    const auto x_range = parse_bound_range(predicate.find("x"));
    const auto y_range = parse_bound_range(predicate.find("y"));
    const auto z_range = parse_bound_range(predicate.find("z"));
    const auto horizontal_range = parse_bound_range(predicate.find("horizontal"));
    const auto absolute_range = parse_bound_range(predicate.find("absolute"));
    if (!x_range || !y_range || !z_range || !horizontal_range || !absolute_range) return false;
    const float dx = static_cast<float>(x1 - x2);
    const float dy = static_cast<float>(y1 - y2);
    const float dz = static_cast<float>(z1 - z2);
    if (!range_test(*x_range, std::abs(dx)) || !range_test(*y_range, std::abs(dy)) ||
        !range_test(*z_range, std::abs(dz))) {
        return false;
    }
    if (!square_range_test(*horizontal_range, static_cast<double>(dx * dx + dz * dz))) return false;
    return square_range_test(*absolute_range, static_cast<double>(dx * dx + dy * dy + dz * dz));
}

[[nodiscard]] inline bool block_state_matches(const JsonValue& state,
                                              std::span<const BlockProperty> properties) {
    if (!state.is_object()) return false;
    for (const auto& [name, value] : state.as_object()) {
        if (name.empty() || !value.is_string()) return false;
        const auto expected = value.as_string();
        if (std::ranges::none_of(properties, [&](const BlockProperty& property) {
                return property.name == name && property.value == expected;
            })) {
            return false;
        }
    }
    return true;
}

// MobEffectsPredicate.test：effects 映射的每一项都必须存在且满足 InstancePredicate
[[nodiscard]] inline bool mob_effects_predicate_matches(const JsonValue& predicate,
                                                        std::span<const EffectContext> effects,
                                                        bool has_effects) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    if (!has_effects) return false;
    for (const auto& [key, value] : predicate.as_object()) {
        const auto expected_id = resource_location(key);
        if (!expected_id || !known_effect_id(*expected_id) || !value.is_object()) return false;
        for (const auto& [field, unused] : value.as_object()) {
            (void)unused;
            if (field != "amplifier" && field != "duration" && field != "ambient" &&
                field != "visible") {
                return false;
            }
        }
        const auto matched = std::ranges::find_if(effects, [&](const EffectContext& effect) {
            return canonical_equal(effect.id, *expected_id);
        });
        if (matched == effects.end()) return false;
        if (!bound_test(value.find("amplifier"), static_cast<float>(matched->amplifier)) ||
            !bound_test(value.find("duration"), static_cast<float>(matched->duration))) {
            return false;
        }
        if (const auto* ambient = value.find("ambient");
            ambient != nullptr && (!ambient->is_bool() || ambient->as_bool() != matched->ambient)) {
            return false;
        }
        if (const auto* visible = value.find("visible");
            visible != nullptr && (!visible->is_bool() || visible->as_bool() != matched->visible)) {
            return false;
        }
    }
    return true;
}

// EntityPredicate.test：type → distance → location → effects → nbt（nbt 未支持，fail closed）
[[nodiscard]] inline bool entity_predicate_matches(const JsonValue* predicate,
                                                   const std::optional<EntityContext>& entity,
                                                   double player_x, double player_y,
                                                   double player_z) {
    if (predicate == nullptr || predicate->is_null()) return true;
    if (!predicate->is_object()) return false;
    for (const auto& [key, unused] : predicate->as_object()) {
        (void)unused;
        if (key != "type" && key != "distance" && key != "location" && key != "effects" &&
            key != "nbt") {
            return false;
        }
    }
    if (!entity.has_value()) return false;
    if (const auto* type = predicate->find("type"); type != nullptr) {
        if (!type->is_string() || !canonical_equal(entity->type, type->as_string())) return false;
    }
    if (const auto* distance = predicate->find("distance");
        distance != nullptr && !distance->is_null()) {
        if (!entity->location.has_position) return false;
        if (!distance_predicate_matches(*distance, player_x, player_y, player_z,
                                        entity->location.x, entity->location.y,
                                        entity->location.z)) {
            return false;
        }
    }
    if (const auto* location = predicate->find("location");
        location != nullptr && !location->is_null()) {
        if (!location_predicate_matches(*location, entity->location)) return false;
    }
    if (const auto* effects = predicate->find("effects");
        effects != nullptr && !effects->is_null()) {
        if (!mob_effects_predicate_matches(*effects, entity->effects, entity->has_effects)) {
            return false;
        }
    }
    if (const auto* nbt = predicate->find("nbt"); nbt != nullptr && !nbt->is_null()) return false;
    return true;
}

// DamageSourcePredicate.test：7 个来源标志 + direct_entity / source_entity
[[nodiscard]] inline bool damage_source_predicate_matches(const JsonValue& predicate,
                                                          const DamageSourceContext& source,
                                                          double player_x, double player_y,
                                                          double player_z) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    for (const auto& [key, unused] : predicate.as_object()) {
        (void)unused;
        if (key != "is_projectile" && key != "is_explosion" && key != "bypasses_armor" &&
            key != "bypasses_invulnerability" && key != "bypasses_magic" && key != "is_fire" &&
            key != "is_magic" && key != "direct_entity" && key != "source_entity") {
            return false;
        }
    }
    const auto flag_matches = [&](std::string_view key, const std::optional<bool>& actual) {
        const auto* value = predicate.find(key);
        if (value == nullptr) return true;
        return value->is_bool() && actual.has_value() && *actual == value->as_bool();
    };
    if (!flag_matches("is_projectile", source.is_projectile) ||
        !flag_matches("is_explosion", source.is_explosion) ||
        !flag_matches("bypasses_armor", source.bypasses_armor) ||
        !flag_matches("bypasses_invulnerability", source.bypasses_invulnerability) ||
        !flag_matches("bypasses_magic", source.bypasses_magic) ||
        !flag_matches("is_fire", source.is_fire) ||
        !flag_matches("is_magic", source.is_magic)) {
        return false;
    }
    if (const auto* direct = predicate.find("direct_entity"); direct != nullptr) {
        if (!entity_predicate_matches(direct, source.direct_entity, player_x, player_y,
                                      player_z)) {
            return false;
        }
    }
    if (const auto* true_source = predicate.find("source_entity"); true_source != nullptr) {
        if (!entity_predicate_matches(true_source, source.source_entity, player_x, player_y,
                                      player_z)) {
            return false;
        }
    }
    return true;
}

// DamagePredicate.test：dealt / taken / source_entity / blocked / type
[[nodiscard]] inline bool damage_predicate_matches(const JsonValue& predicate,
                                                   const std::optional<DamageContext>& damage,
                                                   double player_x, double player_y,
                                                   double player_z) {
    if (predicate.is_null()) return true;
    if (!predicate.is_object()) return false;
    for (const auto& [key, unused] : predicate.as_object()) {
        (void)unused;
        if (key != "dealt" && key != "taken" && key != "source_entity" && key != "blocked" &&
            key != "type") {
            return false;
        }
    }
    if (!damage.has_value()) return false;
    if (const auto* dealt = predicate.find("dealt"); dealt != nullptr && !dealt->is_null()) {
        if (!damage->dealt.has_value() || !bound_test(dealt, *damage->dealt)) return false;
    }
    if (const auto* taken = predicate.find("taken"); taken != nullptr && !taken->is_null()) {
        if (!damage->taken.has_value() || !bound_test(taken, *damage->taken)) return false;
    }
    if (const auto* blocked = predicate.find("blocked"); blocked != nullptr) {
        if (!blocked->is_bool() || !damage->blocked.has_value() ||
            *damage->blocked != blocked->as_bool()) {
            return false;
        }
    }
    if (const auto* source_entity = predicate.find("source_entity"); source_entity != nullptr) {
        if (!entity_predicate_matches(source_entity, damage->source_entity, player_x, player_y,
                                      player_z)) {
            return false;
        }
    }
    if (const auto* type = predicate.find("type"); type != nullptr && !type->is_null()) {
        if (!damage_source_predicate_matches(*type, damage->type, player_x, player_y, player_z)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool item_condition_matches(const JsonValue* predicate,
                                                 const ItemStack* item) {
    if (item == nullptr || item->empty()) return false;
    if (predicate == nullptr || predicate->is_null()) return true;
    return item_predicate_matches(*predicate, *item);
}

[[nodiscard]] inline bool trigger_matches(const CriterionDefinition& criterion, const EventContext& event) {
    const JsonValue& conditions = criterion.conditions;
    if (!conditions.is_object()) return false;
    if (criterion.trigger == "minecraft:inventory_changed") {
        if (event.inventory.size() != kVanillaPlayerInventorySlotCount) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "slots" && key != "items") return false;
        }
        const auto* slots = conditions.get_object("slots");
        if (conditions.find("slots") != nullptr && slots == nullptr) return false;
        if (slots != nullptr) {
            for (const auto& [key, unused] : slots->as_object()) {
                (void)unused;
                if (key != "occupied" && key != "empty") return false;
            }
        }
        if (slots != nullptr) {
            std::int32_t occupied = 0;
            std::int32_t empty = 0;
            for (const auto& stack : event.inventory) {
                if (stack.empty()) {
                    ++empty;
                } else {
                    ++occupied;
                }
            }
            if (!bound_test(slots->find("occupied"), static_cast<float>(occupied)) ||
                !bound_test(slots->find("empty"), static_cast<float>(empty))) {
                return false;
            }
        }
        if (conditions.find("items") != nullptr && conditions.get_array("items") == nullptr) return false;
        const auto* predicates = conditions.get_array("items");
        if (predicates == nullptr) return true;
        std::vector<bool> matched(predicates->size(), false);
        for (const auto& stack : event.inventory) {
            if (stack.empty()) continue;
            for (std::size_t index = 0; index < predicates->size(); ++index) {
                if (!matched[index] && item_predicate_matches((*predicates)[index], stack)) {
                    matched[index] = true;
                }
            }
        }
        return std::ranges::all_of(matched, [](bool value) { return value; });
    }
    if (criterion.trigger == "minecraft:recipe_unlocked") {
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "recipe") return false;
        }
        const auto* recipe = conditions.find("recipe");
        if (recipe == nullptr || !recipe->is_string()) return false;
        return canonical_equal(event.recipe, recipe->as_string());
    }
    if (criterion.trigger == "minecraft:placed_block") {
        if (event.block < 0) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "block" && key != "state" && key != "location" && key != "item") return false;
        }
        const auto* block = conditions.find("block");
        if (block != nullptr) {
            if (!block->is_string()) return false;
            const auto expected = block_id(block->as_string());
            if (!expected || *expected != event.block) return false;
        }
        if (const auto* state = conditions.find("state"); state != nullptr) {
            if (block == nullptr || !block_state_matches(*state, event.block_properties)) return false;
        }
        if (const auto* location = conditions.find("location");
            location != nullptr && !location->is_null()) {
            if (!location_predicate_matches(*location, event_location(event))) return false;
        }
        const auto* predicate = conditions.find("item");
        if (predicate != nullptr) {
            if (event.placed_item == nullptr || event.placed_item->empty() ||
                !item_predicate_matches(*predicate, *event.placed_item)) {
                return false;
            }
        }
        return true;
    }
    if (criterion.trigger == "minecraft:changed_dimension") {
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "from" && key != "to") return false;
        }
        const auto* from = conditions.find("from");
        const auto* to = conditions.find("to");
        const auto from_name = dimension_name(event.from_dimension);
        const auto to_name = dimension_name(event.to_dimension);
        if (from_name.empty() || to_name.empty()) return false;
        if ((from != nullptr && (!from->is_string() || from->as_string() != from_name)) ||
            (to != nullptr && (!to->is_string() || to->as_string() != to_name))) {
            return false;
        }
        return true;
    }
    if (criterion.trigger == "minecraft:enter_block") {
        if (event.block < 0) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "block" && key != "state") return false;
        }
        const auto* block = conditions.find("block");
        if (block != nullptr) {
            if (!block->is_string()) return false;
            const auto expected = block_id(block->as_string());
            if (!expected || *expected != event.block) return false;
        }
        if (const auto* state = conditions.find("state"); state != nullptr) {
            if (block == nullptr || !block_state_matches(*state, event.block_properties)) return false;
        }
        return true;
    }
    if (criterion.trigger == "minecraft:consume_item" ||
        criterion.trigger == "minecraft:used_totem") {
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "item") return false;
        }
        return item_condition_matches(conditions.find("item"), event.item);
    }
    if (criterion.trigger == "minecraft:item_durability_changed") {
        if (event.item == nullptr || event.item->empty() || !event.new_item_damage.has_value()) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "item" && key != "durability" && key != "delta") return false;
        }
        if (const auto* item_predicate = conditions.find("item");
            item_predicate != nullptr && !item_predicate_matches(*item_predicate, *event.item)) {
            return false;
        }
        if (const auto* durability = conditions.find("durability");
            durability != nullptr && !durability->is_null()) {
            const int max = item::max_damage(event.item->id);
            if (max <= 0 ||
                !bound_test(durability, static_cast<float>(max - *event.new_item_damage))) {
                return false;
            }
        }
        if (const auto* delta = conditions.find("delta"); delta != nullptr && !delta->is_null()) {
            if (!bound_test(delta, static_cast<float>(event.item->damage - *event.new_item_damage))) {
                return false;
            }
        }
        return true;
    }
    if (criterion.trigger == "minecraft:enchanted_item") {
        if (event.item == nullptr || event.item->empty() || !event.enchant_levels.has_value()) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "item" && key != "levels") return false;
        }
        if (const auto* item_predicate = conditions.find("item");
            item_predicate != nullptr && !item_predicate_matches(*item_predicate, *event.item)) {
            return false;
        }
        if (const auto* levels = conditions.find("levels");
            levels != nullptr && !levels->is_null() &&
            !bound_test(levels, static_cast<float>(*event.enchant_levels))) {
            return false;
        }
        return true;
    }
    if (criterion.trigger == "minecraft:brewed_potion") {
        if (!known_potion_id(event.potion)) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "potion") return false;
        }
        const auto* potion = conditions.find("potion");
        return potion == nullptr ||
               (potion->is_string() && known_potion_id(potion->as_string()) &&
                canonical_equal(event.potion, potion->as_string()));
    }
    if (criterion.trigger == "minecraft:construct_beacon") {
        if (!event.beacon_level.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "level") return false;
        }
        const auto* level = conditions.find("level");
        return level == nullptr || level->is_null() ||
               bound_test(level, static_cast<float>(*event.beacon_level));
    }
    if (criterion.trigger == "minecraft:villager_trade") {
        if (event.item == nullptr || event.item->empty() || !event.villager.has_value()) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "villager" && key != "item") return false;
        }
        if (const auto* villager = conditions.find("villager");
            villager != nullptr &&
            !entity_predicate_matches(villager, event.villager, event.x, event.y, event.z)) {
            return false;
        }
        const auto* item_predicate = conditions.find("item");
        return item_predicate == nullptr || item_predicate_matches(*item_predicate, *event.item);
    }
    if (criterion.trigger == "minecraft:cured_zombie_villager") {
        if (!event.zombie.has_value() || !event.villager.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "zombie" && key != "villager") return false;
        }
        if (const auto* zombie = conditions.find("zombie");
            zombie != nullptr &&
            !entity_predicate_matches(zombie, event.zombie, event.x, event.y, event.z)) {
            return false;
        }
        const auto* villager = conditions.find("villager");
        return villager == nullptr ||
               entity_predicate_matches(villager, event.villager, event.x, event.y, event.z);
    }
    if (criterion.trigger == "minecraft:bred_animals") {
        if (!event.parent.has_value() || !event.partner.has_value() || !event.child.has_value()) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "parent" && key != "partner" && key != "child") return false;
        }
        const auto* parent = conditions.find("parent");
        const auto* partner = conditions.find("partner");
        if (!entity_predicate_matches(conditions.find("child"), event.child, event.x, event.y,
                                      event.z)) {
            return false;
        }
        const bool ordered =
            entity_predicate_matches(parent, event.parent, event.x, event.y, event.z) &&
            entity_predicate_matches(partner, event.partner, event.x, event.y, event.z);
        const bool swapped =
            entity_predicate_matches(parent, event.partner, event.x, event.y, event.z) &&
            entity_predicate_matches(partner, event.parent, event.x, event.y, event.z);
        return ordered || swapped;
    }
    if (criterion.trigger == "minecraft:summoned_entity" ||
        criterion.trigger == "minecraft:tame_animal") {
        if (!event.entity.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "entity") return false;
        }
        return entity_predicate_matches(conditions.find("entity"), event.entity, event.x, event.y,
                                        event.z);
    }
    if (criterion.trigger == "minecraft:player_killed_entity" ||
        criterion.trigger == "minecraft:entity_killed_player") {
        if (!event.entity.has_value() || !event.killing_blow.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "entity" && key != "killing_blow") return false;
        }
        if (!entity_predicate_matches(conditions.find("entity"), event.entity, event.x, event.y,
                                      event.z)) {
            return false;
        }
        const auto* killing_blow = conditions.find("killing_blow");
        return killing_blow == nullptr || killing_blow->is_null() ||
               damage_source_predicate_matches(*killing_blow, *event.killing_blow, event.x,
                                               event.y, event.z);
    }
    if (criterion.trigger == "minecraft:player_hurt_entity") {
        if (!event.entity.has_value() || !event.damage.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "damage" && key != "entity") return false;
        }
        if (const auto* entity = conditions.find("entity");
            entity != nullptr &&
            !entity_predicate_matches(entity, event.entity, event.x, event.y, event.z)) {
            return false;
        }
        const auto* damage = conditions.find("damage");
        return damage == nullptr ||
               damage_predicate_matches(*damage, event.damage, event.x, event.y, event.z);
    }
    if (criterion.trigger == "minecraft:entity_hurt_player") {
        if (!event.damage.has_value()) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "damage") return false;
        }
        const auto* damage = conditions.find("damage");
        return damage == nullptr ||
               damage_predicate_matches(*damage, event.damage, event.x, event.y, event.z);
    }
    if (criterion.trigger == "minecraft:effects_changed") {
        if (!event.has_effects) return false;
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "effects") return false;
        }
        const auto* effects = conditions.find("effects");
        return effects == nullptr ||
               mob_effects_predicate_matches(*effects, event.effects, event.has_effects);
    }
    if (criterion.trigger == "minecraft:levitation") {
        if (!event.has_position || !event.origin.has_value() || !event.origin->has_position ||
            !event.duration.has_value()) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "distance" && key != "duration") return false;
        }
        if (const auto* distance = conditions.find("distance");
            distance != nullptr && !distance->is_null() &&
            !distance_predicate_matches(*distance, event.origin->x, event.origin->y,
                                        event.origin->z, event.x, event.y, event.z)) {
            return false;
        }
        const auto* duration = conditions.find("duration");
        return duration == nullptr || duration->is_null() ||
               bound_test(duration, static_cast<float>(*event.duration));
    }
    if (criterion.trigger == "minecraft:nether_travel") {
        if (!event.has_position || !event.origin.has_value() || !event.origin->has_position) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "entered" && key != "exited" && key != "distance") return false;
        }
        if (const auto* entered = conditions.find("entered");
            entered != nullptr && !entered->is_null() &&
            !location_predicate_matches(*entered, *event.origin)) {
            return false;
        }
        if (const auto* exited = conditions.find("exited");
            exited != nullptr && !exited->is_null() &&
            !location_predicate_matches(*exited, event_location(event))) {
            return false;
        }
        const auto* distance = conditions.find("distance");
        return distance == nullptr || distance->is_null() ||
               distance_predicate_matches(*distance, event.origin->x, event.origin->y,
                                          event.origin->z, event.x, event.y, event.z);
    }
    if (criterion.trigger == "minecraft:location" ||
        criterion.trigger == "minecraft:slept_in_bed") {
        if (!event.has_position) return false;
        return location_predicate_matches(conditions, event_location(event));
    }
    if (criterion.trigger == "minecraft:used_ender_eye") {
        if (!event.has_position || !event.origin.has_value() || !event.origin->has_position) {
            return false;
        }
        for (const auto& [key, unused] : conditions.as_object()) {
            (void)unused;
            if (key != "distance") return false;
        }
        const auto* distance = conditions.find("distance");
        if (distance == nullptr || distance->is_null()) return true;
        const auto range = parse_bound_range(distance);
        if (!range) return false;
        const double dx = event.x - event.origin->x;
        const double dz = event.z - event.origin->z;
        return square_range_test(*range, dx * dx + dz * dz);
    }
    if (criterion.trigger == "minecraft:tick") return conditions.as_object().empty();
    if (criterion.trigger == "minecraft:impossible") return false;
    return false;
}

// 逐行移植 AdvancementTreeNode：为每个有 display 的进度树计算 x/y
class AdvancementLayoutNode {
public:
    using Definitions = std::map<std::string, AdvancementDefinition>;

    AdvancementLayoutNode(std::string id, AdvancementLayoutNode* parent,
                          AdvancementLayoutNode* sibling, int index, int x,
                          const std::map<std::string, std::vector<std::string>>& children,
                          Definitions& definitions)
        : id_{std::move(id)}, parent_{parent}, sibling_{sibling}, index_{index}, x_{x},
          children_map_{&children}, definitions_{&definitions} {
        ancestor_ = this;
        y_ = -1.0F;
        AdvancementLayoutNode* previous = nullptr;
        if (const auto it = children.find(id_); it != children.end()) {
            for (const auto& child : it->second) {
                previous = build_subtree(child, previous);
            }
        }
    }

    void layout() {
        first_walk();
        const float min_y = second_walk(0.0F, 0, y_);
        if (min_y < 0.0F) {
            third_walk(-min_y);
        }
        update_position();
    }

private:
    [[nodiscard]] bool is_displayed(const std::string& id) const {
        const auto it = definitions_->find(id);
        return it != definitions_->end() && it->second.display.has_value();
    }

    AdvancementLayoutNode* build_subtree(const std::string& id, AdvancementLayoutNode* previous) {
        if (is_displayed(id)) {
            auto node = std::make_unique<AdvancementLayoutNode>(
                id, this, previous, static_cast<int>(children_.size()) + 1, x_ + 1,
                *children_map_, *definitions_);
            auto* raw = node.get();
            children_.push_back(std::move(node));
            return raw;
        }
        if (const auto it = children_map_->find(id); it != children_map_->end()) {
            for (const auto& child : it->second) {
                previous = build_subtree(child, previous);
            }
        }
        return previous;
    }

    void first_walk() {
        if (children_.empty()) {
            y_ = sibling_ != nullptr ? sibling_->y_ + 1.0F : 0.0F;
            return;
        }
        AdvancementLayoutNode* last = nullptr;
        for (auto& child : children_) {
            child->first_walk();
            last = child->apportion(last == nullptr ? child.get() : last);
        }
        execute_shifts();
        const float middle = (children_.front()->y_ + children_.back()->y_) / 2.0F;
        if (sibling_ != nullptr) {
            y_ = sibling_->y_ + 1.0F;
            mod_ = y_ - middle;
        } else {
            y_ = middle;
        }
    }

    [[nodiscard]] float second_walk(float shift, int depth, float min_y) {
        y_ += shift;
        x_ = depth;
        min_y = std::min(min_y, y_);
        for (auto& child : children_) {
            min_y = child->second_walk(shift + mod_, depth + 1, min_y);
        }
        return min_y;
    }

    void third_walk(float offset) {
        y_ += offset;
        for (auto& child : children_) {
            child->third_walk(offset);
        }
    }

    void execute_shifts() {
        float shift = 0.0F;
        float change = 0.0F;
        for (std::size_t i = children_.size(); i-- > 0;) {
            auto& child = *children_[i];
            child.y_ += shift;
            child.mod_ += shift;
            change += child.change_;
            shift += child.shift_ + change;
        }
    }

    [[nodiscard]] AdvancementLayoutNode* first_child() {
        return thread_ != nullptr ? thread_ : (children_.empty() ? nullptr : children_.front().get());
    }

    [[nodiscard]] AdvancementLayoutNode* last_child() {
        return thread_ != nullptr ? thread_ : (children_.empty() ? nullptr : children_.back().get());
    }

    [[nodiscard]] bool contains_child(AdvancementLayoutNode* node) const {
        for (const auto& child : children_) {
            if (child.get() == node) return true;
        }
        return false;
    }

    AdvancementLayoutNode* apportion(AdvancementLayoutNode* node_in) {
        if (sibling_ == nullptr) {
            return node_in;
        }
        AdvancementLayoutNode* left = this;
        AdvancementLayoutNode* left_outer = this;
        AdvancementLayoutNode* right = sibling_;
        AdvancementLayoutNode* right_outer = parent_->children_.front().get();
        float left_shift = mod_;
        float left_outer_shift = mod_;
        float right_shift = right->mod_;
        float right_outer_shift = right_outer->mod_;
        while (right->last_child() != nullptr && left->first_child() != nullptr) {
            right = right->last_child();
            left = left->first_child();
            right_outer = right_outer->first_child();
            left_outer = left_outer->last_child();
            left_outer->ancestor_ = this;
            const float overlap = right->y_ + right_shift - (left->y_ + left_shift) + 1.0F;
            if (overlap > 0.0F) {
                right->get_ancestor(this, node_in)->move_subtree(this, overlap);
                left_shift += overlap;
                left_outer_shift += overlap;
            }
            right_shift += right->mod_;
            left_shift += left->mod_;
            right_outer_shift += right_outer->mod_;
            left_outer_shift += left_outer->mod_;
        }
        if (right->last_child() != nullptr && left_outer->last_child() == nullptr) {
            left_outer->thread_ = right->last_child();
            left_outer->mod_ += right_shift - left_outer_shift;
        } else {
            if (left->first_child() != nullptr && right_outer->first_child() == nullptr) {
                right_outer->thread_ = left->first_child();
                right_outer->mod_ += left_shift - right_outer_shift;
            }
            node_in = this;
        }
        return node_in;
    }

    void move_subtree(AdvancementLayoutNode* node, float shift) {
        const float index_delta = static_cast<float>(node->index_ - index_);
        if (index_delta != 0.0F) {
            node->change_ -= shift / index_delta;
            change_ += shift / index_delta;
        }
        node->shift_ += shift;
        node->y_ += shift;
        node->mod_ += shift;
    }

    [[nodiscard]] AdvancementLayoutNode* get_ancestor(AdvancementLayoutNode* node,
                                                       AdvancementLayoutNode* fallback) {
        if (ancestor_ != nullptr && node->parent_ != nullptr &&
            node->parent_->contains_child(ancestor_)) {
            return ancestor_;
        }
        return fallback;
    }

    void update_position() {
        auto it = definitions_->find(id_);
        if (it != definitions_->end() && it->second.display) {
            it->second.display->x = static_cast<float>(x_);
            it->second.display->y = y_;
        }
        for (auto& child : children_) {
            child->update_position();
        }
    }

    std::string id_;
    AdvancementLayoutNode* parent_{nullptr};
    AdvancementLayoutNode* sibling_{nullptr};
    int index_{0};
    int x_{0};
    float y_{0.0F};
    float mod_{0.0F};
    float change_{0.0F};
    float shift_{0.0F};
    AdvancementLayoutNode* ancestor_{nullptr};
    AdvancementLayoutNode* thread_{nullptr};
    std::vector<std::unique_ptr<AdvancementLayoutNode>> children_;
    const std::map<std::string, std::vector<std::string>>* children_map_{nullptr};
    Definitions* definitions_{nullptr};
};

inline void layout_advancements(std::map<std::string, AdvancementDefinition>& definitions) {
    std::map<std::string, std::vector<std::string>> children;
    for (const auto& [id, definition] : definitions) {
        if (definition.parent) {
            children[*definition.parent].push_back(id);
        }
    }
    for (const auto& [id, definition] : definitions) {
        if (!definition.display) continue;
        if (definition.parent && definitions.contains(*definition.parent)) continue;
        AdvancementLayoutNode root{id, nullptr, nullptr, 1, 0, children, definitions};
        root.layout();
    }
}

}  // namespace detail

[[nodiscard]] inline std::optional<std::string> canonical_resource_location(std::string_view id) {
    return detail::resource_location(id);
}

[[nodiscard]] inline bool is_vanilla_trigger(std::string_view id) {
    const auto canonical = detail::resource_location(id);
    return canonical && detail::known_trigger(*canonical);
}

[[nodiscard]] inline AdvancementParseResult parse_definition(std::string id, const JsonValue& root) {
    auto fail = [](std::string message, std::string unknown = {}) {
        return AdvancementParseResult{std::nullopt, std::move(message), std::move(unknown)};
    };
    const auto canonical_id = detail::resource_location(id);
    if (!canonical_id) return fail("invalid advancement id '" + id + "'");
    if (!root.is_object()) return fail("advancement must be an object");

    AdvancementDefinition definition;
    definition.id = *canonical_id;

    if (const auto* parent = root.find("parent"); parent != nullptr) {
        if (!parent->is_string()) return fail("'parent' must be a string");
        const auto parent_id = detail::resource_location(parent->as_string());
        if (!parent_id) return fail("invalid parent resource location '" + std::string{parent->as_string()} + "'");
        definition.parent = *parent_id;
    }

    if (const auto* display = root.find("display"); display != nullptr) {
        if (!display->is_object()) return fail("'display' must be an object");
        const auto* title = display->find("title");
        const auto* description = display->find("description");
        if (title == nullptr || title->is_null() || description == nullptr || description->is_null()) {
            return fail("both title and description must be set");
        }
        const auto* icon = display->get_object("icon");
        if (icon == nullptr) return fail("'display.icon' must be an object");
        const auto* item = icon->find("item");
        if (item == nullptr || !item->is_string()) return fail("unsupported icon type: 'item' is required");
        const auto item_id = detail::resource_location(item->as_string());
        if (!item_id) return fail("invalid icon item resource location '" + std::string{item->as_string()} + "'");

        DisplayDefinition parsed_display;
        parsed_display.icon.item = *item_id;
        if (const auto* data = icon->find("data"); data != nullptr) {
            const auto parsed_data = detail::int32_value(*data);
            if (!parsed_data) return fail("'display.icon.data' must be a 32-bit integer");
            parsed_display.icon.data = *parsed_data;
        }
        if (const auto* nbt = icon->find("nbt"); nbt != nullptr) parsed_display.icon.nbt = *nbt;
        parsed_display.title = *title;
        parsed_display.description = *description;

        if (const auto* background = display->find("background"); background != nullptr) {
            if (!background->is_string()) return fail("'display.background' must be a string");
            auto background_id = detail::resource_location(background->as_string());
            if (!background_id) return fail("invalid background resource location");
            parsed_display.background = std::move(*background_id);
        }
        if (const auto* frame = display->find("frame"); frame != nullptr) {
            if (!frame->is_string()) return fail("'display.frame' must be a string");
            const auto parsed_frame = detail::parse_frame(frame->as_string());
            if (!parsed_frame) return fail("unknown frame type '" + std::string{frame->as_string()} + "'");
            parsed_display.frame = *parsed_frame;
        }
        if (!detail::optional_bool(*display, "show_toast", true, parsed_display.show_toast)) {
            return fail("'display.show_toast' must be a boolean");
        }
        if (!detail::optional_bool(*display, "announce_to_chat", true, parsed_display.announce_to_chat)) {
            return fail("'display.announce_to_chat' must be a boolean");
        }
        if (!detail::optional_bool(*display, "hidden", false, parsed_display.hidden)) {
            return fail("'display.hidden' must be a boolean");
        }
        definition.display = std::move(parsed_display);
    }

    if (const auto* rewards = root.find("rewards"); rewards != nullptr) {
        if (!rewards->is_object()) return fail("'rewards' must be an object");
        if (const auto* experience = rewards->find("experience"); experience != nullptr) {
            const auto parsed_experience = detail::int32_value(*experience);
            if (!parsed_experience) return fail("'rewards.experience' must be a 32-bit integer");
            definition.rewards.experience = *parsed_experience;
        }
        std::string error;
        if (!detail::read_string_array(*rewards, "loot", definition.rewards.loot, true, error)) return fail(error);
        if (!detail::read_string_array(*rewards, "recipes", definition.rewards.recipes, true, error)) return fail(error);
        if (const auto* function = rewards->find("function"); function != nullptr) {
            if (!function->is_string()) return fail("'rewards.function' must be a string");
            auto function_id = detail::resource_location(function->as_string());
            if (!function_id) return fail("invalid function resource location");
            definition.rewards.function = std::move(*function_id);
        }
    }

    const auto* criteria = root.get_object("criteria");
    if (criteria == nullptr) return fail("'criteria' must be an object");
    if (criteria->as_object().empty()) return fail("advancement criteria cannot be empty");
    for (const auto& [name, criterion] : criteria->as_object()) {
        if (!criterion.is_object()) return fail("criterion '" + name + "' must be an object");
        const auto* trigger = criterion.find("trigger");
        if (trigger == nullptr || !trigger->is_string()) {
            return fail("criterion '" + name + "' must have a string trigger");
        }
        const auto trigger_id = detail::resource_location(trigger->as_string());
        if (!trigger_id) return fail("invalid trigger resource location '" + std::string{trigger->as_string()} + "'");
        if (!detail::known_trigger(*trigger_id)) {
            return fail("invalid criterion trigger: " + *trigger_id, *trigger_id);
        }
        CriterionDefinition parsed_criterion;
        parsed_criterion.trigger = *trigger_id;
        if (const auto* conditions = criterion.find("conditions"); conditions != nullptr) {
            if (!conditions->is_object()) return fail("criterion '" + name + "' conditions must be an object");
            parsed_criterion.conditions = *conditions;
        }
        definition.criteria.emplace(name, std::move(parsed_criterion));
    }

    const auto* requirements = root.find("requirements");
    if (requirements != nullptr && !requirements->is_array()) return fail("'requirements' must be an array");
    if (requirements == nullptr || requirements->as_array().empty()) {
        definition.requirements.reserve(definition.criteria.size());
        for (const auto& [name, unused] : definition.criteria) {
            (void)unused;
            definition.requirements.push_back({name});
        }
    } else {
        std::set<std::string> used_criteria;
        for (std::size_t group_index = 0; group_index < requirements->as_array().size(); ++group_index) {
            const auto& group = requirements->as_array()[group_index];
            if (!group.is_array()) {
                return fail("'requirements[" + std::to_string(group_index) + "]' must be an array");
            }
            std::vector<std::string> parsed_group;
            parsed_group.reserve(group.as_array().size());
            for (std::size_t criterion_index = 0; criterion_index < group.as_array().size(); ++criterion_index) {
                const auto& entry = group.as_array()[criterion_index];
                if (!entry.is_string()) {
                    return fail("requirement names must be strings");
                }
                std::string name{entry.as_string()};
                if (!definition.criteria.contains(name)) {
                    return fail("unknown required criterion '" + name + "'");
                }
                used_criteria.insert(name);
                parsed_group.push_back(std::move(name));
            }
            definition.requirements.push_back(std::move(parsed_group));
        }
        for (const auto& [name, unused] : definition.criteria) {
            (void)unused;
            if (!used_criteria.contains(name)) {
                return fail("criterion '" + name + "' isn't a requirement for completion");
            }
        }
    }

    return AdvancementParseResult{std::move(definition), {}, {}};
}

[[nodiscard]] inline AdvancementParseResult parse_definition_json(std::string id, std::string_view json) {
    const auto parsed = JsonValue::parse(json);
    if (!parsed) return AdvancementParseResult{std::nullopt, "invalid JSON", {}};
    return parse_definition(std::move(id), *parsed);
}

struct AdvancementLoadReport {
    std::size_t loaded{};
    std::vector<std::string> errors;
    std::vector<std::string> unknown_triggers;
};

class AdvancementManager {
public:
    using Definitions = std::map<std::string, AdvancementDefinition>;

    [[nodiscard]] AdvancementLoadReport load_directory(const std::filesystem::path& directory) {
        definitions_.clear();
        children_.clear();
        AdvancementLoadReport report;
        std::error_code error;
        if (!std::filesystem::is_directory(directory, error)) {
            report.errors.push_back("advancement directory not found: " + directory.string());
            return report;
        }

        std::vector<std::filesystem::path> files;
        std::filesystem::recursive_directory_iterator iterator{
            directory, std::filesystem::directory_options::skip_permission_denied, error};
        const std::filesystem::recursive_directory_iterator end;
        for (; iterator != end; iterator.increment(error)) {
            if (error) {
                report.errors.push_back("failed to walk advancement directory: " + error.message());
                error.clear();
                continue;
            }
            if (iterator->is_regular_file(error) && iterator->path().extension() == ".json") {
                files.push_back(iterator->path());
            }
            error.clear();
        }
        std::ranges::sort(files, {}, [](const auto& path) { return path.generic_string(); });

        for (const auto& file : files) {
            std::ifstream input{file, std::ios::binary};
            if (!input) {
                report.errors.push_back("could not read advancement: " + file.string());
                continue;
            }
            std::ostringstream buffer;
            buffer << input.rdbuf();
            std::error_code relative_error;
            auto relative = std::filesystem::relative(file, directory, relative_error);
            if (relative_error) {
                report.errors.push_back("could not derive advancement id from: " + file.string());
                continue;
            }
            relative.replace_extension();
            const std::string id = "minecraft:" + relative.generic_string();
            auto parsed = parse_definition_json(id, buffer.str());
            if (!parsed) {
                report.errors.push_back(id + ": " + parsed.error);
                if (!parsed.unknown_trigger.empty()) report.unknown_triggers.push_back(parsed.unknown_trigger);
                continue;
            }
            definitions_.insert_or_assign(parsed.definition->id, std::move(*parsed.definition));
            ++report.loaded;
        }
        for (const auto& [id, definition] : definitions_) {
            if (definition.parent) {
                children_[*definition.parent].push_back(id);
            }
        }
        detail::layout_advancements(definitions_);
        return report;
    }

    [[nodiscard]] const AdvancementDefinition* find(std::string_view id) const {
        const auto canonical = detail::resource_location(id);
        if (!canonical) return nullptr;
        const auto it = definitions_.find(*canonical);
        return it == definitions_.end() ? nullptr : &it->second;
    }

    [[nodiscard]] const Definitions& all() const noexcept { return definitions_; }
    [[nodiscard]] std::size_t size() const noexcept { return definitions_.size(); }
    [[nodiscard]] const std::vector<std::string>& children_of(std::string_view id) const {
        static const std::vector<std::string> empty;
        const auto it = children_.find(std::string{id});
        return it == children_.end() ? empty : it->second;
    }

private:
    Definitions definitions_;
    std::map<std::string, std::vector<std::string>> children_;
};

[[nodiscard]] inline std::string current_vanilla_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t raw = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_r(&raw, &local);
    std::ostringstream result;
    result << std::put_time(&local, "%Y-%m-%d %H:%M:%S %z");
    auto timestamp = result.str();
    if (timestamp.size() == 20) timestamp += "+0000";
    return timestamp;
}

[[nodiscard]] inline bool is_vanilla_timestamp(std::string_view value) noexcept {
    if (value.size() != 25 || value[4] != '-' || value[7] != '-' || value[10] != ' ' || value[13] != ':' ||
        value[16] != ':' || value[19] != ' ' || (value[20] != '+' && value[20] != '-')) {
        return false;
    }
    if (!detail::all_digits(value, 0, 4) || !detail::all_digits(value, 5, 2) ||
        !detail::all_digits(value, 8, 2) || !detail::all_digits(value, 11, 2) ||
        !detail::all_digits(value, 14, 2) || !detail::all_digits(value, 17, 2) ||
        !detail::all_digits(value, 21, 4)) {
        return false;
    }
    const int month = detail::decimal(value, 5, 2);
    const int day = detail::decimal(value, 8, 2);
    const int hour = detail::decimal(value, 11, 2);
    const int minute = detail::decimal(value, 14, 2);
    const int second = detail::decimal(value, 17, 2);
    const int offset_hour = detail::decimal(value, 21, 2);
    const int offset_minute = detail::decimal(value, 23, 2);
    return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour <= 23 && minute <= 59 && second <= 59 &&
           offset_hour <= 23 && offset_minute <= 59;
}

class AdvancementProgress {
public:
    using CriterionTimes = std::map<std::string, std::optional<std::string>>;

    void update(const AdvancementDefinition& definition) {
        for (auto it = criteria_.begin(); it != criteria_.end();) {
            if (!definition.criteria.contains(it->first)) {
                it = criteria_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& [name, unused] : definition.criteria) {
            (void)unused;
            criteria_.try_emplace(name, std::nullopt);
        }
        requirements_ = definition.requirements;
    }

    [[nodiscard]] bool grant_criterion(std::string_view name) {
        return grant_criterion(name, current_vanilla_timestamp());
    }

    [[nodiscard]] bool grant_criterion(std::string_view name, std::string timestamp) {
        const auto it = criteria_.find(std::string{name});
        if (it == criteria_.end() || it->second.has_value()) return false;
        it->second = std::move(timestamp);
        return true;
    }

    [[nodiscard]] bool revoke_criterion(std::string_view name) {
        const auto it = criteria_.find(std::string{name});
        if (it == criteria_.end() || !it->second.has_value()) return false;
        it->second.reset();
        return true;
    }

    [[nodiscard]] bool is_obtained(std::string_view name) const {
        const auto it = criteria_.find(std::string{name});
        return it != criteria_.end() && it->second.has_value();
    }

    [[nodiscard]] bool is_done() const noexcept {
        if (requirements_.empty()) return false;
        for (const auto& group : requirements_) {
            bool obtained = false;
            for (const auto& name : group) {
                const auto it = criteria_.find(name);
                if (it != criteria_.end() && it->second.has_value()) {
                    obtained = true;
                    break;
                }
            }
            if (!obtained) return false;
        }
        return true;
    }

    [[nodiscard]] bool has_progress() const noexcept {
        for (const auto& [unused, timestamp] : criteria_) {
            (void)unused;
            if (timestamp.has_value()) return true;
        }
        return false;
    }

    [[nodiscard]] std::size_t completed_requirement_count() const noexcept {
        std::size_t completed = 0;
        for (const auto& group : requirements_) {
            for (const auto& name : group) {
                const auto it = criteria_.find(name);
                if (it != criteria_.end() && it->second.has_value()) {
                    ++completed;
                    break;
                }
            }
        }
        return completed;
    }

    [[nodiscard]] float percent() const noexcept {
        if (criteria_.empty()) return 0.0F;
        if (requirements_.empty()) return std::numeric_limits<float>::quiet_NaN();
        return static_cast<float>(completed_requirement_count()) / static_cast<float>(requirements_.size());
    }

    [[nodiscard]] std::optional<std::string> progress_text() const {
        if (criteria_.empty() || requirements_.size() <= 1) return std::nullopt;
        return std::to_string(completed_requirement_count()) + "/" + std::to_string(requirements_.size());
    }

    [[nodiscard]] const CriterionTimes& criteria() const noexcept { return criteria_; }
    [[nodiscard]] const Requirements& requirements() const noexcept { return requirements_; }

    [[nodiscard]] std::string to_json() const {
        std::string output{"{"};
        bool has_obtained = false;
        for (const auto& [unused, timestamp] : criteria_) {
            (void)unused;
            has_obtained |= timestamp.has_value();
        }
        if (has_obtained) {
            output += "\n  \"criteria\": {";
            bool first = true;
            for (const auto& [name, timestamp] : criteria_) {
                if (!timestamp) continue;
                output += first ? "\n    " : ",\n    ";
                first = false;
                detail::append_quoted(output, name);
                output += ": ";
                detail::append_quoted(output, *timestamp);
            }
            output += "\n  },\n";
        } else {
            output += "\n";
        }
        output += "  \"done\": ";
        output += is_done() ? "true\n}" : "false\n}";
        return output;
    }

    [[nodiscard]] static std::optional<AdvancementProgress> from_json(const JsonValue& value,
                                                                       const AdvancementDefinition& definition,
                                                                       std::string* error = nullptr) {
        if (error != nullptr) error->clear();
        auto fail = [error](std::string message) -> std::optional<AdvancementProgress> {
            if (error != nullptr) *error = std::move(message);
            return std::nullopt;
        };
        if (!value.is_object()) return fail("advancement progress must be an object");
        const auto* saved_criteria = value.find("criteria");
        if (saved_criteria != nullptr && !saved_criteria->is_object()) {
            return fail("advancement progress 'criteria' must be an object");
        }

        AdvancementProgress progress;
        progress.update(definition);
        if (saved_criteria != nullptr) {
            for (const auto& [name, timestamp] : saved_criteria->as_object()) {
                if (!definition.criteria.contains(name)) continue;
                if (!timestamp.is_string() || !is_vanilla_timestamp(timestamp.as_string())) {
                    return fail("invalid criterion date for '" + name + "'");
                }
                progress.criteria_.at(name) = std::string{timestamp.as_string()};
            }
        }
        return progress;
    }

private:
    CriterionTimes criteria_;
    Requirements requirements_;
};

class PlayerAdvancements {
public:
    using ProgressMap = std::map<std::string, AdvancementProgress>;

    [[nodiscard]] AdvancementProgress& progress(const AdvancementDefinition& definition) {
        auto [it, inserted] = progress_.try_emplace(definition.id);
        (void)inserted;
        it->second.update(definition);
        return it->second;
    }

    [[nodiscard]] const AdvancementProgress* find_progress(std::string_view id) const {
        const auto canonical = detail::resource_location(id);
        if (!canonical) return nullptr;
        const auto it = progress_.find(*canonical);
        return it == progress_.end() ? nullptr : &it->second;
    }

    [[nodiscard]] bool grant_criterion(const AdvancementDefinition& definition, std::string_view criterion) {
        return progress(definition).grant_criterion(criterion);
    }

    [[nodiscard]] bool grant_criterion(const AdvancementDefinition& definition, std::string_view criterion,
                                       std::string timestamp) {
        return progress(definition).grant_criterion(criterion, std::move(timestamp));
    }

    [[nodiscard]] bool revoke_criterion(const AdvancementDefinition& definition, std::string_view criterion) {
        return progress(definition).revoke_criterion(criterion);
    }

    [[nodiscard]] std::string to_json() const {
        std::string output{"{"};
        bool first = true;
        for (const auto& [id, advancement_progress] : progress_) {
            if (!advancement_progress.has_progress()) continue;
            output += first ? "\n  " : ",\n  ";
            first = false;
            detail::append_quoted(output, id);
            output += ": ";
            output += advancement_progress.to_json();
        }
        if (first) return "{}";
        output += "\n}";
        return output;
    }

    [[nodiscard]] bool load_json(std::string_view json, const AdvancementManager& manager,
                                 std::string* error = nullptr,
                                 std::vector<std::string>* ignored_advancements = nullptr) {
        if (error != nullptr) error->clear();
        auto fail = [error](std::string message) {
            if (error != nullptr) *error = std::move(message);
            return false;
        };
        const auto parsed = JsonValue::parse(json);
        if (!parsed) return fail("invalid player advancement JSON");
        if (!parsed->is_object()) return fail("player advancements must be an object");

        ProgressMap restored;
        for (const auto& [raw_id, saved_progress] : parsed->as_object()) {
            const auto id = detail::resource_location(raw_id);
            if (!id) return fail("invalid advancement id '" + raw_id + "'");
            const auto* definition = manager.find(*id);
            if (definition == nullptr) {
                if (!saved_progress.is_object()) {
                    return fail(*id + ": advancement progress must be an object");
                }
                if (const auto* criteria = saved_progress.find("criteria"); criteria != nullptr) {
                    if (!criteria->is_object()) {
                        return fail(*id + ": advancement progress 'criteria' must be an object");
                    }
                    for (const auto& [name, timestamp] : criteria->as_object()) {
                        if (!timestamp.is_string() || !is_vanilla_timestamp(timestamp.as_string())) {
                            return fail(*id + ": invalid criterion date for '" + name + "'");
                        }
                    }
                }
                if (ignored_advancements != nullptr) ignored_advancements->push_back(*id);
                continue;
            }
            std::string parse_error;
            auto advancement_progress = AdvancementProgress::from_json(saved_progress, *definition, &parse_error);
            if (!advancement_progress) return fail(*id + ": " + parse_error);
            restored.insert_or_assign(*id, std::move(*advancement_progress));
        }
        progress_ = std::move(restored);
        return true;
    }

    [[nodiscard]] const ProgressMap& all_progress() const noexcept { return progress_; }

private:
    ProgressMap progress_;
};

}  // namespace cyane::game::advancement
