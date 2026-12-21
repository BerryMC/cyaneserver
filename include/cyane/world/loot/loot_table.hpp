#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <fstream>
#include <functional>
#include <sstream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "cyane/core/json_parse.hpp"
#include "cyane/core/log.hpp"
#include "cyane/item/enchant_random.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/world/loot/loot_types.hpp"
#include "cyane/world/noise.hpp"

namespace cyane::world::loot {

// 物品名 → 物品 id 的解析器由调用方提供（服务端接入自己的注册表；不在此处内置任何名表）
using ItemResolver = std::function<std::optional<std::int16_t>(std::string_view name)>;

// 熔炉配方解析器（furnace_smelt 用）：输入物品 id → 产物物品 id
using SmeltResolver = std::function<std::optional<std::int16_t>(std::int16_t input_item_id)>;

// 条件/函数名注册表（对齐 vanilla LootConditionManager / LootFunctionManager 的 name→serializer 表）
class LootRegistries {
public:
    using ConditionFactory = std::function<std::optional<LootCondition>(const core::JsonValue&)>;
    using FunctionFactory = std::function<std::optional<LootFunction>(const core::JsonValue&)>;

    bool add_condition(std::string name, ConditionFactory factory) {
        return conditions_.emplace(std::move(name), std::move(factory)).second;
    }

    bool add_function(std::string name, FunctionFactory factory) {
        return functions_.emplace(std::move(name), std::move(factory)).second;
    }

    [[nodiscard]] const ConditionFactory* find_condition(std::string_view name) const noexcept {
        const auto it = conditions_.find(std::string{name});
        return it == conditions_.end() ? nullptr : &it->second;
    }

    [[nodiscard]] const FunctionFactory* find_function(std::string_view name) const noexcept {
        const auto it = functions_.find(std::string{name});
        return it == functions_.end() ? nullptr : &it->second;
    }

private:
    std::unordered_map<std::string, ConditionFactory> conditions_;
    std::unordered_map<std::string, FunctionFactory> functions_;
};

// 1.12.2 原版掉落条目（LootEntry / LootEntryItem / LootEntryTable / LootEntryEmpty）
class LootEntry {
public:
    enum class Type : std::uint8_t { Item, Table, Empty };

    Type type{Type::Empty};
    int weight{1};
    int quality{0};
    std::int16_t item_id{-1};
    std::string table_name;                      // type==Table 时生效
    std::vector<LootFunction> functions;         // type==Item 时生效
    std::vector<LootCondition> conditions;

    // LootEntry.getEffectiveWeight(luck)
    [[nodiscard]] int effective_weight(float luck) const noexcept {
        const int value = static_cast<int>(static_cast<float>(weight) + static_cast<float>(quality) * luck);
        return value < 0 ? 0 : value;
    }
};

// 1.12.2 原版掉落池（LootPool）
class LootPool {
public:
    std::vector<LootEntry> entries;
    std::vector<LootCondition> conditions;
    RandomValueRange rolls{1.0f};
    RandomValueRange bonus_rolls{0.0f};
    std::string name;

    void generate_loot(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                       const LootContext& ctx, class LootTableManager& manager) const;

private:
    void create_loot_roll(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                          const LootContext& ctx, class LootTableManager& manager) const;
};

// 1.12.2 原版掉落表（LootTable）
// 自引用保护：vanilla 用 context.addLootTable 去重，这里用 active_tables 集合等价实现。
class LootTable {
public:
    std::string name;
    std::vector<LootPool> pools;

    void generate_loot(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                       const LootContext& ctx, class LootTableManager& manager) const;

    // vanilla LootTable.generateLootForPools
    void generate_loot_for_pools(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                                 const LootContext& ctx, class LootTableManager& manager) const;

    // 从 loot table JSON 加载；解析失败返回 false（对齐 LootTable.Serializer）
    bool load(const core::JsonValue& json, const ItemResolver& resolver,
              const class LootRegistries& registries, const SmeltResolver& smelt);
};

namespace detail {
[[nodiscard]] inline LootRegistries make_default_registries(const SmeltResolver& smelt);
}  // namespace detail

// 1.12.2 原版掉落表管理器（LootTableManager）
class LootTableManager {
public:
    explicit LootTableManager(ItemResolver resolver, SmeltResolver smelt = {});

    // 注册一张表；name 形如 "minecraft:chests/simple_dungeon"
    bool add_table(std::string name, const core::JsonValue& json) {
        LootTable table;
        table.name = name;
        if (!table.load(json, resolver_, registries_, smelt_)) return false;
        tables_[std::move(name)] = std::move(table);
        return true;
    }

    // 从 JSON 文本直接注册
    bool add_table_json(std::string name, std::string_view json_text) {
        const auto parsed = core::JsonValue::parse(json_text);
        if (!parsed) return false;
        return add_table(std::move(name), *parsed);
    }

    [[nodiscard]] const LootTable* find(std::string_view name) const noexcept {
        const auto it = tables_.find(std::string{name});
        return it == tables_.end() ? nullptr : &it->second;
    }

    // 生成掉落；表不存在时返回空
    [[nodiscard]] std::vector<item::ItemStack> generate(std::string_view name, gen::JavaRandom& rand,
                                                        LootContext ctx) {
        std::vector<item::ItemStack> out;
        if (const auto* table = find(name)) {
            table->generate_loot(out, rand, ctx, *this);
        }
        return out;
    }

    [[nodiscard]] std::size_t size() const noexcept { return tables_.size(); }

    // 载入一个 loot_tables 目录（vanilla LootTableManager.loadLootTables）：
    // 表名 = prefix + 相对路径（去掉 .json），如 prefix="minecraft:" → "minecraft:chests/simple_dungeon"
    [[nodiscard]] std::size_t load_directory(const std::filesystem::path& root, std::string_view prefix = "minecraft:") {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec)) return 0;
        std::size_t loaded = 0;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root, ec)) {
            if (ec) break;
            if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
            std::ifstream stream{entry.path()};
            if (!stream) continue;
            std::stringstream buffer;
            buffer << stream.rdbuf();
            auto relative = std::filesystem::relative(entry.path(), root, ec);
            if (ec) continue;
            auto name = std::string{prefix};
            name += relative.replace_extension().generic_string();
            if (add_table_json(std::move(name), buffer.str())) ++loaded;
        }
        return loaded;
    }

    // 递归保护（vanilla LootContext.addLootTable / removeLootTable）
    [[nodiscard]] bool add_active_table(const std::string& name) { return active_tables_.insert(name).second; }
    void remove_active_table(const std::string& name) { active_tables_.erase(name); }

private:
    ItemResolver resolver_;
    SmeltResolver smelt_;
    LootRegistries registries_;
    std::unordered_map<std::string, LootTable> tables_;
    std::unordered_set<std::string> active_tables_;
};

// ---- LootPool 实现（依赖 LootTableManager，故定义在后面）----

inline void LootPool::create_loot_roll(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                                       const LootContext& ctx, LootTableManager& manager) const {
    // 先筛出满足条件的条目并累加有效权重（vanilla 第一轮循环）
    std::vector<const LootEntry*> candidates;
    int total_weight = 0;
    for (const auto& entry : entries) {
        if (!test_all_conditions(entry.conditions, rand, ctx)) continue;
        const int weight = entry.effective_weight(ctx.luck);
        if (weight > 0) {
            candidates.push_back(&entry);
            total_weight += weight;
        }
    }
    if (total_weight == 0 || candidates.empty()) return;

    // 加权随机（vanilla 第二轮循环）
    int pick = rand.next_int(total_weight);
    for (const auto* entry : candidates) {
        pick -= entry->effective_weight(ctx.luck);
        if (pick < 0) {
            switch (entry->type) {
                case LootEntry::Type::Empty:
                    break;
                case LootEntry::Type::Table: {
                    if (const auto* nested = manager.find(entry->table_name)) {
                        if (manager.add_active_table(entry->table_name)) {
                            nested->generate_loot(out, rand, ctx, manager);
                            manager.remove_active_table(entry->table_name);
                        }
                    }
                    break;
                }
                case LootEntry::Type::Item: {
                    item::ItemStack stack{entry->item_id, 1, 0};
                    for (const auto& function : entry->functions) {
                        if (!test_all_conditions(function.conditions, rand, ctx)) continue;
                        function.apply(stack, rand, ctx);
                    }
                    // LootEntryItem 按堆叠上限拆堆：set_count 允许超过 64
                    while (!stack.empty()) {
                        item::ItemStack chunk = stack;
                        const auto take = static_cast<std::uint8_t>(
                            std::min<int>(stack.count, static_cast<int>(item::kMaxStack)));
                        chunk.count = take;
                        stack.count = static_cast<std::uint8_t>(stack.count - take);
                        out.push_back(chunk);
                    }
                    break;
                }
            }
            return;
        }
    }
}

inline void LootPool::generate_loot(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                                    const LootContext& ctx, LootTableManager& manager) const {
    if (!test_all_conditions(conditions, rand, ctx)) return;
    const int count = rolls.generate_int(rand) +
                      static_cast<int>(std::floor(bonus_rolls.generate_float(rand) * ctx.luck));
    for (int i = 0; i < count; ++i) {
        create_loot_roll(out, rand, ctx, manager);
    }
}

// ---- LootTableManager 构造（需 registries 工厂已定义）----

inline LootTableManager::LootTableManager(ItemResolver resolver, SmeltResolver smelt)
    : resolver_(std::move(resolver)),
      smelt_(std::move(smelt)),
      registries_(detail::make_default_registries(smelt_)) {}

// ---- LootTable 实现 ----

inline void LootTable::generate_loot(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                                     const LootContext& ctx, LootTableManager& manager) const {
    if (!manager.add_active_table(name)) return; // 自引用保护
    generate_loot_for_pools(out, rand, ctx, manager);
    manager.remove_active_table(name);
}

inline void LootTable::generate_loot_for_pools(std::vector<item::ItemStack>& out, gen::JavaRandom& rand,
                                               const LootContext& ctx, LootTableManager& manager) const {
    for (const auto& pool : pools) {
        pool.generate_loot(out, rand, ctx, manager);
    }
}

// ---- 容器填充（vanilla LootTable.fillInventory / shuffleItems）----

// Collections.shuffle(list, rand)：i 从 size 递减到 2，swap(i-1, nextInt(i))
template <typename T>
inline void shuffle_with_java_random(std::vector<T>& list, gen::JavaRandom& rand) {
    for (auto i = static_cast<int>(list.size()); i > 1; --i) {
        const int j = rand.next_int(i);
        std::swap(list[static_cast<std::size_t>(i - 1)], list[static_cast<std::size_t>(j)]);
    }
}

// LootTable.shuffleItems：把数量 > 1 的堆随机拆开，直到件数不超过可用槽位
inline void shuffle_items(std::vector<item::ItemStack>& stacks, int slots, gen::JavaRandom& rand) {
    std::vector<item::ItemStack> split;
    std::erase_if(stacks, [&split](const item::ItemStack& stack) {
        if (stack.count > 1) {
            split.push_back(stack);
            return true;
        }
        return false;
    });
    slots -= static_cast<int>(stacks.size());
    while (slots > 0 && !split.empty()) {
        const auto pick = static_cast<std::size_t>(rand.next_int(static_cast<int>(split.size())));
        item::ItemStack& stack = split[pick];
        // nextInt(1, count/2)：count/2 可能为 1，此时取 1
        const int half = stack.count / 2;
        const int take = half < 1 ? 1 : rand.next_int(half) + 1;
        item::ItemStack half_stack = stack;
        half_stack.count = static_cast<std::uint8_t>(take);
        stack.count = static_cast<std::uint8_t>(stack.count - take);
        const bool keep_rest = stack.count > 1 && rand.next_boolean();
        if (!keep_rest) {
            stacks.push_back(stack);
        } else {
            split.push_back(stack);
        }
        split.erase(split.begin() + static_cast<std::ptrdiff_t>(pick));
        if (half_stack.count > 1 && rand.next_boolean()) {
            split.push_back(half_stack);
        } else {
            stacks.push_back(half_stack);
        }
    }
    stacks.insert(stacks.end(), split.begin(), split.end());
    shuffle_with_java_random(stacks, rand);
}

// LootTable.fillInventory：把掉落表内容塞进容器的空槽位。
// slots 是要填充的容器（Chest 为 27 格），会在原地写入。
inline void fill_inventory(const LootTable& table, std::vector<item::ItemStack>& slots,
                           gen::JavaRandom& rand, const LootContext& ctx,
                           LootTableManager& manager) {
    std::vector<item::ItemStack> items;
    table.generate_loot(items, rand, ctx, manager);
    std::vector<std::size_t> empty;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].empty()) {
            empty.push_back(i);
        }
    }
    shuffle_with_java_random(empty, rand);
    shuffle_items(items, static_cast<int>(empty.size()), rand);
    for (const auto& stack : items) {
        if (empty.empty()) {
            return;  // vanilla: "Tried to over-fill a container"
        }
        const auto index = empty.back();
        empty.pop_back();
        slots[index] = stack;
    }
}

// ---- JSON 反序列化（对齐 vanilla Serializer.deserialize）----

namespace detail {

// RandomValueRange：对象 {min,max} 或裸数字
[[nodiscard]] inline RandomValueRange read_range(const core::JsonValue& value) {
    if (value.is_number()) {
        return RandomValueRange{static_cast<float>(value.as_number())};
    }
    return RandomValueRange{static_cast<float>(value.get_number("min", 0.0)),
                            static_cast<float>(value.get_number("max", 0.0))};
}

[[nodiscard]] inline std::vector<LootCondition> read_conditions(const core::JsonValue& owner,
                                                               const LootRegistries& registries) {
    std::vector<LootCondition> out;
    const auto* array = owner.get_array("conditions");
    if (array == nullptr) return out;

    for (const auto& item : *array) {
        const auto tag = item.get_string("condition");
        const auto* factory = registries.find_condition(tag);
        if (factory == nullptr) {
            // 原版 LootConditionManager 对未知条件抛异常、整表降级 EMPTY。
            // 这里退一步：保留一个恒假条件，至少不会把"未知"当成"满足"。
            log::error("loot: unsupported condition '{}' — treated as never-true", tag);
            LootCondition never;
            never.kind = LootCondition::Kind::Unsupported;
            out.push_back(std::move(never));
            continue;
        }
        if (auto condition = (*factory)(item)) out.push_back(std::move(*condition));
    }
    return out;
}

[[nodiscard]] inline std::vector<LootFunction> read_functions(const core::JsonValue& owner,
                                                             const LootRegistries& registries) {
    std::vector<LootFunction> out;
    const auto* array = owner.get_array("functions");
    if (array == nullptr) return out;

    for (const auto& item : *array) {
        const auto tag = item.get_string("function");
        const auto* factory = registries.find_function(tag);
        if (factory == nullptr) continue;
        auto function = (*factory)(item);
        if (!function) continue;
        function->conditions = read_conditions(item, registries);
        out.push_back(std::move(*function));
    }
    return out;
}

// 内置条件/函数注册（对齐 vanilla 静态初始化里的 registerCondition/registerFunction）
[[nodiscard]] inline LootRegistries make_default_registries(const SmeltResolver& smelt) {
    LootRegistries registries;

    registries.add_condition("random_chance", [](const core::JsonValue& json) -> std::optional<LootCondition> {
        LootCondition condition;
        condition.kind = LootCondition::Kind::RandomChance;
        condition.chance = static_cast<float>(json.get_number("chance", 0.0));
        return condition;
    });

    registries.add_condition("random_chance_with_looting", [](const core::JsonValue& json) -> std::optional<LootCondition> {
        LootCondition condition;
        condition.kind = LootCondition::Kind::RandomChanceWithLooting;
        condition.chance = static_cast<float>(json.get_number("chance", 0.0));
        condition.looting_multiplier = static_cast<float>(json.get_number("looting_multiplier", 0.0));
        return condition;
    });

    registries.add_condition("killed_by_player", [](const core::JsonValue& json) -> std::optional<LootCondition> {
        LootCondition condition;
        condition.kind = LootCondition::Kind::KilledByPlayer;
        condition.inverse = json.get_bool("inverse", false);
        return condition;
    });

    // entity_properties：当前只支持 {"entity":"this","properties":{"on_fire":bool}}，
    // 其余属性同样按"未实现 → 恒假"处理，避免误判。
    registries.add_condition("entity_properties", [](const core::JsonValue& json) -> std::optional<LootCondition> {
        const auto entity = json.get_string("entity", "this");
        const auto* properties = json.find("properties");
        LootCondition condition;
        if (entity != "this" || properties == nullptr || !properties->is_object()) {
            condition.kind = LootCondition::Kind::Unsupported;
            return condition;
        }
        bool saw_on_fire = false;
        for (const auto& [key, value] : properties->as_object()) {
            if (key == "on_fire") {
                condition.kind = LootCondition::Kind::EntityOnFire;
                condition.inverse = !value.get_bool("", true);
                saw_on_fire = true;
            } else {
                log::error("loot: unsupported entity property '{}' — treated as never-true", key);
                condition.kind = LootCondition::Kind::Unsupported;
                return condition;
            }
        }
        if (!saw_on_fire) condition.kind = LootCondition::Kind::Unsupported;
        return condition;
    });

    registries.add_function("set_count", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        const auto* count = json.find("count");
        if (count == nullptr) return std::nullopt;
        LootFunction function;
        function.kind = LootFunction::Kind::SetCount;
        function.count = read_range(*count);
        return function;
    });

    registries.add_function("set_data", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        const auto* data = json.find("data");
        if (data == nullptr) return std::nullopt;
        LootFunction function;
        function.kind = LootFunction::Kind::SetData;
        function.count = RandomValueRange{static_cast<float>(data->as_number())};
        return function;
    });

    registries.add_function("set_damage", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        const auto* damage = json.find("damage");
        if (damage == nullptr) return std::nullopt;
        LootFunction function;
        // SetDamage.apply 用 generateFloat，不是整数区间
        function.kind = LootFunction::Kind::SetDamage;
        function.count = read_range(*damage);
        return function;
    });

    registries.add_function("looting_enchant", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        LootFunction function;
        function.kind = LootFunction::Kind::LootingEnchant;
        if (const auto* count = json.find("count"); count != nullptr) function.count = read_range(*count);
        function.limit = static_cast<int>(json.get_int("limit", 0));
        return function;
    });

    registries.add_function("enchant_randomly", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        LootFunction function;
        function.kind = LootFunction::Kind::EnchantRandomly;
        if (const auto* list = json.get_array("enchantments"); list != nullptr) {
            for (const auto& entry : *list) {
                const auto name = entry.as_string();
                if (const auto id = item::enchant::enchantment_id_by_name(name); id >= 0) {
                    function.enchantments.push_back(static_cast<std::int8_t>(id));
                }
            }
        }
        return function;
    });

    registries.add_function("enchant_with_levels", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        const auto* levels = json.find("levels");
        if (levels == nullptr) return std::nullopt;
        LootFunction function;
        function.kind = LootFunction::Kind::EnchantWithLevels;
        function.count = read_range(*levels);
        function.limit = json.get_bool("treasure", false) ? 1 : 0;
        return function;
    });

    // set_nbt（vanilla SetNBT.Serializer.deserialize）：
    //   JsonUtils.getString(object, "tag") → JsonToNBT.getTagFromJson(...)，即 "tag" 是 SNBT 字符串。
    //   SNBT 非法时 vanilla 抛 JsonSyntaxException（整张表降级），这里记错并丢弃该函数。
    //   "tag" 写成 JSON 对象/数组是本项目的扩展（detail::json_to_nbt）。
    registries.add_function("set_nbt", [](const core::JsonValue& json) -> std::optional<LootFunction> {
        const auto* tag = json.find("tag");
        if (tag == nullptr) {
            return std::nullopt;
        }
        LootFunction function;
        function.kind = LootFunction::Kind::SetNbt;
        if (tag->is_string()) {
            auto parsed = detail::snbt_to_nbt(tag->as_string());
            if (!parsed) {
                log::error("loot: set_nbt has invalid SNBT tag '{}' — function dropped", tag->as_string());
                return std::nullopt;
            }
            function.nbt = std::move(*parsed);
            return function;
        }
        auto converted = detail::json_to_nbt(*tag);
        if (!converted || !converted->is(world::nbt::Tag::compound)) {
            log::error("loot: set_nbt 'tag' must be an SNBT string or a JSON object — function dropped");
            return std::nullopt;
        }
        function.nbt = std::move(*converted);
        return function;
    });

    // set_attributes：AttributeModifier 依赖 SharedAttributes 注册表，尚未实现 → Noop + 加载期告警
    registries.add_function("set_attributes", [](const core::JsonValue&) -> std::optional<LootFunction> {
        static std::once_flag warned;
        std::call_once(warned, [] {
            log::warn("loot: function 'set_attributes' needs the missing SharedAttributes registry — no-op");
        });
        LootFunction function;
        function.kind = LootFunction::Kind::Noop;
        return function;
    });

    // furnace_smelt：加载期把配方解析成产物 id（熔炉配方静态，等价于 apply 期查询）
    registries.add_function("furnace_smelt", [smelt](const core::JsonValue&) -> std::optional<LootFunction> {
        LootFunction function;
        function.kind = LootFunction::Kind::Smelt;
        (void)smelt; // 产物 id 在条目解析时按物品逐个解析（见 load）
        return function;
    });

    return registries;
}

}  // namespace detail

inline bool LootTable::load(const core::JsonValue& json, const ItemResolver& resolver,
                            const LootRegistries& registries, const SmeltResolver& smelt) {
    pools.clear();
    // vanilla 的空表就是 {"pools": []}；jar 里 entities/bat.json 等写成了 {}，
    // GSON 反序列化时缺省为空数组，故缺 pools 键等同空表而不是解析失败
    const auto* pool_array = json.get_array("pools");
    if (pool_array == nullptr) return true;

    for (const auto& pool_json : *pool_array) {
        LootPool pool;
        pool.name = std::string{pool_json.get_string("name", "")};
        pool.conditions = detail::read_conditions(pool_json, registries);

        if (const auto* rolls = pool_json.find("rolls"); rolls != nullptr) {
            pool.rolls = detail::read_range(*rolls);
        }
        if (const auto* bonus = pool_json.find("bonus_rolls"); bonus != nullptr) {
            pool.bonus_rolls = detail::read_range(*bonus);
        }

        const auto* entry_array = pool_json.get_array("entries");
        if (entry_array == nullptr) continue;

        for (const auto& entry_json : *entry_array) {
            LootEntry entry;
            entry.weight = static_cast<int>(entry_json.get_int("weight", 1));
            entry.quality = static_cast<int>(entry_json.get_int("quality", 0));
            entry.conditions = detail::read_conditions(entry_json, registries);

            const auto type_tag = entry_json.get_string("type", "item");
            if (type_tag == "empty") {
                entry.type = LootEntry::Type::Empty;
            } else if (type_tag == "loot_table") {
                entry.type = LootEntry::Type::Table;
                entry.table_name = std::string{entry_json.get_string("name", "")};
                if (entry.table_name.empty()) continue;
            } else if (type_tag == "item") {
                entry.type = LootEntry::Type::Item;
                const auto item_name = entry_json.get_string("name", "");
                const auto id = resolver ? resolver(item_name) : std::nullopt;
                if (!id) continue; // 未注册物品：跳过（原版会抛异常，服务端更稳妥是跳过）
                entry.item_id = *id;
                entry.functions = detail::read_functions(entry_json, registries);

                // furnace_smelt 的产物在此按具体物品解析
                if (smelt) {
                    for (auto& function : entry.functions) {
                        if (function.kind != LootFunction::Kind::Smelt) continue;
                        if (const auto result = smelt(entry.item_id); result.has_value()) {
                            function.smelt_result = *result;
                        }
                    }
                }
            } else {
                continue;
            }
            pool.entries.push_back(std::move(entry));
        }

        // 空池同样保留：原版 LootPool.generate_loot 无条件执行 rolls.generateInt(rand)，
        // 提前丢弃会让后续池的随机序列与原版错开。
        pools.push_back(std::move(pool));
    }
    return true;
}

// 1.12.2 内置掉落表名（LootTableList）
namespace table_names {
inline constexpr std::string_view kEmpty = "minecraft:empty";
inline constexpr std::string_view kChestsSimpleDungeon = "minecraft:chests/simple_dungeon";
inline constexpr std::string_view kChestsAbandonedMineshaft = "minecraft:chests/abandoned_mineshaft";
inline constexpr std::string_view kChestsVillageBlacksmith = "minecraft:chests/village_blacksmith";
inline constexpr std::string_view kChestsStrongholdCorridor = "minecraft:chests/stronghold_corridor";
inline constexpr std::string_view kChestsStrongholdCrossing = "minecraft:chests/stronghold_crossing";
inline constexpr std::string_view kChestsStrongholdLibrary = "minecraft:chests/stronghold_library";
inline constexpr std::string_view kChestsNetherBridge = "minecraft:chests/nether_bridge";
inline constexpr std::string_view kChestsDesertPyramid = "minecraft:chests/desert_pyramid";
inline constexpr std::string_view kChestsJungleTemple = "minecraft:chests/jungle_temple";
inline constexpr std::string_view kChestsJungleTempleDispenser = "minecraft:chests/jungle_temple_dispenser";
inline constexpr std::string_view kChestsIglooChest = "minecraft:chests/igloo_chest";
inline constexpr std::string_view kChestsEndCityTreasure = "minecraft:chests/end_city_treasure";
inline constexpr std::string_view kChestsWoodlandMansion = "minecraft:chests/woodland_mansion";
inline constexpr std::string_view kSpawnBonusChest = "minecraft:chests/spawn_bonus_chest";
}  // namespace table_names

}  // namespace cyane::world::loot
