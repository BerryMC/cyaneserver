#!/usr/bin/env python3
"""从反编译源码抽取结构模板需要的方块状态表（block_states.hpp）。

- kBlockNames    : 注册名 -> 方块 id（Block.java 的 registerBlock）
- kDyeColors     : 颜色名 -> metadata（EnumDyeColor 的第一个参数）
- kBlockVariants : 带 variant 属性的方块，variant 名 -> metadata
                   （stairs/slab 的 meta 组合规则在 C++ 侧实现）
"""
import re
import sys
from pathlib import Path

SRC = Path("/home/cycy/code/ForgeDevEnv-master/build/rfg/minecraft-src/java/net/minecraft")
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "include" / "cyane" / "world" / "block_states.hpp"

BLOCK = re.compile(r'registerBlock\((\d+),\s*"([a-z_0-9]+)"')
BLOCK_CONST = re.compile(r'registerBlock\((\d+),\s*([A-Z_0-9]+),')
CONST_NAME = re.compile(r'static final ResourceLocation ([A-Z_0-9]+) = new ResourceLocation\("([a-z_0-9]+)"\)')
DYE = re.compile(r'^\s+([A-Z_]+)\((\d+),\s*(\d+),', re.M)
# 枚举项：NAME(n, ...) 或 NAME("str", ...)（无显式 meta 时按声明顺序）
ENUM_ITEM = re.compile(r'^\s+([A-Z][A-Z_0-9]*)\((\d+|"[a-z_0-9]+")', re.M)

# 需要 variant 表的方块 -> (枚举所在文件, 枚举名)
VARIANT_SOURCES = {
    "planks": ("BlockPlanks", "EnumType"),
    "log": ("BlockLog", "EnumType"),
    "log2": ("BlockNewLog", "EnumType"),
    "stone_slab": ("Blocks", None),          # 见下方复合枚举
    "stone_slab2": ("BlockStoneSlabNew", "EnumType"),
    "wooden_slab": ("BlockPlanks", "EnumType"),
    "cobblestone_wall": ("BlockCobbleWall", "EnumType"),
    "purpur_slab": ("BlockPurpurSlab", "EnumType"),
}


def enum_entries(cls: str, enum: str | None):
    """返回 [(名字, meta)]；meta 优先取枚举的第一个整数参数，否则用声明顺序。"""
    path = SRC / "block" / (cls + ".java")
    if not path.exists():
        return []
    text = path.read_text()
    if enum is None:
        return []
    m = re.search(r'enum\s+' + enum + r'\b', text)
    if not m:
        return []
    body = text[m.start():]
    out = []
    for i, item in enumerate(ENUM_ITEM.finditer(body)):
        token = item.group(2)
        if token.startswith('"'):
            name = token.strip('"')
            meta = i
        else:
            meta = int(token)
            # 名字：该行第一个字符串字面量
            rest = body[item.start():item.start() + 200]
            strings = re.findall(r'"([a-z_0-9]+)"', rest)
            name = strings[0] if strings else item.group(1).lower()
        out.append((name, meta))
        if len(out) >= 32:
            break
    return out


def main() -> int:
    block_src = (SRC / "block" / "Block.java").read_text()
    names = {m.group(2): int(m.group(1)) for m in BLOCK.finditer(block_src)}
    consts = {m.group(1): m.group(2) for m in CONST_NAME.finditer(block_src)}
    for match in BLOCK_CONST.finditer(block_src):
        name = consts.get(match.group(2))
        if name is not None:
            names.setdefault(name, int(match.group(1)))

    dyes = [(m.group(1).lower(), int(m.group(2)))
            for m in DYE.finditer((SRC / "item" / "EnumDyeColor.java").read_text())]

    # stone_slab 的 variant 枚举在 BlockStoneSlab 内部，但带 MapColor 参数
    slab_types = [("stone", 0), ("sandstone", 1), ("wood_old", 2), ("cobblestone", 3),
                  ("brick", 4), ("stone_brick", 5), ("nether_brick", 6), ("quartz", 7)]

    variants = {}
    for block_name, (cls, enum) in VARIANT_SOURCES.items():
        if block_name == "stone_slab":
            variants[block_name] = slab_types
        elif block_name == "wooden_slab":
            variants[block_name] = enum_entries("BlockPlanks", "EnumType")
        else:
            items = enum_entries(cls, enum)
            if items:
                variants[block_name] = items
            else:
                print("variant 未解析: " + block_name, file=sys.stderr)

    lines = [
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "#include <string_view>",
        "",
        "// 由 tools/extract_block_states.py 从反编译的原版源码生成，请勿手改。",
        "namespace cyane::world::block_states {",
        "",
        "struct NamedId {",
        "    std::string_view name;",
        "    std::int16_t id;",
        "};",
        "",
        "struct NamedMeta {",
        "    std::string_view name;",
        "    std::int8_t meta;",
        "};",
        "",
        "inline constexpr std::array<NamedId, " + str(len(names)) + "> kBlockNames{{",
    ]
    for name, block_id in sorted(names.items()):
        lines.append('    {"%s", %d},' % (name, block_id))
    lines += ["}};", ""]
    lines += [
        "inline constexpr std::array<NamedMeta, " + str(len(dyes)) + "> kDyeColors{{",
    ]
    for name, meta in dyes:
        lines.append('    {"%s", %d},' % (name, meta))
    lines += ["}};", ""]

    # variant 表：扁平存储 (block_id, name, meta)
    flat = []
    for block_name, items in variants.items():
        block_id = names.get(block_name)
        if block_id is None:
            print("variant 方块不在注册表: " + block_name, file=sys.stderr)
            continue
        for name, meta in items:
            flat.append((block_id, name, meta))
    flat.sort()
    lines += [
        "// variant 属性：方块 id + variant 名 -> metadata",
        "struct VariantEntry {",
        "    std::int16_t block_id;",
        "    std::string_view variant;",
        "    std::int8_t meta;",
        "};",
        "",
        "inline constexpr std::array<VariantEntry, " + str(len(flat)) + "> kBlockVariants{{",
    ]
    for block_id, name, meta in flat:
        lines.append('    {%d, "%s", %d},' % (block_id, name, meta))
    lines += ["}};", "", "}  // namespace cyane::world::block_states"]
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(lines) + "\n")
    print("方块 %d、颜色 %d、variant %d -> %s" % (len(names), len(dyes), len(flat), OUT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
