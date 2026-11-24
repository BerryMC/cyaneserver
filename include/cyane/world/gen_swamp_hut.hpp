#pragma once

#include <cstdint>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"
#include "cyane/world/structure_component.hpp"

namespace cyane::world::gen {
namespace swamp_hut {

// ComponentScatteredFeaturePieces.SwampHut：Feature(rand, x, 64, z, 7, 7, 9)
inline constexpr std::int32_t kWidth = 7;
inline constexpr std::int32_t kDepth = 9;
// 结构本身只写到 y=4（屋顶楼梯），包围盒上界按实际写入位置收窄
inline constexpr std::int32_t kTopY = 4;
// 四根原木柱子从 y=0 起，地基 replaceAirAndLiquidDownwards 从 y=-1 起向下延伸
inline constexpr std::int32_t kFoundationDepth = 1;

// Blocks.PLANKS.getStateFromMeta(BlockPlanks.EnumType.SPRUCE.getMetadata() = 1)
inline constexpr std::uint16_t kSprucePlanks = static_cast<std::uint16_t>((5 << 4) | 1);
// Blocks.LOG.getDefaultState()：橡木原木（EnumAxis.Y = 0）
inline constexpr std::uint16_t kOakLog = 17 << 4;
// Blocks.OAK_FENCE.getDefaultState()：连接位全 false，meta 0
inline constexpr std::uint16_t kOakFence = 85 << 4;
// Blocks.CRAFTING_TABLE / Blocks.CAULDRON 默认态 meta 均为 0
inline constexpr std::uint16_t kCraftingTable = 58 << 4;
inline constexpr std::uint16_t kCauldron = 118 << 4;
// Blocks.FLOWER_POT.withProperty(CONTENTS, MUSHROOM_RED)：BlockFlowerPot.getMetaFromState
// 读的是 LEGACY_DATA（默认 0），所以方块元数据仍是 0，红蘑菇内容由方块实体承载
inline constexpr std::uint16_t kFlowerPotRedMushroom = 140 << 4;
// Blocks.SPRUCE_STAIRS：BlockStairs.getMetaFromState -> 5 - FACING.getIndex()
// EnumFacing 序号 NORTH=2 EAST=5 WEST=4 SOUTH=3
inline constexpr std::uint16_t kSpruceStairsNorth = static_cast<std::uint16_t>((134 << 4) | 3);
inline constexpr std::uint16_t kSpruceStairsEast = static_cast<std::uint16_t>((134 << 4) | 0);
inline constexpr std::uint16_t kSpruceStairsWest = static_cast<std::uint16_t>((134 << 4) | 1);
inline constexpr std::uint16_t kSpruceStairsSouth = static_cast<std::uint16_t>((134 << 4) | 2);

}  // namespace swamp_hut

// ComponentScatteredFeaturePieces.SwampHut.addComponentParts 逐行转写。
// origin 为 offsetToAverageGroundLevel(..., 0) 之后的包围盒最小角，朝向按 SOUTH：
// 世界坐标 = origin + 局部坐标。
inline bool generate_swamp_hut(BlockTarget& target, JavaRandom& rand, std::int32_t origin_x,
                               std::int32_t origin_y, std::int32_t origin_z) {
    using namespace swamp_hut;

    // addComponentParts 全程不掷随机数：女巫那一段只做实体生成，不碰 Random
    (void)rand;

    // 原版组件盒是 (origin)..(origin+6, +6, +8)（宽 7、高 7、深 9），只参与放置重叠判定；
    // setBlockState 用的是「当前区块盒」。本项目一次生成整座结构，可写体积取所有实际写入
    // 位置的并集：x 0..6、z 0..8、y -1..4（原版盒 y=5..6 没有任何内容，地基则在盒下方）。
    // 地基向下挖的循环本身不受盒限制（原版同样只校验起点），与地形一致地向下延伸。
    const comp::ComponentBase base{
        .origin_x = origin_x,
        .origin_y = origin_y,
        .origin_z = origin_z,
        .box = structure::StructureBoundingBox{origin_x, origin_y - kFoundationDepth, origin_z,
                                               origin_x + kWidth - 1, origin_y + kTopY,
                                               origin_z + kDepth - 1}};

    // 地板、顶棚、门廊台阶、内墙、两侧墙、后墙（全部云杉木板）
    comp::fill_with_blocks(target, base, 1, 1, 1, 5, 1, 7, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 1, 4, 2, 5, 4, 7, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 2, 1, 0, 4, 1, 0, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 2, 2, 2, 3, 3, 2, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 1, 2, 3, 1, 3, 6, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 5, 2, 3, 5, 3, 6, kSprucePlanks, kSprucePlanks, false);
    comp::fill_with_blocks(target, base, 2, 2, 7, 4, 3, 7, kSprucePlanks, kSprucePlanks, false);

    // 四角原木柱（(1,2)、(5,2)、(1,7)、(5,7)，y 0..3）
    comp::fill_with_blocks(target, base, 1, 0, 2, 1, 3, 2, kOakLog, kOakLog, false);
    comp::fill_with_blocks(target, base, 5, 0, 2, 5, 3, 2, kOakLog, kOakLog, false);
    comp::fill_with_blocks(target, base, 1, 0, 7, 1, 3, 7, kOakLog, kOakLog, false);
    comp::fill_with_blocks(target, base, 5, 0, 7, 5, 3, 7, kOakLog, kOakLog, false);

    // 门楣栅栏、窗洞、花盆、工作台、炼药锅、门口栅栏
    comp::set_block(target, base, kOakFence, 2, 3, 2);
    comp::set_block(target, base, kOakFence, 3, 3, 7);
    comp::set_block(target, base, kStateAir, 1, 3, 4);
    comp::set_block(target, base, kStateAir, 5, 3, 4);
    comp::set_block(target, base, kStateAir, 5, 3, 5);
    comp::set_block(target, base, kFlowerPotRedMushroom, 1, 3, 5);
    comp::set_block(target, base, kCraftingTable, 3, 2, 6);
    comp::set_block(target, base, kCauldron, 4, 2, 6);
    comp::set_block(target, base, kOakFence, 1, 2, 1);
    comp::set_block(target, base, kOakFence, 5, 2, 1);

    // 屋檐：四面云杉木楼梯（北/东/西/南各自朝外）
    comp::fill_with_blocks(target, base, 0, 4, 1, 6, 4, 1, kSpruceStairsNorth,
                           kSpruceStairsNorth, false);
    comp::fill_with_blocks(target, base, 0, 4, 2, 0, 4, 7, kSpruceStairsEast,
                           kSpruceStairsEast, false);
    comp::fill_with_blocks(target, base, 6, 4, 2, 6, 4, 7, kSpruceStairsWest,
                           kSpruceStairsWest, false);
    comp::fill_with_blocks(target, base, 0, 4, 8, 6, 4, 8, kSpruceStairsSouth,
                           kSpruceStairsSouth, false);

    // 柱脚地基：四根柱子 (j,i) = (1,2)/(5,2)/(1,7)/(5,7)，从 y=-1 向下填到地面
    for (std::int32_t i = 2; i <= 7; i += 5) {
        for (std::int32_t j = 1; j <= 5; j += 4) {
            comp::replace_air_and_liquid_downwards(target, base, kOakLog, j, -1, i);
        }
    }

    // 原版 hasWitch 分支只生成 EntityWitch（坐标为局部 (2,2,2) 转世界），属于实体系统，
    // 本生成器只负责方块，故此处不再有额外动作。
    return true;
}

}  // namespace cyane::world::gen
