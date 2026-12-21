#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#include "cyane/core/json_parse.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/nbt.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::loot {

// 1.12.2 原版随机值区间（RandomValueRange 逐行转写）
// generate_int = MathHelper.getInt(rand, floor(min), floor(max))
// generate_float = MathHelper.nextFloat(rand, min, max)
struct RandomValueRange {
    float min{0.0f};
    float max{0.0f};

    constexpr RandomValueRange() noexcept = default;
    constexpr explicit RandomValueRange(float value) noexcept : min(value), max(value) {}
    constexpr RandomValueRange(float lo, float hi) noexcept : min(lo), max(hi) {}

    [[nodiscard]] int generate_int(gen::JavaRandom& rand) const noexcept {
        const int lo = static_cast<int>(std::floor(min));
        const int hi = static_cast<int>(std::floor(max));
        return lo >= hi ? lo : rand.next_int(hi - lo + 1) + lo;
    }

    [[nodiscard]] float generate_float(gen::JavaRandom& rand) const noexcept {
        return rand.next_float() * (max - min) + min;
    }

    [[nodiscard]] bool is_in_range(int value) const noexcept {
        return static_cast<float>(value) <= max && static_cast<float>(value) >= min;
    }
};

// 1.12.2 原版掉落上下文（LootContext 的服务端可用子集）
// 实体/世界对象在 C++ 侧按值语义传递，这里只保留掉落判定真正用到的字段。
struct LootContext {
    float luck{0.0f};
    int looting_modifier{0};   // EntityLivingBase.getLootingModifier
    bool killer_is_player{false};
    bool has_living_killer{false};
    // entity_properties 用：被掉落实体（"this"）的状态
    bool entity_on_fire{false};
};

// 1.12.2 原版掉落条件（LootCondition 的已实现子类，按 tag 分派）
class LootCondition {
public:
    enum class Kind : std::uint8_t {
        RandomChance,
        RandomChanceWithLooting,
        KilledByPlayer,
        EntityOnFire,
        // 未实现的 tag：一律判定失败，绝不当作"恒真"
        Unsupported,
    };

    Kind kind{Kind::RandomChance};
    float chance{0.0f};
    float looting_multiplier{0.0f};
    // KilledByPlayer.inverse：EntityHasProperty 同款取反语义
    bool inverse{false};

    [[nodiscard]] bool test(gen::JavaRandom& rand, const LootContext& ctx) const noexcept {
        switch (kind) {
            case Kind::RandomChance:
                return rand.next_float() < chance;
            case Kind::RandomChanceWithLooting:
                return rand.next_float() < chance + static_cast<float>(ctx.looting_modifier) * looting_multiplier;
            case Kind::KilledByPlayer:
                return ctx.killer_is_player != inverse;
            case Kind::EntityOnFire:
                return ctx.entity_on_fire != inverse;
            case Kind::Unsupported:
                return false;
        }
        return false;
    }
};

// ---- NBT 工具 ----

// NBTTagCompound.merge：other 的每个键——值是 compound 且 target 同键也是 compound 时递归合并，
// 其余一律覆盖（拷贝）。SetNBT.apply 用它把函数的标签并进物品标签。
inline void merge_nbt(nbt::Value& target, const nbt::Value& other) {
    const auto* fields = other.get_if<nbt::Compound>();
    if (fields == nullptr || target.get_if<nbt::Compound>() == nullptr) {
        return;
    }
    for (const auto& [key, value] : *fields) {
        if (value.is(nbt::Tag::compound)) {
            if (auto* existing = target.find_mut(key);
                existing != nullptr && existing->is(nbt::Tag::compound)) {
                merge_nbt(*existing, value);
                continue;
            }
        }
        target.set(key, value);
    }
}

namespace detail {

// ---- JSON → NBT ----
// set_nbt 的 "tag" 写成 JSON 对象/数组时的扩展路径（vanilla 只接受 SNBT 字符串）：
// number → i32（能精确表示的整数）或 f64，string → string，bool → byte，object → compound，
// array → list。NBT 表示不了 null 与异构列表，返回 nullopt。
[[nodiscard]] inline std::optional<nbt::Value> json_to_nbt(const core::JsonValue& json) {
    switch (json.type()) {
        case core::JsonValue::Type::Bool:
            return nbt::make_i8(static_cast<std::int8_t>(json.as_bool() ? 1 : 0));
        case core::JsonValue::Type::Number: {
            const double number = json.as_number();
            if (std::trunc(number) == number && number >= -2147483648.0 && number <= 2147483647.0) {
                return nbt::make_i32(static_cast<std::int32_t>(number));
            }
            return nbt::make_f64(number);
        }
        case core::JsonValue::Type::String:
            return nbt::make_string(std::string{json.as_string()});
        case core::JsonValue::Type::Object: {
            auto compound = nbt::make_compound({});
            for (const auto& [key, value] : json.as_object()) {
                auto converted = json_to_nbt(value);
                if (!converted) {
                    return std::nullopt;
                }
                compound.set(key, std::move(*converted));
            }
            return compound;
        }
        case core::JsonValue::Type::Array: {
            nbt::List items;
            items.reserve(json.as_array().size());
            std::optional<nbt::Tag> element_type;
            for (const auto& value : json.as_array()) {
                auto converted = json_to_nbt(value);
                if (!converted) {
                    return std::nullopt;
                }
                if (!element_type) {
                    element_type = converted->type;
                } else if (*element_type != converted->type) {
                    return std::nullopt;  // NBT 列表必须同构
                }
                items.push_back(std::move(*converted));
            }
            return nbt::make_list(std::move(items));
        }
        case core::JsonValue::Type::Null:
            break;
    }
    return std::nullopt;
}

// ---- SNBT → NBT（1.12.2 JsonToNBT 逐行转写）----

[[nodiscard]] constexpr bool snbt_is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

[[nodiscard]] constexpr char snbt_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// Character.isWhitespace 的 ASCII 部分（\t \n \v \f \r、0x1C-0x1F 与空格）
[[nodiscard]] constexpr bool snbt_is_whitespace(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return (u >= 0x09 && u <= 0x0D) || (u >= 0x1C && u <= 0x1F) || u == 0x20;
}

// JsonToNBT.isAllowedInKey：0-9 A-Z a-z _ - . +
[[nodiscard]] constexpr bool snbt_allowed_in_key(char c) noexcept {
    return snbt_is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' ||
           c == '.' || c == '+';
}

[[nodiscard]] constexpr bool snbt_iequals(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (snbt_lower(lhs[i]) != snbt_lower(rhs[i])) {
            return false;
        }
    }
    return true;
}

// [-+]?(?:0|[1-9][0-9]*)<suffix>；suffix == '\0' 即 INT_PATTERN（无后缀）
[[nodiscard]] constexpr bool snbt_match_integer(std::string_view text, char suffix,
                                                std::string_view& number) noexcept {
    std::size_t i = 0;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
        ++i;
    }
    const std::size_t begin = i;
    if (i < text.size() && text[i] == '0') {
        ++i;
    } else if (i < text.size() && text[i] >= '1' && text[i] <= '9') {
        while (i < text.size() && snbt_is_digit(text[i])) {
            ++i;
        }
    } else {
        return false;
    }
    if (i < text.size() && snbt_is_digit(text[i])) {
        return false;  // 整数字面量不允许前导零
    }
    if (suffix == '\0') {
        if (i != text.size()) {
            return false;
        }
    } else if (i + 1 != text.size() || snbt_lower(text[i]) != suffix) {
        return false;
    }
    number = text.substr(begin, i - begin);
    return true;
}

// [-+]?(?:[0-9]+[.]?|[0-9]*[.][0-9]+)(?:e[-+]?[0-9]+)?<suffix>；
// dot_required 对应 DOUBLE_PATTERN_NOSUFFIX 的第一支 [0-9]+[.]（点必须出现）
[[nodiscard]] constexpr bool snbt_match_float(std::string_view text, bool dot_required, char suffix,
                                              std::string_view& number) noexcept {
    std::size_t i = 0;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
        ++i;
    }
    const std::size_t begin = i;
    std::size_t int_digits = 0;
    while (i < text.size() && snbt_is_digit(text[i])) {
        ++i;
        ++int_digits;
    }
    std::size_t frac_digits = 0;
    bool dot = false;
    if (i < text.size() && text[i] == '.') {
        dot = true;
        ++i;
        while (i < text.size() && snbt_is_digit(text[i])) {
            ++i;
            ++frac_digits;
        }
    }
    if (!dot) {
        if (dot_required || int_digits == 0) {
            return false;
        }
    } else if (int_digits + frac_digits == 0) {
        return false;
    }
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
            ++j;
        }
        const std::size_t exp_begin = j;
        while (j < text.size() && snbt_is_digit(text[j])) {
            ++j;
        }
        if (j == exp_begin) {
            return false;
        }
        i = j;
    }
    if (suffix == '\0') {
        if (i != text.size()) {
            return false;
        }
    } else if (i + 1 != text.size() || snbt_lower(text[i]) != suffix) {
        return false;
    }
    number = text.substr(begin, i - begin);
    return true;
}

template <typename T>
[[nodiscard]] bool snbt_parse_integer(std::string_view text, T& out) noexcept {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);  // from_chars 不接受前导 '+'，Java parseXxx 接受
    }
    const auto* first = text.data();
    const auto* last = first + text.size();
    const auto result = std::from_chars(first, last, out);
    return result.ec == std::errc{} && result.ptr == last;
}

template <typename T>
[[nodiscard]] bool snbt_parse_real(std::string_view text, T& out) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    const auto* first = text.data();
    const auto* last = first + text.size();
    const auto result = std::from_chars(first, last, out);
    if (result.ec == std::errc{} && result.ptr == last) {
        return true;
    }
    if (result.ec != std::errc::result_out_of_range) {
        return false;  // NumberFormatException → 回落成 String
    }
    // Java parseFloat / parseDouble：溢出给 Infinity、下溢给 0，不抛异常
    const std::string copy{text};
    if constexpr (std::is_same_v<T, float>) {
        out = std::strtof(copy.c_str(), nullptr);
    } else {
        out = std::strtod(copy.c_str(), nullptr);
    }
    return true;
}

// JsonToNBT.type：FLOAT → BYTE → LONG → SHORT → INT → DOUBLE → DOUBLE_NOSUFFIX → true/false → String。
// 匹配到模式但数值溢出（Java 抛 NumberFormatException）同样回落成 String。
[[nodiscard]] inline nbt::Value snbt_typed_value(std::string_view text) {
    std::string_view number;
    if (snbt_match_float(text, false, 'f', number)) {
        if (float value = 0.0f; snbt_parse_real(number, value)) {
            return nbt::make_f32(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_integer(text, 'b', number)) {
        if (std::int8_t value = 0; snbt_parse_integer(number, value)) {
            return nbt::make_i8(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_integer(text, 'l', number)) {
        if (std::int64_t value = 0; snbt_parse_integer(number, value)) {
            return nbt::make_i64(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_integer(text, 's', number)) {
        if (std::int16_t value = 0; snbt_parse_integer(number, value)) {
            return nbt::make_i16(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_integer(text, '\0', number)) {
        if (std::int32_t value = 0; snbt_parse_integer(number, value)) {
            return nbt::make_i32(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_float(text, false, 'd', number)) {
        if (double value = 0.0; snbt_parse_real(number, value)) {
            return nbt::make_f64(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_match_float(text, true, '\0', number)) {
        if (double value = 0.0; snbt_parse_real(number, value)) {
            return nbt::make_f64(value);
        }
        return nbt::make_string(std::string{text});
    }
    if (snbt_iequals(text, "true")) {
        return nbt::make_i8(static_cast<std::int8_t>(1));
    }
    if (snbt_iequals(text, "false")) {
        return nbt::make_i8(static_cast<std::int8_t>(0));
    }
    return nbt::make_string(std::string{text});
}

class SnbtReader {
public:
    explicit SnbtReader(std::string_view text) noexcept : text_{text} {}

    // JsonToNBT.readSingleStruct：根必须是 struct，其后不得有多余数据
    [[nodiscard]] std::optional<nbt::Value> read_single_struct() {
        auto compound = read_struct();
        if (!compound) {
            return std::nullopt;
        }
        skip_whitespace();
        if (can_read()) {
            return std::nullopt;  // Trailing data found
        }
        return compound;
    }

private:
    [[nodiscard]] bool can_read(std::size_t ahead = 0) const noexcept {
        return cursor_ + ahead < text_.size();
    }
    [[nodiscard]] char peek(std::size_t ahead = 0) const noexcept {
        return can_read(ahead) ? text_[cursor_ + ahead] : '\0';
    }
    [[nodiscard]] char pop() noexcept { return text_[cursor_++]; }

    void skip_whitespace() noexcept {
        while (can_read() && snbt_is_whitespace(peek())) {
            ++cursor_;
        }
    }

    [[nodiscard]] bool expect(char expected) noexcept {
        skip_whitespace();
        if (!can_read() || peek() != expected) {
            return false;
        }
        ++cursor_;
        return true;
    }

    [[nodiscard]] bool has_element_separator() noexcept {
        skip_whitespace();
        if (!can_read() || peek() != ',') {
            return false;
        }
        ++cursor_;
        skip_whitespace();
        return true;
    }

    [[nodiscard]] std::string read_string() {
        const std::size_t begin = cursor_;
        while (can_read() && snbt_allowed_in_key(peek())) {
            ++cursor_;
        }
        return std::string{text_.substr(begin, cursor_ - begin)};
    }

    [[nodiscard]] std::optional<std::string> read_quoted_string() {
        const std::size_t begin = ++cursor_;  // 跳过起始引号
        std::optional<std::string> builder;
        bool escaping = false;
        while (can_read()) {
            const char c = pop();
            if (escaping) {
                if (c != '\\' && c != '"') {
                    return std::nullopt;  // Invalid escape
                }
                escaping = false;
            } else if (c == '\\') {
                escaping = true;
                if (!builder) {
                    builder = std::string{text_.substr(begin, cursor_ - 1 - begin)};
                }
                continue;
            } else if (c == '"') {
                if (builder) {
                    return std::move(*builder);
                }
                return std::string{text_.substr(begin, cursor_ - 1 - begin)};
            }
            if (builder) {
                builder->push_back(c);
            }
        }
        return std::nullopt;  // Missing termination quote
    }

    [[nodiscard]] std::optional<std::string> read_key() {
        skip_whitespace();
        if (!can_read()) {
            return std::nullopt;  // Expected key
        }
        if (peek() == '"') {
            return read_quoted_string();
        }
        return read_string();
    }

    [[nodiscard]] std::optional<nbt::Value> read_typed_value() {
        skip_whitespace();
        if (peek() == '"') {
            auto text = read_quoted_string();
            if (!text) {
                return std::nullopt;
            }
            return nbt::make_string(std::move(*text));
        }
        const auto text = read_string();
        if (text.empty()) {
            return std::nullopt;  // Expected value
        }
        return snbt_typed_value(text);
    }

    [[nodiscard]] std::optional<nbt::Value> read_value() {
        skip_whitespace();
        if (!can_read()) {
            return std::nullopt;  // Expected value
        }
        const char c = peek();
        if (c == '{') {
            return read_struct();
        }
        if (c == '[') {
            return read_list();
        }
        return read_typed_value();
    }

    [[nodiscard]] std::optional<nbt::Value> read_struct() {
        if (!expect('{')) {
            return std::nullopt;
        }
        auto compound = nbt::make_compound({});
        skip_whitespace();
        while (can_read() && peek() != '}') {
            auto key = read_key();
            if (!key || key->empty()) {
                return std::nullopt;  // Expected (non-empty) key
            }
            if (!expect(':')) {
                return std::nullopt;
            }
            auto value = read_value();
            if (!value) {
                return std::nullopt;
            }
            compound.set(*key, std::move(*value));  // NBTTagCompound.setTag：同键覆盖
            if (!has_element_separator()) {
                break;
            }
            if (!can_read()) {
                return std::nullopt;  // Expected key
            }
        }
        if (!expect('}')) {
            return std::nullopt;
        }
        return compound;
    }

    // JsonToNBT.readList：[X; 形式（且第二字符不是引号）是数组标签
    [[nodiscard]] std::optional<nbt::Value> read_list() {
        if (can_read(2) && peek(1) != '"' && peek(2) == ';') {
            return read_array_tag();
        }
        return read_list_tag();
    }

    [[nodiscard]] std::optional<nbt::Value> read_list_tag() {
        if (!expect('[')) {
            return std::nullopt;
        }
        skip_whitespace();
        if (!can_read()) {
            return std::nullopt;  // Expected value
        }
        nbt::List items;
        std::optional<nbt::Tag> element_type;
        while (peek() != ']') {
            auto value = read_value();
            if (!value) {
                return std::nullopt;
            }
            if (!element_type) {
                element_type = value->type;
            } else if (*element_type != value->type) {
                return std::nullopt;  // Unable to insert X into ListTag of type Y
            }
            items.push_back(std::move(*value));
            if (!has_element_separator()) {
                break;
            }
            if (!can_read()) {
                return std::nullopt;  // Expected value
            }
        }
        if (!expect(']')) {
            return std::nullopt;
        }
        return nbt::make_list(std::move(items));
    }

    [[nodiscard]] std::optional<nbt::Value> read_array_tag() {
        if (!expect('[')) {
            return std::nullopt;
        }
        const char kind = pop();
        static_cast<void>(pop());  // ';'
        skip_whitespace();
        if (!can_read()) {
            return std::nullopt;  // Expected value
        }
        switch (kind) {
            case 'B':
                return read_array<std::int8_t>(nbt::Tag::i8, [](std::vector<std::int8_t> values) {
                    Bytes raw;
                    raw.reserve(values.size());
                    for (const auto v : values) {
                        raw.push_back(static_cast<std::byte>(v));
                    }
                    return nbt::make_byte_array(std::move(raw));
                });
            case 'L':
                return read_array<std::int64_t>(nbt::Tag::i64, [](std::vector<std::int64_t> values) {
                    return nbt::make_long_array(std::move(values));
                });
            case 'I':
                return read_array<std::int32_t>(nbt::Tag::i32, [](std::vector<std::int32_t> values) {
                    return nbt::make_int_array(std::move(values));
                });
            default:
                return std::nullopt;  // Invalid array type
        }
    }

    template <typename T, typename Make>
    [[nodiscard]] std::optional<nbt::Value> read_array(nbt::Tag element_tag, Make&& make) {
        std::vector<T> values;
        while (true) {
            if (peek() != ']') {
                auto value = read_value();
                if (!value || value->type != element_tag) {
                    return std::nullopt;  // Unable to insert X into <array>
                }
                const auto* raw = value->get_if<T>();
                if (raw == nullptr) {
                    return std::nullopt;
                }
                values.push_back(*raw);
                if (has_element_separator()) {
                    if (!can_read()) {
                        return std::nullopt;  // Expected value
                    }
                    continue;
                }
            }
            if (!expect(']')) {
                return std::nullopt;
            }
            return make(std::move(values));
        }
    }

    std::string_view text_;
    std::size_t cursor_{0};
};

// vanilla SetNBT.Serializer.deserialize 用的正是 JsonToNBT.getTagFromJson
[[nodiscard]] inline std::optional<nbt::Value> snbt_to_nbt(std::string_view text) {
    SnbtReader reader{text};
    return reader.read_single_struct();
}

}  // namespace detail

// 1.12.2 原版掉落函数（LootFunction 的已实现子类）
class LootFunction {
public:
    enum class Kind : std::uint8_t {
        SetCount,       // set_count
        SetData,        // set_data：直接写 metadata
        SetDamage,      // set_damage：按比例产生磨损（floor((1-x) * maxDamage)）
        LootingEnchant, // looting_enchant
        Smelt,          // furnace_smelt：掉落物替换为熔炼产物
        EnchantRandomly,    // enchant_randomly
        EnchantWithLevels,  // enchant_with_levels
        SetNbt,         // set_nbt：把函数的 NBTTagCompound 并进物品标签
        Noop,           // 已识别但依赖未实现的子系统（属性修饰符）
    };

    Kind kind{Kind::SetCount};
    RandomValueRange count{1.0f};
    int limit{0};
    std::int16_t smelt_result{-1};  // Smelt 用：加载期由熔炉配方解析出的产物 id
    std::vector<std::int8_t> enchantments;  // EnchantRandomly 的白名单（空 = 任意）
    std::vector<LootCondition> conditions;
    world::nbt::Value nbt{world::nbt::Tag::compound, world::nbt::Compound{}};  // SetNbt 用

    // apply：对齐 vanilla 各 LootFunction.apply
    void apply(item::ItemStack& stack, gen::JavaRandom& rand, const LootContext& ctx) const noexcept {
        switch (kind) {
            case Kind::SetCount: {
                // SetCount 不截断到 64；超过堆叠上限由调用方拆堆（LootEntryItem 同）
                const int value = count.generate_int(rand);
                stack.count = static_cast<std::uint8_t>(value < 0 ? 0 : (value > 255 ? 255 : value));
                break;
            }
            case Kind::SetData:
                stack.damage = static_cast<std::int16_t>(count.generate_int(rand));
                break;
            case Kind::SetDamage: {
                // SetDamage.apply：f = 1 - generateFloat；damage = floor(f * maxDamage)
                const int max = item::max_damage(stack.id);
                if (max <= 0) break;  // 不可损坏物品原样返回
                const float f = 1.0f - count.generate_float(rand);
                stack.damage = static_cast<std::int16_t>(std::floor(f * static_cast<float>(max)));
                break;
            }
            case Kind::EnchantRandomly: {
                // EnchantRandomly.apply：空书也吃任意附魔；选中后等级在
                // [minLevel, maxLevel] 里随机，书本转成附魔书(403)
                std::int32_t chosen = -1;
                if (!enchantments.empty()) {
                    chosen = enchantments[static_cast<std::size_t>(
                        rand.next_int(static_cast<int>(enchantments.size())))];
                } else {
                    std::vector<std::int8_t> candidates;
                    candidates.reserve(item::enchant::kEnchantments.size());
                    const bool book = item::enchant::is_book(stack.id);
                    for (const auto& def : item::enchant::kEnchantments) {
                        if (book || item::enchant::can_apply_at_table(def.id, stack.id)) {
                            candidates.push_back(def.id);
                        }
                    }
                    if (candidates.empty()) {
                        break;
                    }
                    chosen = candidates[static_cast<std::size_t>(
                        rand.next_int(static_cast<int>(candidates.size())))];
                }
                const auto* def = item::enchant::find_def(static_cast<std::int8_t>(chosen));
                if (def == nullptr) {
                    break;
                }
                const auto level = rand.next_int(def->max_level) + 1;
                if (item::enchant::is_book(stack.id)) {
                    stack.id = item::kEnchantedBookItem;
                }
                append_enchantment(stack, static_cast<std::int8_t>(chosen),
                                   static_cast<std::int8_t>(level));
                break;
            }
            case Kind::EnchantWithLevels: {
                // EnchantmentHelper.addRandomEnchantment(rand, stack, randomLevel.generateInt(rand), isTreasure)
                const auto list =
                    item::enchant::build_enchantment_list(rand, stack.id, count.generate_int(rand), limit != 0);
                for (const auto& data : list) {
                    append_enchantment(stack, data.id, data.level);
                }
                break;
            }
            case Kind::SetNbt: {
                // SetNBT.apply：物品没有标签 → tag.copy()；否则 NBTTagCompound.merge
                if (const auto* existing = item::tag_compound(stack); existing != nullptr) {
                    auto merged = *existing;
                    merge_nbt(merged, nbt);
                    item::set_tag_compound(stack, std::move(merged));
                } else {
                    item::set_tag_compound(stack, nbt);
                }
                break;
            }
            case Kind::Noop:
                break;
            case Kind::Smelt: {
                // vanilla Smelt.apply：换成熔炼产物并保留数量；无配方则原样返回
                if (smelt_result >= 0) {
                    stack.id = smelt_result;
                    stack.damage = 0;
                }
                break;
            }
            case Kind::LootingEnchant: {
                if (!ctx.has_living_killer) break;
                if (ctx.looting_modifier == 0) break;
                const float amount = static_cast<float>(ctx.looting_modifier) * count.generate_float(rand);
                const int grown = static_cast<int>(stack.count) + static_cast<int>(std::lround(amount));
                stack.count = static_cast<std::uint8_t>(grown < 0 ? 0 : (grown > 255 ? 255 : grown));
                if (limit != 0 && stack.count > limit) {
                    stack.count = static_cast<std::uint8_t>(limit);
                }
                break;
            }
        }
    }
};

[[nodiscard]] inline bool test_all_conditions(const std::vector<LootCondition>& conditions,
                                              gen::JavaRandom& rand, const LootContext& ctx) noexcept {
    for (const auto& condition : conditions) {
        if (!condition.test(rand, ctx)) return false;
    }
    return true;
}

}  // namespace cyane::world::loot
