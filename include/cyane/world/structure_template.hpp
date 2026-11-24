#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/core/error.hpp"
#include "cyane/world/block_states.hpp"
#include "cyane/world/blocks.hpp"
#include "cyane/world/nbt.hpp"

namespace cyane::world::tpl {

// 单个方块项：模板内坐标（原版 Template.BlockInfo）
struct TemplateBlock {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};
    std::uint16_t state{kStateAir};
};

// 原版 Template：size + palette + blocks（entities 暂不处理）
struct StructureTemplate {
    std::int32_t size_x{0};
    std::int32_t size_y{0};
    std::int32_t size_z{0};
    std::vector<TemplateBlock> blocks;
};

namespace detail {

[[nodiscard]] inline const nbt::List& list_of(const nbt::Value& value) noexcept {
    static const nbt::List kEmpty{};
    const auto* list = value.get_if<nbt::List>();
    return list != nullptr ? *list : kEmpty;
}

[[nodiscard]] inline std::int16_t block_id_by_name(std::string_view name) noexcept {
    constexpr std::string_view kPrefix = "minecraft:";
    if (name.starts_with(kPrefix)) {
        name.remove_prefix(kPrefix.size());
    }
    for (const auto& entry : block_states::kBlockNames) {
        if (entry.name == name) {
            return entry.id;
        }
    }
    return -1;
}

[[nodiscard]] inline const nbt::Value* property(const nbt::Value& props,
                                                std::string_view key) noexcept {
    const auto* v = props.find(key);
    return v != nullptr ? v : nullptr;
}

[[nodiscard]] inline std::string_view property_text(const nbt::Value& props,
                                                    std::string_view key) noexcept {
    const auto* v = property(props, key);
    return v != nullptr ? v->text().value_or(std::string_view{}) : std::string_view{};
}

// 楼梯 meta：BlockStairs.getMetaFromState = (half==top ? 4 : 0) | (5 - facing 索引)
[[nodiscard]] inline std::optional<std::int16_t> stairs_meta(const nbt::Value& props) noexcept {
    const auto facing = property_text(props, "facing");
    std::int16_t index = -1;
    if (facing == "east") {
        index = 5;
    } else if (facing == "west") {
        index = 4;
    } else if (facing == "south") {
        index = 3;
    } else if (facing == "north") {
        index = 2;
    }
    if (index < 0) {
        return std::nullopt;
    }
    const auto half = property_text(props, "half");
    return static_cast<std::int16_t>((half == "top" ? 4 : 0) | (5 - index));
}

// 原木/柱体：BlockLog.EnumAxis（X=4 / Z=8 / Y=0）
[[nodiscard]] inline std::int16_t axis_bits(const nbt::Value& props) noexcept {
    const auto axis = property_text(props, "axis");
    if (axis == "x") {
        return 4;
    }
    if (axis == "z") {
        return 8;
    }
    return 0;
}

[[nodiscard]] inline std::optional<std::int16_t> variant_meta(std::int16_t id,
                                                              std::string_view variant) noexcept {
    for (const auto& entry : block_states::kBlockVariants) {
        if (entry.block_id == id && entry.variant == variant) {
            return entry.meta;
        }
    }
    return std::nullopt;
}

[[nodiscard]] inline std::int16_t dye_meta(std::string_view color) noexcept {
    for (const auto& entry : block_states::kDyeColors) {
        if (entry.name == color) {
            return entry.meta;
        }
    }
    return -1;
}

// 把 palette 的 (Name, Properties) 映射成内部状态（id << 4 | meta）。
// 无法识别的属性组合退回 meta 0（调用方可以通过统计发现）。
[[nodiscard]] inline std::uint16_t resolve_state(std::string_view name,
                                                 const nbt::Value& props) noexcept {
    const auto id = block_id_by_name(name);
    if (id < 0) {
        return kStateAir;
    }
    std::int16_t meta = 0;

    const auto variant = property_text(props, "variant");
    const auto color = property_text(props, "color");

    // 颜色类（wool / carpet / stained_glass / stained_hardened_clay）
    if (!color.empty()) {
        const auto dye = dye_meta(color);
        if (dye >= 0) {
            meta = dye;
        }
    } else if (!variant.empty()) {
        if (id == 17 || id == 162) {  // log / log2：variant 来自 BlockPlanks.EnumType
            const auto planks = variant_meta(5, variant);
            if (planks.has_value()) {
                meta = static_cast<std::int16_t>(*planks - (id == 162 ? 4 : 0));
            }
        } else if (const auto found = variant_meta(id, variant); found.has_value()) {
            meta = *found;
        }
    }

    if (!props.find("axis")) {
        // 无 axis 属性
    } else {
        meta = static_cast<std::int16_t>(meta | axis_bits(props));
    }

    if (props.find("facing") != nullptr && props.find("half") != nullptr) {
        if (const auto stairs = stairs_meta(props); stairs.has_value()) {
            meta = *stairs;
        }
    }
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(id) << 4) |
                                      static_cast<std::uint16_t>(meta & 0xF));
}

}  // namespace detail

// 从 NBT 根构建模板
[[nodiscard]] inline StructureTemplate from_nbt(const nbt::Value& root) {
    StructureTemplate out;
    if (const auto* size = root.find("size"); size != nullptr) {
        const auto& list = detail::list_of(*size);
        if (list.size() >= 3) {
            out.size_x = static_cast<std::int32_t>(list[0].scalar().value_or(0));
            out.size_y = static_cast<std::int32_t>(list[1].scalar().value_or(0));
            out.size_z = static_cast<std::int32_t>(list[2].scalar().value_or(0));
        }
    }

    std::vector<std::uint16_t> palette;
    if (const auto* pal = root.find("palette"); pal != nullptr) {
        for (const auto& entry : detail::list_of(*pal)) {
            const auto name = entry.find("Name") != nullptr
                                  ? entry.find("Name")->text().value_or(std::string_view{})
                                  : std::string_view{};
            const auto* props = entry.find("Properties");
            const nbt::Value empty = nbt::make_compound({});
            palette.push_back(detail::resolve_state(name, props != nullptr ? *props : empty));
        }
    }

    if (const auto* blocks = root.find("blocks"); blocks != nullptr) {
        out.blocks.reserve(detail::list_of(*blocks).size());
        for (const auto& entry : detail::list_of(*blocks)) {
            TemplateBlock block;
            if (const auto* pos = entry.find("pos"); pos != nullptr) {
                const auto& p = detail::list_of(*pos);
                if (p.size() >= 3) {
                    block.x = static_cast<std::int32_t>(p[0].scalar().value_or(0));
                    block.y = static_cast<std::int32_t>(p[1].scalar().value_or(0));
                    block.z = static_cast<std::int32_t>(p[2].scalar().value_or(0));
                }
            }
            const auto index = entry.find("state") != nullptr
                                   ? entry.find("state")->scalar().value_or(0)
                                   : 0;
            block.state = index < static_cast<std::int64_t>(palette.size())
                              ? palette[static_cast<std::size_t>(index)]
                              : kStateAir;
            out.blocks.push_back(block);
        }
    }
    return out;
}

// 读取 .nbt 模板文件（原版为 gzip 压缩的 NBT）
[[nodiscard]] inline Result<StructureTemplate> load(const std::filesystem::path& path) {
    std::ifstream stream{path, std::ios::binary};
    if (!stream) {
        return make_error(ErrorCode::config, std::format("cannot open {}", path.string()));
    }
    std::ostringstream contents;
    contents << stream.rdbuf();
    const auto text = contents.str();
    const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
    auto parsed = nbt::parse_compressed(ByteSpan{bytes, text.size()});
    if (!parsed) {
        return std::unexpected{std::move(parsed.error())};
    }
    return from_nbt(*parsed);
}

}  // namespace cyane::world::tpl
