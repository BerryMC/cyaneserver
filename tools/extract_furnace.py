#!/usr/bin/env python3
"""从反编译的原版源码抽取熔炼表与燃料表（生成 furnace_table.hpp）。"""
import re
import sys
from pathlib import Path

SRC = Path("/home/cycy/code/ForgeDevEnv-master/build/rfg/minecraft-src/java/net/minecraft")
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "include" / "cyane" / "item" / "furnace_table.hpp"

BLOCK = re.compile(r'registerBlock\((\d+),\s*"([a-z_0-9]+)"')
BLOCK_CONST = re.compile(r'registerBlock\((\d+),\s*([A-Z_0-9]+),')
CONST_NAME = re.compile(r'static final ResourceLocation ([A-Z_0-9]+) = new ResourceLocation\("([a-z_0-9]+)"\)')
ITEM = re.compile(r'registerItem\((\d+),\s*"([a-z_0-9]+)"')
BLOCK_FIELD = re.compile(r'\b([A-Z][A-Z_0-9]*) = (?:\([A-Za-z]+\))?getRegisteredBlock\("([a-z_0-9]+)"\)')
ITEM_FIELD = re.compile(r'\b([A-Z][A-Z_0-9]*) = (?:\([A-Za-z]+\))?getRegisteredItem\("([a-z_0-9]+)"\)')
DYE = re.compile(r'^\s+([A-Z_]+)\((\d+),\s*(\d+),', re.M)
STONE_BRICK_META = {"DEFAULT": 0, "MOSSY": 1, "CRACKED": 2, "CHISELED": 3}
COOKABLE_FISH = [0, 1]

STACK = r'new ItemStack\(([A-Za-z0-9_$.]+)(?:,\s*(\d+))?(?:,\s*([^)]+?))?\)'


def main() -> int:
    block_src = (SRC / "block" / "Block.java").read_text()
    blocks = {m.group(2): int(m.group(1)) for m in BLOCK.finditer(block_src)}
    consts = {m.group(1): m.group(2) for m in CONST_NAME.finditer(block_src)}
    for match in BLOCK_CONST.finditer(block_src):
        name = consts.get(match.group(2))
        if name is not None:
            blocks.setdefault(name, int(match.group(1)))
    block_fields = {m.group(1): m.group(2) for m in BLOCK_FIELD.finditer((SRC / "init" / "Blocks.java").read_text())}
    item_ids = {int(m.group(1)): m.group(2) for m in ITEM.finditer((SRC / "item" / "Item.java").read_text())}
    item_fields = {m.group(1): m.group(2) for m in ITEM_FIELD.finditer((SRC / "init" / "Items.java").read_text())}
    name_to_id = {name: i for i, name in item_ids.items()}
    dyes = {m.group(1): (int(m.group(2)), int(m.group(3))) for m in DYE.finditer((SRC / "item" / "EnumDyeColor.java").read_text())}

    def resolve(token):
        if "." not in token:
            return None
        owner, field = token.split(".", 1)
        if owner == "Blocks":
            name = block_fields.get(field)
            if name is None or name not in blocks:
                return None
            return blocks[name]
        if owner == "Items":
            name = item_fields.get(field)
            if name is None:
                return None
            return name_to_id.get(name, blocks.get(name))
        return None

    def meta_expr(expr):
        if expr is None:
            return 0
        expr = expr.strip()
        if expr.isdigit():
            return int(expr)
        m = re.fullmatch(r'EnumDyeColor\.([A-Z_]+)\.getMetadata\(\)', expr)
        if m:
            return dyes[m.group(1)][0]
        m = re.fullmatch(r'EnumDyeColor\.([A-Z_]+)\.getDyeDamage\(\)', expr)
        if m:
            return dyes[m.group(1)][1]
        m = re.fullmatch(r'BlockStoneBrick\.([A-Z_]+)_META', expr)
        if m:
            return STONE_BRICK_META.get(m.group(1))
        if expr == "itemfishfood$fishtype.getMetadata()":
            return -1
        return None

    entries = []
    fish_marker = None

    TOKEN = r'([A-Za-z]+\.[A-Z_0-9]+)'
    RE_FOR_BLOCK = re.compile(r'\s*this\.addSmeltingRecipeForBlock\(' + TOKEN +
                              r',\s*new ItemStack\(' + TOKEN + r'(?:,\s*(\d+))?(?:,\s*([^)]+?))?\)' +
                              r',\s*([0-9.]+)F\);')
    RE_PLAIN = re.compile(r'\s*this\.addSmelting\(' + TOKEN +
                          r',\s*new ItemStack\(' + TOKEN + r'(?:,\s*(\d+))?(?:,\s*([^)]+?))?\)' +
                          r',\s*([0-9.]+)F\);')
    RE_RECIPE = re.compile(r'\s*this\.addSmeltingRecipe\(new ItemStack\(' + TOKEN +
                           r'(?:,\s*(\d+))?(?:,\s*([^)]+?))?\)' +
                           r',\s*new ItemStack\(' + TOKEN + r'(?:,\s*(\d+))?(?:,\s*([^)]+?))?\)' +
                           r',\s*([0-9.]+)F\);')

    def split_args(text):
        """按顶层逗号切分参数（跳过括号内的逗号）"""
        parts, depth, cur = [], 0, []
        for ch in text:
            if ch == '(':
                depth += 1
            elif ch == ')':
                depth -= 1
            if ch == ',' and depth == 0:
                parts.append(''.join(cur).strip())
                cur = []
                continue
            cur.append(ch)
        if cur:
            parts.append(''.join(cur).strip())
        return parts

    def parse_arg(text):
        """返回 (item id, metadata) 或 None。
        支持 Blocks.X / Items.X 与 new ItemStack(X[, count[, meta]])"""
        text = text.strip()
        if text.startswith("new ItemStack("):
            inner = text[len("new ItemStack("):-1]
            args = split_args(inner)
            ident = resolve(args[0])
            if ident is None:
                return None
            meta = meta_expr(args[2]) if len(args) > 2 else 0
            return None if meta is None else (ident, meta)
        ident = resolve(text)
        return None if ident is None else (ident, 32767)

    def add_line(line):
        nonlocal fish_marker
        m = re.match(r'\s*this\.(addSmeltingRecipeForBlock|addSmeltingRecipe|addSmelting)\((.*)\);\s*$', line)
        if not m:
            return False
        kind, body = m.group(1), m.group(2)
        args = split_args(body)
        if len(args) < 2:
            return False
        # 最后一个参数是经验（浮点）
        try:
            xp = float(args[-1].rstrip('Ff'))
        except ValueError:
            return False
        if kind in ("addSmeltingRecipeForBlock", "addSmelting"):
            inp = parse_arg(args[0])
            out = parse_arg(args[1])
        else:  # addSmeltingRecipe
            inp = parse_arg(args[0])
            out = parse_arg(args[1])
            inp = (inp[0], inp[1]) if inp else None
        if inp is None or out is None:
            return False
        if inp[1] == -1:  # 鱼类循环
            fish_marker = (inp[0], out[0], xp)
            return True
        entries.append((inp[0], inp[1], out[0], out[1], xp))
        return True

    source = (SRC / "item" / "crafting" / "FurnaceRecipes.java").read_text()
    skipped = []
    for line in source.splitlines():
        if "addSmelting" not in line or "EnumDyeColor.WHITE.getMetadata()" in line:
            continue
        if not add_line(line) and ("public " not in line and "private " not in line):
            skipped.append(line.strip()[:110])

    if fish_marker is not None:
        fish_in, fish_out, xp = fish_marker
        for meta in COOKABLE_FISH:
            entries.append((fish_in, meta, fish_out, meta, xp))

    glazed = ["WHITE", "ORANGE", "MAGENTA", "LIGHT_BLUE", "YELLOW", "LIME", "PINK", "GRAY",
              "SILVER", "CYAN", "PURPLE", "BLUE", "BROWN", "GREEN", "RED", "BLACK"]
    stained = blocks.get("stained_hardened_clay")
    for color in glazed:
        out_id = blocks.get(color.lower() + "_glazed_terracotta")
        if stained is None or out_id is None:
            skipped.append("glazed " + color)
            continue
        entries.append((stained, dyes[color][0], out_id, 0, 0.1))

    # —— 木头材质方块（原版 `Material.WOOD`）：作为燃料 300 tick ——
    WOOD_CLASSES = {"BlockPlanks", "BlockLog", "BlockOldLog", "BlockNewLog", "BlockWoodSlab",
                    "BlockHalfWoodSlab", "BlockDoubleWoodSlab", "BlockFenceGate", "BlockChest",
                    "BlockWorkbench", "BlockJukebox", "BlockNote", "BlockBookshelf"}

    def regs_of(text):
        out = []
        for m in re.finditer(r'registerBlock\((\d+),\s*"([a-z_0-9]+)",', text):
            i, depth = m.end(), 1
            start = i
            while i < len(text) and depth > 0:
                if text[i] == '(':
                    depth += 1
                elif text[i] == ')':
                    depth -= 1
                i += 1
            out.append((int(m.group(1)), m.group(2), text[start:i - 1]))
        return out

    def is_wood(body):
        if "Material.WOOD" in body or "BlockPlanks.VARIANT" in body:
            return True
        m = re.search(r'new (Block[A-Za-z0-9$]+)\(', body)
        if m and m.group(1) in WOOD_CLASSES:
            return True
        if re.fullmatch(r'\s*[A-Za-z_][A-Za-z0-9_]*\s*\)?\s*', body):
            var = body.strip().rstrip(')').strip()
            am = re.search(re.escape(var) + r'\s*=\s*\(?\s*new (Block[A-Za-z0-9$]+)\(', block_src)
            return bool(am and am.group(1) in WOOD_CLASSES)
        return False

    wood_blocks = sorted(i for i, _, body in regs_of(block_src) if is_wood(body))

    def item_ids_of(pred):
        return sorted(i for i, name in item_ids.items() if pred(name))

    # 木质工具/剑/锄 200；船 400；弓与钓鱼竿 300；门（非铁门）200
    wooden_tools = item_ids_of(lambda n: n in {
        "wooden_sword", "wooden_shovel", "wooden_pickaxe", "wooden_axe", "wooden_hoe"})
    boats = item_ids_of(lambda n: n.endswith("boat"))
    bow_rod = item_ids_of(lambda n: n in {"bow", "fishing_rod"})
    doors = item_ids_of(lambda n: n.endswith("_door") and n != "iron_door")
    # 显式表里已有的项不再重复（顺序靠前的分支优先）
    explicit_fuel = {ident for ident, _ in []}

    fuel_table = []
    for kind, field, ticks in [
        ("block", "WOODEN_SLAB", 150), ("block", "WOOL", 100), ("block", "CARPET", 67),
        ("block", "LADDER", 300), ("block", "WOODEN_BUTTON", 100),
        ("block", "COAL_BLOCK", 16000), ("item", "STICK", 100), ("item", "SIGN", 200),
        ("item", "COAL", 1600), ("item", "LAVA_BUCKET", 20000),
        ("block", "SAPLING", 100), ("item", "BOWL", 100), ("item", "BLAZE_ROD", 2400),
    ]:
        if kind == "block":
            ident = blocks.get(block_fields.get(field, ""))
        else:
            ident = name_to_id.get(item_fields.get(field, ""), blocks.get(item_fields.get(field, "")))
        if ident is None:
            skipped.append("fuel " + field)
            continue
        fuel_table.append((ident, ticks))

    entries.sort()
    lines = [
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "",
        "// 由 tools/extract_furnace.py 从反编译的原版源码生成，请勿手改。",
        "// 熔炼：FurnaceRecipes.addSmelting*；燃料：TileEntityFurnace.getItemBurnTime 的显式分支。",
        "namespace cyane::item {",
        "",
        "struct SmeltingEntry {",
        "    std::int16_t input_id;",
        "    std::int16_t input_data;  // 32767 = 任意",
        "    std::int16_t output_id;",
        "    std::int16_t output_data;",
        "    float experience;",
        "};",
        "",
        "inline constexpr std::array<SmeltingEntry, " + str(len(entries)) + "> kSmelting{{",
    ]
    for e in entries:
        lines.append("    {%d, %d, %d, %d, %.2ff}," % e)
    lines += [
        "}};",
        "",
        "// 燃料：按原版分支顺序，先命中者生效",
        "struct FuelEntry {",
        "    std::int16_t item_id;",
        "    std::int32_t burn_ticks;",
        "};",
        "",
        "inline constexpr std::array<FuelEntry, " + str(len(fuel_table)) + "> kFuels{{",
    ]
    for ident, ticks in fuel_table:
        lines.append("    {%d, %d}," % (ident, ticks))
    lines += ["}};", ""]
    lines += [
        "// Material.WOOD 的方块（原版 getItemBurnTime 的 catch-all 分支，燃烧 300）",
        "inline constexpr std::array<std::int16_t, " + str(len(wood_blocks)) + "> kWoodMaterialBlocks{{",
        "    " + ", ".join(str(i) for i in wood_blocks),
        "}};",
        "",
        "// 木质工具/剑/锄与木门（200）、船（400）、弓与钓鱼竿（300）",
        "inline constexpr std::array<std::int16_t, " + str(len(wooden_tools)) + "> kWoodenToolItems{{",
        "    " + ", ".join(str(i) for i in wooden_tools),
        "}};",
        "inline constexpr std::array<std::int16_t, " + str(len(doors)) + "> kWoodenDoorItems{{",
        "    " + ", ".join(str(i) for i in doors),
        "}};",
        "inline constexpr std::array<std::int16_t, " + str(len(boats)) + "> kBoatItems{{",
        "    " + ", ".join(str(i) for i in boats),
        "}};",
        "inline constexpr std::array<std::int16_t, " + str(len(bow_rod)) + "> kBowAndRodItems{{",
        "    " + ", ".join(str(i) for i in bow_rod),
        "}};",
        "",
        "}  // namespace cyane::item",
    ]
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(lines) + "\n")
    print("熔炼 %d 条、燃料 %d 条 -> %s" % (len(entries), len(fuel_table), OUT))
    for s in skipped:
        print("未解析: " + s, file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
