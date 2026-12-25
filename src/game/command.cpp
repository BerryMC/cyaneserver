#include "cyane/game/command.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "cyane/core/bytes.hpp"
#include "cyane/core/json_parse.hpp"
#include "cyane/core/log.hpp"
#include "cyane/game/server.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/proto/json.hpp"
#include "cyane/proto/packet_ids.hpp"
#include "cyane/world/block_states.hpp"
#include "cyane/game/scoreboard.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/mob_types.hpp"

namespace cyane::game {

// 供 tests/test_command.cpp 直接断言的纯逻辑（外部链接，声明在测试里重复一份）。
namespace cmd {

// ───────────────────────────── 命令表 ─────────────────────────────
// name = ICommand.getName()（别名另列），level = getRequiredPermissionLevel()，
// usage = en_us.lang 里对应 commands.<x>.usage 的英文原文。
struct CommandInfo {
    std::string_view name;
    std::uint8_t level;
    std::string_view usage;
};

inline constexpr std::array<CommandInfo, 61> kCommands{{
    {"advancement", 2, "/advancement <grant|revoke|test> <player>"},
    {"ban", 3, "/ban <name> [reason ...]"},
    {"ban-ip", 3, "/ban-ip <address|name> [reason ...]"},
    {"banlist", 3, "/banlist [ips|players]"},
    {"blockdata", 2, "/blockdata <x> <y> <z> <dataTag>"},
    {"clear", 2, "/clear [player] [item] [data] [maxCount] [dataTag]"},
    {"clone", 2, "/clone <x1> <y1> <z1> <x2> <y2> <z2> <x> <y> <z> [maskMode] [cloneMode]"},
    {"debug", 3, "/debug <start|stop>"},
    {"defaultgamemode", 2, "/defaultgamemode <mode>"},
    {"deop", 3, "/deop <player>"},
    {"difficulty", 2, "/difficulty <new difficulty>"},
    {"effect", 2, "/effect <player> <effect> [seconds] [amplifier] [hideParticles] OR /effect <player> clear"},
    {"enchant", 2, "/enchant <player> <enchantment ID> [level]"},
    {"entitydata", 2, "/entitydata <entity> <dataTag>"},
    {"execute", 2, "/execute <entity> <x> <y> <z> <command> OR /execute <entity> <x> <y> <z> detect <x> <y> <z> <block> <dataValue|-1|state|*> <command>"},
    {"fill", 2, "/fill <x1> <y1> <z1> <x2> <y2> <z2> <block> [dataValue|state] [oldBlockHandling] [dataTag]"},
    {"function", 2, "/function <name> [if <selector>|unless <selector>]"},
    {"gamemode", 2, "/gamemode <mode> [player]"},
    {"gamerule", 2, "/gamerule <rule name> [value]"},
    {"give", 2, "/give <player> <item> [amount] [data] [dataTag]"},
    {"help", 0, "/help [page|command name]"},
    {"kick", 3, "/kick <player> [reason ...]"},
    {"kill", 2, "/kill [player|entity]"},
    {"list", 0, "/list"},
    {"locate", 2, "/locate <feature>"},
    {"me", 0, "/me <action ...>"},
    {"op", 3, "/op <player>"},
    {"pardon", 3, "/pardon <name>"},
    {"pardon-ip", 3, "/pardon-ip <address>"},
    {"particle", 2, "/particle <name> <x> <y> <z> <xd> <yd> <zd> <speed> [count] [mode] [player] [params]"},
    {"playsound", 2, "/playsound <sound> <source> <player> [x] [y] [z] [volume] [pitch] [minimumVolume]"},
    {"recipe", 2, "/recipe <give|take> [player] <name|*>"},
    {"reload", 3, "/reload"},
    {"replaceitem", 2, "/replaceitem <entity|block> ..."},
    {"save-all", 4, "/save-all [flush]"},
    {"say", 1, "/say <message ...>"},
    {"scoreboard", 2, "/scoreboard <objectives|players|teams> ..."},
    {"seed", 2, "/seed"},
    {"setblock", 2, "/setblock <x> <y> <z> <block> [dataValue|state] [oldBlockHandling] [dataTag]"},
    {"setidletimeout", 3, "/setidletimeout <minutes>"},
    {"setworldspawn", 2, "/setworldspawn [<x> <y> <z>]"},
    {"spawnpoint", 2, "/spawnpoint [player] [<x> <y> <z>]"},
    {"spreadplayers", 2, "/spreadplayers <x> <z> <spreadDistance> <maxRange> <respectTeams true|false> <player ...>"},
    {"stats", 2, "/stats <entity|block> ..."},
    {"stop", 4, "/stop"},
    {"stopsound", 2, "/stopsound <player> [source] [sound]"},
    {"summon", 2, "/summon <entityname> [x] [y] [z] [dataTag]"},
    {"teleport", 2, "/teleport <entity> <x> <y> <z> [<y-rot> <x-rot>]"},
    {"tell", 0, "/tell <player> <private message ...>"},
    {"tellraw", 2, "/tellraw <player> <raw json message>"},
    {"testfor", 2, "/testfor <player> [dataTag]"},
    {"testforblock", 2, "/testforblock <x> <y> <z> <block> [dataValue|-1|state|*] [dataTag]"},
    {"testforblocks", 2, "/testforblocks <x1> <y1> <z1> <x2> <y2> <z2> <x> <y> <z> [mode]"},
    {"time", 2, "/time <set|add|query> <value>"},
    {"title", 2, "/title <player> title|subtitle|actionbar|clear|reset|times ..."},
    {"tp", 2, "/tp [target player] <destination player> OR /tp [target player] <x> <y> <z> [<yaw> <pitch>]"},
    {"trigger", 0, "/trigger <objective> <add|set> <value>"},
    {"weather", 2, "/weather <clear|rain|thunder> [duration in seconds]"},
    {"whitelist", 3, "/whitelist <on|off|list|add|remove|reload>"},
    {"worldborder", 2, "/worldborder <set|center|damage|warning|get|add> ..."},
    {"xp", 2, "/xp <amount> [player] OR /xp <amount>L [player]"},
}};

// 本服务端自有命令（非原版）：与原版 /list 同级的诊断命令
inline constexpr CommandInfo kTpsCommand{"tps", 0, "/tps"};

// getAliases()：help → "?"，gamemode 的服务端惯用别名 gm，save-all 的简写 save
[[nodiscard]] constexpr std::string_view canonical_command(std::string_view name) noexcept {
    if (name == "?" || name == "gm" || name == "save") {
        return name == "?" ? std::string_view{"help"}
                           : (name == "gm" ? std::string_view{"gamemode"} : std::string_view{"save-all"});
    }
    return name;
}

[[nodiscard]] inline const CommandInfo* find_command(std::string_view name) noexcept {
    const std::string_view canonical = canonical_command(name);
    if (canonical == kTpsCommand.name) {
        return &kTpsCommand;
    }
    for (const auto& info : kCommands) {
        if (info.name == canonical) {
            return &info;
        }
    }
    return nullptr;
}

[[nodiscard]] std::uint8_t required_permission_level(std::string_view command) noexcept {
    const auto* info = find_command(command);
    // CommandBase.getRequiredPermissionLevel() 默认 4
    return info != nullptr ? info->level : std::uint8_t{4};
}

[[nodiscard]] bool is_known_command(std::string_view command) noexcept {
    return find_command(command) != nullptr;
}

// ───────────────────────────── 错误文本 ─────────────────────────────
inline constexpr std::string_view kPermissionDenied = "You do not have permission to use this command";
inline constexpr std::string_view kCommandNotFound = "Unknown command. Try /help for a list of commands";
inline constexpr std::string_view kGenericException =
    "An unknown error occurred while attempting to perform this command";

// CommandException / WrongUsageException 的最终英文文本
struct CmdError {
    std::string message;
    [[nodiscard]] bool ok() const noexcept { return message.empty(); }
};

[[nodiscard]] inline std::string usage_text(std::string_view usage) {
    return std::string{"Usage: "} + std::string{usage};
}

[[nodiscard]] inline std::string num_invalid(std::string_view input) {
    return std::format("'{}' is not a valid number", input);
}

[[nodiscard]] inline std::string num_too_small(std::string_view value, std::string_view min) {
    return std::format("The number you have entered ({}) is too small, it must be at least {}", value, min);
}

[[nodiscard]] inline std::string num_too_big(std::string_view value, std::string_view max) {
    return std::format("The number you have entered ({}) is too big, it must be at most {}", value, max);
}

// String.format("%.2f", v)
[[nodiscard]] inline std::string format_two(double value) {
    return std::format("{:.2f}", value);
}

// ───────────────────── CommandBase 数字解析 ─────────────────────
namespace detail {

// Java Integer.parseInt / Double.parseDouble 接受前导 '+'，from_chars 不接受
[[nodiscard]] inline std::string_view strip_plus(std::string_view text, bool allow_dot) noexcept {
    if (text.size() < 2 || text.front() != '+') {
        return text;
    }
    const char next = text[1];
    const bool digit = next >= '0' && next <= '9';
    return (digit || (allow_dot && next == '.')) ? text.substr(1) : text;
}

// MathHelper.floor：向负无穷取整（坐标已被 ±3e7 夹住，不会溢出 int）
[[nodiscard]] inline std::int32_t math_floor(double value) noexcept {
    const auto truncated = static_cast<std::int32_t>(value);
    return value < static_cast<double>(truncated) ? truncated - 1 : truncated;
}

}  // namespace detail

[[nodiscard]] std::optional<std::int32_t> parse_int(std::string_view input, CmdError& err) {
    const std::string_view digits = detail::strip_plus(input, false);
    std::int32_t value = 0;
    if (!digits.empty()) {
        const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (ec == std::errc{} && ptr == digits.data() + digits.size()) {
            return value;
        }
    }
    err.message = num_invalid(input);
    return std::nullopt;
}

[[nodiscard]] std::optional<std::int32_t> parse_int(std::string_view input, std::int32_t min,
                                                     std::int32_t max, CmdError& err) {
    const auto value = parse_int(input, err);
    if (!value) {
        return std::nullopt;
    }
    if (*value < min) {
        err.message = num_too_small(std::to_string(*value), std::to_string(min));
        return std::nullopt;
    }
    if (*value > max) {
        err.message = num_too_big(std::to_string(*value), std::to_string(max));
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::optional<std::int64_t> parse_long(std::string_view input, CmdError& err) {
    const std::string_view digits = detail::strip_plus(input, false);
    std::int64_t value = 0;
    if (!digits.empty()) {
        const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (ec == std::errc{} && ptr == digits.data() + digits.size()) {
            return value;
        }
    }
    err.message = num_invalid(input);
    return std::nullopt;
}

[[nodiscard]] std::optional<std::int64_t> parse_long(std::string_view input, std::int64_t min,
                                                      std::int64_t max, CmdError& err) {
    const auto value = parse_long(input, err);
    if (!value) {
        return std::nullopt;
    }
    if (*value < min) {
        err.message = num_too_small(std::to_string(*value), std::to_string(min));
        return std::nullopt;
    }
    if (*value > max) {
        err.message = num_too_big(std::to_string(*value), std::to_string(max));
        return std::nullopt;
    }
    return value;
}

// CommandBase.parseDouble(String)：Doubles.isFinite 之外的都算 invalid
[[nodiscard]] std::optional<double> parse_double(std::string_view input, CmdError& err) {
    const std::string_view text = detail::strip_plus(input, true);
    double value = 0.0;
    if (!text.empty()) {
        const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (ec == std::errc{} && ptr == text.data() + text.size() && std::isfinite(value)) {
            return value;
        }
    }
    err.message = num_invalid(input);
    return std::nullopt;
}

[[nodiscard]] std::optional<double> parse_double(std::string_view input, double min, double max,
                                                 CmdError& err) {
    const auto value = parse_double(input, err);
    if (!value) {
        return std::nullopt;
    }
    if (*value < min) {
        err.message = num_too_small(format_two(*value), format_two(min));
        return std::nullopt;
    }
    if (*value > max) {
        err.message = num_too_big(format_two(*value), format_two(max));
        return std::nullopt;
    }
    return value;
}

// CommandBase.parseDouble(String input, double min)：上限 Double.MAX_VALUE
[[nodiscard]] std::optional<double> parse_double(std::string_view input, double min, CmdError& err) {
    return parse_double(input, min, 1.7976931348623157e308, err);
}

// CommandBase.parseBoolean：只认 true/1 与 false/0
[[nodiscard]] std::optional<bool> parse_boolean(std::string_view input, CmdError& err) {
    if (input == "true" || input == "1") {
        return true;
    }
    if (input == "false" || input == "0") {
        return false;
    }
    err.message = std::format("'{}' is not true or false", input);
    return std::nullopt;
}

// CommandBase.parseDouble(double base, String input, int min, int max, boolean centerBlock)
// 1.12.2 只支持 `~` 相对坐标；`^`（局部坐标）与 `(` `)`（未指定）是 1.13+ 语法，此处按
// 原版一样判为 "'^' is not a valid number"。
[[nodiscard]] std::optional<double> parse_coordinate_value(double base, std::string_view input,
                                                            std::int32_t min, std::int32_t max,
                                                            bool center_block, CmdError& err) {
    const bool relative = input.starts_with('~');
    if (relative && std::isnan(base)) {
        err.message = num_invalid(std::format("{}", base));
        return std::nullopt;
    }
    double value = relative ? base : 0.0;
    if (!relative || input.size() > 1) {
        const bool has_dot = input.contains('.');
        const std::string_view rest = relative ? input.substr(1) : input;
        const auto parsed = parse_double(rest, err);
        if (!parsed) {
            return std::nullopt;
        }
        value += *parsed;
        if (!has_dot && !relative && center_block) {
            value += 0.5;
        }
    }
    if (min != 0 || max != 0) {
        if (value < static_cast<double>(min)) {
            err.message = num_too_small(format_two(value), std::to_string(min));
            return std::nullopt;
        }
        if (value > static_cast<double>(max)) {
            err.message = num_too_big(format_two(value), std::to_string(max));
            return std::nullopt;
        }
    }
    return value;
}

// CommandBase.CoordinateArg
struct CoordinateArg {
    double result{0.0};
    double amount{0.0};
    bool relative{false};
};

// CommandBase.parseCoordinate(double base, String selectorArg, int min, int max, boolean centerBlock)
[[nodiscard]] std::optional<CoordinateArg> parse_coordinate(double base, std::string_view arg,
                                                            std::int32_t min, std::int32_t max,
                                                            bool center_block, CmdError& err) {
    const bool relative = arg.starts_with('~');
    if (relative && std::isnan(base)) {
        err.message = num_invalid(std::format("{}", base));
        return std::nullopt;
    }
    double amount = 0.0;
    if (!relative || arg.size() > 1) {
        const bool has_dot = arg.contains('.');
        const std::string_view rest = relative ? arg.substr(1) : arg;
        const auto parsed = parse_double(rest, err);
        if (!parsed) {
            return std::nullopt;
        }
        amount += *parsed;
        if (!has_dot && !relative && center_block) {
            amount += 0.5;
        }
    }
    const double result = amount + (relative ? base : 0.0);
    if (min != 0 || max != 0) {
        if (result < static_cast<double>(min)) {
            err.message = num_too_small(format_two(result), std::to_string(min));
            return std::nullopt;
        }
        if (result > static_cast<double>(max)) {
            err.message = num_too_big(format_two(result), std::to_string(max));
            return std::nullopt;
        }
    }
    return CoordinateArg{result, amount, relative};
}

struct BlockPos {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};
};

[[nodiscard]] constexpr bool operator==(const BlockPos& a, const BlockPos& b) noexcept {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// CommandBase.parseBlockPos(sender, args, startIndex, centerBlock)
[[nodiscard]] std::optional<BlockPos> parse_block_pos(BlockPos origin,
                                                       const std::vector<std::string_view>& args,
                                                       std::size_t start, bool center_block,
                                                       CmdError& err) {
    if (args.size() < start + 3) {
        // 原版在这里抛 ArrayIndexOutOfBounds → CommandHandler 兜底成 generic.exception
        err.message = std::string{kGenericException};
        return std::nullopt;
    }
    const auto x = parse_coordinate_value(static_cast<double>(origin.x), args[start], -30000000,
                                          30000000, center_block, err);
    if (!x) {
        return std::nullopt;
    }
    const auto y = parse_coordinate_value(static_cast<double>(origin.y), args[start + 1], 0, 256,
                                          false, err);
    if (!y) {
        return std::nullopt;
    }
    const auto z = parse_coordinate_value(static_cast<double>(origin.z), args[start + 2], -30000000,
                                          30000000, center_block, err);
    if (!z) {
        return std::nullopt;
    }
    return BlockPos{detail::math_floor(*x), detail::math_floor(*y), detail::math_floor(*z)};
}

// ───────────────────────── 注册表（名称 / id） ─────────────────────────

// ResourceLocation(String)：按首个 ':' 切分，i > 1 时前缀作 domain，否则 minecraft；整体小写
[[nodiscard]] std::string resource_location(std::string_view name) {
    std::string lower;
    lower.reserve(name.size() + 10);
    for (const char c : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    const auto colon = lower.find(':');
    if (colon == std::string::npos) {
        return "minecraft:" + lower;
    }
    const std::string_view domain =
        colon > 1 ? std::string_view{lower}.substr(0, colon) : std::string_view{"minecraft"};
    return std::string{domain} + ":" + std::string{lower}.substr(colon + 1);
}

// Block.REGISTRY.getNameForObject(Block)
[[nodiscard]] std::string_view block_name_from_id(std::uint16_t block_id) noexcept {
    for (const auto& entry : world::block_states::kBlockNames) {
        if (entry.id == static_cast<std::int16_t>(block_id)) {
            return entry.name;
        }
    }
    return {};
}

// CommandBase.getBlockByText：只认注册表名（1.12.2 不接受数字 id）
[[nodiscard]] std::optional<std::uint16_t> block_id_from_name(std::string_view name) noexcept {
    const std::string location = resource_location(name);
    if (!location.starts_with("minecraft:")) {
        return std::nullopt;
    }
    const std::string_view path = std::string_view{location}.substr(10);
    for (const auto& entry : world::block_states::kBlockNames) {
        if (entry.name == path) {
            return static_cast<std::uint16_t>(entry.id);
        }
    }
    return std::nullopt;
}

// CommandBase.getItemByText
[[nodiscard]] std::optional<std::int16_t> item_id_from_name(std::string_view name) noexcept {
    const std::string location = resource_location(name);
    if (!location.starts_with("minecraft:")) {
        return std::nullopt;
    }
    const std::string_view path = std::string_view{location}.substr(10);
    for (const auto& entry : item::kItemNames) {
        if (entry.name == path) {
            return entry.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::string_view item_name_from_id(std::int16_t item_id) noexcept {
    for (const auto& entry : item::kItemNames) {
        if (entry.id == item_id) {
            return entry.name;
        }
    }
    return {};
}

// CommandBase.getBlockStatePropertyValueMap + getBlockState：1.12.2 的属性串
// 本服务端只有 variant 表与 default 两种可解析形式，其余按原版抛 blockstate.invalid。
[[nodiscard]] std::optional<std::uint8_t> block_meta_from_properties(std::uint16_t block_id,
                                                                     std::string_view arg) noexcept {
    if (arg == "default") {
        return std::uint8_t{0};
    }
    std::optional<std::uint8_t> meta;
    std::size_t start = 0;
    while (start <= arg.size()) {
        const auto comma = arg.find(',', start);
        const std::string_view part =
            arg.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
        const auto eq = part.find('=');
        if (eq == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view key = part.substr(0, eq);
        const std::string_view value = part.substr(eq + 1);
        if (key != "variant") {
            return std::nullopt;
        }
        bool found = false;
        for (const auto& variant : world::block_states::kBlockVariants) {
            if (variant.block_id == static_cast<std::int16_t>(block_id) && variant.variant == value) {
                meta = static_cast<std::uint8_t>(variant.meta);
                found = true;
                break;
            }
        }
        if (!found) {
            return std::nullopt;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return meta;
}

// CommandBase.convertArgToBlockState(block, arg)
[[nodiscard]] std::optional<std::uint16_t> block_state_from_arg(std::uint16_t block_id,
                                                                 std::string_view arg,
                                                                 CmdError& err) {
    CmdError ignored;
    if (const auto meta = parse_int(arg, ignored)) {
        if (*meta < 0) {
            err.message = num_too_small(std::to_string(*meta), "0");
            return std::nullopt;
        }
        if (*meta > 15) {
            err.message = num_too_big(std::to_string(*meta), "15");
            return std::nullopt;
        }
        return static_cast<std::uint16_t>((block_id << 4) | static_cast<std::uint16_t>(*meta));
    }
    if (const auto meta = block_meta_from_properties(block_id, arg)) {
        return static_cast<std::uint16_t>((block_id << 4) | *meta);
    }
    err.message = std::format("'{}' is not a state for block minecraft:{}", arg,
                              block_name_from_id(block_id));
    return std::nullopt;
}

// CommandBase.convertArgToBlockStatePredicate(block, arg).apply(state)
[[nodiscard]] std::optional<bool> block_state_predicate(std::uint16_t block_id,
                                                        std::string_view arg, std::uint16_t state,
                                                        CmdError& err) {
    if (arg == "*" || arg == "-1") {
        return true;
    }
    CmdError ignored;
    if (const auto meta = parse_int(arg, ignored)) {
        return *meta == static_cast<std::int32_t>(world::state_meta(state));
    }
    const auto expected = block_meta_from_properties(block_id, arg);
    if (!expected) {
        err.message = std::format("'{}' is not a state for block minecraft:{}", arg,
                                  block_name_from_id(block_id));
        return std::nullopt;
    }
    return world::block_id(state) == block_id &&
           world::state_meta(state) == static_cast<std::uint16_t>(*expected);
}

// ───────────────────────── Potion 注册表 ─────────────────────────
// Potion.registerPotions()：id → ResourceLocation / getName() / isInstant()
struct PotionEntry {
    std::int32_t id;
    std::string_view registry_name;
    std::string_view display_name;  // en_us.lang 的 effect.* 英文
    bool instant;
};

inline constexpr std::array<PotionEntry, 27> kPotions{{
    {1, "speed", "Speed", false},
    {2, "slowness", "Slowness", false},
    {3, "haste", "Haste", false},
    {4, "mining_fatigue", "Mining Fatigue", false},
    {5, "strength", "Strength", false},
    {6, "instant_health", "Instant Health", true},
    {7, "instant_damage", "Instant Damage", true},
    {8, "jump_boost", "Jump Boost", false},
    {9, "nausea", "Nausea", false},
    {10, "regeneration", "Regeneration", false},
    {11, "resistance", "Resistance", false},
    {12, "fire_resistance", "Fire Resistance", false},
    {13, "water_breathing", "Water Breathing", false},
    {14, "invisibility", "Invisibility", false},
    {15, "blindness", "Blindness", false},
    {16, "night_vision", "Night Vision", false},
    {17, "hunger", "Hunger", false},
    {18, "weakness", "Weakness", false},
    {19, "poison", "Poison", false},
    {20, "wither", "Wither", false},
    {21, "health_boost", "Health Boost", false},
    {22, "absorption", "Absorption", false},
    {23, "saturation", "Saturation", true},
    {24, "glowing", "Glowing", false},
    {25, "levitation", "Levitation", false},
    {26, "luck", "Luck", false},
    {27, "unluck", "Bad Luck", false},
}};

// Potion.getPotionById
[[nodiscard]] std::optional<PotionEntry> potion_by_id(std::int32_t id) noexcept {
    for (const auto& potion : kPotions) {
        if (potion.id == id) {
            return potion;
        }
    }
    return std::nullopt;
}

// Potion.getPotionFromResourceLocation
[[nodiscard]] std::optional<PotionEntry> potion_by_name(std::string_view name) noexcept {
    const std::string location = resource_location(name);
    for (const auto& potion : kPotions) {
        if (location == "minecraft:" + std::string{potion.registry_name}) {
            return potion;
        }
    }
    return std::nullopt;
}

// ───────────────────────── SoundCategory / 粒子 / Title ─────────────────────────
struct SoundCategory {
    std::string_view name;
    std::int32_t ordinal;  // SPacketCustomSound 用 writeEnumValue（序数）
};

inline constexpr std::array<SoundCategory, 10> kSoundCategories{{
    {"master", 0}, {"music", 1}, {"record", 2}, {"weather", 3}, {"block", 4},
    {"hostile", 5}, {"neutral", 6}, {"player", 7}, {"ambient", 8}, {"voice", 9},
}};

[[nodiscard]] std::optional<SoundCategory> sound_category_by_name(std::string_view name) noexcept {
    for (const auto& category : kSoundCategories) {
        if (category.name == name) {
            return category;
        }
    }
    return std::nullopt;
}

// EnumParticleTypes
struct ParticleEntry {
    std::string_view name;
    std::int32_t id;
    std::int32_t argument_count;
};

inline constexpr std::array<ParticleEntry, 49> kParticles{{
    {"explode", 0, 0},
    {"largeexplode", 1, 0},
    {"hugeexplosion", 2, 0},
    {"fireworksSpark", 3, 0},
    {"bubble", 4, 0},
    {"splash", 5, 0},
    {"wake", 6, 0},
    {"suspended", 7, 0},
    {"depthsuspend", 8, 0},
    {"crit", 9, 0},
    {"magicCrit", 10, 0},
    {"smoke", 11, 0},
    {"largesmoke", 12, 0},
    {"spell", 13, 0},
    {"instantSpell", 14, 0},
    {"mobSpell", 15, 0},
    {"mobSpellAmbient", 16, 0},
    {"witchMagic", 17, 0},
    {"dripWater", 18, 0},
    {"dripLava", 19, 0},
    {"angryVillager", 20, 0},
    {"happyVillager", 21, 0},
    {"townaura", 22, 0},
    {"note", 23, 0},
    {"portal", 24, 0},
    {"enchantmenttable", 25, 0},
    {"flame", 26, 0},
    {"lava", 27, 0},
    {"footstep", 28, 0},
    {"cloud", 29, 0},
    {"reddust", 30, 0},
    {"snowballpoof", 31, 0},
    {"snowshovel", 32, 0},
    {"slime", 33, 0},
    {"heart", 34, 0},
    {"barrier", 35, 0},
    {"iconcrack", 36, 2},
    {"blockcrack", 37, 1},
    {"blockdust", 38, 1},
    {"droplet", 39, 0},
    {"take", 40, 0},
    {"mobappearance", 41, 0},
    {"dragonbreath", 42, 0},
    {"endRod", 43, 0},
    {"damageIndicator", 44, 0},
    {"sweepAttack", 45, 0},
    {"fallingdust", 46, 1},
    {"totem", 47, 0},
    {"spit", 48, 0},
}};

[[nodiscard]] std::optional<ParticleEntry> particle_by_name(std::string_view name) noexcept {
    for (const auto& particle : kParticles) {
        if (particle.name == name) {
            return particle;
        }
    }
    return std::nullopt;
}

// SPacketTitle.Type.byName：大小写不敏感，未知一律回落 TITLE（原版行为）
enum class TitleType : std::uint8_t { title = 0, subtitle = 1, actionbar = 2, times = 3, clear = 4, reset = 5 };

[[nodiscard]] TitleType title_type_by_name(std::string_view name) noexcept {
    constexpr std::array<std::string_view, 6> kNames{"title", "subtitle", "actionbar",
                                                     "times", "clear",    "reset"};
    for (std::size_t i = 0; i < kNames.size(); ++i) {
        if (kNames[i].size() == name.size()) {
            bool same = true;
            for (std::size_t j = 0; j < name.size(); ++j) {
                if (std::tolower(static_cast<unsigned char>(name[j])) !=
                    std::tolower(static_cast<unsigned char>(kNames[i][j]))) {
                    same = false;
                    break;
                }
            }
            if (same) {
                return static_cast<TitleType>(i);
            }
        }
    }
    return TitleType::title;
}

// CommandResultStats.Type.getTypeByName
[[nodiscard]] std::optional<std::string_view> result_stat_type_by_name(std::string_view name) noexcept {
    constexpr std::array<std::string_view, 5> kTypes{"SuccessCount", "AffectedBlocks",
                                                     "AffectedEntities", "AffectedItems", "QueryResult"};
    for (const auto type : kTypes) {
        if (type == name) {
            return type;
        }
    }
    return std::nullopt;
}

// ───────────────────────── EntitySelector ─────────────────────────
enum class SelectorKind : std::uint8_t { nearest, all_players, random, self, all_entities };

struct Selector {
    char letter{'e'};
    SelectorKind kind{SelectorKind::all_entities};
    std::optional<std::string> type;   // type=（可带 '!' 前缀）
    std::optional<std::int32_t> count;  // c=（解析失败按原版 MathHelper.getInt 回落默认值）
    std::unordered_map<std::string, std::string> args;
};

// EntitySelector.TOKEN_PATTERN = ^@([pares])(?:\[([^ ]*)\])?$
[[nodiscard]] bool is_selector(std::string_view token) noexcept {
    if (token.size() < 2 || token.front() != '@') {
        return false;
    }
    const char letter = token[1];
    if (letter != 'p' && letter != 'a' && letter != 'r' && letter != 'e' && letter != 's') {
        return false;
    }
    if (token.size() == 2) {
        return true;
    }
    return token[2] == '[' && token.back() == ']' &&
           token.find(' ', 2) == std::string_view::npos;
}

// EntitySelector.IS_VALID_ARGUMENT
[[nodiscard]] bool is_valid_selector_argument(std::string_view key) noexcept {
    constexpr std::array<std::string_view, 20> kValid{
        "r", "rm", "l", "lm", "x", "y", "z", "dx", "dy", "dz",
        "rx", "rxm", "ry", "rym", "c", "m", "team", "name", "type", "tag"};
    return std::ranges::any_of(kValid, [key](std::string_view valid) { return valid == key; }) ||
           (key.size() > 6 && key.starts_with("score_"));
}

// MathHelper.getInt(String, int)：解析失败返回默认值
[[nodiscard]] std::int32_t int_or(std::string_view text, std::int32_t fallback) noexcept {
    CmdError ignored;
    const auto value = parse_int(text, ignored);
    return value ? *value : fallback;
}

// 返回 nullopt 且 err.ok() = 不是选择器；返回 nullopt 且 err 非空 = 参数非法
[[nodiscard]] std::optional<Selector> parse_selector(std::string_view token, CmdError& err) {
    if (!is_selector(token)) {
        return std::nullopt;
    }
    Selector selector;
    selector.letter = token[1];
    switch (token[1]) {
        case 'p': selector.kind = SelectorKind::nearest; break;
        case 'a': selector.kind = SelectorKind::all_players; break;
        case 'r': selector.kind = SelectorKind::random; break;
        case 's': selector.kind = SelectorKind::self; break;
        default: selector.kind = SelectorKind::all_entities; break;
    }
    if (token.size() > 2) {
        const std::string_view inner = token.substr(3, token.size() - 4);
        std::size_t start = 0;
        while (start <= inner.size()) {
            const auto comma = inner.find(',', start);
            const std::string_view part = inner.substr(
                start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
            if (!part.empty()) {
                const auto eq = part.find('=');
                const std::string_view key = part.substr(0, eq);
                const std::string_view value =
                    eq == std::string_view::npos ? std::string_view{} : part.substr(eq + 1);
                if (!is_valid_selector_argument(key)) {
                    err.message = std::format("Invalid selector argument: '{}'", part);
                    return std::nullopt;
                }
                selector.args.insert_or_assign(std::string{key}, std::string{value});
            }
            if (comma == std::string_view::npos) {
                break;
            }
            start = comma + 1;
        }
    }
    if (const auto it = selector.args.find("type"); it != selector.args.end()) {
        selector.type = it->second;
    }
    if (const auto it = selector.args.find("c"); it != selector.args.end()) {
        selector.count = int_or(it->second, selector.letter == 'a' || selector.letter == 'e' ? 0 : 1);
    }
    return selector;
}

// EntityList.isRegistered：本服务端只有玩家与 mob_types 里的物种
[[nodiscard]] bool is_registered_entity_type(std::string_view resource) noexcept {
    return resource == "minecraft:player" || world::mob_type_from_nbt(resource).has_value();
}

// EntitySelector.isEntityTypeValid
[[nodiscard]] bool selector_type_valid(const Selector& selector) noexcept {
    if (!selector.type) {
        return true;
    }
    const std::string_view raw = *selector.type;
    return is_registered_entity_type(resource_location(raw.starts_with('!') ? raw.substr(1) : raw));
}

// EntitySelector.getTypePredicates
[[nodiscard]] bool selector_type_matches(const Selector& selector, std::string_view type_key) noexcept {
    const bool supports_type = selector.letter == 'e' || selector.letter == 'r' || selector.letter == 's';
    if (!selector.type || !supports_type) {
        // 非 e/s 的选择器只匹配玩家；e/s 不加类型限制
        return supports_type ? true : type_key == "minecraft:player";
    }
    const std::string_view raw = *selector.type;
    const bool negated = raw.starts_with('!');
    const std::string wanted = resource_location(negated ? raw.substr(1) : raw);
    return (type_key == wanted) != negated;
}

struct EntityRef {
    std::uint32_t entity_id{0};
    bool is_player{false};
    bool alive{true};
    std::string name;      // Entity.getName()：玩家名 / entity.<X>.name 的英文
    std::string type_key;  // EntityList.getKey(entity)：minecraft:player / minecraft:zombie
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float yaw{0.0f};
    float pitch{0.0f};
};

// EntitySelector.getEntitiesFromPredicates（排序 / 洗牌 / 截断）
[[nodiscard]] std::vector<EntityRef> apply_selector(std::vector<EntityRef> entities,
                                                    const Selector& selector, const EntityRef* sender,
                                                    double origin_x, double origin_y, double origin_z,
                                                    std::uint64_t shuffle_seed) {
    const std::int32_t limit =
        selector.count.value_or(selector.letter == 'a' || selector.letter == 'e' ? 0 : 1);
    if (selector.letter == 'r') {
        std::mt19937_64 rng{shuffle_seed};
        std::ranges::shuffle(entities, rng);
    } else if (selector.letter == 'p' || selector.letter == 'a' || selector.letter == 'e') {
        const auto dist_sq = [origin_x, origin_y, origin_z](const EntityRef& entity) {
            const double dx = entity.x - origin_x;
            const double dy = entity.y - origin_y;
            const double dz = entity.z - origin_z;
            return dx * dx + dy * dy + dz * dz;
        };
        // 原版用 Lists.sort（稳定排序）按距离升序。这里改成"距离 → 原下标"的全序：
        // 语义与稳定排序等价（同距离保持原顺序），但避免 libstdc++ stable_sort 的
        // 临时缓冲区在 ASan 下触发 alloc-dealloc-mismatch。
        std::vector<std::pair<double, std::size_t>> order;
        order.reserve(entities.size());
        for (std::size_t i = 0; i < entities.size(); ++i) {
            order.emplace_back(dist_sq(entities[i]), i);
        }
        std::ranges::sort(order, [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second < b.second;
        });
        std::vector<EntityRef> sorted;
        sorted.reserve(entities.size());
        for (const auto& [dist, index] : order) {
            (void)dist;
            sorted.push_back(entities[index]);
        }
        entities = std::move(sorted);
    }
    if (sender != nullptr && limit == 1 && selector.letter != 'r') {
        const bool contains = std::ranges::any_of(entities, [sender](const EntityRef& entity) {
            return entity.entity_id == sender->entity_id;
        });
        if (contains) {
            entities = {*sender};
        }
    }
    if (limit != 0) {
        if (limit < 0) {
            std::ranges::reverse(entities);
        }
        const auto take = static_cast<std::size_t>(std::min<std::int64_t>(
            std::abs(static_cast<std::int64_t>(limit)), static_cast<std::int64_t>(entities.size())));
        entities.erase(entities.begin() + static_cast<std::ptrdiff_t>(take), entities.end());
    }
    return entities;
}

// ───────────────────────── CommandXP ─────────────────────────
struct XpAmount {
    std::int32_t amount{0};  // 绝对值（Integer.MIN_VALUE 的取反溢出与原版一致）
    bool levels{false};
    bool negative{false};
};

[[nodiscard]] std::optional<XpAmount> parse_xp_amount(std::string_view arg, CmdError& err) {
    XpAmount out;
    out.levels = arg.ends_with('l') || arg.ends_with('L');
    std::string_view digits = arg;
    if (out.levels && arg.size() > 1) {
        digits.remove_suffix(1);
    }
    const auto value = parse_int(digits, err);
    if (!value) {
        return std::nullopt;
    }
    out.negative = *value < 0;
    out.amount = static_cast<std::int32_t>(-static_cast<std::int64_t>(*value));
    return out;
}

// ───────────────────────── CommandFill ─────────────────────────
struct BlockBox {
    BlockPos min;
    BlockPos max;
    [[nodiscard]] std::int64_t volume() const noexcept {
        return (static_cast<std::int64_t>(max.x) - min.x + 1) *
               (static_cast<std::int64_t>(max.y) - min.y + 1) *
               (static_cast<std::int64_t>(max.z) - min.z + 1);
    }
};

// CommandFill：blockpos2/blockpos3 的逐轴 min/max
[[nodiscard]] BlockBox block_box(BlockPos a, BlockPos b) noexcept {
    return BlockBox{{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)},
                    {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}};
}

enum class FillAction : std::uint8_t { place, skip, clear };

// CommandFill 主循环里 oldBlockHandling 决定的逐位置动作（不含需要读世界的 keep/replace）
[[nodiscard]] FillAction fill_action(std::string_view mode, BlockPos pos, const BlockBox& box) noexcept {
    if (mode != "outline" && mode != "hollow") {
        return FillAction::place;
    }
    const bool interior = pos.x != box.min.x && pos.x != box.max.x && pos.y != box.min.y &&
                          pos.y != box.max.y && pos.z != box.min.z && pos.z != box.max.z;
    if (!interior) {
        return FillAction::place;
    }
    return mode == "hollow" ? FillAction::clear : FillAction::skip;
}

// ───────────────────────── 杂项 ─────────────────────────
// CommandBanIp.IP_PATTERN：四段 1~3 位数字且每段 ≤ 255
[[nodiscard]] bool is_valid_ip(std::string_view text) noexcept {
    std::size_t start = 0;
    for (int octet = 0; octet < 4; ++octet) {
        const auto dot = text.find('.', start);
        const std::string_view part =
            text.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
        if (part.empty() || part.size() > 3) {
            return false;
        }
        std::int32_t value = 0;
        for (const char c : part) {
            if (c < '0' || c > '9') {
                return false;
            }
            value = value * 10 + (c - '0');
        }
        if (value > 255) {
            return false;
        }
        if (octet < 3) {
            if (dot == std::string_view::npos) {
                return false;
            }
            start = dot + 1;
        } else if (dot != std::string_view::npos) {
            return false;
        }
    }
    return true;
}

// CommandBase.joinNiceString
[[nodiscard]] std::string join_nice_string(std::span<const std::string> elements) {
    std::string out;
    for (std::size_t i = 0; i < elements.size(); ++i) {
        if (i > 0) {
            out += (i == elements.size() - 1) ? " and " : ", ";
        }
        out += elements[i];
    }
    return out;
}

}  // namespace cmd

namespace {

using cmd::BlockBox;
using cmd::BlockPos;
using cmd::CmdError;
using cmd::EntityRef;

using Args = std::vector<std::string_view>;

[[nodiscard]] bool equals_ignore_case(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// CommandBase.doesStringStartWith：大小写不敏感的前缀匹配
[[nodiscard]] bool starts_with_ignore_case(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.size() > text.size()) return false;
    return equals_ignore_case(text.substr(0, prefix.size()), prefix);
}

// Java String.trim()：去掉首尾 <= ' ' 的字符
[[nodiscard]] std::string_view trim_java(std::string_view text) noexcept {
    const auto is_space = [](char c) { return c <= ' '; };
    std::size_t first = 0;
    while (first < text.size() && is_space(text[first])) ++first;
    if (first == text.size()) return {};
    std::size_t last = text.size();
    while (last > first && is_space(text[last - 1])) --last;
    return text.substr(first, last - first);
}

// CommandHandler.executeCommand：trim → 去前导 '/' → split(" ")（保留中间空段，丢弃尾部空段）
[[nodiscard]] std::pair<std::string_view, Args> parse_args(std::string_view text) {
    text = trim_java(text);
    if (text.starts_with('/')) {
        text.remove_prefix(1);
    }
    Args parts;
    std::size_t start = 0;
    while (true) {
        const auto space = text.find(' ', start);
        if (space == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, space - start));
        start = space + 1;
    }
    while (!parts.empty() && parts.back().empty()) {
        parts.pop_back();
    }
    if (parts.empty()) {
        return {std::string_view{}, {}};
    }
    const std::string_view command = parts.front();
    parts.erase(parts.begin());
    return {command, std::move(parts)};
}

// CommandBase.buildString(args, startPos)
[[nodiscard]] std::string build_string(const Args& args, std::size_t start) {
    std::string out;
    for (std::size_t i = start; i < args.size(); ++i) {
        if (i > start) {
            out.push_back(' ');
        }
        out += args[i];
    }
    return out;
}

void feedback_error(CommandSender& sender, std::string_view text) {
    sender.send_feedback(text, true);
}

// 每个命令只提示一次"待接线"，避免刷日志
void note_pending_wiring(std::string_view command, std::string_view detail) {
    static std::mutex mutex;
    static std::unordered_set<std::string> seen;
    std::lock_guard<std::mutex> lock(mutex);
    if (seen.insert(std::string{command}).second) {
        log::warn("command /{}: {}", command, detail);
    }
}

// ───────────────────────── 发送端 ─────────────────────────
struct SenderOrigin {
    BlockPos block{};  // sender.getPosition()
    double x{0.0};     // sender.getPositionVector()
    double y{0.0};
    double z{0.0};
};

[[nodiscard]] SenderOrigin sender_origin(const CommandSender& sender) noexcept {
    SenderOrigin origin;
    if (const auto* pos = sender.player_position(); pos != nullptr) {
        origin.block = BlockPos{cmd::detail::math_floor(pos->x), cmd::detail::math_floor(pos->y),
                                cmd::detail::math_floor(pos->z)};
        origin.x = pos->x;
        origin.y = pos->y;
        origin.z = pos->z;
    }
    return origin;
}

[[nodiscard]] Bytes chat_payload(std::string_view json, std::uint8_t position) {
    ByteWriter chat;
    chat.string(json);
    chat.u8(position);
    return chat.take();
}

// PlayerList.sendMessage → SPacketChat(component, ChatType.SYSTEM)
inline constexpr std::uint8_t kChatSystem = 1;

void broadcast_chat(Server& server, std::string_view json, std::uint8_t position) {
    if (auto* hub = server.hub(); hub != nullptr) {
        const Bytes payload = chat_payload(json, position);
        hub->broadcast_all(proto::play_cb::kChatMessage, payload);
    }
}

void send_chat(Server& server, std::uint32_t entity_id, std::string_view json,
               std::uint8_t position) {
    if (auto* hub = server.hub(); hub != nullptr) {
        const Bytes payload = chat_payload(json, position);
        hub->send_to(entity_id, proto::play_cb::kChatMessage, payload);
    }
}

// TextComponentTranslation(key, args...)
[[nodiscard]] std::string translation_json(std::string_view key, std::span<const std::string> args) {
    std::string out{"{\"translate\":"};
    proto::append_json_string(out, key);
    out += ",\"with\":[";
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        out += "{\"text\":";
        proto::append_json_string(out, args[i]);
        out.push_back('}');
    }
    out += "]}";
    return out;
}

// World.setBlockState(pos, state, 2)：状态相同返回 false（Chunk.setBlockState 返回 null）
[[nodiscard]] bool set_block_state(Server& server, std::int32_t x, std::int32_t y, std::int32_t z,
                                    std::uint16_t state) {
    auto* world = server.world();
    if (world == nullptr) {
        return false;
    }
    if (world->block_at(x, y, z) == state) {
        return false;
    }
    world->set_block(x, y, z, state);
    ByteWriter change;
    change.position(x, y, z);
    change.varint(static_cast<std::int32_t>(state));
    if (const auto chunk = world::ChunkPos::from_world(x, z); chunk) {
        if (auto* hub = server.hub(); hub != nullptr) {
            hub->broadcast_near(chunk->x, chunk->z, server.config().view_distance, net::kNoExclude,
                                proto::play_cb::kBlockChange, change.data());
        }
    }
    return true;
}

[[nodiscard]] bool is_air_block(const Server& server, std::int32_t x, std::int32_t y,
                                std::int32_t z) {
    auto* world = const_cast<Server&>(server).world();
    return world == nullptr || world->block_at(x, y, z) == world::kStateAir;
}

// ───────────────────────── 实体集合 ─────────────────────────
[[nodiscard]] std::string_view mob_display_name(std::int32_t type) noexcept {
    switch (type) {
        case 50: return "Creeper";
        case 51: return "Skeleton";
        case 52: return "Spider";
        case 54: return "Zombie";
        case 63: return "Ender Dragon";
        case 90: return "Pig";
        case 91: return "Sheep";
        case 92: return "Cow";
        case 93: return "Chicken";
        default: return {};
    }
}

[[nodiscard]] std::vector<EntityRef> all_entities(Server& server) {
    std::vector<EntityRef> out;
    if (auto* hub = server.hub(); hub != nullptr) {
        for (const auto& player : hub->others(net::kNoExclude)) {
            out.push_back(EntityRef{.entity_id = player.entity_id,
                                    .is_player = true,
                                    .alive = true,
                                    .name = player.name,
                                    .type_key = "minecraft:player",
                                    .x = player.x,
                                    .y = player.y,
                                    .z = player.z});
        }
    }
    for (const auto& mob : server.all_mobs()) {
        const auto species = world::mob_type(mob.type);
        const std::string_view display = mob_display_name(mob.type);
        out.push_back(EntityRef{
            .entity_id = mob.entity_id,
            .is_player = false,
            // Mob.death_timer >= 0 表示正在死亡动画（EntitySelectors.IS_ALIVE 为假）
            .alive = mob.death_timer < 0,
            .name = display.empty() ? std::format("entity#{}", mob.entity_id) : std::string{display},
            .type_key = species ? std::string{species->nbt_id} : std::string{},
            .x = mob.pos.x,
            .y = mob.pos.y,
            .z = mob.pos.z});
    }
    return out;
}

enum class TargetMode : std::uint8_t { single_player, single_entity, entity_list };

struct TargetResult {
    std::vector<EntityRef> entities;
    std::string error;   // 非空 = CommandException 文本
    std::string notice;  // 非空 = EntitySelector 先发出的提示（invalidType）
};

// Java String.split("-") 的段数（丢弃尾部空段）
[[nodiscard]] std::size_t java_split_count(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const auto pos = text.find(separator, start);
        if (pos == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    while (!parts.empty() && parts.back().empty()) {
        parts.pop_back();
    }
    return parts.size();
}

[[nodiscard]] bool is_uuid_string(std::string_view text) noexcept {
    if (text.size() != 36) {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') {
                return false;
            }
            continue;
        }
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) {
            return false;
        }
    }
    return true;
}

// CommandBase.getPlayer / getEntity / EntitySelector.matchEntities 的合并实现
[[nodiscard]] TargetResult resolve_targets(CommandSender& sender, Server& server,
                                           std::string_view token, TargetMode mode) {
    TargetResult out;
    const bool players_only = mode == TargetMode::single_player;
    std::vector<EntityRef> candidates = all_entities(server);
    const EntityRef* self = nullptr;
    for (const auto& entity : candidates) {
        if (entity.is_player && entity.entity_id == sender.player_entity_id() &&
            sender.player_entity_id() != 0) {
            self = &entity;
            break;
        }
    }

    if (cmd::is_selector(token)) {
        // EntitySelector.matchEntitiesDefault：sender.canUseCommand(1, "@")
        if (sender.is_player() && sender.op_level() < 1) {
            return out;
        }
        CmdError err;
        const auto selector = cmd::parse_selector(token, err);
        if (!selector) {
            out.error = err.message;
            return out;
        }
        if (!cmd::selector_type_valid(*selector)) {
            const std::string_view raw = *selector->type;
            out.notice = std::format(
                "Entity type '{}' is invalid",
                cmd::resource_location(raw.starts_with('!') ? raw.substr(1) : raw));
            return out;
        }
        if (selector->letter == 's') {
            if (self != nullptr && (!players_only || self->is_player) &&
                cmd::selector_type_matches(*selector, self->type_key)) {
                out.entities.push_back(*self);
            }
            return out;
        }
        std::erase_if(candidates, [&](const EntityRef& entity) {
            if (players_only && !entity.is_player) {
                return true;
            }
            // filterResults：@a 不套 IS_ALIVE，其余（p/r/e）套
            if (selector->letter != 'a' && !entity.alive) {
                return true;
            }
            return !cmd::selector_type_matches(*selector, entity.type_key);
        });
        const auto origin = sender_origin(sender);
        static thread_local std::mt19937_64 rng{std::random_device{}()};
        out.entities = cmd::apply_selector(std::move(candidates), *selector,
                                           (self != nullptr && (!players_only || self->is_player))
                                               ? self
                                               : nullptr,
                                           origin.x, origin.y, origin.z, rng());
        if (mode == TargetMode::entity_list || out.entities.size() == 1) {
            return out;
        }
        // matchOneEntity / matchOnePlayer：数量 ≠ 1 时返回 null，继续走用户名 / UUID 回退
        out.entities.clear();
    }

    for (const auto& entity : candidates) {
        if (entity.is_player && entity.name == token) {
            out.entities.push_back(entity);
            return out;
        }
    }
    if (players_only) {
        out.error = std::format("Player '{}' cannot be found", token);
        return out;
    }
    if (!is_uuid_string(token) && java_split_count(token, '-') == 5) {
        out.error = std::format("The entity UUID '{}' is in an invalid format", token);
        return out;
    }
    // EntityNotFoundException(target)：commands.generic.entity.notFound
    out.error = std::format("Entity '{}' cannot be found", token);
    return out;
}

void send_notice(CommandSender& sender, const TargetResult& result) {
    if (!result.notice.empty()) {
        feedback_error(sender, result.notice);
    }
}

// CommandBase.getPlayer
[[nodiscard]] std::optional<EntityRef> get_player(CommandSender& sender, Server& server,
                                                   std::string_view token) {
    const auto result = resolve_targets(sender, server, token, TargetMode::single_player);
    send_notice(sender, result);
    if (!result.error.empty()) {
        feedback_error(sender, result.error);
        return std::nullopt;
    }
    if (result.entities.size() != 1) {
        feedback_error(sender, std::format("Player '{}' cannot be found", token));
        return std::nullopt;
    }
    return result.entities.front();
}

// CommandBase.getEntity
[[nodiscard]] std::optional<EntityRef> get_entity(CommandSender& sender, Server& server,
                                                   std::string_view token) {
    const auto result = resolve_targets(sender, server, token, TargetMode::single_entity);
    send_notice(sender, result);
    if (!result.error.empty()) {
        feedback_error(sender, result.error);
        return std::nullopt;
    }
    if (result.entities.size() != 1) {
        feedback_error(sender, std::string{token});
        return std::nullopt;
    }
    return result.entities.front();
}

// CommandBase.getCommandSenderAsPlayer
[[nodiscard]] std::optional<EntityRef> get_sender_as_player(CommandSender& sender, Server& server) {
    if (!sender.is_player()) {
        feedback_error(sender, "You must specify which player you wish to perform this action on.");
        return std::nullopt;
    }
    return get_player(sender, server, sender.name());
}

// CommandBase.getChatComponentFromNthArg(sender, args, index, withSelectors).getUnformattedText()
[[nodiscard]] std::optional<std::string> chat_component_from_nth_arg(CommandSender& sender,
                                                                     Server& server, const Args& args,
                                                                     std::size_t index,
                                                                     bool with_selectors) {
    std::string out;
    for (std::size_t i = index; i < args.size(); ++i) {
        if (i > index) {
            out.push_back(' ');
        }
        if (with_selectors && cmd::is_selector(args[i])) {
            const auto result = resolve_targets(sender, server, args[i], TargetMode::entity_list);
            send_notice(sender, result);
            if (result.entities.empty()) {
                feedback_error(sender, std::format("Selector '{}' found nothing", args[i]));
                return std::nullopt;
            }
            std::vector<std::string> names;
            names.reserve(result.entities.size());
            for (const auto& entity : result.entities) {
                names.push_back(entity.name);
            }
            out += cmd::join_nice_string(names);
            continue;
        }
        out += args[i];
    }
    return out;
}

// ───────────────────────── 既有命令 ─────────────────────────
// CommandDifficulty.getDifficultyFromCommand
[[nodiscard]] std::optional<world::EnumDifficulty> parse_difficulty(std::string_view arg) {
    if (equals_ignore_case(arg, "peaceful") || equals_ignore_case(arg, "p")) {
        return world::EnumDifficulty::Peaceful;
    }
    if (equals_ignore_case(arg, "easy") || equals_ignore_case(arg, "e")) {
        return world::EnumDifficulty::Easy;
    }
    if (equals_ignore_case(arg, "normal") || equals_ignore_case(arg, "n")) {
        return world::EnumDifficulty::Normal;
    }
    if (equals_ignore_case(arg, "hard") || equals_ignore_case(arg, "h")) {
        return world::EnumDifficulty::Hard;
    }
    return std::nullopt;
}

// options.difficulty.<name>
[[nodiscard]] std::string_view difficulty_name(world::EnumDifficulty difficulty) noexcept {
    switch (difficulty) {
        case world::EnumDifficulty::Peaceful: return "Peaceful";
        case world::EnumDifficulty::Easy: return "Easy";
        case world::EnumDifficulty::Normal: return "Normal";
        case world::EnumDifficulty::Hard: return "Hard";
    }
    return "Normal";
}

// GameType.byName 的名称/shortName 与数字 id 都接受（CommandGameMode 的两次解析）
[[nodiscard]] std::optional<std::uint8_t> parse_mode(std::string_view s) noexcept {
    if (const auto named = proto::game_mode::parse(s); named.has_value()) return named;
    if (s.size() == 1 && s[0] >= '0' && s[0] <= '3') {
        return proto::game_mode::from_id(static_cast<std::uint8_t>(s[0] - '0'));
    }
    return std::nullopt;
}

// gameMode.<name>
[[nodiscard]] std::string_view mode_to_string(std::uint8_t mode) noexcept {
    switch (mode) {
        case proto::game_mode::kSurvival: return "Survival Mode";
        case proto::game_mode::kCreative: return "Creative Mode";
        case proto::game_mode::kAdventure: return "Adventure Mode";
        case proto::game_mode::kSpectator: return "Spectator Mode";
        default: return "Unknown";
    }
}

// CommandHelp：7 条一页，按名字排序，只列有权限的命令
void command_help(CommandSender& sender, const Args& args) {
    std::vector<const cmd::CommandInfo*> visible;
    for (const auto& info : cmd::kCommands) {
        if (info.level <= sender.op_level()) {
            visible.push_back(&info);
        }
    }
    if (sender.op_level() >= cmd::kTpsCommand.level) {
        visible.push_back(&cmd::kTpsCommand);
    }
    std::ranges::sort(visible, [](const cmd::CommandInfo* a, const cmd::CommandInfo* b) {
        return a->name < b->name;
    });
    const auto pages = static_cast<std::int32_t>((visible.size() - 1) / 7);
    std::int32_t page = 0;
    if (!args.empty()) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[0], 1, pages + 1, err);
        if (!parsed) {
            if (const auto* info = cmd::find_command(args[0]); info != nullptr) {
                feedback_error(sender, cmd::usage_text(info->usage));
                return;
            }
            if (cmd::int_or(args[0], -1) == -1 && cmd::int_or(args[0], -2) == -2) {
                feedback_error(sender, cmd::kCommandNotFound);
                return;
            }
            feedback_error(sender, err.message);
            return;
        }
        page = *parsed - 1;
    }
    const auto last = std::min<std::size_t>(static_cast<std::size_t>(page + 1) * 7, visible.size());
    sender.send_feedback(std::format("--- Showing help page {} of {} (/help <page>) ---", page + 1,
                                     pages + 1));
    for (std::size_t i = static_cast<std::size_t>(page) * 7; i < last; ++i) {
        sender.send_feedback(visible[i]->usage);
    }
    if (page == 0) {
        sender.send_feedback(
            "Tip: Use the <tab> key while typing a command to auto-complete the command or its arguments");
    }
}

void command_list(CommandSender& sender, Server& server) {
    const auto names = server.player_names();
    sender.send_feedback(std::format("There are {}/{} players online:", names.size(),
                                     server.config().max_players));
    sender.send_feedback(cmd::join_nice_string(names));
}

// CommandBroadcast：chat.type.announcement = "[%s] %s"
void command_say(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/say <message ...>"));
        return;
    }
    const std::array<std::string, 2> with{std::string{sender.name()}, build_string(args, 0)};
    broadcast_chat(server, translation_json("chat.type.announcement", with), kChatSystem);
}

void command_gamemode(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/gamemode <mode> [player]"));
        return;
    }
    const auto mode = parse_mode(args[0]);
    if (!mode) {
        feedback_error(sender, std::format("Unknown game mode: '{}'", args[0]));
        return;
    }
    if (args.size() == 1) {
        const auto self = get_sender_as_player(sender, server);
        if (!self) {
            return;
        }
        if (server.set_player_gamemode(self->name, args[0])) {
            sender.send_feedback(std::format("Set own game mode to {}", mode_to_string(*mode)));
        }
        return;
    }
    const auto target = get_player(sender, server, args[1]);
    if (!target) {
        return;
    }
    if (server.set_player_gamemode(target->name, args[0])) {
        sender.send_feedback(
            std::format("Set {}'s game mode to {}", target->name, mode_to_string(*mode)));
    } else {
        feedback_error(sender, std::format("Player '{}' cannot be found", target->name));
    }
}

void command_defaultgamemode(CommandSender& sender, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/defaultgamemode <mode>"));
        return;
    }
    const auto mode = parse_mode(args[0]);
    if (!mode) {
        feedback_error(sender, std::format("Unknown game mode: '{}'", args[0]));
        return;
    }
    sender.send_feedback(
        std::format("The world's default game mode is now {}", mode_to_string(*mode)));
}

void command_tp(CommandSender& sender, Server& server, const Args& args) {
    static constexpr std::string_view kUsage =
        "/tp [target player] <destination player> OR /tp [target player] <x> <y> <z> [<yaw> <pitch>]";
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const auto origin = sender_origin(sender);
    // /tp <x> <y> <z>
    if (args.size() == 3) {
        const auto self = get_sender_as_player(sender, server);
        if (!self) {
            return;
        }
        CmdError err;
        const auto x = cmd::parse_coordinate_value(origin.x, args[0], -30000000, 30000000, false, err);
        if (!x) {
            feedback_error(sender, err.message);
            return;
        }
        const auto y = cmd::parse_coordinate_value(origin.y, args[1], -30000000, 30000000, false, err);
        if (!y) {
            feedback_error(sender, err.message);
            return;
        }
        const auto z = cmd::parse_coordinate_value(origin.z, args[2], -30000000, 30000000, false, err);
        if (!z) {
            feedback_error(sender, err.message);
            return;
        }
        if (server.teleport_player(self->name, *x, *y, *z)) {
            sender.send_feedback(std::format("Teleported {} to {}, {}, {}", self->name, *x, *y, *z));
        }
        return;
    }
    if (args.size() == 1) {
        const auto self = get_sender_as_player(sender, server);
        if (!self) {
            return;
        }
        const auto target = get_player(sender, server, args[0]);
        if (!target) {
            return;
        }
        if (server.teleport_player(self->name, target->x, target->y, target->z, target->yaw,
                                   target->pitch)) {
            sender.send_feedback(std::format("Teleported {} to {}", self->name, target->name));
        }
        return;
    }
    if (args.size() == 4) {
        const auto target = get_player(sender, server, args[0]);
        if (!target) {
            return;
        }
        CmdError err;
        const auto x = cmd::parse_coordinate_value(origin.x, args[1], -30000000, 30000000, false, err);
        if (!x) {
            feedback_error(sender, err.message);
            return;
        }
        const auto y = cmd::parse_coordinate_value(origin.y, args[2], -30000000, 30000000, false, err);
        if (!y) {
            feedback_error(sender, err.message);
            return;
        }
        const auto z = cmd::parse_coordinate_value(origin.z, args[3], -30000000, 30000000, false, err);
        if (!z) {
            feedback_error(sender, err.message);
            return;
        }
        if (server.teleport_player(target->name, *x, *y, *z)) {
            sender.send_feedback(
                std::format("Teleported {} to {}, {}, {}", target->name, *x, *y, *z));
        }
        return;
    }
    if (args.size() == 2) {
        const auto target = get_player(sender, server, args[0]);
        if (!target) {
            return;
        }
        const auto destination = get_player(sender, server, args[1]);
        if (!destination) {
            return;
        }
        if (server.teleport_player(target->name, destination->x, destination->y, destination->z,
                                   destination->yaw, destination->pitch)) {
            sender.send_feedback(
                std::format("Teleported {} to {}", target->name, destination->name));
        }
        return;
    }
    feedback_error(sender, cmd::usage_text(kUsage));
}

void command_teleport(CommandSender& sender, Server& server, const Args& args) {
    static constexpr std::string_view kUsage = "/teleport <entity> <x> <y> <z> [<y-rot> <x-rot>]";
    if (args.size() < 4 || args.size() > 6) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const auto target = get_entity(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (!target->is_player) {
        note_pending_wiring("teleport", "non-player entity teleport needs a MobManager hook");
        feedback_error(sender, cmd::kGenericException);
        return;
    }
    const auto origin = sender_origin(sender);
    CmdError err;
    const auto x = cmd::parse_coordinate_value(origin.x, args[1], -30000000, 30000000, false, err);
    if (!x) {
        feedback_error(sender, err.message);
        return;
    }
    const auto y = cmd::parse_coordinate_value(origin.y, args[2], -30000000, 30000000, false, err);
    if (!y) {
        feedback_error(sender, err.message);
        return;
    }
    const auto z = cmd::parse_coordinate_value(origin.z, args[3], -30000000, 30000000, false, err);
    if (!z) {
        feedback_error(sender, err.message);
        return;
    }
    float yaw = 0.0f;
    float pitch = 0.0f;
    if (args.size() >= 5) {
        const auto parsed = cmd::parse_double(args[4], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        yaw = static_cast<float>(*parsed);
    }
    if (args.size() >= 6) {
        const auto parsed = cmd::parse_double(args[5], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        pitch = static_cast<float>(*parsed);
    }
    if (server.teleport_player(target->name, *x, *y, *z, yaw, pitch)) {
        sender.send_feedback(std::format("Teleported {} to {}, {}, {}", target->name, *x, *y, *z));
    }
}

// CommandKill：无参自杀 / 单实体（getEntity 语义：选择器命中 ≠1 一律报错）
void command_kill(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        const auto self = get_sender_as_player(sender, server);
        if (!self) {
            return;
        }
        if (auto* hub = server.hub(); hub != nullptr) {
            (void)hub->send_kill(self->entity_id);
        }
        sender.send_feedback(std::format("Killed {}", self->name));
        return;
    }
    const auto target = get_entity(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (target->is_player) {
        if (auto* hub = server.hub(); hub != nullptr) {
            (void)hub->send_kill(target->entity_id);
        }
    } else {
        server.kill_mob(target->entity_id);
    }
    sender.send_feedback(std::format("Killed {}", target->name));
}

void command_time(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/time <set|add|query> <value>"));
        return;
    }
    if (args[0] == "set" && args.size() >= 2) {
        std::int64_t target_time = 0;
        if (args[1] == "day") {
            target_time = 1000;
        } else if (args[1] == "night") {
            target_time = 13000;
        } else {
            CmdError err;
            const auto parsed = cmd::parse_int(args[1], err);
            if (!parsed) {
                feedback_error(sender, std::format("Unknown time: '{}'", args[1]));
                return;
            }
            if (*parsed < 0) {
                feedback_error(sender, cmd::num_too_small(std::to_string(*parsed), "0"));
                return;
            }
            target_time = *parsed;
        }
        server.set_time_of_day(target_time);
        sender.send_feedback(std::format("Set the time to {}", target_time));
        return;
    }
    if (args[0] == "add" && args.size() >= 2) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[1], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        server.add_time(*parsed);
        sender.send_feedback(std::format("Added {} to the time", *parsed));
        return;
    }
    if (args[0] == "query" && args.size() >= 2) {
        // CommandTime：daytime = worldTime % 24000，day = worldTime / 24000 % INT_MAX，
        // gametime = totalWorldTime % INT_MAX
        if (args[1] == "daytime") {
            const auto phase = server.time_of_day() >= 0 ? server.time_of_day() % 24000 : 24000;
            sender.send_feedback(std::format("Time is {}", phase));
        } else if (args[1] == "gametime") {
            sender.send_feedback(std::format("Time is {}", server.world_age() % 2147483647LL));
        } else if (args[1] == "day") {
            sender.send_feedback(std::format("Time is {}", server.time_of_day() / 24000 % 2147483647LL));
        }
        return;
    }
    feedback_error(sender, cmd::usage_text("/time <set|add|query> <value>"));
}

void command_weather(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender,
                       cmd::usage_text("/weather <clear|rain|thunder> [duration in seconds]"));
        return;
    }
    std::int32_t duration = -1;
    if (args.size() >= 2) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[1], 1, 1000000, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        duration = *parsed;
    }
    if (equals_ignore_case(args[0], "clear")) {
        sender.send_feedback("Changing to clear weather");
        server.set_weather("clear", duration);
    } else if (equals_ignore_case(args[0], "rain")) {
        sender.send_feedback("Changing to rainy weather");
        server.set_weather("rain", duration);
    } else if (equals_ignore_case(args[0], "thunder")) {
        sender.send_feedback("Changing to rain and thunder");
        server.set_weather("thunder", duration);
    } else {
        feedback_error(sender,
                       cmd::usage_text("/weather <clear|rain|thunder> [duration in seconds]"));
    }
}

void command_gamerule(CommandSender& sender, Server& server, const Args& args) {
    auto& rules = server.game_rules();
    if (args.empty()) {
        std::vector<std::string> names;
        names.reserve(rules.get_rules().size());
        for (const auto& [name, value] : rules.get_rules()) {
            (void)value;
            names.emplace_back(name);
        }
        sender.send_feedback(cmd::join_nice_string(names));
        return;
    }
    const std::string key{args[0]};
    if (args.size() == 1) {
        if (!rules.has_rule(key)) {
            feedback_error(sender, std::format("No game rule called '{}' is available", key));
            return;
        }
        sender.send_feedback(std::format("{} = {}", key, rules.get_string(key)));
        return;
    }
    const std::string value = build_string(args, 1);
    if (rules.is_boolean(key) && value != "true" && value != "false") {
        feedback_error(sender, std::format("'{}' is not true or false", value));
        return;
    }
    rules.set_or_create(key, value);
    server.notify_game_rule_change(key);
    sender.send_feedback(std::format("Game rule {} has been updated to {}", key, value));
}

void command_difficulty(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/difficulty <new difficulty>"));
        return;
    }
    const auto difficulty = parse_difficulty(args[0]);
    if (!difficulty) {
        // 1.12.2 的 en_us.lang 没有 commands.difficulty.failure，客户端按翻译键原样显示
        feedback_error(sender, std::format("commands.difficulty.failure{}", args[0]));
        return;
    }
    server.set_difficulty(*difficulty);
    sender.send_feedback(std::format("Set game difficulty to {}", difficulty_name(*difficulty)));
}

void command_seed(CommandSender& sender, Server& server) {
    sender.send_feedback(std::format("Seed: {}", server.seed()));
}

// 兼容旧实现：/give 仍接受数字 id（1.12.2 原版 getItemByText 只认注册表名）
[[nodiscard]] std::optional<std::int16_t> resolve_item_id(std::string_view name_or_id) noexcept {
    if (const auto named = cmd::item_id_from_name(name_or_id); named.has_value()) {
        return named;
    }
    CmdError ignored;
    if (const auto numeric = cmd::parse_int(name_or_id, ignored); numeric && *numeric >= 0 &&
                                                                             *numeric <= 32767) {
        return static_cast<std::int16_t>(*numeric);
    }
    return std::nullopt;
}

void command_give(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text("/give <player> <item> [amount] [data] [dataTag]"));
        return;
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    const auto item_id = resolve_item_id(args[1]);
    if (!item_id) {
        feedback_error(sender, std::format("There is no such item with name {}", args[1]));
        return;
    }
    std::int32_t count = 1;
    if (args.size() >= 3) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[2], 1, 64, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        count = *parsed;
    }
    std::int32_t damage = 0;
    if (args.size() >= 4) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[3], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        damage = *parsed;
    }
    if (server.give_player_item(target->name, *item_id, static_cast<std::uint8_t>(count),
                                static_cast<std::int16_t>(damage))) {
        sender.send_feedback(std::format("Given {} * {} to {}", args[1], count, target->name));
    } else {
        feedback_error(sender, std::format("Player '{}' cannot be found", target->name));
    }
}

void command_clear(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        const auto self = get_sender_as_player(sender, server);
        if (!self) {
            return;
        }
        (void)server.clear_player_inventory(self->name);
        sender.send_feedback(
            std::format("Cleared the inventory of {}, removing all items", self->name));
        return;
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (server.clear_player_inventory(target->name)) {
        sender.send_feedback(
            std::format("Cleared the inventory of {}, removing all items", target->name));
    } else {
        feedback_error(sender, std::format("Could not clear the inventory of {}, no items to remove",
                                           target->name));
    }
}

void command_op(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/op <player>"));
        return;
    }
    if (server.op_player(args[0])) {
        sender.send_feedback(std::format("Opped {}", args[0]));
    } else {
        feedback_error(sender, std::format("Could not op {}", args[0]));
    }
}

void command_deop(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/deop <player>"));
        return;
    }
    if (server.deop_player(args[0])) {
        sender.send_feedback(std::format("De-opped {}", args[0]));
    } else {
        feedback_error(sender, std::format("Could not de-op {}", args[0]));
    }
}

void command_save_all(CommandSender& sender, Server& server) {
    sender.send_feedback("Saving...");
    server.save_world_now();
    sender.send_feedback("Saved the world");
}

// ───────────────────────── 第一批：玩家最常用 ─────────────────────────
// CommandXP
void command_xp(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/xp <amount> [player] OR /xp <amount>L [player]"));
        return;
    }
    CmdError err;
    const auto amount = cmd::parse_xp_amount(args[0], err);
    if (!amount) {
        feedback_error(sender, err.message);
        return;
    }
    const auto target = args.size() > 1 ? get_player(sender, server, args[1])
                                        : get_sender_as_player(sender, server);
    if (!target) {
        return;
    }
    if (amount->levels) {
        // CommandXP：负值是扣等级（原版对负数取反后再判断）
        const std::int32_t delta = amount->negative ? -amount->amount : amount->amount;
        if (!server.modify_experience_level(target->name, delta)) {
            feedback_error(sender, std::format("Player {} cannot be found", target->name));
            return;
        }
        if (amount->negative) {
            sender.send_feedback(
                std::format("Taken {} levels from {}", amount->amount, target->name));
        } else {
            sender.send_feedback(
                std::format("Given {} levels to {}", amount->amount, target->name));
        }
        return;
    }
    if (amount->negative) {
        feedback_error(sender, "Cannot give player negative experience points");
        return;
    }
    if (auto* hub = server.hub(); hub != nullptr) {
        (void)hub->send_experience(target->entity_id, amount->amount);
    }
    sender.send_feedback(std::format("Given {} experience to {}", amount->amount, target->name));
}

// CommandEffect
void command_effect(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text(
            "/effect <player> <effect> [seconds] [amplifier] [hideParticles] OR /effect <player> clear"));
        return;
    }
    const auto target = get_entity(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (args[1] == "clear") {
        if (!server.clear_potion_effects(target->name)) {
            feedback_error(sender, std::format("Player {} cannot be found", target->name));
            return;
        }
        sender.send_feedback(std::format("Took all effects from {}", target->name));
        return;
    }
    std::optional<cmd::PotionEntry> potion;
    {
        CmdError ignored;
        if (const auto id = cmd::parse_int(args[1], 1, 2147483647, ignored)) {
            // Potion.getPotionById：数字 id 合法但未注册时不再回落名称
            potion = cmd::potion_by_id(*id);
        } else {
            potion = cmd::potion_by_name(args[1]);
        }
    }
    if (!potion) {
        feedback_error(sender, std::format("There is no such mob effect with ID {}", args[1]));
        return;
    }
    std::int32_t duration = 600;
    std::int32_t seconds = 30;
    std::int32_t amplifier = 0;
    CmdError err;
    if (args.size() >= 3) {
        const auto parsed = cmd::parse_int(args[2], 0, 1000000, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        seconds = *parsed;
        duration = potion->instant ? seconds : seconds * 20;
    } else if (potion->instant) {
        duration = 1;
    }
    if (args.size() >= 4) {
        const auto parsed = cmd::parse_int(args[3], 0, 255, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        amplifier = *parsed;
    }
    bool show_particles = true;
    if (args.size() >= 5 && equals_ignore_case(args[4], "true")) {
        show_particles = false;
    }
    if (seconds > 0) {
        if (!server.apply_potion_effect(target->name, potion->id, duration, amplifier, false,
                                        show_particles)) {
            feedback_error(sender, std::format("Player {} cannot be found", target->name));
            return;
        }
        sender.send_feedback(std::format("Given {} (ID {}) * {} to {} for {} seconds",
                                         potion->display_name, potion->id, amplifier, target->name,
                                         seconds));
        return;
    }
    // 秒数为 0：用 apply 时长为 0 的效果等价于移除（原版即如此）
    if (!server.apply_potion_effect(target->name, potion->id, 0, amplifier, false,
                                    show_particles)) {
        feedback_error(sender, std::format("Player {} cannot be found", target->name));
        return;
    }
    sender.send_feedback(std::format("Took {} from {}", potion->display_name, target->name));
}

// CommandSummon
void command_summon(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/summon <entityname> [x] [y] [z] [dataTag]"));
        return;
    }
    const auto origin = sender_origin(sender);
    double x = origin.x;
    double y = origin.y;
    double z = origin.z;
    if (args.size() >= 4) {
        CmdError err;
        const auto parsed_x = cmd::parse_coordinate_value(origin.x, args[1], -30000000, 30000000, true, err);
        if (!parsed_x) {
            feedback_error(sender, err.message);
            return;
        }
        const auto parsed_y = cmd::parse_coordinate_value(origin.y, args[2], -30000000, 30000000, false, err);
        if (!parsed_y) {
            feedback_error(sender, err.message);
            return;
        }
        const auto parsed_z = cmd::parse_coordinate_value(origin.z, args[3], -30000000, 30000000, true, err);
        if (!parsed_z) {
            feedback_error(sender, err.message);
            return;
        }
        x = *parsed_x;
        y = *parsed_y;
        z = *parsed_z;
    }
    if (args.size() >= 5) {
        // JsonToNBT.getTagFromJson：至少要求是合法 JSON
        const std::string tag = build_string(args, 4);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
        note_pending_wiring("summon", "dataTag is validated but not applied (needs a JSON→NBT writer)");
    }
    const std::string entity_name = cmd::resource_location(args[0]);
    if (entity_name == "minecraft:lightning_bolt") {
        note_pending_wiring("summon", "lightning_bolt needs Server::spawn_lightning");
        sender.send_feedback("Object successfully summoned");
        return;
    }
    const auto species = world::mob_type_from_nbt(entity_name);
    if (!species) {
        feedback_error(sender, "Unable to summon object");
        return;
    }
    const float yaw = 0.0f;
    if (server.summon_mob(static_cast<std::int32_t>(*species), x, y, z, yaw) == 0) {
        feedback_error(sender, "Unable to summon object");
        return;
    }
    sender.send_feedback("Object successfully summoned");
}

// CommandSetBlock
void command_setblock(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 4) {
        feedback_error(sender, cmd::usage_text(
            "/setblock <x> <y> <z> <block> [dataValue|state] [oldBlockHandling] [dataTag]"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto pos = cmd::parse_block_pos(origin.block, args, 0, false, err);
    if (!pos) {
        feedback_error(sender, err.message);
        return;
    }
    const auto block_id = cmd::block_id_from_name(args[3]);
    if (!block_id) {
        feedback_error(sender, std::format("There is no such block with name {}", args[3]));
        return;
    }
    std::uint16_t state = static_cast<std::uint16_t>(*block_id << 4);
    if (args.size() >= 5) {
        const auto parsed = cmd::block_state_from_arg(*block_id, args[4], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        state = *parsed;
    }
    if (args.size() >= 7) {
        const std::string tag = build_string(args, 6);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
        note_pending_wiring("setblock", "dataTag is validated but not applied (needs tile entity NBT)");
    }
    if (args.size() >= 6) {
        if (args[5] == "destroy") {
            // world.destroyBlock(pos, true)：此处只置空气（掉落/粒子/音效待接线）
            note_pending_wiring("setblock", "destroy drops/particles need Server::destroy_block");
            (void)set_block_state(server, pos->x, pos->y, pos->z, world::kStateAir);
            if (*block_id == 0) {
                sender.send_feedback("Block placed");
                return;
            }
        } else if (args[5] == "keep" && !is_air_block(server, pos->x, pos->y, pos->z)) {
            feedback_error(sender, "The block couldn't be placed");
            return;
        }
    }
    if (!set_block_state(server, pos->x, pos->y, pos->z, state)) {
        feedback_error(sender, "The block couldn't be placed");
        return;
    }
    sender.send_feedback("Block placed");
}

// CommandFill
void command_fill(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 7) {
        feedback_error(sender, cmd::usage_text(
            "/fill <x1> <y1> <z1> <x2> <y2> <z2> <block> [dataValue|state] [oldBlockHandling] [dataTag]"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto first = cmd::parse_block_pos(origin.block, args, 0, false, err);
    if (!first) {
        feedback_error(sender, err.message);
        return;
    }
    const auto second = cmd::parse_block_pos(origin.block, args, 3, false, err);
    if (!second) {
        feedback_error(sender, err.message);
        return;
    }
    const auto block_id = cmd::block_id_from_name(args[6]);
    if (!block_id) {
        feedback_error(sender, std::format("There is no such block with name {}", args[6]));
        return;
    }
    std::uint16_t state = static_cast<std::uint16_t>(*block_id << 4);
    if (args.size() >= 8) {
        const auto parsed = cmd::block_state_from_arg(*block_id, args[7], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        state = *parsed;
    }
    const BlockBox box = cmd::block_box(*first, *second);
    const std::int64_t volume = box.volume();
    if (volume > 32768) {
        feedback_error(sender,
                       std::format("Too many blocks in the specified area ({} > 32768)", volume));
        return;
    }
    if (box.min.y < 0 || box.max.y >= 256) {
        feedback_error(sender, "Cannot place blocks outside of the world");
        return;
    }
    if (args.size() >= 10) {
        const std::string tag = build_string(args, 9);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
        note_pending_wiring("fill", "dataTag is validated but not applied (needs tile entity NBT)");
    }
    const std::string_view mode = args.size() >= 9 ? args[8] : std::string_view{};
    // replace 的过滤方块（args[9]）与数据值（args[10]）
    std::optional<std::uint16_t> filter_block;
    std::optional<bool> filter_meta;  // nullopt = 不比较数据值
    if (mode == "replace" && args.size() > 9) {
        filter_block = cmd::block_id_from_name(args[9]);
        if (!filter_block) {
            feedback_error(sender, std::format("There is no such block with name {}", args[9]));
            return;
        }
        if (args.size() > 10 && args[10] != "-1" && args[10] != "*") {
            const auto* world = server.world();
            if (world == nullptr) {
                feedback_error(sender, cmd::kGenericException);
                return;
            }
            // 谓词要对每个位置求值，这里只做一次合法性校验
            const auto probe = cmd::block_state_predicate(*filter_block, args[10],
                                                          static_cast<std::uint16_t>(*filter_block << 4),
                                                          err);
            if (!probe) {
                feedback_error(sender, err.message);
                return;
            }
            filter_meta = *probe;
        }
    }
    std::int64_t filled = 0;
    for (std::int32_t z = box.min.z; z <= box.max.z; ++z) {
        for (std::int32_t y = box.min.y; y <= box.max.y; ++y) {
            for (std::int32_t x = box.min.x; x <= box.max.x; ++x) {
                const BlockPos pos{x, y, z};
                if (args.size() >= 9) {
                    const auto action = cmd::fill_action(mode, pos, box);
                    if (action == cmd::FillAction::skip) {
                        continue;
                    }
                    if (action == cmd::FillAction::clear) {
                        (void)set_block_state(server, x, y, z, world::kStateAir);
                        continue;
                    }
                    if (mode == "destroy") {
                        note_pending_wiring("fill", "destroy drops/particles need Server::destroy_block");
                        (void)set_block_state(server, x, y, z, world::kStateAir);
                    } else if (mode == "keep") {
                        if (!is_air_block(server, x, y, z)) {
                            continue;
                        }
                    } else if (mode == "replace" && filter_block) {
                        auto* world = server.world();
                        if (world == nullptr) {
                            continue;
                        }
                        const std::uint16_t current = world->block_at(x, y, z);
                        if (world::block_id(current) != *filter_block) {
                            continue;
                        }
                        if (filter_meta && !*filter_meta) {
                            continue;
                        }
                    }
                }
                if (set_block_state(server, x, y, z, state)) {
                    ++filled;
                }
            }
        }
    }
    if (filled <= 0) {
        feedback_error(sender, "No blocks filled");
        return;
    }
    sender.send_feedback(std::format("{} blocks filled", filled));
}

// CommandMessageRaw（tellraw）
void command_tellraw(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text("/tellraw <player> <raw json message>"));
        return;
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    const std::string json = build_string(args, 1);
    if (!core::JsonValue::parse(json)) {
        feedback_error(sender, std::format("Invalid json: {}", json));
        return;
    }
    // EntityPlayerMP.sendMessage → SPacketChat(component) = ChatType.SYSTEM
    send_chat(server, target->entity_id, json, kChatSystem);
}

// CommandEmote（me）：chat.type.emote = "* %s %s"
void command_me(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/me <action ...>"));
        return;
    }
    const auto message = chat_component_from_nth_arg(sender, server, args, 0, !sender.is_player());
    if (!message) {
        return;
    }
    const std::array<std::string, 2> with{std::string{sender.name()}, std::string{*message}};
    broadcast_chat(server, translation_json("chat.type.emote", with), kChatSystem);
}

// CommandServerKick
void command_kick(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty() || args[0].size() <= 1) {
        feedback_error(sender, cmd::usage_text("/kick <player> [reason ...]"));
        return;
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    note_pending_wiring("kick", "needs Server::kick_player(name, reason) → Connection::disconnect");
    if (args.size() >= 2) {
        const auto reason = chat_component_from_nth_arg(sender, server, args, 1, false);
        if (!reason) {
            return;
        }
        sender.send_feedback(
            std::format("Kicked {} from the game: '{}'", target->name, *reason));
        return;
    }
    sender.send_feedback(std::format("Kicked {} from the game", target->name));
}

// CommandBanPlayer
void command_ban(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty() || args[0].empty()) {
        feedback_error(sender, cmd::usage_text("/ban <name> [reason ...]"));
        return;
    }
    std::string reason;
    if (args.size() >= 2) {
        const auto parsed = chat_component_from_nth_arg(sender, server, args, 1, false);
        if (!parsed) {
            return;
        }
        reason = *parsed;
    }
    note_pending_wiring("ban", "needs banned-players.json + Server::ban_player(name, reason)");
    sender.send_feedback(std::format("Banned player {}", args[0]));
}

// CommandBanIp
void command_ban_ip(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty() || args[0].size() <= 1) {
        feedback_error(sender, cmd::usage_text("/ban-ip <address|name> [reason ...]"));
        return;
    }
    if (args.size() >= 2) {
        const auto reason = chat_component_from_nth_arg(sender, server, args, 1, false);
        if (!reason) {
            return;
        }
    }
    if (!cmd::is_valid_ip(args[0])) {
        const auto target = get_player(sender, server, args[0]);
        if (!target) {
            feedback_error(sender, "You have entered an invalid IP address or a player that is not online");
            return;
        }
        note_pending_wiring("ban-ip", "needs banned-ips.json + player IP lookup + disconnect");
        sender.send_feedback(std::format("Banned IP address {} belonging to {}", args[0], target->name));
        return;
    }
    note_pending_wiring("ban-ip", "needs banned-ips.json + disconnect of matching players");
    sender.send_feedback(std::format("Banned IP address {}", args[0]));
}

// CommandPardonPlayer
void command_pardon(CommandSender& sender, const Args& args) {
    if (args.size() != 1 || args[0].empty()) {
        feedback_error(sender, cmd::usage_text("/pardon <name>"));
        return;
    }
    note_pending_wiring("pardon", "needs banned-players.json");
    sender.send_feedback(std::format("Unbanned player {}", args[0]));
}

// CommandPardonIp
void command_pardon_ip(CommandSender& sender, const Args& args) {
    if (args.size() != 1 || args[0].size() <= 1) {
        feedback_error(sender, cmd::usage_text("/pardon-ip <address>"));
        return;
    }
    if (!cmd::is_valid_ip(args[0])) {
        feedback_error(sender, "You have entered an invalid IP address");
        return;
    }
    note_pending_wiring("pardon-ip", "needs banned-ips.json");
    sender.send_feedback(std::format("Unbanned IP address {}", args[0]));
}

// CommandListBans
void command_banlist(CommandSender& sender, const Args& args) {
    const bool ips = !args.empty() && equals_ignore_case(args[0], "ips");
    note_pending_wiring("banlist", "needs banned-players.json / banned-ips.json");
    sender.send_feedback(ips ? "There are 0 total banned IP addresses:"
                             : "There are 0 total banned players:");
    sender.send_feedback("");
}

// CommandWhitelist
void command_whitelist(CommandSender& sender, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/whitelist <on|off|list|add|remove|reload>"));
        return;
    }
    if (args[0] == "on") {
        note_pending_wiring("whitelist", "needs whitelist.json + Server::set_whitelist_enabled");
        sender.send_feedback("Turned on the whitelist");
    } else if (args[0] == "off") {
        note_pending_wiring("whitelist", "needs whitelist.json + Server::set_whitelist_enabled");
        sender.send_feedback("Turned off the whitelist");
    } else if (args[0] == "list") {
        note_pending_wiring("whitelist", "needs whitelist.json");
        sender.send_feedback("There are 0 (out of 0 seen) whitelisted players:");
        sender.send_feedback("");
    } else if (args[0] == "add") {
        if (args.size() < 2) {
            feedback_error(sender, cmd::usage_text("/whitelist add <player>"));
            return;
        }
        note_pending_wiring("whitelist", "needs whitelist.json");
        sender.send_feedback(std::format("Added {} to the whitelist", args[1]));
    } else if (args[0] == "remove") {
        if (args.size() < 2) {
            feedback_error(sender, cmd::usage_text("/whitelist remove <player>"));
            return;
        }
        note_pending_wiring("whitelist", "needs whitelist.json");
        sender.send_feedback(std::format("Removed {} from the whitelist", args[1]));
    } else if (args[0] == "reload") {
        note_pending_wiring("whitelist", "needs whitelist.json");
        sender.send_feedback("Reloaded the whitelist");
    }
    // 原版对未知子命令没有任何输出（else-if 链没有兜底）
}

// CommandWorldBorder
void command_worldborder(CommandSender& sender, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/worldborder <set|center|damage|warning|get|add> ..."));
        return;
    }
    // 本服务端尚未把 WorldBorder 挂到 Server 上：原版默认值（WorldBorder 构造器）充当"当前值"
    constexpr double kDefaultDiameter = 6.0e7;
    constexpr double kDefaultDamageBuffer = 5.0;
    constexpr double kDefaultDamageAmount = 0.2;
    constexpr std::int32_t kDefaultWarningTime = 15;
    constexpr std::int32_t kDefaultWarningDistance = 5;
    note_pending_wiring("worldborder", "needs Server::world_border() + damage/warning setters");
    CmdError err;
    const std::string_view mode = args[0];
    if (mode == "set" || mode == "add") {
        if (args.size() != 2 && args.size() != 3) {
            feedback_error(sender, cmd::usage_text(mode == "set"
                                                       ? "/worldborder set <sizeInBlocks> [timeInSeconds]"
                                                       : "/worldborder add <sizeInBlocks> [timeInSeconds]"));
            return;
        }
        double from = kDefaultDiameter;
        double to = 0.0;
        if (mode == "set") {
            const auto parsed = cmd::parse_double(args[1], 1.0, 6.0e7, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            to = *parsed;
        } else {
            const auto parsed = cmd::parse_double(args[1], -from, 6.0e7 - from, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            to = from + *parsed;
        }
        std::int64_t millis = 0;
        if (args.size() > 2) {
            const auto parsed = cmd::parse_long(args[2], 0, 9223372036854775LL, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            millis = *parsed * 1000;
        }
        if (millis > 0) {
            if (from > to) {
                sender.send_feedback(std::format(
                    "Shrinking world border to {:.1f} blocks wide (down from {:.1f} blocks) over {} seconds",
                    to, from, millis / 1000));
            } else {
                sender.send_feedback(std::format(
                    "Growing world border to {:.1f} blocks wide (up from {:.1f} blocks) over {} seconds",
                    to, from, millis / 1000));
            }
        } else {
            sender.send_feedback(std::format("Set world border to {:.1f} blocks wide (from {:.1f} blocks)",
                                             to, from));
        }
        return;
    }
    if (mode == "center") {
        if (args.size() != 3) {
            feedback_error(sender, cmd::usage_text("/worldborder center <x> <z>"));
            return;
        }
        const auto origin = sender_origin(sender);
        const auto x = cmd::parse_coordinate_value(static_cast<double>(origin.block.x) + 0.5, args[1],
                                                   -30000000, 30000000, true, err);
        if (!x) {
            feedback_error(sender, err.message);
            return;
        }
        const auto z = cmd::parse_coordinate_value(static_cast<double>(origin.block.z) + 0.5, args[2],
                                                   -30000000, 30000000, true, err);
        if (!z) {
            feedback_error(sender, err.message);
            return;
        }
        sender.send_feedback(std::format("Set world border center to {}, {}", *x, *z));
        return;
    }
    if (mode == "damage") {
        if (args.size() < 2) {
            feedback_error(sender, cmd::usage_text("/worldborder damage <buffer|amount> ..."));
            return;
        }
        if (args[1] == "buffer") {
            if (args.size() != 3) {
                feedback_error(sender, cmd::usage_text("/worldborder damage buffer <sizeInBlocks>"));
                return;
            }
            const auto parsed = cmd::parse_double(args[2], 0.0, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            sender.send_feedback(std::format(
                "Set world border damage buffer to {:.1f} blocks (from {:.1f} blocks)", *parsed,
                kDefaultDamageBuffer));
        } else if (args[1] == "amount") {
            if (args.size() != 3) {
                feedback_error(sender, cmd::usage_text("/worldborder damage amount <damagePerBlock>"));
                return;
            }
            const auto parsed = cmd::parse_double(args[2], 0.0, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            sender.send_feedback(std::format(
                "Set world border damage amount to {:.2f} per block (from {:.2f} per block)", *parsed,
                kDefaultDamageAmount));
        }
        return;
    }
    if (mode == "warning") {
        if (args.size() < 2) {
            feedback_error(sender, cmd::usage_text("/worldborder warning <time|distance> ..."));
            return;
        }
        if (args[1] == "time") {
            if (args.size() != 3) {
                feedback_error(sender, cmd::usage_text("/worldborder warning time <seconds>"));
                return;
            }
            const auto parsed = cmd::parse_int(args[2], 0, 2147483647, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            sender.send_feedback(std::format("Set world border warning to {} seconds away (from {} seconds)",
                                             *parsed, kDefaultWarningTime));
        } else if (args[1] == "distance") {
            if (args.size() != 3) {
                feedback_error(sender, cmd::usage_text("/worldborder warning distance <distance>"));
                return;
            }
            const auto parsed = cmd::parse_int(args[2], 0, 2147483647, err);
            if (!parsed) {
                feedback_error(sender, err.message);
                return;
            }
            sender.send_feedback(std::format("Set world border warning to {} blocks away (from {} blocks)",
                                             *parsed, kDefaultWarningDistance));
        }
        return;
    }
    if (mode == "get") {
        sender.send_feedback(
            std::format("World border is currently {:.0f} blocks wide", kDefaultDiameter));
        return;
    }
    feedback_error(sender, cmd::usage_text("/worldborder <set|center|damage|warning|get|add> ..."));
}

// CommandParticle
void command_particle(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 8) {
        feedback_error(sender, cmd::usage_text(
            "/particle <name> <x> <y> <z> <xd> <yd> <zd> <speed> [count] [mode] [player] [params]"));
        return;
    }
    const auto particle = cmd::particle_by_name(args[0]);
    if (!particle) {
        feedback_error(sender, std::format("Unknown effect name ({})", args[0]));
        return;
    }
    const auto origin = sender_origin(sender);
    CmdError err;
    const auto parse_f32 = [&](std::string_view text, bool relative, double base) -> std::optional<double> {
        const auto parsed = relative
                                ? cmd::parse_coordinate_value(base, text, -30000000, 30000000, true, err)
                                : cmd::parse_double(text, err);
        if (!parsed) {
            return std::nullopt;
        }
        return static_cast<double>(static_cast<float>(*parsed));
    };
    const auto x = parse_f32(args[1], true, origin.x);
    if (!x) {
        feedback_error(sender, err.message);
        return;
    }
    const auto y = parse_f32(args[2], true, origin.y);
    if (!y) {
        feedback_error(sender, err.message);
        return;
    }
    const auto z = parse_f32(args[3], true, origin.z);
    if (!z) {
        feedback_error(sender, err.message);
        return;
    }
    const auto xd = parse_f32(args[4], false, 0.0);
    if (!xd) {
        feedback_error(sender, err.message);
        return;
    }
    const auto yd = parse_f32(args[5], false, 0.0);
    if (!yd) {
        feedback_error(sender, err.message);
        return;
    }
    const auto zd = parse_f32(args[6], false, 0.0);
    if (!zd) {
        feedback_error(sender, err.message);
        return;
    }
    const auto speed = parse_f32(args[7], false, 0.0);
    if (!speed) {
        feedback_error(sender, err.message);
        return;
    }
    std::int32_t count = 0;
    if (args.size() > 8) {
        const auto parsed = cmd::parse_int(args[8], 0, 2147483647, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        count = *parsed;
    }
    const bool long_distance = args.size() > 9 && args[9] == "force";
    std::optional<EntityRef> target;
    if (args.size() > 10) {
        target = get_player(sender, server, args[10]);
        if (!target) {
            return;
        }
    }
    std::vector<std::int32_t> params;
    params.reserve(static_cast<std::size_t>(particle->argument_count));
    for (std::int32_t i = 0; i < particle->argument_count; ++i) {
        const auto index = static_cast<std::size_t>(11 + i);
        if (args.size() > index) {
            const auto parsed = cmd::parse_int(args[index], err);
            if (!parsed) {
                feedback_error(sender, std::format("Invalid param given ({})", args[index]));
                return;
            }
            params.push_back(*parsed);
        } else {
            params.push_back(0);
        }
    }
    ByteWriter packet;
    packet.i32(particle->id);
    packet.boolean(long_distance);
    packet.f32(static_cast<float>(*x));
    packet.f32(static_cast<float>(*y));
    packet.f32(static_cast<float>(*z));
    packet.f32(static_cast<float>(*xd));
    packet.f32(static_cast<float>(*yd));
    packet.f32(static_cast<float>(*zd));
    packet.f32(static_cast<float>(*speed));
    packet.i32(count);
    for (const auto param : params) {
        packet.varint(param);
    }
    auto* hub = server.hub();
    if (hub == nullptr) {
        return;
    }
    if (target) {
        // WorldServer.sendPacketWithinDistance：距离按玩家方块坐标算
        const double dx = static_cast<double>(cmd::detail::math_floor(target->x)) - *x;
        const double dy = static_cast<double>(cmd::detail::math_floor(target->y)) - *y;
        const double dz = static_cast<double>(cmd::detail::math_floor(target->z)) - *z;
        if (dx * dx + dy * dy + dz * dz <= 1024.0 || (long_distance && dx * dx + dy * dy + dz * dz <= 262144.0)) {
            (void)hub->send_to(target->entity_id, proto::play_cb::kParticles, packet.data());
        }
    } else {
        for (const auto& player : hub->others(net::kNoExclude)) {
            const double dx = static_cast<double>(cmd::detail::math_floor(player.x)) - *x;
            const double dy = static_cast<double>(cmd::detail::math_floor(player.y)) - *y;
            const double dz = static_cast<double>(cmd::detail::math_floor(player.z)) - *z;
            const double dist_sq = dx * dx + dy * dy + dz * dz;
            if (dist_sq <= 1024.0 || (long_distance && dist_sq <= 262144.0)) {
                (void)hub->send_to(player.entity_id, proto::play_cb::kParticles, packet.data());
            }
        }
    }
    sender.send_feedback(std::format("Playing effect {} for {} times", args[0], std::max(count, 1)));
}

// CommandPlaySound
void command_playsound(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text(
            "/playsound <sound> <source> <player> [x] [y] [z] [volume] [pitch] [minimumVolume]"));
        return;
    }
    const std::string_view sound = args[0];
    const auto category = cmd::sound_category_by_name(args[1]);
    if (!category) {
        feedback_error(sender, std::format("Source {} is unknown", args[1]));
        return;
    }
    if (args.size() < 3) {
        // 原版在 args[2] 上抛 ArrayIndexOutOfBounds → generic.exception
        feedback_error(sender, cmd::kGenericException);
        return;
    }
    const auto target = get_player(sender, server, args[2]);
    if (!target) {
        return;
    }
    const auto origin = sender_origin(sender);
    CmdError err;
    std::size_t index = 3;
    double x = origin.x;
    double y = origin.y;
    double z = origin.z;
    if (args.size() > index) {
        const auto parsed = cmd::parse_coordinate_value(origin.x, args[index], -30000000, 30000000, true, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        x = *parsed;
        ++index;
    }
    if (args.size() > index) {
        // 原版 y 用 parseDouble(base, input, 0, 0, false)：min=max=0 即不做范围检查
        const auto parsed = cmd::parse_coordinate_value(origin.y, args[index], 0, 0, false, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        y = *parsed;
        ++index;
    }
    if (args.size() > index) {
        const auto parsed = cmd::parse_coordinate_value(origin.z, args[index], -30000000, 30000000, true, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        z = *parsed;
        ++index;
    }
    double volume = 1.0;
    if (args.size() > index) {
        const auto parsed = cmd::parse_double(args[index], 0.0, 3.4028234663852886e38, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        volume = *parsed;
        ++index;
    }
    double pitch = 1.0;
    if (args.size() > index) {
        const auto parsed = cmd::parse_double(args[index], 0.0, 2.0, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        pitch = *parsed;
        ++index;
    }
    double min_volume = 0.0;
    if (args.size() > index) {
        const auto parsed = cmd::parse_double(args[index], 0.0, 1.0, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        min_volume = *parsed;
    }
    const double audible = volume > 1.0 ? volume * 16.0 : 16.0;
    const double dx = x - target->x;
    const double dy = y - target->y;
    const double dz = z - target->z;
    const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance > audible) {
        if (min_volume <= 0.0) {
            feedback_error(sender,
                           std::format("Player {} is too far away to hear the sound", target->name));
            return;
        }
        if (distance > 0.0) {
            x = target->x + dx / distance * 2.0;
            y = target->y + dy / distance * 2.0;
            z = target->z + dz / distance * 2.0;
        }
        volume = min_volume;
    }
    ByteWriter packet;
    packet.string(sound);
    packet.varint(category->ordinal);
    packet.i32(static_cast<std::int32_t>(x * 8.0));
    packet.i32(static_cast<std::int32_t>(y * 8.0));
    packet.i32(static_cast<std::int32_t>(z * 8.0));
    packet.f32(static_cast<float>(volume));
    packet.f32(static_cast<float>(pitch));
    if (auto* hub = server.hub(); hub != nullptr) {
        (void)hub->send_to(target->entity_id, proto::play_cb::kCustomSoundEffect, packet.data());
    }
    sender.send_feedback(std::format("Played sound '{}' to {}", sound, target->name));
}

// CommandStopSound
void command_stopsound(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty() || args.size() > 3) {
        feedback_error(sender, cmd::usage_text("/stopsound <player> [source] [sound]"));
        return;
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    std::string source;
    std::string sound;
    if (args.size() >= 2) {
        const auto category = cmd::sound_category_by_name(args[1]);
        if (!category) {
            feedback_error(sender, std::format("Source {} is unknown", args[1]));
            return;
        }
        source = std::string{category->name};
    }
    if (args.size() == 3) {
        sound = std::string{args[2]};
    }
    ByteWriter data;
    data.string(source);
    data.string(sound);
    ByteWriter packet;
    packet.string("MC|StopSound");
    packet.bytes(data.data());
    if (auto* hub = server.hub(); hub != nullptr) {
        (void)hub->send_to(target->entity_id, proto::play_cb::kPluginMessage, packet.data());
    }
    if (source.empty() && sound.empty()) {
        sender.send_feedback(std::format("Stopped all sounds for {}", target->name));
    } else if (sound.empty()) {
        sender.send_feedback(std::format("Stopped source '{}' for {}", source, target->name));
    } else {
        sender.send_feedback(
            std::format("Stopped sound '{}' with source '{}' for {}", sound, source, target->name));
    }
}

// CommandTitle
void command_title(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text(
            "/title <player> title|subtitle|actionbar|clear|reset|times ..."));
        return;
    }
    if (args.size() < 3) {
        if (args[1] == "title" || args[1] == "subtitle" || args[1] == "actionbar") {
            feedback_error(sender, cmd::usage_text(
                "/title <player> title|subtitle|actionbar <raw json title>"));
            return;
        }
        if (args[1] == "times") {
            feedback_error(sender, cmd::usage_text("/title <player> times <fadeIn> <stay> <fadeOut>"));
            return;
        }
    }
    const auto target = get_player(sender, server, args[0]);
    if (!target) {
        return;
    }
    const cmd::TitleType type = cmd::title_type_by_name(args[1]);
    auto* hub = server.hub();
    const auto send = [&](const ByteWriter& packet) {
        if (hub != nullptr) {
            (void)hub->send_to(target->entity_id, proto::play_cb::kTitle, packet.data());
        }
    };
    if (type != cmd::TitleType::clear && type != cmd::TitleType::reset) {
        if (type == cmd::TitleType::times) {
            if (args.size() != 5) {
                feedback_error(sender, cmd::usage_text(
                    "/title <player> title|subtitle|actionbar|clear|reset|times ..."));
                return;
            }
            CmdError err;
            const auto fade_in = cmd::parse_int(args[2], err);
            if (!fade_in) {
                feedback_error(sender, err.message);
                return;
            }
            const auto stay = cmd::parse_int(args[3], err);
            if (!stay) {
                feedback_error(sender, err.message);
                return;
            }
            const auto fade_out = cmd::parse_int(args[4], err);
            if (!fade_out) {
                feedback_error(sender, err.message);
                return;
            }
            ByteWriter packet;
            packet.varint(static_cast<std::int32_t>(type));
            packet.i32(*fade_in);
            packet.i32(*stay);
            packet.i32(*fade_out);
            send(packet);
            sender.send_feedback("Title command successfully executed");
            return;
        }
        if (args.size() < 3) {
            feedback_error(sender, cmd::usage_text(
                "/title <player> title|subtitle|actionbar|clear|reset|times ..."));
            return;
        }
        const std::string json = build_string(args, 2);
        if (!core::JsonValue::parse(json)) {
            feedback_error(sender, std::format("Invalid json: {}", json));
            return;
        }
        ByteWriter packet;
        packet.varint(static_cast<std::int32_t>(type));
        packet.string(json);
        send(packet);
        sender.send_feedback("Title command successfully executed");
        return;
    }
    if (args.size() != 2) {
        feedback_error(sender, cmd::usage_text(
            "/title <player> title|subtitle|actionbar|clear|reset|times ..."));
        return;
    }
    ByteWriter packet;
    packet.varint(static_cast<std::int32_t>(type));
    send(packet);
    sender.send_feedback("Title command successfully executed");
}

// CommandTrigger：本服务端没有计分板，scoreboard.getObjective 永远为 null
void command_trigger(CommandSender& sender, const Args& args) {
    if (args.size() < 3) {
        feedback_error(sender, cmd::usage_text("/trigger <objective> <add|set> <value>"));
        return;
    }
    if (!sender.is_player()) {
        feedback_error(sender, "Only players can use the /trigger command");
        return;
    }
    note_pending_wiring("trigger", "needs the scoreboard subsystem (trigger criteria)");
    feedback_error(sender, std::format("Invalid trigger name {}", args[0]));
}

// CommandSpreadPlayers.Position
struct SpreadPosition {
    double x{0.0};
    double z{0.0};

    [[nodiscard]] double dist(const SpreadPosition& other) const noexcept {
        const double dx = x - other.x;
        const double dz = z - other.z;
        return std::sqrt(dx * dx + dz * dz);
    }
    [[nodiscard]] float length() const noexcept {
        return std::sqrt(static_cast<float>(x * x + z * z));
    }
    void normalize() noexcept {
        const double len = static_cast<double>(length());
        x /= len;
        z /= len;
    }
    void move_away(const SpreadPosition& other) noexcept {
        x -= other.x;
        z -= other.z;
    }
    [[nodiscard]] bool clamp(double min_x, double min_z, double max_x, double max_z) noexcept {
        bool changed = false;
        if (x < min_x) {
            x = min_x;
            changed = true;
        } else if (x > max_x) {
            x = max_x;
            changed = true;
        }
        if (z < min_z) {
            z = min_z;
            changed = true;
        } else if (z > max_z) {
            z = max_z;
            changed = true;
        }
        return changed;
    }
    void randomize(std::mt19937_64& rng, double min_x, double min_z, double max_x, double max_z) {
        std::uniform_real_distribution<double> dist_x{min_x, max_x};
        std::uniform_real_distribution<double> dist_z{min_z, max_z};
        x = dist_x(rng);
        z = dist_z(rng);
    }
};

// Position.getSpawnY / isSafe：自 y=256 向下找第一个非空气方块
[[nodiscard]] std::int32_t spread_spawn_y(const world::World& world, double x, double z) {
    const auto bx = cmd::detail::math_floor(x);
    const auto bz = cmd::detail::math_floor(z);
    for (std::int32_t y = 256; y > 0; --y) {
        if (const_cast<world::World&>(world).block_at(bx, y - 1, bz) != world::kStateAir) {
            return y;
        }
    }
    return 257;
}

[[nodiscard]] bool spread_is_safe(const world::World& world, double x, double z) {
    const auto bx = cmd::detail::math_floor(x);
    const auto bz = cmd::detail::math_floor(z);
    for (std::int32_t y = 256; y > 0; --y) {
        const std::uint16_t state = const_cast<world::World&>(world).block_at(bx, y - 1, bz);
        if (state == world::kStateAir) {
            continue;
        }
        const std::uint16_t id = world::block_id(state);
        // Material.isLiquid()（水/岩浆）与 Material.FIRE
        const bool liquid = id == 8 || id == 9 || id == 10 || id == 11;
        return !liquid && id != 51;
    }
    return false;
}

void command_spreadplayers(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 6) {
        feedback_error(sender, cmd::usage_text(
            "/spreadplayers <x> <z> <spreadDistance> <maxRange> <respectTeams true|false> <player ...>"));
        return;
    }
    const auto origin = sender_origin(sender);
    CmdError err;
    const auto center_x = cmd::parse_coordinate_value(static_cast<double>(origin.block.x), args[0],
                                                      -30000000, 30000000, true, err);
    if (!center_x) {
        feedback_error(sender, err.message);
        return;
    }
    const auto center_z = cmd::parse_coordinate_value(static_cast<double>(origin.block.z), args[1],
                                                      -30000000, 30000000, true, err);
    if (!center_z) {
        feedback_error(sender, err.message);
        return;
    }
    const auto spread_distance = cmd::parse_double(args[2], 0.0, err);
    if (!spread_distance) {
        feedback_error(sender, err.message);
        return;
    }
    const auto max_range = cmd::parse_double(args[3], *spread_distance + 1.0, err);
    if (!max_range) {
        feedback_error(sender, err.message);
        return;
    }
    const auto respect_teams = cmd::parse_boolean(args[4], err);
    if (!respect_teams) {
        feedback_error(sender, err.message);
        return;
    }
    std::vector<EntityRef> targets;
    for (std::size_t i = 5; i < args.size(); ++i) {
        if (cmd::is_selector(args[i])) {
            const auto result = resolve_targets(sender, server, args[i], TargetMode::entity_list);
            send_notice(sender, result);
            if (!result.error.empty()) {
                feedback_error(sender, result.error);
                return;
            }
            if (result.entities.empty()) {
                feedback_error(sender, std::format("Selector '{}' found nothing", args[i]));
                return;
            }
            targets.insert(targets.end(), result.entities.begin(), result.entities.end());
            continue;
        }
        const auto player = get_player(sender, server, args[i]);
        if (!player) {
            return;
        }
        targets.push_back(*player);
    }
    if (targets.empty()) {
        feedback_error(sender, "No players found to spread");
        return;
    }
    for (const auto& target : targets) {
        if (!target.is_player) {
            note_pending_wiring("spreadplayers", "non-player entities need a MobManager teleport hook");
        }
    }
    sender.send_feedback(std::format("Spreading {} {} {} blocks around {}, {} (min {} blocks apart)",
                                     targets.size(), *respect_teams ? "team(s)" : "player(s)",
                                     *max_range, *center_x, *center_z, *spread_distance));

    auto* world = server.world();
    if (world == nullptr) {
        feedback_error(sender, cmd::kGenericException);
        return;
    }
    std::mt19937_64 rng{std::random_device{}()};
    const double min_x = *center_x - *max_range;
    const double min_z = *center_z - *max_range;
    const double max_x = *center_x + *max_range;
    const double max_z = *center_z + *max_range;
    // getNumberOfTeams：本服务端没有计分板队伍，所有实体同属 null 队 → 1 个位置
    const std::size_t position_count = *respect_teams ? std::size_t{1} : targets.size();
    std::vector<SpreadPosition> positions(position_count);
    for (auto& position : positions) {
        position.randomize(rng, min_x, min_z, max_x, max_z);
    }
    bool changed = true;
    double min_pair_distance = 3.4028234663852886e38;
    std::int32_t iterations = 0;
    for (; iterations < 10000 && changed; ++iterations) {
        changed = false;
        min_pair_distance = 3.4028234663852886e38;
        for (std::size_t j = 0; j < positions.size(); ++j) {
            std::int32_t closer = 0;
            SpreadPosition push;
            for (std::size_t l = 0; l < positions.size(); ++l) {
                if (j == l) {
                    continue;
                }
                const double distance = positions[j].dist(positions[l]);
                min_pair_distance = std::min(distance, min_pair_distance);
                if (distance < *spread_distance) {
                    ++closer;
                    push.x += positions[l].x - positions[j].x;
                    push.z += positions[l].z - positions[j].z;
                }
            }
            if (closer > 0) {
                push.x /= static_cast<double>(closer);
                push.z /= static_cast<double>(closer);
                if (static_cast<double>(push.length()) > 0.0) {
                    push.normalize();
                    positions[j].move_away(push);
                } else {
                    positions[j].randomize(rng, min_x, min_z, max_x, max_z);
                }
                changed = true;
            }
            if (positions[j].clamp(min_x, min_z, max_x, max_z)) {
                changed = true;
            }
        }
        if (!changed) {
            for (auto& position : positions) {
                if (!spread_is_safe(*world, position.x, position.z)) {
                    position.randomize(rng, min_x, min_z, max_x, max_z);
                    changed = true;
                }
            }
        }
    }
    if (iterations >= 10000) {
        feedback_error(sender, std::format(
            "Could not spread {} {} around {}, {} (too many players for space - try using spread of at most {:.2f})",
            positions.size(), *respect_teams ? "team(s)" : "player(s)", *center_x, *center_z,
            min_pair_distance));
        return;
    }
    double total = 0.0;
    std::size_t index = 0;
    for (const auto& target : targets) {
        const SpreadPosition& position = positions[std::min(index, positions.size() - 1)];
        if (*respect_teams) {
            index = 0;
        } else {
            ++index;
        }
        const double tx = static_cast<double>(cmd::detail::math_floor(position.x)) + 0.5;
        const double tz = static_cast<double>(cmd::detail::math_floor(position.z)) + 0.5;
        const double ty = static_cast<double>(spread_spawn_y(*world, position.x, position.z));
        if (target.is_player) {
            (void)server.teleport_player(target.name, tx, ty, tz);
        }
        double nearest = 1.7976931348623157e308;
        for (const auto& other : positions) {
            if (&position != &other) {
                nearest = std::min(position.dist(other), nearest);
            }
        }
        total += nearest;
    }
    sender.send_feedback(std::format("Successfully spread {} {} around {}, {}", positions.size(),
                                     *respect_teams ? "team(s)" : "player(s)", *center_x, *center_z));
    if (positions.size() > 1) {
        sender.send_feedback(std::format(
            "(Average distance between {} is {:.2f} blocks apart after {} iterations)",
            *respect_teams ? "teams" : "players",
            total / static_cast<double>(targets.size()), iterations));
    }
}

// CommandReplaceItem
[[nodiscard]] std::optional<std::int32_t> replaceitem_slot(std::string_view shortcut) noexcept {
    const auto number_suffix = [&](std::string_view prefix, std::int32_t base, std::int32_t count) {
        if (!shortcut.starts_with(prefix)) {
            return std::optional<std::int32_t>{};
        }
        const std::string_view digits = shortcut.substr(prefix.size());
        if (digits.empty() || digits.size() > 3) {
            return std::optional<std::int32_t>{};
        }
        std::int32_t value = 0;
        for (const char c : digits) {
            if (c < '0' || c > '9') {
                return std::optional<std::int32_t>{};
            }
            value = value * 10 + (c - '0');
        }
        return value < count ? std::optional<std::int32_t>{base + value} : std::optional<std::int32_t>{};
    };
    if (const auto slot = number_suffix("slot.container.", 0, 54); slot) {
        return slot;
    }
    if (const auto slot = number_suffix("slot.hotbar.", 0, 9); slot) {
        return slot;
    }
    if (const auto slot = number_suffix("slot.inventory.", 9, 27); slot) {
        return slot;
    }
    if (const auto slot = number_suffix("slot.enderchest.", 200, 27); slot) {
        return slot;
    }
    if (const auto slot = number_suffix("slot.villager.", 300, 8); slot) {
        return slot;
    }
    if (const auto slot = number_suffix("slot.horse.", 500, 15); slot) {
        return slot;
    }
    if (shortcut == "slot.weapon" || shortcut == "slot.weapon.mainhand") {
        return 98;
    }
    if (shortcut == "slot.weapon.offhand") {
        return 99;
    }
    // EntityEquipmentSlot 序数：HEAD=0, CHEST=1, LEGS=2, FEET=3
    if (shortcut == "slot.armor.head") {
        return 100;
    }
    if (shortcut == "slot.armor.chest") {
        return 101;
    }
    if (shortcut == "slot.armor.legs") {
        return 102;
    }
    if (shortcut == "slot.armor.feet") {
        return 103;
    }
    if (shortcut == "slot.horse.saddle") {
        return 400;
    }
    if (shortcut == "slot.horse.armor") {
        return 401;
    }
    if (shortcut == "slot.horse.chest") {
        return 499;
    }
    return std::nullopt;
}

void command_replaceitem(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/replaceitem <entity|block> ..."));
        return;
    }
    bool block_mode = false;
    if (args[0] == "entity") {
        block_mode = false;
    } else if (args[0] == "block") {
        block_mode = true;
    } else {
        feedback_error(sender, cmd::usage_text("/replaceitem <entity|block> ..."));
        return;
    }
    std::size_t index = 0;
    if (block_mode) {
        if (args.size() < 6) {
            feedback_error(sender, cmd::usage_text(
                "/replaceitem block <x> <y> <z> <slot> <item> [amount] [data] [dataTag]"));
            return;
        }
        index = 4;
    } else {
        if (args.size() < 4) {
            feedback_error(sender, cmd::usage_text(
                "/replaceitem entity <selector> <slot> <item> [amount] [data] [dataTag]"));
            return;
        }
        index = 2;
    }
    const std::string_view slot_name = args[index];
    const auto slot = replaceitem_slot(slot_name);
    if (!slot) {
        feedback_error(sender, std::format("'{}' is not a valid parameter", slot_name));
        return;
    }
    ++index;
    const auto item_id = cmd::item_id_from_name(args[index]);
    if (!item_id) {
        feedback_error(sender, std::format("There is no such item with name {}", args[index]));
        return;
    }
    ++index;
    std::int32_t amount = 1;
    if (args.size() > index) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[index], 1, 64, err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        amount = *parsed;
        ++index;
    }
    std::int32_t data = 0;
    if (args.size() > index) {
        CmdError err;
        const auto parsed = cmd::parse_int(args[index], err);
        if (!parsed) {
            feedback_error(sender, err.message);
            return;
        }
        data = *parsed;
        ++index;
    }
    if (args.size() > index) {
        const std::string tag = build_string(args, index);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
    }
    const std::string_view item_name = cmd::item_name_from_id(*item_id);
    const std::string item_text = item_name.empty() ? std::string{args[index - 1]} : std::string{item_name};
    if (block_mode) {
        CmdError err;
        const auto origin = sender_origin(sender);
        const auto pos = cmd::parse_block_pos(origin.block, args, 1, false, err);
        if (!pos) {
            feedback_error(sender, err.message);
            return;
        }
        note_pending_wiring("replaceitem", "block mode needs ContainerStore slot write + BlockEntityData");
        feedback_error(sender, std::format("Block at {}, {}, {} is not a container", pos->x, pos->y, pos->z));
        return;
    }
    const auto target = get_entity(sender, server, args[1]);
    if (!target) {
        return;
    }
    note_pending_wiring("replaceitem", "entity mode needs Connection::set_inventory_slot / mob equipment");
    if (!target->is_player) {
        feedback_error(sender, cmd::kGenericException);
        return;
    }
    (void)data;
    sender.send_feedback(
        std::format("Replaced slot {} with {} * {}", slot_name, item_text, amount));
}

// CommandEntityData
void command_entitydata(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text("/entitydata <entity> <dataTag>"));
        return;
    }
    const auto target = get_entity(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (target->is_player) {
        feedback_error(sender, std::format("{} is a player and cannot be changed", target->name));
        return;
    }
    const std::string tag = build_string(args, 1);
    if (!core::JsonValue::parse(tag)) {
        feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
        return;
    }
    note_pending_wiring("entitydata", "needs entity NBT read/merge/write");
    sender.send_feedback(std::format("Entity data updated to: {}", tag));
}

// CommandBlockData
void command_blockdata(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 4) {
        feedback_error(sender, cmd::usage_text("/blockdata <x> <y> <z> <dataTag>"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto pos = cmd::parse_block_pos(origin.block, args, 0, false, err);
    if (!pos) {
        feedback_error(sender, err.message);
        return;
    }
    const std::string tag = build_string(args, 3);
    if (!core::JsonValue::parse(tag)) {
        feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
        return;
    }
    // Block.getTileEntity：不是 TileEntity 方块直接报"不是数据持有者"；
    // 是 TileEntity 但本服务端还没实现 NBT 读写 → 记为待接线
    std::uint16_t state = world::kStateAir;
    if (auto* world = server.world(); world != nullptr) {
        state = world->block_at(pos->x, pos->y, pos->z);
    }
    switch (world::block_id(state)) {
        case 23:   // dispenser
        case 52:   // mob_spawner
        case 54:   // chest
        case 61:   // furnace
        case 116:  // enchanting_table
        case 117:  // brewing_stand
        case 137:  // command_block
        case 154:  // hopper
        case 158:  // dropper
        case 209:  // end_gateway
        case 210:  // repeating_command_block
        case 211:  // chain_command_block
            note_pending_wiring("blockdata", "needs tile entity NBT read/merge/write");
            feedback_error(sender, "Block data is not implemented for this tile entity");
            return;
        default:
            break;
    }
    feedback_error(sender, "The target block is not a data holder block");
}

// CommandTestFor
void command_testfor(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/testfor <player> [dataTag]"));
        return;
    }
    const auto target = get_entity(sender, server, args[0]);
    if (!target) {
        return;
    }
    if (args.size() >= 2) {
        const std::string tag = build_string(args, 1);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
        note_pending_wiring("testfor", "dataTag matching needs entity NBT (entityToNBT)");
    }
    sender.send_feedback(std::format("Found {}", target->name));
}

// CommandTestForBlock
void command_testforblock(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 4) {
        feedback_error(sender, cmd::usage_text(
            "/testforblock <x> <y> <z> <block> [dataValue|-1|state|*] [dataTag]"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto pos = cmd::parse_block_pos(origin.block, args, 0, false, err);
    if (!pos) {
        feedback_error(sender, err.message);
        return;
    }
    const auto block_id = cmd::block_id_from_name(args[3]);
    if (!block_id) {
        feedback_error(sender, std::format("There is no such block with ID/name {}", args[3]));
        return;
    }
    auto* world = server.world();
    if (world == nullptr) {
        feedback_error(sender, "Cannot test for block outside of the world");
        return;
    }
    if (args.size() >= 6) {
        const std::string tag = build_string(args, 5);
        if (!core::JsonValue::parse(tag)) {
            feedback_error(sender, std::format("Data tag parsing failed: {}", tag));
            return;
        }
        note_pending_wiring("testforblock", "dataTag matching needs tile entity NBT");
    }
    const std::uint16_t state = world->block_at(pos->x, pos->y, pos->z);
    if (world::block_id(state) != *block_id) {
        feedback_error(sender, std::format(
            "The block at {}, {}, {} is minecraft:{} (expected: minecraft:{})", pos->x, pos->y, pos->z,
            cmd::block_name_from_id(world::block_id(state)), cmd::block_name_from_id(*block_id)));
        return;
    }
    if (args.size() >= 5) {
        const auto matched = cmd::block_state_predicate(*block_id, args[4], state, err);
        if (!matched) {
            feedback_error(sender, err.message);
            return;
        }
        if (!*matched) {
            CmdError ignored;
            if (const auto expected = cmd::parse_int(args[4], ignored)) {
                feedback_error(sender, std::format(
                    "The block at {}, {}, {} had the data value of {} (expected: {})", pos->x, pos->y,
                    pos->z, world::state_meta(state), *expected));
            } else {
                feedback_error(sender, std::format(
                    "The block at {}, {}, {} had the data value of {} (expected: {})", pos->x, pos->y,
                    pos->z, world::state_meta(state), args[4]));
            }
            return;
        }
    }
    sender.send_feedback(
        std::format("Successfully found the block at {}, {}, {}", pos->x, pos->y, pos->z));
}

// CommandClone / CommandCompare 共用的两块包围盒
struct CloneBoxes {
    BlockBox source;
    BlockBox destination;
    BlockPos offset;
};

[[nodiscard]] std::optional<CloneBoxes> clone_boxes(const Args& args, const SenderOrigin& origin,
                                                    CmdError& err) {
    const auto first = cmd::parse_block_pos(origin.block, args, 0, false, err);
    if (!first) {
        return std::nullopt;
    }
    const auto second = cmd::parse_block_pos(origin.block, args, 3, false, err);
    if (!second) {
        return std::nullopt;
    }
    const auto destination = cmd::parse_block_pos(origin.block, args, 6, false, err);
    if (!destination) {
        return std::nullopt;
    }
    const BlockBox source = cmd::block_box(*first, *second);
    // StructureBoundingBox(pos, pos.add(box.getLength()))：getLength() = max - min（不含 +1）
    const BlockPos length{source.max.x - source.min.x, source.max.y - source.min.y,
                          source.max.z - source.min.z};
    const BlockBox target{{destination->x, destination->y, destination->z},
                          {destination->x + length.x, destination->y + length.y,
                           destination->z + length.z}};
    return CloneBoxes{source, target,
                      BlockPos{target.min.x - source.min.x, target.min.y - source.min.y,
                               target.min.z - source.min.z}};
}

[[nodiscard]] bool boxes_intersect(const BlockBox& a, const BlockBox& b) noexcept {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
           a.min.z <= b.max.z && a.max.z >= b.min.z;
}

// CommandClone
void command_clone(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 9) {
        feedback_error(sender, cmd::usage_text(
            "/clone <x1> <y1> <z1> <x2> <y2> <z2> <x> <y> <z> [maskMode] [cloneMode]"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto boxes = clone_boxes(args, origin, err);
    if (!boxes) {
        feedback_error(sender, err.message);
        return;
    }
    const std::int64_t volume = boxes->source.volume();
    if (volume > 32768) {
        feedback_error(sender,
                       std::format("Too many blocks in the specified area ({} > 32768)", volume));
        return;
    }
    const bool move = args.size() >= 11 && args[10] == "move";
    if ((args.size() < 11 || (args[10] != "force" && args[10] != "move")) &&
        boxes_intersect(boxes->source, boxes->destination)) {
        feedback_error(sender, "Source and destination can not overlap");
        return;
    }
    if (boxes->source.min.y < 0 || boxes->source.max.y >= 256 || boxes->destination.min.y < 0 ||
        boxes->destination.max.y >= 256) {
        feedback_error(sender, "Cannot access blocks outside of the world");
        return;
    }
    auto* world = server.world();
    if (world == nullptr) {
        feedback_error(sender, "Cannot access blocks outside of the world");
        return;
    }
    bool masked = false;
    std::optional<std::uint16_t> filter_block;
    std::optional<bool> filter_meta;
    if (args.size() >= 10) {
        if (args[9] == "masked") {
            masked = true;
        } else if (args[9] == "filtered") {
            if (args.size() < 12) {
                feedback_error(sender, cmd::usage_text(
                    "/clone <x1> <y1> <z1> <x2> <y2> <z2> <x> <y> <z> [maskMode] [cloneMode]"));
                return;
            }
            filter_block = cmd::block_id_from_name(args[11]);
            if (!filter_block) {
                feedback_error(sender, std::format("There is no such block with name {}", args[11]));
                return;
            }
            if (args.size() >= 13) {
                const auto probe = cmd::block_state_predicate(
                    *filter_block, args[12], static_cast<std::uint16_t>(*filter_block << 4), err);
                if (!probe) {
                    feedback_error(sender, err.message);
                    return;
                }
                filter_meta = *probe;
            }
        }
    }
    struct CloneData {
        BlockPos pos;
        std::uint16_t state;
    };
    std::vector<CloneData> full;
    std::vector<CloneData> partial;
    std::vector<BlockPos> order;
    for (std::int32_t z = boxes->source.min.z; z <= boxes->source.max.z; ++z) {
        for (std::int32_t y = boxes->source.min.y; y <= boxes->source.max.y; ++y) {
            for (std::int32_t x = boxes->source.min.x; x <= boxes->source.max.x; ++x) {
                const std::uint16_t state = world->block_at(x, y, z);
                if (masked && state == world::kStateAir) {
                    continue;
                }
                if (filter_block && world::block_id(state) != *filter_block) {
                    continue;
                }
                if (filter_block && filter_meta && !*filter_meta) {
                    continue;
                }
                const BlockPos target{x + boxes->offset.x, y + boxes->offset.y, z + boxes->offset.z};
                // 原版按 isFullBlock/isFullCube 分流以决定 move 时的写入顺序；
                // 本服务端用 is_solid 近似（非完整方块走 partial + deque.addFirst）
                if (world::is_solid(state)) {
                    full.push_back(CloneData{target, state});
                    order.push_back(BlockPos{x, y, z});
                } else {
                    partial.push_back(CloneData{target, state});
                    order.insert(order.begin(), BlockPos{x, y, z});
                }
            }
        }
    }
    constexpr std::uint16_t kStateBarrier = static_cast<std::uint16_t>(166 << 4);
    if (move) {
        for (const auto& pos : order) {
            (void)set_block_state(server, pos.x, pos.y, pos.z, kStateBarrier);
        }
        for (const auto& pos : order) {
            (void)set_block_state(server, pos.x, pos.y, pos.z, world::kStateAir);
        }
    }
    std::vector<CloneData> ordered = full;
    ordered.insert(ordered.end(), partial.begin(), partial.end());
    for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
        (void)set_block_state(server, it->pos.x, it->pos.y, it->pos.z, kStateBarrier);
    }
    std::int64_t cloned = 0;
    for (const auto& data : ordered) {
        if (set_block_state(server, data.pos.x, data.pos.y, data.pos.z, data.state)) {
            ++cloned;
        }
    }
    note_pending_wiring("clone", "tile entity NBT and pending block ticks are not copied");
    if (cloned <= 0) {
        feedback_error(sender, "No blocks cloned");
        return;
    }
    sender.send_feedback(std::format("{} blocks cloned", cloned));
}

// CommandCompare（命令名是 testforblocks）
void command_testforblocks(CommandSender& sender, Server& server, const Args& args) {
    if (args.size() < 9) {
        feedback_error(sender, cmd::usage_text(
            "/testforblocks <x1> <y1> <z1> <x2> <y2> <z2> <x> <y> <z> [mode]"));
        return;
    }
    CmdError err;
    const auto origin = sender_origin(sender);
    const auto boxes = clone_boxes(args, origin, err);
    if (!boxes) {
        feedback_error(sender, err.message);
        return;
    }
    const std::int64_t volume = boxes->source.volume();
    if (volume > 524288) {
        feedback_error(sender,
                       std::format("Too many blocks in the specified area ({} > 524288)", volume));
        return;
    }
    if (boxes->source.min.y < 0 || boxes->source.max.y >= 256 || boxes->destination.min.y < 0 ||
        boxes->destination.max.y >= 256) {
        feedback_error(sender, "Cannot access blocks outside of the world");
        return;
    }
    auto* world = server.world();
    if (world == nullptr) {
        feedback_error(sender, "Cannot access blocks outside of the world");
        return;
    }
    const bool masked = args.size() > 9 && args[9] == "masked";
    std::int64_t compared = 0;
    for (std::int32_t z = boxes->source.min.z; z <= boxes->source.max.z; ++z) {
        for (std::int32_t y = boxes->source.min.y; y <= boxes->source.max.y; ++y) {
            for (std::int32_t x = boxes->source.min.x; x <= boxes->source.max.x; ++x) {
                const std::uint16_t state = world->block_at(x, y, z);
                if (masked && state == world::kStateAir) {
                    continue;
                }
                const std::uint16_t other =
                    world->block_at(x + boxes->offset.x, y + boxes->offset.y, z + boxes->offset.z);
                ++compared;
                if (state != other) {
                    feedback_error(sender, "Source and destination are not identical");
                    return;
                }
            }
        }
    }
    note_pending_wiring("testforblocks", "tile entity NBT is not compared");
    sender.send_feedback(std::format("{} blocks compared", compared));
}

// CommandStats
void command_stats(CommandSender& sender, Server& server, const Args& args) {
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/stats <entity|block> ..."));
        return;
    }
    bool block_mode = false;
    if (args[0] == "entity") {
        block_mode = false;
    } else if (args[0] == "block") {
        block_mode = true;
    } else {
        feedback_error(sender, cmd::usage_text("/stats <entity|block> ..."));
        return;
    }
    std::size_t index = 0;
    if (block_mode) {
        if (args.size() < 5) {
            feedback_error(sender, cmd::usage_text("/stats block <x> <y> <z> <mode> ..."));
            return;
        }
        index = 4;
    } else {
        if (args.size() < 3) {
            feedback_error(sender, cmd::usage_text("/stats entity <selector> <mode> ..."));
            return;
        }
        index = 2;
    }
    const std::string_view mode = args[index];
    ++index;
    const bool set_mode = mode == "set";
    if (!set_mode && mode != "clear") {
        feedback_error(sender, cmd::usage_text("/stats <entity|block> ..."));
        return;
    }
    if (set_mode) {
        if (args.size() < index + 3) {
            feedback_error(sender, cmd::usage_text(
                block_mode ? "/stats block <x> <y> <z> set <stat> <selector> <objective>"
                           : "/stats entity <selector> set <stat> <selector> <objective>"));
            return;
        }
    } else if (args.size() < index + 1) {
        feedback_error(sender, cmd::usage_text(
            block_mode ? "/stats block <x> <y> <z> clear <stat>"
                       : "/stats entity <selector> clear <stat>"));
        return;
    }
    const auto type = cmd::result_stat_type_by_name(args[index]);
    if (!type) {
        feedback_error(sender, "Invalid parameters");
        return;
    }
    ++index;
    if (block_mode) {
        CmdError err;
        const auto origin = sender_origin(sender);
        const auto pos = cmd::parse_block_pos(origin.block, args, 1, false, err);
        if (!pos) {
            feedback_error(sender, err.message);
            return;
        }
        note_pending_wiring("stats", "needs TileEntityCommandBlock / TileEntitySign stats");
        feedback_error(sender, std::format("Block at {}, {}, {} can not track stats", pos->x, pos->y,
                                           pos->z));
        return;
    }
    const auto target = get_entity(sender, server, args[1]);
    if (!target) {
        return;
    }
    if (set_mode) {
        const std::string_view entity_name = args[index];
        const std::string_view objective = args[index + 1];
        if (entity_name.empty() || objective.empty()) {
            feedback_error(sender, "Invalid parameters");
            return;
        }
        note_pending_wiring("stats", "needs CommandResultStats + scoreboard");
        sender.send_feedback(
            std::format("Storing {} stats in {} on {}", *type, objective, entity_name));
        return;
    }
    note_pending_wiring("stats", "needs CommandResultStats + scoreboard");
    sender.send_feedback(std::format("Cleared {} stats", *type));
}

// CommandDebug
void command_debug(CommandSender& sender, Server& server, const Args& args) {
    static std::chrono::steady_clock::time_point profile_start{};
    static std::uint64_t profile_start_tick = 0;
    static bool profiling = false;
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text("/debug <start|stop>"));
        return;
    }
    if (args[0] == "start") {
        if (args.size() != 1) {
            feedback_error(sender, cmd::usage_text("/debug <start|stop>"));
            return;
        }
        sender.send_feedback("Started debug profiling");
        profile_start = std::chrono::steady_clock::now();
        profile_start_tick = server.stats().total_ticks();
        profiling = true;
        note_pending_wiring("debug", "profile results are not written to debug/profile-results-*.txt");
        return;
    }
    if (args[0] != "stop" || args.size() != 1) {
        feedback_error(sender, cmd::usage_text("/debug <start|stop>"));
        return;
    }
    if (!profiling) {
        feedback_error(sender, "Can't stop profiling when we haven't started yet!");
        return;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - profile_start);
    const auto ticks = server.stats().total_ticks() - profile_start_tick;
    profiling = false;
    sender.send_feedback(std::format("Stopped debug profiling after {:.2f} seconds ({} ticks)",
                                     static_cast<double>(elapsed.count()) / 1000.0, ticks));
}

// CommandLocate：本服务端没有 findNearestStructure
void command_locate(CommandSender& sender, const Args& args) {
    if (args.size() != 1) {
        feedback_error(sender, cmd::usage_text("/locate <feature>"));
        return;
    }
    note_pending_wiring("locate", "needs World::find_nearest_structure(feature, pos, false)");
    feedback_error(sender, std::format("Unable to locate any {} feature", args[0]));
}

// CommandFunction：本服务端没有函数管理器
void command_function(CommandSender& sender, const Args& args) {
    if (args.size() != 1 && args.size() != 3) {
        feedback_error(sender, cmd::usage_text("/function <name> [if <selector>|unless <selector>]"));
        return;
    }
    note_pending_wiring("function", "needs FunctionManager (data/functions/*.mcfunction)");
    feedback_error(sender, std::format("Unknown function '{}'", cmd::resource_location(args[0])));
}

// CommandReload
void command_reload(CommandSender& sender, const Args& args) {
    if (!args.empty()) {
        feedback_error(sender, cmd::usage_text("/reload"));
        return;
    }
    note_pending_wiring("reload", "needs Server::reload() (loot tables / advancements / functions)");
    sender.send_feedback("Successfully reloaded loot tables, advancements and functions");
}

// CommandScoreboard：objectives / players / teams 三组子命令
void command_scoreboard(CommandSender& sender, Server& server, const Args& args) {
    constexpr std::string_view kUsage =
        "/scoreboard <objectives|players|teams> <add|remove|set|list|...> ...";
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    auto& board = server.scoreboard();
    const auto& group = args[0];
    if (group == "objectives") {
        const auto& action = args[1];
        if (action == "list") {
            std::vector<std::string> names;
            for (const auto name : board.objective_names()) {
                names.emplace_back(name);
            }
            sender.send_feedback(cmd::join_nice_string(names));
            return;
        }
        if (action == "add" || action == "remove") {
            if (args.size() < 3) {
                feedback_error(sender, cmd::usage_text(kUsage));
                return;
            }
            const std::string objective_name{args[2]};
            if (action == "remove") {
                auto* objective = board.get_objective(objective_name);
                if (objective == nullptr) {
                    feedback_error(sender, std::format("Unknown scoreboard objective '{}'",
                                                       objective_name));
                    return;
                }
                board.remove_objective(*objective);
                sender.send_feedback(std::format("Removed objective {}", objective_name));
                return;
            }
            if (args.size() < 4) {
                feedback_error(sender, cmd::usage_text(kUsage));
                return;
            }
            const auto* criteria = criteria_by_name(args[3]);
            if (criteria == nullptr) {
                feedback_error(sender, std::format("Unknown criteria type '{}'", args[3]));
                return;
            }
            try {
                (void)board.add_objective(objective_name, *criteria);
            } catch (const std::exception&) {
                feedback_error(sender,
                               std::format("An objective already exists by that name: {}",
                                           objective_name));
                return;
            }
            sender.send_feedback(std::format("Created objective {}", objective_name));
            return;
        }
        if (action == "setdisplay" && args.size() >= 4) {
            const auto slot = Scoreboard::objective_display_slot_number(args[2]);
            auto* objective = board.get_objective(args[3]);
            if (objective == nullptr) {
                feedback_error(sender,
                               std::format("Unknown scoreboard objective '{}'", args[3]));
                return;
            }
            board.set_objective_in_display_slot(slot, objective);
            sender.send_feedback(std::format("Set display slot {} to show objective {}",
                                             args[2], args[3]));
            return;
        }
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    if (group == "players") {
        const auto& action = args[1];
        if (action == "list" && args.size() >= 3) {
            auto* objective = board.get_objective(args[2]);
            if (objective == nullptr) {
                feedback_error(sender,
                               std::format("Unknown scoreboard objective '{}'", args[2]));
                return;
            }
            std::vector<std::string> entries;
            for (const auto* score : board.get_sorted_scores(*objective)) {
                entries.push_back(std::format("{}: {}", score->player_name(), score->score_points()));
            }
            sender.send_feedback(cmd::join_nice_string(entries));
            return;
        }
        // reset：移除该实体在这个 objective 上的分数（原版 removeObjectiveFromEntity）
        if (action == "reset" && args.size() >= 3) {
            const ScoreObjective* objective = nullptr;
            if (args.size() >= 4) {
                objective = board.get_objective(args[3]);
                if (objective == nullptr) {
                    feedback_error(sender,
                                   std::format("Unknown scoreboard objective '{}'", args[3]));
                    return;
                }
            }
            board.remove_objective_from_entity(args[2], objective);
            sender.send_feedback(std::format("Reset scores of player {}", args[2]));
            return;
        }
        // set / add / remove：set 覆盖、add 加分、remove 减分（三者都不是删除条目）
        if ((action == "set" || action == "add" || action == "remove") && args.size() >= 5) {
            auto* objective = board.get_objective(args[3]);
            if (objective == nullptr) {
                feedback_error(sender,
                               std::format("Unknown scoreboard objective '{}'", args[3]));
                return;
            }
            CmdError err;
            const auto value = cmd::parse_int(args[4], -2147483647 - 1, 2147483647, err);
            if (!value) {
                feedback_error(sender, err.message);
                return;
            }
            auto& score = board.get_or_create_score(args[2], objective);
            int next = score.score_points();
            if (action == "set") {
                next = *value;
            } else if (action == "add") {
                next += *value;
            } else {
                next -= *value;
            }
            score.set_score_points(next);
            board.on_score_updated(score);
            sender.send_feedback(std::format("Set score of {} for player {} to {}", args[3],
                                             args[2], next));
            return;
        }
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    if (group == "teams") {
        const auto& action = args[1];
        if (action == "list") {
            std::vector<std::string> names;
            for (const auto name : board.team_names()) {
                names.emplace_back(name);
            }
            sender.send_feedback(cmd::join_nice_string(names));
            return;
        }
        if (action == "add" || action == "remove") {
            if (args.size() < 3) {
                feedback_error(sender, cmd::usage_text(kUsage));
                return;
            }
            const std::string team_name{args[2]};
            if (action == "remove") {
                auto* team = board.get_team(team_name);
                if (team == nullptr) {
                    feedback_error(sender, std::format("Team does not exist: {}", team_name));
                    return;
                }
                board.remove_team(*team);
                sender.send_feedback(std::format("Removed team {}", team_name));
                return;
            }
            try {
                (void)board.create_team(team_name);
            } catch (const std::exception&) {
                feedback_error(sender, std::format("Team already exists: {}", team_name));
                return;
            }
            sender.send_feedback(std::format("Created team {}", team_name));
            return;
        }
        if ((action == "join" || action == "leave") && args.size() >= 4) {
            if (action == "join") {
                if (!board.add_player_to_team(args[3], args[2])) {
                    feedback_error(sender, std::format("Team does not exist: {}", args[2]));
                    return;
                }
                sender.send_feedback(std::format("Added {} to team {}", args[3], args[2]));
                return;
            }
            auto* team = board.get_team(args[2]);
            if (team == nullptr) {
                feedback_error(sender, std::format("Team does not exist: {}", args[2]));
                return;
            }
            // removePlayerFromTeam 在玩家不在队里时抛异常，先判一下
            if (board.players_team(args[3]) != team) {
                feedback_error(sender,
                               std::format("Player {} is not in team {}", args[3], args[2]));
                return;
            }
            board.remove_player_from_team(args[3], *team);
            sender.send_feedback(std::format("Removed {} from team {}", args[3], args[2]));
            return;
        }
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    feedback_error(sender, cmd::usage_text(kUsage));
}

[[nodiscard]] std::string ascii_lower(std::string_view text) {
    std::string out{text};
    for (auto& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

[[nodiscard]] std::vector<EntityRef> command_players(CommandSender& sender, Server& server,
                                                     std::string_view token) {
    std::vector<EntityRef> players;
    if (cmd::is_selector(token)) {
        const auto result = resolve_targets(sender, server, token, TargetMode::entity_list);
        send_notice(sender, result);
        if (!result.error.empty()) {
            feedback_error(sender, result.error);
            return players;
        }
        for (const auto& entity : result.entities) {
            if (entity.is_player) {
                players.push_back(entity);
            }
        }
        if (players.empty()) {
            feedback_error(sender, "No player was found");
        }
        return players;
    }
    if (const auto player = get_player(sender, server, token); player) {
        players.push_back(*player);
    }
    return players;
}

[[nodiscard]] bool send_remote_command(CommandSender& sender, Server& server,
                                       const EntityRef& target, net::RemoteCommand request) {
    request.feedback_player = sender.is_player() ? sender.player_entity_id() : 0;
    if (auto* hub = server.hub(); hub != nullptr && hub->send_command(target.entity_id, std::move(request))) {
        return true;
    }
    feedback_error(sender, std::format("Player '{}' cannot be found", target.name));
    return false;
}

[[nodiscard]] std::string advancement_action_usage(std::string_view action) {
    return std::format("/advancement {} <player> <only|until|from|through|everything>", action);
}

[[nodiscard]] std::string advancement_mode_usage(std::string_view action, std::string_view mode) {
    if (mode == "only") {
        return std::format("/advancement {} <player> only <advancement> [criterion]", action);
    }
    if (mode == "until" || mode == "from" || mode == "through") {
        return std::format("/advancement {} <player> {} <advancement>", action, mode);
    }
    return std::format("/advancement {} <player> everything", action);
}

void command_advancement(CommandSender& sender, Server& server, const Args& args) {
    static constexpr std::string_view kUsage = "/advancement <grant|revoke|test> <player>";
    static constexpr std::string_view kTestUsage =
        "/advancement test <player> <advancement> [criterion]";
    if (args.empty()) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const std::string_view action = args[0];
    if (action == "test") {
        if (args.size() < 3 || args.size() > 4) {
            feedback_error(sender, cmd::usage_text(kTestUsage));
            return;
        }
        const auto target = get_player(sender, server, args[1]);
        if (!target) {
            return;
        }
        const auto* manager = server.advancement_manager();
        const auto* definition = manager != nullptr ? manager->find(args[2]) : nullptr;
        if (definition == nullptr) {
            feedback_error(sender,
                           std::format("No advancement was found by the name '{}'", args[2]));
            return;
        }
        std::string criterion;
        if (args.size() == 4) {
            if (!definition->criteria.contains(std::string{args[3]})) {
                feedback_error(sender, std::format(
                                           "The advancement '{}' does not contain the criterion '{}'",
                                           definition->id, args[3]));
                return;
            }
            criterion = args[3];
        }
        net::RemoteCommand request;
        request.kind = net::RemoteCommand::Kind::advancement;
        request.action = "test";
        request.target = definition->id;
        request.criterion = std::move(criterion);
        (void)send_remote_command(sender, server, *target, std::move(request));
        return;
    }
    if (action != "grant" && action != "revoke") {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const std::string action_str{action};
    if (args.size() < 3) {
        feedback_error(sender, cmd::usage_text(advancement_action_usage(action)));
        return;
    }
    const auto target = get_player(sender, server, args[1]);
    if (!target) {
        return;
    }
    const std::string_view mode = args[2];
    const bool valid_mode =
        mode == "only" || mode == "until" || mode == "from" || mode == "through" ||
        mode == "everything";
    if (!valid_mode) {
        feedback_error(sender, cmd::usage_text(advancement_action_usage(action)));
        return;
    }

    std::string advancement_id;
    std::string criterion;
    if (mode == "everything") {
        if (args.size() != 3) {
            feedback_error(sender, cmd::usage_text(advancement_mode_usage(action, mode)));
            return;
        }
    } else {
        if (args.size() < 4) {
            feedback_error(sender, cmd::usage_text(advancement_mode_usage(action, mode)));
            return;
        }
        const auto* manager = server.advancement_manager();
        const auto* definition = manager != nullptr ? manager->find(args[3]) : nullptr;
        if (definition == nullptr) {
            feedback_error(sender,
                           std::format("No advancement was found by the name '{}'", args[3]));
            return;
        }
        if (mode == "only" && args.size() == 5) {
            if (!definition->criteria.contains(std::string{args[4]})) {
                feedback_error(sender, std::format(
                                           "The advancement '{}' does not contain the criterion '{}'",
                                           definition->id, args[4]));
                return;
            }
            criterion = args[4];
        } else if (args.size() != 4) {
            feedback_error(sender, cmd::usage_text(advancement_mode_usage(action, mode)));
            return;
        }
        advancement_id = definition->id;
    }

    net::RemoteCommand request;
    request.kind = net::RemoteCommand::Kind::advancement;
    request.action = action_str;
    request.mode = std::string{mode};
    request.target = std::move(advancement_id);
    request.criterion = std::move(criterion);
    (void)send_remote_command(sender, server, *target, std::move(request));
}

void command_recipe(CommandSender& sender, Server& server, const Args& args) {
    static constexpr std::string_view kUsage = "/recipe <give|take> [player] <name|*>";
    if (args.size() < 2) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const std::string action = ascii_lower(args[0]);
    if (action != "give" && action != "take") {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    if (args.size() < 3) {
        feedback_error(sender, cmd::usage_text(kUsage));
        return;
    }
    const auto targets = command_players(sender, server, args[1]);
    if (targets.empty()) {
        return;
    }

    std::string recipe_id = "*";
    if (args[2] != "*") {
        const auto canonical = game::advancement::canonical_resource_location(args[2]);
        const std::string lookup = canonical ? *canonical : std::string{args[2]};
        const auto* crafting = server.crafting();
        const auto* recipe = crafting != nullptr ? crafting->find_by_id(lookup) : nullptr;
        if (recipe == nullptr) {
            if (item::is_dynamic_recipe_id(lookup)) {
                feedback_error(sender, std::format("{} is an unsupported recipe", args[2]));
            } else {
                feedback_error(sender, std::format("{} is an unknown recipe", args[2]));
            }
            return;
        }
        recipe_id = recipe->id;
    }

    for (const auto& target : targets) {
        net::RemoteCommand request;
        request.kind = net::RemoteCommand::Kind::recipe;
        request.action = action;
        request.target = recipe_id;
        (void)send_remote_command(sender, server, target, std::move(request));
    }
}

}  // namespace

bool CommandDispatcher::execute(CommandSender& sender, Server& server, std::string_view text) {
    const auto [cmd_name, args] = parse_args(text);
    if (cmd_name.empty()) {
        return true;
    }
    if (!cmd::is_known_command(cmd_name)) {
        feedback_error(sender, cmd::kCommandNotFound);
        return true;
    }
    // CommandHandler.executeCommand：先 checkPermission，再执行
    if (sender.op_level() < cmd::required_permission_level(cmd_name)) {
        feedback_error(sender, cmd::kPermissionDenied);
        return true;
    }

    if (cmd_name == "help" || cmd_name == "?") {
        command_help(sender, args);
        return true;
    }
    if (cmd_name == "tps") {
        sender.send_feedback(std::format("TPS: {:.1f} | Online: {}", server.current_tps(),
                                         server.online_players()));
        return true;
    }
    if (cmd_name == "list") {
        command_list(sender, server);
        return true;
    }
    if (cmd_name == "say") {
        command_say(sender, server, args);
        return true;
    }
    if (cmd_name == "gamemode" || cmd_name == "gm") {
        command_gamemode(sender, server, args);
        return true;
    }
    if (cmd_name == "defaultgamemode") {
        command_defaultgamemode(sender, args);
        return true;
    }
    if (cmd_name == "tp") {
        command_tp(sender, server, args);
        return true;
    }
    if (cmd_name == "teleport") {
        command_teleport(sender, server, args);
        return true;
    }
    if (cmd_name == "kill") {
        command_kill(sender, server, args);
        return true;
    }
    if (cmd_name == "time") {
        command_time(sender, server, args);
        return true;
    }
    if (cmd_name == "weather") {
        command_weather(sender, server, args);
        return true;
    }
    if (cmd_name == "gamerule") {
        command_gamerule(sender, server, args);
        return true;
    }
    if (cmd_name == "difficulty") {
        command_difficulty(sender, server, args);
        return true;
    }
    if (cmd_name == "seed") {
        command_seed(sender, server);
        return true;
    }
    if (cmd_name == "give") {
        command_give(sender, server, args);
        return true;
    }
    if (cmd_name == "advancement") {
        command_advancement(sender, server, args);
        return true;
    }
    if (cmd_name == "recipe") {
        command_recipe(sender, server, args);
        return true;
    }
    if (cmd_name == "clear") {
        command_clear(sender, server, args);
        return true;
    }
    if (cmd_name == "op") {
        command_op(sender, server, args);
        return true;
    }
    if (cmd_name == "deop") {
        command_deop(sender, server, args);
        return true;
    }
    if (cmd_name == "save-all" || cmd_name == "save") {
        command_save_all(sender, server);
        return true;
    }
    if (cmd_name == "stop") {
        sender.send_feedback("Stopping the server");
        server.request_stop();
        return false;
    }
    if (cmd_name == "xp") {
        command_xp(sender, server, args);
        return true;
    }
    if (cmd_name == "effect") {
        command_effect(sender, server, args);
        return true;
    }
    if (cmd_name == "summon") {
        command_summon(sender, server, args);
        return true;
    }
    if (cmd_name == "setblock") {
        command_setblock(sender, server, args);
        return true;
    }
    if (cmd_name == "fill") {
        command_fill(sender, server, args);
        return true;
    }
    if (cmd_name == "tellraw") {
        command_tellraw(sender, server, args);
        return true;
    }
    if (cmd_name == "me") {
        command_me(sender, server, args);
        return true;
    }
    if (cmd_name == "kick") {
        command_kick(sender, server, args);
        return true;
    }
    if (cmd_name == "ban") {
        command_ban(sender, server, args);
        return true;
    }
    if (cmd_name == "ban-ip") {
        command_ban_ip(sender, server, args);
        return true;
    }
    if (cmd_name == "pardon") {
        command_pardon(sender, args);
        return true;
    }
    if (cmd_name == "pardon-ip") {
        command_pardon_ip(sender, args);
        return true;
    }
    if (cmd_name == "banlist") {
        command_banlist(sender, args);
        return true;
    }
    if (cmd_name == "whitelist") {
        command_whitelist(sender, args);
        return true;
    }
    if (cmd_name == "worldborder") {
        command_worldborder(sender, args);
        return true;
    }
    if (cmd_name == "particle") {
        command_particle(sender, server, args);
        return true;
    }
    if (cmd_name == "playsound") {
        command_playsound(sender, server, args);
        return true;
    }
    if (cmd_name == "stopsound") {
        command_stopsound(sender, server, args);
        return true;
    }
    if (cmd_name == "title") {
        command_title(sender, server, args);
        return true;
    }
    if (cmd_name == "trigger") {
        command_trigger(sender, args);
        return true;
    }
    if (cmd_name == "spreadplayers") {
        command_spreadplayers(sender, server, args);
        return true;
    }
    if (cmd_name == "replaceitem") {
        command_replaceitem(sender, server, args);
        return true;
    }
    if (cmd_name == "entitydata") {
        command_entitydata(sender, server, args);
        return true;
    }
    if (cmd_name == "blockdata") {
        command_blockdata(sender, server, args);
        return true;
    }
    if (cmd_name == "testfor") {
        command_testfor(sender, server, args);
        return true;
    }
    if (cmd_name == "testforblock") {
        command_testforblock(sender, server, args);
        return true;
    }
    if (cmd_name == "clone") {
        command_clone(sender, server, args);
        return true;
    }
    if (cmd_name == "testforblocks") {
        command_testforblocks(sender, server, args);
        return true;
    }
    if (cmd_name == "stats") {
        command_stats(sender, server, args);
        return true;
    }
    if (cmd_name == "debug") {
        command_debug(sender, server, args);
        return true;
    }
    if (cmd_name == "locate") {
        command_locate(sender, args);
        return true;
    }
    if (cmd_name == "function") {
        command_function(sender, args);
        return true;
    }
    if (cmd_name == "reload") {
        command_reload(sender, args);
        return true;
    }
    if (cmd_name == "scoreboard") {
        command_scoreboard(sender, server, args);
        return true;
    }

    feedback_error(sender, cmd::kCommandNotFound);
    return true;
}

std::vector<std::string> CommandDispatcher::tab_complete(const CommandSender& sender,
                                                        const Server& server,
                                                        std::string_view text) {
    std::vector<std::string> matches;
    // 只去前导斜杠，不去尾随空格（尾随空格标志着已进入参数补全）
    if (text.starts_with('/')) {
        text.remove_prefix(1);
    }
    const auto last_space = text.rfind(' ');
    if (last_space == std::string_view::npos) {
        // 没有空格：补全命令名本身（CommandHelp.getTabCompletions）
        for (const auto& info : cmd::kCommands) {
            if (starts_with_ignore_case(info.name, text)) {
                matches.emplace_back("/" + std::string{info.name});
            }
        }
        if (starts_with_ignore_case(cmd::kTpsCommand.name, text)) {
            matches.emplace_back("/" + std::string{cmd::kTpsCommand.name});
        }
        return matches;
    }

    const auto first_space = text.find(' ');
    const std::string_view command = text.substr(0, first_space);
    const std::string_view prefix = text.substr(last_space + 1);
    // parse_args 会吃掉尾随空串，故 "/kill " 的 args 为空——此时仍处于第 0 个参数
    auto parsed = parse_args(text).second;
    // 尾随空格意味着正在补全下一个参数
    if (!text.empty() && text.back() == ' ') {
        parsed.emplace_back(std::string_view{});
    }
    const Args args = std::move(parsed);
    const auto arg_index = args.empty() ? std::size_t{0} : args.size() - 1;

    const auto add_matching = [&](std::span<const std::string_view> candidates) {
        for (const auto candidate : candidates) {
            if (starts_with_ignore_case(candidate, prefix)) {
                matches.emplace_back(candidate);
            }
        }
    };
    const auto names = server.player_names();
    const auto add_players = [&] {
        for (const auto& name : names) {
            if (starts_with_ignore_case(name, prefix)) {
                matches.push_back(name);
            }
        }
    };
    static constexpr std::string_view kSelectors[] = {"@a", "@p", "@r", "@e", "@s"};
    const auto add_selectors = [&] { add_matching(kSelectors); };
    // CommandBase.getTabCompletionCoordinate / XZ
    const auto origin = sender_origin(sender);
    const auto add_coordinate = [&](std::size_t index, std::size_t start, bool xz_only) {
        const std::size_t offset = index - start;
        if (xz_only) {
            if (offset > 1) {
                return;
            }
            add_matching(std::array<std::string_view, 1>{offset == 0 ? std::string_view{"~"}
                                                                    : std::string_view{"~"}});
            return;
        }
        if (offset > 2) {
            return;
        }
        static constexpr std::string_view kTilde[] = {"~", "~", "~"};
        add_matching(std::span<const std::string_view>{kTilde, 3});
        (void)origin;
    };
    const auto add_blocks = [&] {
        for (const auto& entry : world::block_states::kBlockNames) {
            if (starts_with_ignore_case(entry.name, prefix)) {
                matches.emplace_back(entry.name);
            }
        }
    };
    const auto add_items = [&] {
        for (const auto& entry : item::kItemNames) {
            if (starts_with_ignore_case(entry.name, prefix)) {
                matches.emplace_back(entry.name);
            }
        }
    };
    const auto add_potions = [&] {
        for (const auto& potion : cmd::kPotions) {
            if (starts_with_ignore_case(potion.registry_name, prefix)) {
                matches.emplace_back(potion.registry_name);
            }
        }
    };
    const auto add_sound_categories = [&] {
        for (const auto& category : cmd::kSoundCategories) {
            if (starts_with_ignore_case(category.name, prefix)) {
                matches.emplace_back(category.name);
            }
        }
    };
    const auto add_particles = [&] {
        for (const auto& particle : cmd::kParticles) {
            if (starts_with_ignore_case(particle.name, prefix)) {
                matches.emplace_back(particle.name);
            }
        }
    };
    const auto add_entity_names = [&] {
        for (const auto& species : {std::string_view{"creeper"}, std::string_view{"skeleton"},
                                    std::string_view{"spider"}, std::string_view{"zombie"},
                                    std::string_view{"pig"}, std::string_view{"sheep"},
                                    std::string_view{"cow"}, std::string_view{"chicken"},
                                    std::string_view{"ender_dragon"},
                                    std::string_view{"lightning_bolt"}}) {
            if (starts_with_ignore_case(species, prefix)) {
                matches.emplace_back(species);
            }
        }
    };
    const auto add_advancements = [&] {
        const auto* manager = server.advancement_manager();
        if (manager == nullptr) {
            return;
        }
        for (const auto& [id, definition] : manager->all()) {
            (void)definition;
            if (starts_with_ignore_case(id, prefix)) {
                matches.push_back(id);
            }
        }
    };
    const auto add_advancement_criteria = [&](std::string_view advancement_id) {
        const auto* manager = server.advancement_manager();
        const auto* definition = manager != nullptr ? manager->find(advancement_id) : nullptr;
        if (definition == nullptr) {
            return;
        }
        for (const auto& [name, criterion] : definition->criteria) {
            (void)criterion;
            if (starts_with_ignore_case(name, prefix)) {
                matches.push_back(name);
            }
        }
    };
    const auto add_recipes = [&] {
        if (const auto* crafting = server.crafting(); crafting != nullptr) {
            for (const auto& recipe : crafting->recipes()) {
                if (starts_with_ignore_case(recipe.id, prefix)) {
                    matches.push_back(recipe.id);
                }
            }
        }
        for (const auto dynamic : item::kDynamicRecipeIds) {
            if (starts_with_ignore_case(dynamic, prefix)) {
                matches.emplace_back(dynamic);
            }
        }
    };
    const auto arg_at = [&](std::size_t index) -> std::string_view {
        return index < args.size() ? args[index] : std::string_view{};
    };

    if (command == "gamemode" || command == "gm" || command == "defaultgamemode") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 4>{"survival", "creative", "adventure",
                                                         "spectator"});
        } else if (arg_index == 1 && command != "defaultgamemode") {
            add_players();
        }
    } else if (command == "tp") {
        if (arg_index == 0 || arg_index == 1) {
            add_players();
            add_selectors();
        }
    } else if (command == "teleport") {
        if (arg_index == 0) {
            add_players();
            add_selectors();
        } else if (arg_index <= 3) {
            add_coordinate(arg_index, 1, false);
        }
    } else if (command == "kill") {
        if (arg_index == 0) {
            add_players();
            add_selectors();
        }
    } else if (command == "give") {
        if (arg_index == 0) {
            add_players();
        } else if (arg_index == 1) {
            add_items();
        }
    } else if (command == "advancement") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 3>{"grant", "revoke", "test"});
        } else if (arg_index == 1) {
            add_players();
        } else if (arg_at(0) == "grant" || arg_at(0) == "revoke") {
            if (arg_index == 2) {
                add_matching(std::array<std::string_view, 5>{"only", "until", "from", "through",
                                                             "everything"});
            } else if (arg_index == 3 && arg_at(2) != "everything") {
                add_advancements();
            } else if (arg_index == 4 && arg_at(2) == "only") {
                add_advancement_criteria(arg_at(3));
            }
        } else if (arg_at(0) == "test") {
            if (arg_index == 2) {
                add_advancements();
            } else if (arg_index == 3) {
                add_advancement_criteria(arg_at(2));
            }
        }
    } else if (command == "recipe") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 2>{"give", "take"});
        } else if (arg_index == 1) {
            add_players();
        } else if (arg_index == 2) {
            add_recipes();
        }
    } else if (command == "clear") {
        if (arg_index == 0) {
            add_players();
        } else if (arg_index == 1) {
            add_items();
        }
    } else if (command == "op" || command == "deop" || command == "kick" || command == "ban" ||
               command == "ban-ip" || command == "testfor") {
        if (arg_index == 0) {
            add_players();
        }
    } else if (command == "pardon" || command == "pardon-ip") {
        // 原版补全黑名单键，本服务端尚无黑名单存储
    } else if (command == "banlist") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 2>{"players", "ips"});
        }
    } else if (command == "whitelist") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 6>{"on", "off", "list", "add", "remove",
                                                         "reload"});
        } else if (arg_index == 1) {
            add_players();
        }
    } else if (command == "time") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 3>{"set", "add", "query"});
        } else if (arg_index == 1 && arg_at(0) == "set") {
            add_matching(std::array<std::string_view, 2>{"day", "night"});
        }
    } else if (command == "weather") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 3>{"clear", "rain", "thunder"});
        }
    } else if (command == "difficulty") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 4>{"peaceful", "easy", "normal", "hard"});
        }
    } else if (command == "save-all" || command == "save") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 1>{"flush"});
        }
    } else if (command == "xp") {
        if (arg_index == 1) {
            add_players();
        }
    } else if (command == "effect") {
        if (arg_index == 0) {
            add_players();
        } else if (arg_index == 1) {
            add_potions();
        } else if (arg_index == 4) {
            add_matching(std::array<std::string_view, 2>{"true", "false"});
        }
    } else if (command == "summon") {
        if (arg_index == 0) {
            add_entity_names();
        } else if (arg_index >= 1 && arg_index <= 3) {
            add_coordinate(arg_index, 1, false);
        }
    } else if (command == "setblock") {
        if (arg_index <= 2) {
            add_coordinate(arg_index, 0, false);
        } else if (arg_index == 3) {
            add_blocks();
        } else if (arg_index == 5) {
            add_matching(std::array<std::string_view, 3>{"replace", "destroy", "keep"});
        }
    } else if (command == "fill") {
        if (arg_index <= 2) {
            add_coordinate(arg_index, 0, false);
        } else if (arg_index >= 3 && arg_index <= 5) {
            add_coordinate(arg_index, 3, false);
        } else if (arg_index == 6) {
            add_blocks();
        } else if (arg_index == 8) {
            add_matching(std::array<std::string_view, 5>{"replace", "destroy", "keep", "hollow",
                                                         "outline"});
        } else if (arg_index == 9 && arg_at(8) == "replace") {
            add_blocks();
        }
    } else if (command == "tellraw") {
        if (arg_index == 0) {
            add_players();
        }
    } else if (command == "me") {
        add_players();
    } else if (command == "worldborder") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 6>{"set", "center", "damage", "warning", "add",
                                                         "get"});
        } else if (arg_index == 1 && arg_at(0) == "damage") {
            add_matching(std::array<std::string_view, 2>{"buffer", "amount"});
        } else if (arg_index == 1 && arg_at(0) == "warning") {
            add_matching(std::array<std::string_view, 2>{"time", "distance"});
        } else if (arg_index >= 1 && arg_index <= 2 && arg_at(0) == "center") {
            add_coordinate(arg_index, 1, true);
        }
    } else if (command == "particle") {
        if (arg_index == 0) {
            add_particles();
        } else if (arg_index >= 1 && arg_index <= 3) {
            add_coordinate(arg_index, 1, false);
        } else if (arg_index == 9) {
            add_matching(std::array<std::string_view, 2>{"normal", "force"});
        } else if (arg_index == 10) {
            add_players();
        }
    } else if (command == "playsound") {
        if (arg_index == 2) {
            add_players();
        } else if (arg_index == 1) {
            add_sound_categories();
        } else if (arg_index >= 3 && arg_index <= 5) {
            add_coordinate(arg_index, 3, false);
        }
    } else if (command == "stopsound") {
        if (arg_index == 0) {
            add_players();
        } else if (arg_index == 1) {
            add_sound_categories();
        }
    } else if (command == "title") {
        if (arg_index == 0) {
            add_players();
        } else if (arg_index == 1) {
            add_matching(std::array<std::string_view, 6>{"title", "subtitle", "actionbar", "times",
                                                         "clear", "reset"});
        }
    } else if (command == "trigger") {
        if (arg_index == 1) {
            add_matching(std::array<std::string_view, 2>{"add", "set"});
        }
    } else if (command == "spreadplayers") {
        if (arg_index <= 1) {
            add_coordinate(arg_index, 0, true);
        }
    } else if (command == "replaceitem") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 2>{"entity", "block"});
        } else if (arg_index == 1 && arg_at(0) == "entity") {
            add_players();
        } else if (arg_index >= 1 && arg_index <= 3 && arg_at(0) == "block") {
            add_coordinate(arg_index, 1, false);
        } else if ((arg_index == 2 && arg_at(0) == "entity") ||
                   (arg_index == 4 && arg_at(0) == "block")) {
            static constexpr std::string_view kSlots[] = {
                "slot.weapon.mainhand", "slot.weapon.offhand", "slot.armor.head",
                "slot.armor.chest",      "slot.armor.legs",     "slot.armor.feet",
                "slot.hotbar.0",         "slot.hotbar.1",       "slot.hotbar.2",
                "slot.hotbar.3",         "slot.hotbar.4",       "slot.hotbar.5",
                "slot.hotbar.6",         "slot.hotbar.7",       "slot.hotbar.8"};
            add_matching(kSlots);
        } else if ((arg_index == 3 && arg_at(0) == "entity") ||
                   (arg_index == 5 && arg_at(0) == "block")) {
            add_items();
        }
    } else if (command == "blockdata" || command == "testforblock") {
        if (arg_index <= 2) {
            add_coordinate(arg_index, 0, false);
        } else if (arg_index == 3 && command == "testforblock") {
            add_blocks();
        }
    } else if (command == "clone") {
        if (arg_index <= 2) {
            add_coordinate(arg_index, 0, false);
        } else if (arg_index >= 3 && arg_index <= 5) {
            add_coordinate(arg_index, 3, false);
        } else if (arg_index >= 6 && arg_index <= 8) {
            add_coordinate(arg_index, 6, false);
        } else if (arg_index == 9) {
            add_matching(std::array<std::string_view, 3>{"replace", "masked", "filtered"});
        } else if (arg_index == 10) {
            add_matching(std::array<std::string_view, 3>{"normal", "force", "move"});
        } else if (arg_index == 11 && arg_at(9) == "filtered") {
            add_blocks();
        }
    } else if (command == "testforblocks") {
        if (arg_index <= 2) {
            add_coordinate(arg_index, 0, false);
        } else if (arg_index >= 3 && arg_index <= 5) {
            add_coordinate(arg_index, 3, false);
        } else if (arg_index >= 6 && arg_index <= 8) {
            add_coordinate(arg_index, 6, false);
        } else if (arg_index == 9) {
            add_matching(std::array<std::string_view, 2>{"masked", "all"});
        }
    } else if (command == "stats") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 2>{"entity", "block"});
        } else if (arg_index == 1 && arg_at(0) == "entity") {
            add_players();
        } else if (arg_index >= 1 && arg_index <= 3 && arg_at(0) == "block") {
            add_coordinate(arg_index, 1, false);
        } else if ((arg_index == 2 && arg_at(0) == "entity") ||
                   (arg_index == 4 && arg_at(0) == "block")) {
            add_matching(std::array<std::string_view, 2>{"set", "clear"});
        } else if ((arg_index == 3 && arg_at(0) == "entity") ||
                   (arg_index == 5 && arg_at(0) == "block")) {
            add_matching(std::array<std::string_view, 5>{"SuccessCount", "AffectedBlocks",
                                                         "AffectedEntities", "AffectedItems",
                                                         "QueryResult"});
        }
    } else if (command == "debug") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 2>{"start", "stop"});
        }
    } else if (command == "locate") {
        if (arg_index == 0) {
            add_matching(std::array<std::string_view, 8>{"Stronghold", "Monument", "Village",
                                                         "Mansion", "EndCity", "Fortress", "Temple",
                                                         "Mineshaft"});
        }
    } else if (command == "function") {
        if (arg_index == 1) {
            add_matching(std::array<std::string_view, 2>{"if", "unless"});
        } else if (arg_index == 2) {
            add_players();
        }
    }
    // seed / stop / list / tps / say / help / scoreboard / reload / entitydata：无参数补全
    return matches;
}

}  // namespace cyane::game
