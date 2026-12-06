#!/usr/bin/env python3
"""从反编译的原版源码抽取 物品名 -> 数字 id 映射。

1.12.2 的 id 分配：
  - Item.java : registerItem(id, "name", ...)              纯物品的显式 id
  - Item.java : registerItemBlock(Blocks.FIELD)            有方块物品的方块
  - Block.java: registerBlock(id, "name", ...)             方块 id（方块物品沿用它）
  - Blocks.java: FIELD = getRegisteredBlock("name")        字段名 -> 注册名

注意：门/床/活塞头等方块**没有**方块物品，因此不进 Item.REGISTRY，
必须靠 registerItemBlock 的调用集来筛掉。
"""
import re
import sys
from pathlib import Path

SRC = Path("/home/cycy/code/ForgeDevEnv-master/build/rfg/minecraft-src/java/net/minecraft")
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "item_ids.toml"
HEADER = ROOT / "include" / "cyane" / "item" / "item_names.hpp"

BLOCK = re.compile(r'registerBlock\((\d+),\s*"([a-z_0-9]+)"')
BLOCK_CONST = re.compile(r'registerBlock\((\d+),\s*([A-Z_0-9]+),')
CONST_NAME = re.compile(r'static final ResourceLocation ([A-Z_0-9]+) = new ResourceLocation\("([a-z_0-9]+)"\)')
ITEM = re.compile(r'registerItem\((\d+),\s*"([a-z_0-9]+)"')
FIELD = re.compile(r'\b([A-Z][A-Z_0-9]*) = (?:\([A-Za-z]+\))?getRegisteredBlock\("([a-z_0-9]+)"\)')
ITEM_BLOCK = re.compile(r'registerItemBlock\(Blocks\.([A-Z_0-9]+)')


def main() -> int:
    block_source = (SRC / "block" / "Block.java").read_text()
    block_ids: dict[str, int] = {}
    for match in BLOCK.finditer(block_source):
        block_ids[match.group(2)] = int(match.group(1))
    # 少数方块用常量代替字面量（registerBlock(0, AIR_ID, ...)）
    const_names = {m.group(1): m.group(2) for m in CONST_NAME.finditer(block_source)}
    for match in BLOCK_CONST.finditer(block_source):
        name = const_names.get(match.group(2))
        if name is not None:
            block_ids.setdefault(name, int(match.group(1)))

    field_names: dict[str, str] = {}
    for match in FIELD.finditer((SRC / "init" / "Blocks.java").read_text()):
        field_names[match.group(1)] = match.group(2)

    items_source = (SRC / "item" / "Item.java").read_text()
    mapping: dict[int, str] = {}
    for match in ITEM.finditer(items_source):
        mapping[int(match.group(1))] = match.group(2)

    explicit = set(mapping.values())
    missing = 0
    for match in ITEM_BLOCK.finditer(items_source):
        registry_name = field_names.get(match.group(1))
        if registry_name is None or registry_name in explicit:
            continue
        block_id = block_ids.get(registry_name)
        if block_id is None:
            missing += 1
            continue
        mapping.setdefault(block_id, registry_name)

    if missing:
        print(f"警告：{missing} 个方块未能解析 id", file=sys.stderr)

    lines = [
        "# 由 tools/extract_item_ids.py 从反编译的原版源码生成，请勿手改。",
        "# 方块名沿用方块 id（registerItemBlock），纯物品用 registerItem 的显式 id。",
        "",
        "[items]",
    ]
    for item_id in sorted(mapping):
        lines.append(f'"{mapping[item_id]}" = {item_id}')
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(lines) + "\n")

    entries = sorted(mapping.items())
    header = [
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "#include <string_view>",
        "",
        "// 由 tools/extract_item_ids.py 从反编译的原版源码生成，请勿手改。",
        "// 名称 -> 物品 id（方块的物品 id 等于方块 id）。",
        "namespace cyane::item {",
        "",
        "struct ItemNameEntry {",
        "    std::string_view name;",
        "    std::int16_t id;",
        "};",
        "",
        "// 按 id 升序排列",
        "inline constexpr std::array<ItemNameEntry, " + str(len(entries)) + "> kItemNames{{",
    ]
    for item_id, name in entries:
        header.append('    {"' + name + '", ' + str(item_id) + '},')
    header += [
        "}};",
        "",
        "// 接受裸名与 \"minecraft:xxx\" 两种写法（loot_tables 等资产用带前缀的形式）",
        "[[nodiscard]] constexpr std::int16_t item_id_by_name(std::string_view name) noexcept {",
        "    constexpr std::string_view kPrefix = \"minecraft:\";",
        "    if (name.starts_with(kPrefix)) {",
        "        name.remove_prefix(kPrefix.size());",
        "    }",
        "    for (const auto& entry : kItemNames) {",
        "        if (entry.name == name) {",
        "            return entry.id;",
        "        }",
        "    }",
        "    return -1;",
        "}",
        "",
        "[[nodiscard]] constexpr std::string_view item_name_by_id(std::int16_t id) noexcept {",
        "    for (const auto& entry : kItemNames) {",
        "        if (entry.id == id) {",
        "            return entry.name;",
        "        }",
        "    }",
        "    return {};",
        "}",
        "",
        "}  // namespace cyane::item",
    ]
    HEADER.parent.mkdir(parents=True, exist_ok=True)
    HEADER.write_text("\n".join(header) + "\n")
    print(f"{len(mapping)} 个名称 -> {OUT} 与 {HEADER}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
