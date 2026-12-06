#pragma once

#include <cstdint>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"
#include "cyane/world/structure_component.hpp"

namespace cyane::world::gen {

// ComponentScatteredFeaturePieces.DesertPyramid.addComponentParts 逐行转写。
// 构造器 super(rand, x, 64, z, 21, 15, 21)：width = depth = 21、height = 15。
// addComponentParts 本身不消耗随机数（原版 generateChest 只查邻居定朝向，也不用 Random）。
inline bool generate_desert_pyramid(BlockTarget& target, JavaRandom& rand,
                                    std::int32_t origin_x, std::int32_t origin_y,
                                    std::int32_t origin_z) {
    static_cast<void>(rand);

    constexpr std::int32_t kWidth = 21;
    constexpr std::int32_t kHeight = 15;
    constexpr std::int32_t kDepth = 21;

    // 原版 addComponentParts 收到的 structureBoundingBoxIn 是"正在 populate 的区块盒"
    // （StructureBoundingBox(i, j, i+15, j+15)：minY=0、maxY=255），因此 y=-4..0 的地基
    // 与 y=-14..-1 的藏宝室/TNT/箱子在被裁剪后仍会写入。若按组件自身盒（minY=origin_y）
    // 裁剪，这些层会全部消失，故纵向下界取结构实际写到的 -14。
    const comp::ComponentBase base{
        origin_x, origin_y, origin_z,
        structure::StructureBoundingBox{origin_x, origin_y - 14, origin_z,
                                        origin_x + kWidth - 1, origin_y + kHeight - 1,
                                        origin_z + kDepth - 1}};

    using comp::fill_with_blocks;
    using comp::replace_air_and_liquid_downwards;
    using comp::set_block;
    using comp::set_loot_chest;

    // BlockSandStone.EnumType：DEFAULT=0、CHISELED=1、SMOOTH=2
    constexpr std::uint16_t kChiseled = static_cast<std::uint16_t>(kStateSandstone | 1);
    constexpr std::uint16_t kSmooth = static_cast<std::uint16_t>(kStateSandstone | 2);
    // BlockStairs.getMetaFromState = (half == TOP ? 4 : 0) | (5 - facing.getIndex())，
    // 此处 HALF 为默认 BOTTOM；EnumFacing 索引 NORTH=2、SOUTH=3、WEST=4、EAST=5
    constexpr std::uint16_t kStairsNorth = static_cast<std::uint16_t>((128 << 4) | (5 - 2));
    constexpr std::uint16_t kStairsSouth = static_cast<std::uint16_t>((128 << 4) | (5 - 3));
    constexpr std::uint16_t kStairsEast = static_cast<std::uint16_t>((128 << 4) | (5 - 5));
    constexpr std::uint16_t kStairsWest = static_cast<std::uint16_t>((128 << 4) | (5 - 4));
    // EnumDyeColor.ORANGE.getDyeDamage() = 14、BLUE = 4；~dyeDamage & 15 即方块 meta
    constexpr std::uint16_t kClayOrange = static_cast<std::uint16_t>((159 << 4) | ((~14) & 15));
    constexpr std::uint16_t kClayBlue = static_cast<std::uint16_t>((159 << 4) | ((~4) & 15));
    // BlockStoneSlab.EnumType.SAND.getMetadata() = 1
    constexpr std::uint16_t kSandSlab = static_cast<std::uint16_t>((44 << 4) | 1);
    // 石头压力板（70）与 TNT（46）的默认状态
    constexpr std::uint16_t kStonePressurePlate = static_cast<std::uint16_t>(70 << 4);
    constexpr std::uint16_t kTnt = static_cast<std::uint16_t>(46 << 4);

    // 地基：y = -4..0 一整块砂岩
    fill_with_blocks(target, base, 0, -4, 0, kWidth - 1, 0, kDepth - 1, kStateSandstone,
                     kStateSandstone, false);

    // 九层台阶：外圈实心、内圈掏空
    for (std::int32_t i = 1; i <= 9; ++i) {
        fill_with_blocks(target, base, i, i, i, kWidth - 1 - i, i, kDepth - 1 - i,
                         kStateSandstone, kStateSandstone, false);
        fill_with_blocks(target, base, i + 1, i, i + 1, kWidth - 2 - i, i, kDepth - 2 - i,
                         kStateAir, kStateAir, false);
    }

    // 每列从 y = -5 向下灌砂岩，把金字塔"种"进地面
    for (std::int32_t i2 = 0; i2 < kWidth; ++i2) {
        for (std::int32_t j = 0; j < kDepth; ++j) {
            replace_air_and_liquid_downwards(target, base, kStateSandstone, i2, -5, j);
        }
    }

    // x = 0 一侧的入口（掏出中空，顶部一圈砂岩，四面各一段楼梯）
    fill_with_blocks(target, base, 0, 0, 0, 4, 9, 4, kStateSandstone, kStateAir, false);
    fill_with_blocks(target, base, 1, 10, 1, 3, 10, 3, kStateSandstone, kStateSandstone,
                     false);
    set_block(target, base, kStairsNorth, 2, 10, 0);
    set_block(target, base, kStairsSouth, 2, 10, 4);
    set_block(target, base, kStairsEast, 0, 10, 2);
    set_block(target, base, kStairsWest, 4, 10, 2);

    // x = width-1 一侧的入口（与上一条镜像）
    fill_with_blocks(target, base, kWidth - 5, 0, 0, kWidth - 1, 9, 4, kStateSandstone,
                     kStateAir, false);
    fill_with_blocks(target, base, kWidth - 4, 10, 1, kWidth - 2, 10, 3, kStateSandstone,
                     kStateSandstone, false);
    set_block(target, base, kStairsNorth, kWidth - 3, 10, 0);
    set_block(target, base, kStairsSouth, kWidth - 3, 10, 4);
    set_block(target, base, kStairsEast, kWidth - 5, 10, 2);
    set_block(target, base, kStairsWest, kWidth - 1, 10, 2);

    // 塔身正面的门廊
    fill_with_blocks(target, base, 8, 0, 0, 12, 4, 4, kStateSandstone, kStateAir, false);
    fill_with_blocks(target, base, 9, 1, 0, 11, 3, 4, kStateAir, kStateAir, false);
    set_block(target, base, kSmooth, 9, 1, 1);
    set_block(target, base, kSmooth, 9, 2, 1);
    set_block(target, base, kSmooth, 9, 3, 1);
    set_block(target, base, kSmooth, 10, 3, 1);
    set_block(target, base, kSmooth, 11, 3, 1);
    set_block(target, base, kSmooth, 11, 2, 1);
    set_block(target, base, kSmooth, 11, 1, 1);

    // 入口厅两侧的凹槽
    fill_with_blocks(target, base, 4, 1, 1, 8, 3, 3, kStateSandstone, kStateAir, false);
    fill_with_blocks(target, base, 4, 1, 2, 8, 2, 2, kStateAir, kStateAir, false);
    fill_with_blocks(target, base, 12, 1, 1, 16, 3, 3, kStateSandstone, kStateAir, false);
    fill_with_blocks(target, base, 12, 1, 2, 16, 2, 2, kStateAir, kStateAir, false);

    // 二层平台与中央竖井开口
    fill_with_blocks(target, base, 5, 4, 5, kWidth - 6, 4, kDepth - 6, kStateSandstone,
                     kStateSandstone, false);
    fill_with_blocks(target, base, 9, 4, 9, 11, 4, 11, kStateAir, kStateAir, false);

    // 平台四角的立柱
    fill_with_blocks(target, base, 8, 1, 8, 8, 3, 8, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, 12, 1, 8, 12, 3, 8, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, 8, 1, 12, 8, 3, 12, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, 12, 1, 12, 12, 3, 12, kSmooth, kSmooth, false);

    // 东西两侧的侧厅
    fill_with_blocks(target, base, 1, 1, 5, 4, 4, 11, kStateSandstone, kStateSandstone,
                     false);
    fill_with_blocks(target, base, kWidth - 5, 1, 5, kWidth - 2, 4, 11, kStateSandstone,
                     kStateSandstone, false);

    // 上层平台的壁柱与凹槽
    fill_with_blocks(target, base, 6, 7, 9, 6, 7, 11, kStateSandstone, kStateSandstone,
                     false);
    fill_with_blocks(target, base, kWidth - 7, 7, 9, kWidth - 7, 7, 11, kStateSandstone,
                     kStateSandstone, false);
    fill_with_blocks(target, base, 5, 5, 9, 5, 7, 11, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, kWidth - 6, 5, 9, kWidth - 6, 7, 11, kSmooth, kSmooth,
                     false);
    set_block(target, base, kStateAir, 5, 5, 10);
    set_block(target, base, kStateAir, 5, 6, 10);
    set_block(target, base, kStateAir, 6, 6, 10);
    set_block(target, base, kStateAir, kWidth - 6, 5, 10);
    set_block(target, base, kStateAir, kWidth - 6, 6, 10);
    set_block(target, base, kStateAir, kWidth - 7, 6, 10);

    // 侧厅楼梯口
    fill_with_blocks(target, base, 2, 4, 4, 2, 6, 4, kStateAir, kStateAir, false);
    fill_with_blocks(target, base, kWidth - 3, 4, 4, kWidth - 3, 6, 4, kStateAir, kStateAir,
                     false);
    set_block(target, base, kStairsNorth, 2, 4, 5);
    set_block(target, base, kStairsNorth, 2, 3, 4);
    set_block(target, base, kStairsNorth, kWidth - 3, 4, 5);
    set_block(target, base, kStairsNorth, kWidth - 3, 3, 4);
    fill_with_blocks(target, base, 1, 1, 3, 2, 2, 3, kStateSandstone, kStateSandstone,
                     false);
    fill_with_blocks(target, base, kWidth - 3, 1, 3, kWidth - 2, 2, 3, kStateSandstone,
                     kStateSandstone, false);
    set_block(target, base, kStateSandstone, 1, 1, 2);
    set_block(target, base, kStateSandstone, kWidth - 2, 1, 2);
    set_block(target, base, kSandSlab, 1, 2, 2);
    set_block(target, base, kSandSlab, kWidth - 2, 2, 2);
    set_block(target, base, kStairsWest, 2, 1, 2);
    set_block(target, base, kStairsEast, kWidth - 3, 1, 2);

    // 通往地下藏宝室的侧廊
    fill_with_blocks(target, base, 4, 3, 5, 4, 3, 18, kStateSandstone, kStateSandstone,
                     false);
    fill_with_blocks(target, base, kWidth - 5, 3, 5, kWidth - 5, 3, 17, kStateSandstone,
                     kStateSandstone, false);
    fill_with_blocks(target, base, 3, 1, 5, 4, 2, 16, kStateAir, kStateAir, false);
    fill_with_blocks(target, base, kWidth - 6, 1, 5, kWidth - 5, 2, 16, kStateAir, kStateAir,
                     false);

    for (std::int32_t j1 = 5; j1 <= 17; j1 += 2) {
        set_block(target, base, kSmooth, 4, 1, j1);
        set_block(target, base, kChiseled, 4, 2, j1);
        set_block(target, base, kSmooth, kWidth - 5, 1, j1);
        set_block(target, base, kChiseled, kWidth - 5, 2, j1);
    }

    // 正门地面的染色陶瓦纹样（ORANGE）
    set_block(target, base, kClayOrange, 10, 0, 7);
    set_block(target, base, kClayOrange, 10, 0, 8);
    set_block(target, base, kClayOrange, 9, 0, 9);
    set_block(target, base, kClayOrange, 11, 0, 9);
    set_block(target, base, kClayOrange, 8, 0, 10);
    set_block(target, base, kClayOrange, 12, 0, 10);
    set_block(target, base, kClayOrange, 7, 0, 10);
    set_block(target, base, kClayOrange, 13, 0, 10);
    set_block(target, base, kClayOrange, 9, 0, 11);
    set_block(target, base, kClayOrange, 11, 0, 11);
    set_block(target, base, kClayOrange, 10, 0, 12);
    set_block(target, base, kClayOrange, 10, 0, 13);
    set_block(target, base, kClayBlue, 10, 0, 10);

    // 东西两壁的浮雕（x = 0 与 x = width-1 两个截面）
    for (std::int32_t j2 = 0; j2 <= kWidth - 1; j2 += kWidth - 1) {
        set_block(target, base, kSmooth, j2, 2, 1);
        set_block(target, base, kClayOrange, j2, 2, 2);
        set_block(target, base, kSmooth, j2, 2, 3);
        set_block(target, base, kSmooth, j2, 3, 1);
        set_block(target, base, kClayOrange, j2, 3, 2);
        set_block(target, base, kSmooth, j2, 3, 3);
        set_block(target, base, kClayOrange, j2, 4, 1);
        set_block(target, base, kChiseled, j2, 4, 2);
        set_block(target, base, kClayOrange, j2, 4, 3);
        set_block(target, base, kSmooth, j2, 5, 1);
        set_block(target, base, kClayOrange, j2, 5, 2);
        set_block(target, base, kSmooth, j2, 5, 3);
        set_block(target, base, kClayOrange, j2, 6, 1);
        set_block(target, base, kChiseled, j2, 6, 2);
        set_block(target, base, kClayOrange, j2, 6, 3);
        set_block(target, base, kClayOrange, j2, 7, 1);
        set_block(target, base, kClayOrange, j2, 7, 2);
        set_block(target, base, kClayOrange, j2, 7, 3);
        set_block(target, base, kSmooth, j2, 8, 1);
        set_block(target, base, kSmooth, j2, 8, 2);
        set_block(target, base, kSmooth, j2, 8, 3);
    }

    // 南北两壁的浮雕（z = 0 截面）
    for (std::int32_t k2 = 2; k2 <= kWidth - 3; k2 += kWidth - 3 - 2) {
        set_block(target, base, kSmooth, k2 - 1, 2, 0);
        set_block(target, base, kClayOrange, k2, 2, 0);
        set_block(target, base, kSmooth, k2 + 1, 2, 0);
        set_block(target, base, kSmooth, k2 - 1, 3, 0);
        set_block(target, base, kClayOrange, k2, 3, 0);
        set_block(target, base, kSmooth, k2 + 1, 3, 0);
        set_block(target, base, kClayOrange, k2 - 1, 4, 0);
        set_block(target, base, kChiseled, k2, 4, 0);
        set_block(target, base, kClayOrange, k2 + 1, 4, 0);
        set_block(target, base, kSmooth, k2 - 1, 5, 0);
        set_block(target, base, kClayOrange, k2, 5, 0);
        set_block(target, base, kSmooth, k2 + 1, 5, 0);
        set_block(target, base, kClayOrange, k2 - 1, 6, 0);
        set_block(target, base, kChiseled, k2, 6, 0);
        set_block(target, base, kClayOrange, k2 + 1, 6, 0);
        set_block(target, base, kClayOrange, k2 - 1, 7, 0);
        set_block(target, base, kClayOrange, k2, 7, 0);
        set_block(target, base, kClayOrange, k2 + 1, 7, 0);
        set_block(target, base, kSmooth, k2 - 1, 8, 0);
        set_block(target, base, kSmooth, k2, 8, 0);
        set_block(target, base, kSmooth, k2 + 1, 8, 0);
    }

    // 门楣上方的匾额
    fill_with_blocks(target, base, 8, 4, 0, 12, 6, 0, kSmooth, kSmooth, false);
    set_block(target, base, kStateAir, 8, 6, 0);
    set_block(target, base, kStateAir, 12, 6, 0);
    set_block(target, base, kClayOrange, 9, 5, 0);
    set_block(target, base, kChiseled, 10, 5, 0);
    set_block(target, base, kClayOrange, 11, 5, 0);

    // 地下藏宝室（y = -14..-1）
    fill_with_blocks(target, base, 8, -14, 8, 12, -11, 12, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, 8, -10, 8, 12, -10, 12, kChiseled, kChiseled, false);
    fill_with_blocks(target, base, 8, -9, 8, 12, -9, 12, kSmooth, kSmooth, false);
    fill_with_blocks(target, base, 8, -8, 8, 12, -1, 12, kStateSandstone, kStateSandstone,
                     false);
    fill_with_blocks(target, base, 9, -11, 9, 11, -1, 11, kStateAir, kStateAir, false);
    set_block(target, base, kStonePressurePlate, 10, -11, 10);
    fill_with_blocks(target, base, 9, -13, 9, 11, -13, 11, kTnt, kStateAir, false);

    // 四面侧廊的开口（各两格高，外侧一格砂岩收边）
    set_block(target, base, kStateAir, 8, -11, 10);
    set_block(target, base, kStateAir, 8, -10, 10);
    set_block(target, base, kChiseled, 7, -10, 10);
    set_block(target, base, kSmooth, 7, -11, 10);
    set_block(target, base, kStateAir, 12, -11, 10);
    set_block(target, base, kStateAir, 12, -10, 10);
    set_block(target, base, kChiseled, 13, -10, 10);
    set_block(target, base, kSmooth, 13, -11, 10);
    set_block(target, base, kStateAir, 10, -11, 8);
    set_block(target, base, kStateAir, 10, -10, 8);
    set_block(target, base, kChiseled, 10, -10, 7);
    set_block(target, base, kSmooth, 10, -11, 7);
    set_block(target, base, kStateAir, 10, -11, 12);
    set_block(target, base, kStateAir, 10, -10, 12);
    set_block(target, base, kChiseled, 10, -10, 13);
    set_block(target, base, kSmooth, 10, -11, 13);

    // 四个壁龛里的箱子，EnumFacing.Plane.HORIZONTAL 顺序 NORTH、EAST、SOUTH、WEST，
    // 偏移 = facing.getXOffset()*2 / getZOffset()*2。
    // 原版 generateChest 用 correctFacing 定朝向并挂战利品表，BlockTarget 只有方块状态，
    // 故落仓库统一的箱子状态。
    // generateChest：放箱子 + setLootTable(LootTableList.CHESTS_DESERT_PYRAMID, rand.nextLong())
    constexpr std::string_view kTable = "minecraft:chests/desert_pyramid";
    set_loot_chest(target, base, kStateChest, 10, -11, 8, kTable, static_cast<std::int64_t>(rand.next_long()));
    set_loot_chest(target, base, kStateChest, 12, -11, 10, kTable, static_cast<std::int64_t>(rand.next_long()));
    set_loot_chest(target, base, kStateChest, 10, -11, 12, kTable, static_cast<std::int64_t>(rand.next_long()));
    set_loot_chest(target, base, kStateChest, 8, -11, 10, kTable, static_cast<std::int64_t>(rand.next_long()));

    return true;
}

}  // namespace cyane::world::gen
