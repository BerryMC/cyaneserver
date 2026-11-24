#include "cyane/item/crafting.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <sstream>

#include "cyane/core/json_parse.hpp"
#include "cyane/item/item_names.hpp"

namespace cyane::item {
namespace {

// shaped 匹配：图案在网格内平移对齐，且同时尝试原序与水平镜像
// （ShapedRecipes.matches 对每个平移位置分别调用 checkMatch(mirror=true/false)）
[[nodiscard]] bool match_shaped_at(const Recipe& r, const std::array<ItemStack, 9>& grid,
                                   std::size_t rows, std::size_t cols, std::size_t off_row,
                                   std::size_t off_col, bool mirrored) {
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t col = 0; col < cols; ++col) {
            const bool inside = row >= off_row && row < off_row + r.rows &&
                                col >= off_col && col < off_col + r.cols;
            const std::size_t cell = row * 3 + col;
            if (!inside) {
                if (!grid[cell].empty()) {
                    return false;
                }
                continue;
            }
            const std::size_t lr = row - off_row;
            std::size_t lc = col - off_col;
            if (mirrored) {
                lc = r.cols - 1 - lc;
            }
            if (!r.slot_matches(r.grid[lr * r.cols + lc], grid[cell])) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] bool match_shaped(const Recipe& r, const std::array<ItemStack, 9>& grid,
                                std::size_t rows, std::size_t cols) {
    if (r.rows > rows || r.cols > cols) {
        return false;
    }
    for (std::size_t off_row = 0; off_row + r.rows <= rows; ++off_row) {
        for (std::size_t off_col = 0; off_col + r.cols <= cols; ++off_col) {
            if (match_shaped_at(r, grid, rows, cols, off_row, off_col, false) ||
                match_shaped_at(r, grid, rows, cols, off_row, off_col, true)) {
                return true;
            }
        }
    }
    return false;
}

// shapeless 匹配：每个非空格子必须被一个尚未消耗的成分匹配
[[nodiscard]] bool match_shapeless(const Recipe& r, const std::array<ItemStack, 9>& grid) {
    std::size_t count = 0;
    for (const auto& cell : grid) {
        if (!cell.empty()) {
            ++count;
        }
    }
    if (count != r.ingredient_count) {
        return false;
    }
    std::array<bool, 9> consumed{};
    for (const auto& cell : grid) {
        if (cell.empty()) {
            continue;
        }
        bool found = false;
        for (std::size_t j = 0; j < r.ingredient_count; ++j) {
            if (!consumed[j] && r.slot_matches(r.grid[j], cell)) {
                consumed[j] = true;
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

// "minecraft:stone" -> 1；未知名称返回 -1
[[nodiscard]] std::int16_t resolve_name(std::string_view name) {
    constexpr std::string_view kPrefix = "minecraft:";
    if (name.starts_with(kPrefix)) {
        name.remove_prefix(kPrefix.size());
    }
    return item_id_by_name(name);
}

// 把 {"item":"minecraft:x","data":n} 追加进候选池；返回候选数（0 表示解析失败）
[[nodiscard]] std::uint16_t append_alternatives(const core::JsonValue& value,
                                                std::vector<IngredientAlt>& pool) {
    const auto append_one = [&pool](const core::JsonValue& entry) -> bool {
        const auto* item = entry.find("item");
        if (item == nullptr || !item->is_string()) {
            return false;
        }
        const auto id = resolve_name(item->as_string());
        if (id < 0) {
            return false;
        }
        const auto* data = entry.find("data");
        const auto meta = data != nullptr ? static_cast<std::int16_t>(data->as_int(0))
                                          : static_cast<std::int16_t>(32767);
        pool.push_back(IngredientAlt{id, meta});
        return true;
    };

    if (value.is_array()) {
        // 一个槽位可以有多个候选（Ingredient 的可选表）
        const auto before = pool.size();
        for (const auto& entry : value.as_array()) {
            if (!append_one(entry)) {
                pool.resize(before);
                return 0;
            }
        }
        return static_cast<std::uint16_t>(pool.size() - before);
    }
    return append_one(value) ? std::uint16_t{1} : std::uint16_t{0};
}

// 解析一条配方 JSON；无法识别（缺字段/未知物品）返回 false 并填 error_reason
[[nodiscard]] bool parse_recipe(const core::JsonValue& root, Recipe& out, std::string& reason) {
    const auto* type = root.find("type");
    if (type == nullptr || !type->is_string()) {
        reason = "missing 'type'";
        return false;
    }
    const auto type_name = type->as_string();

    const auto* result = root.find("result");
    if (result == nullptr) {
        reason = "missing 'result'";
        return false;
    }
    const auto* result_item = result->find("item");
    if (result_item == nullptr || !result_item->is_string()) {
        reason = "missing 'result.item'";
        return false;
    }
    out.result_id = resolve_name(result_item->as_string());
    if (out.result_id < 0) {
        reason = std::format("unknown result item '{}'", result_item->as_string());
        return false;
    }
    out.result_count = static_cast<std::uint8_t>(
        std::clamp<std::int64_t>(result->get_int("count", 1), 1, 64));
    out.result_data = static_cast<std::int16_t>(result->get_int("data", 0));

    if (type_name == "crafting_shaped") {
        const auto* pattern = root.find("pattern");
        const auto* key = root.find("key");
        if (pattern == nullptr || !pattern->is_array() || key == nullptr ||
            !key->is_object()) {
            reason = "malformed shaped recipe";
            return false;
        }
        const auto& rows_array = pattern->as_array();
        if (rows_array.empty() || rows_array.size() > 3) {
            reason = "pattern must be 1..3 rows";
            return false;
        }
        out.rows = rows_array.size();
        out.cols = 0;
        for (const auto& row_value : rows_array) {
            if (!row_value.is_string()) {
                reason = "pattern row must be a string";
                return false;
            }
            out.cols = std::max<std::size_t>(out.cols, row_value.as_string().size());
        }
        if (out.cols == 0 || out.cols > 3) {
            reason = "pattern must be 1..3 columns";
            return false;
        }
        for (std::size_t row = 0; row < out.rows; ++row) {
            const auto text = rows_array[row].as_string();
            for (std::size_t col = 0; col < out.cols; ++col) {
                const std::size_t cell = row * out.cols + col;
                if (col >= text.size() || text[col] == ' ') {
                    out.grid[cell] = Ingredient{};
                    continue;
                }
                const auto symbol = std::string(1, text[col]);
                const auto* entry = key->find(symbol);
                if (entry == nullptr) {
                    reason = std::format("pattern symbol '{}' missing from key", symbol);
                    return false;
                }
                const auto offset = static_cast<std::uint32_t>(out.alternatives.size());
                const auto count = append_alternatives(*entry, out.alternatives);
                if (count == 0) {
                    reason = "unknown ingredient item";
                    return false;
                }
                out.grid[cell] = Ingredient{offset, count};
            }
        }
        return true;
    }

    if (type_name == "crafting_shapeless") {
        const auto* ingredients = root.find("ingredients");
        if (ingredients == nullptr || !ingredients->is_array()) {
            reason = "missing 'ingredients'";
            return false;
        }
        const auto& list = ingredients->as_array();
        if (list.empty() || list.size() > 9) {
            reason = "ingredients must be 1..9 entries";
            return false;
        }
        out.rows = 0;
        out.cols = 0;
        out.ingredient_count = list.size();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto offset = static_cast<std::uint32_t>(out.alternatives.size());
            const auto count = append_alternatives(list[i], out.alternatives);
            if (count == 0) {
                reason = "unknown ingredient item";
                return false;
            }
            out.grid[i] = Ingredient{offset, count};
        }
        return true;
    }

    reason = std::format("unsupported recipe type '{}'", type_name);
    return false;
}

}  // namespace

Result<void> CraftingRegistry::load_json(std::string_view text) {
    auto parsed = core::JsonValue::parse(text);
    if (!parsed) {
        return make_error(ErrorCode::config, "recipe json: parse failure");
    }
    Recipe recipe;
    std::string reason;
    if (!parse_recipe(*parsed, recipe, reason)) {
        return make_error(ErrorCode::config, reason);
    }
    recipes_.push_back(std::move(recipe));
    return {};
}

Result<void> CraftingRegistry::load_json_directory(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return make_error(ErrorCode::config,
                          std::format("recipe directory not found: {}", dir.string()));
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    if (ec) {
        return make_error(ErrorCode::config, std::format("cannot scan {}", dir.string()));
    }
    // vanilla 按资源包内的字典序加载，匹配时先注册者优先
    std::sort(files.begin(), files.end());

    recipes_.clear();
    recipes_.reserve(files.size());
    for (const auto& file : files) {
        std::ifstream stream{file, std::ios::binary};
        if (!stream) {
            return make_error(ErrorCode::config, std::format("cannot open {}", file.string()));
        }
        std::ostringstream contents;
        contents << stream.rdbuf();
        auto parsed = core::JsonValue::parse(contents.str());
        if (!parsed) {
            return make_error(ErrorCode::config,
                              std::format("{}: parse failure", file.string()));
        }
        Recipe recipe;
        std::string reason;
        if (!parse_recipe(*parsed, recipe, reason)) {
            // 原版会跳过无法识别的配方（例如模组/未来版本的数据包），这里只记日志
            continue;
        }
        recipes_.push_back(std::move(recipe));
    }
    return {};
}

std::optional<Recipe> CraftingRegistry::find(const std::array<ItemStack, 9>& grid,
                                             std::size_t rows, std::size_t cols) const {
    const bool empty_grid = std::all_of(grid.begin(), grid.end(),
                                        [](const ItemStack& s) { return s.empty(); });
    if (empty_grid) {
        return std::nullopt;
    }
    for (const auto& r : recipes_) {
        if (r.shaped() ? match_shaped(r, grid, rows, cols) : match_shapeless(r, grid)) {
            return r;
        }
    }
    return std::nullopt;
}

std::optional<Recipe> CraftingRegistry::find_2x2(const std::array<ItemStack, 4>& cells) const {
    std::array<ItemStack, 9> grid{};
    for (std::size_t i = 0; i < 4; ++i) {
        grid[(i / 2) * 3 + (i % 2)] = cells[i];
    }
    return find(grid, 2, 2);
}

Result<void> CraftingRegistry::load_furnace_config(
    const Config& config,
    std::unordered_map<std::int16_t, std::int32_t>& fuel,
    std::unordered_map<std::int16_t, std::pair<std::int16_t, std::uint8_t>>& smelting) const {
    fuel.clear();
    smelting.clear();
    if (const auto* tables = config.table_array("smelting")) {
        for (const auto& table : *tables) {
            const auto in_it = table.find("input");
            const auto out_it = table.find("result");
            if (in_it == table.end() || out_it == table.end() ||
                !std::holds_alternative<std::int64_t>(in_it->second) ||
                !std::holds_alternative<std::int64_t>(out_it->second)) {
                return make_error(ErrorCode::config, "smelting: need integer 'input' and 'result'");
            }
            const auto in_id = std::get<std::int64_t>(in_it->second);
            const auto out_id = std::get<std::int64_t>(out_it->second);
            if (in_id <= 0 || in_id > 0x7FFF || out_id <= 0 || out_id > 0x7FFF) {
                return make_error(ErrorCode::config, "smelting: item id out of range");
            }
            smelting[static_cast<std::int16_t>(in_id)] =
                {static_cast<std::int16_t>(out_id), 1};
        }
    }
    if (const auto* tables = config.table_array("fuel")) {
        for (const auto& table : *tables) {
            const auto item_it = table.find("item");
            const auto ticks_it = table.find("ticks");
            if (item_it == table.end() || ticks_it == table.end() ||
                !std::holds_alternative<std::int64_t>(item_it->second) ||
                !std::holds_alternative<std::int64_t>(ticks_it->second)) {
                return make_error(ErrorCode::config, "fuel: need integer 'item' and 'ticks'");
            }
            const auto item_id = std::get<std::int64_t>(item_it->second);
            const auto ticks = std::get<std::int64_t>(ticks_it->second);
            if (item_id <= 0 || item_id > 0x7FFF || ticks <= 0) {
                return make_error(ErrorCode::config, "fuel: invalid item id or ticks");
            }
            fuel[static_cast<std::int16_t>(item_id)] = static_cast<std::int32_t>(ticks);
        }
    }
    return {};
}

}  // namespace cyane::item
