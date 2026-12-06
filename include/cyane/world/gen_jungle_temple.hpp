#pragma once

#include <cstdint>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"
#include "cyane/world/structure_component.hpp"

namespace cyane::world::gen {
namespace jungle_temple {

// ComponentScatteredFeaturePieces.JunglePyramid：Feature(rand, x, 64, z, 12, 10, 15)
inline constexpr std::int32_t kWidth = 12;
inline constexpr std::int32_t kHeight = 10;
inline constexpr std::int32_t kDepth = 15;
// 地宫最低一层：第 1 条 fillWithRandomizedBlocks(0, -4, 0, 11, 0, 14) 的 y 下界
inline constexpr std::int32_t kBasementDepth = 4;

// Blocks.STONE_STAIRS（1.12.2 注册名 stone_stairs，id 67）。
// BlockStairs.getMetaFromState：meta = (HALF == TOP ? 4 : 0) | (5 - FACING.getIndex())
// EnumFacing 序号 EAST=5 WEST=4 SOUTH=3 NORTH=2
inline constexpr std::uint16_t kStairsFacingEast = static_cast<std::uint16_t>((67 << 4) | 0);
inline constexpr std::uint16_t kStairsFacingWest = static_cast<std::uint16_t>((67 << 4) | 1);
inline constexpr std::uint16_t kStairsFacingSouth = static_cast<std::uint16_t>((67 << 4) | 2);
inline constexpr std::uint16_t kStairsFacingNorth = static_cast<std::uint16_t>((67 << 4) | 3);
// Blocks.TRIPWIRE_HOOK（131）：meta = FACING.getHorizontalIndex() | (ATTACHED ? 4 : 0)
// 水平序号 SOUTH=0 WEST=1 NORTH=2 EAST=3，这里的三个钩子都带 ATTACHED
inline constexpr std::uint16_t kTripwireHookSouth = static_cast<std::uint16_t>((131 << 4) | 4);
inline constexpr std::uint16_t kTripwireHookNorth = static_cast<std::uint16_t>((131 << 4) | 6);
inline constexpr std::uint16_t kTripwireHookWest = static_cast<std::uint16_t>((131 << 4) | 5);
inline constexpr std::uint16_t kTripwireHookEast = static_cast<std::uint16_t>((131 << 4) | 7);
// Blocks.TRIPWIRE（132）：meta = (POWERED ? 1 : 0) | (ATTACHED ? 4 : 0)
inline constexpr std::uint16_t kTripwireAttached = static_cast<std::uint16_t>((132 << 4) | 4);
// Blocks.REDSTONE_WIRE（55）：默认状态 meta 0
inline constexpr std::uint16_t kRedstoneWire = 55 << 4;
// Blocks.VINE（106）：meta 位 SOUTH=1 WEST=2 NORTH=4 EAST=8
inline constexpr std::uint16_t kVineSouth = static_cast<std::uint16_t>((106 << 4) | 1);
inline constexpr std::uint16_t kVineEast = static_cast<std::uint16_t>((106 << 4) | 8);
// Blocks.STONEBRICK（98）：BlockStoneBrick.CHISELED_META = 3
inline constexpr std::uint16_t kChiseledStoneBrick = static_cast<std::uint16_t>((98 << 4) | 3);
// Blocks.LEVER（69）：BlockLever.EnumOrientation.NORTH = 4
inline constexpr std::uint16_t kLeverFacingNorth = static_cast<std::uint16_t>((69 << 4) | 4);
// Blocks.STICKY_PISTON（29）：meta = FACING.getIndex()
inline constexpr std::uint16_t kStickyPistonUp = static_cast<std::uint16_t>((29 << 4) | 1);
inline constexpr std::uint16_t kStickyPistonWest = static_cast<std::uint16_t>((29 << 4) | 4);
// Blocks.UNPOWERED_REPEATER（93）：meta = FACING.getHorizontalIndex() | (DELAY - 1) << 2
inline constexpr std::uint16_t kRepeaterFacingNorth = static_cast<std::uint16_t>((93 << 4) | 2);
// Blocks.DISPENSER（23）：meta = FACING.getIndex()
inline constexpr std::uint16_t kDispenserFacingNorth = static_cast<std::uint16_t>((23 << 4) | 2);
inline constexpr std::uint16_t kDispenserFacingWest = static_cast<std::uint16_t>((23 << 4) | 4);
// Blocks.CHEST（54）：meta = FACING.getIndex()；空腔内四邻都不是满方块，
// BlockChest.correctFacing 保持默认 NORTH
inline constexpr std::uint16_t kChestFacingNorth = static_cast<std::uint16_t>((54 << 4) | 2);

// JunglePyramid.Stones.selectBlocks：nextFloat() < 0.4F → 圆石，否则苔石
[[nodiscard]] inline std::uint16_t select_stone(JavaRandom& rand) {
    return rand.next_float() < 0.4F ? kStateCobblestone : kStateMossyCobblestone;
}

// StructureComponent.fillWithRandomizedBlocks（原版所有调用都传 alwaysReplace=false）。
// 每格点先掷一次 nextFloat 选方块，再 setBlockState：可写体积之外的格点
// 虽然写不进去，但随机数照样消耗——这条顺序决定后续所有生成，不能省。
inline void fill_with_randomized_blocks(BlockTarget& target, const comp::ComponentBase& base,
                                        JavaRandom& rand, std::int32_t x_min,
                                        std::int32_t y_min, std::int32_t z_min,
                                        std::int32_t x_max, std::int32_t y_max,
                                        std::int32_t z_max) {
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                const auto state = select_stone(rand);
                comp::set_block(target, base, state, x, y, z);
            }
        }
    }
}

// StructureComponent.fillWithAir：逐格 setBlockState(AIR)，不区分六面与内部
inline void fill_with_air(BlockTarget& target, const comp::ComponentBase& base,
                          std::int32_t x_min, std::int32_t y_min, std::int32_t z_min,
                          std::int32_t x_max, std::int32_t y_max, std::int32_t z_max) {
    comp::fill_with_blocks(target, base, x_min, y_min, z_min, x_max, y_max, z_max, kStateAir,
                           kStateAir, false);
}

// StructureComponent.createDispenser：包围盒内且当前不是发射器才放，
// 放完用 nextLong() 作战利品表种子（随机数顺序的一部分）
[[nodiscard]] inline bool create_dispenser(BlockTarget& target, const comp::ComponentBase& base,
                                           JavaRandom& rand, std::int32_t x, std::int32_t y,
                                           std::int32_t z, std::uint16_t state) {
    const auto wx = base.world_x(x);
    const auto wy = base.world_y(y);
    const auto wz = base.world_z(z);
    if (!base.box.contains(wx, wy, wz) || block_id(target.get(wx, wy, wz)) == 23) {
        return false;
    }
    comp::set_block(target, base, state, x, y, z);
    (void)static_cast<std::int64_t>(rand.next_long());
    return true;
}

// StructureComponent.generateChest：包围盒内且当前不是箱子才放，同样消耗 nextLong()
[[nodiscard]] inline bool generate_chest(BlockTarget& target, const comp::ComponentBase& base,
                                         JavaRandom& rand, std::int32_t x, std::int32_t y,
                                         std::int32_t z) {
    const auto wx = base.world_x(x);
    const auto wy = base.world_y(y);
    const auto wz = base.world_z(z);
    if (!base.box.contains(wx, wy, wz) || block_id(target.get(wx, wy, wz)) == 54) {
        return false;
    }
    comp::set_block(target, base, kChestFacingNorth, x, y, z);
    // generateChest：setLootTable(LootTableList.CHESTS_JUNGLE_TEMPLE, rand.nextLong())
    emit_loot_chest(wx, wy, wz, "minecraft:chests/jungle_temple", static_cast<std::int64_t>(rand.next_long()));
    return true;
}

}  // namespace jungle_temple

// ComponentScatteredFeaturePieces.JunglePyramid.addComponentParts 逐行转写。
// origin 为定位之后的组件包围盒最小角（原版 offsetToAverageGroundLevel(..., 0) 的结果由调用方给出），
// 朝向按 SOUTH 处理：世界坐标 = origin + 局部坐标。
inline bool generate_jungle_temple(BlockTarget& target, JavaRandom& rand, std::int32_t origin_x,
                                   std::int32_t origin_y, std::int32_t origin_z) {
    using namespace jungle_temple;

    // 原版组件包围盒是 (origin)..(origin + 11, +9, +14)，只参与放置重叠判定；
    // setBlockState 用的是「当前区块盒」（x/z 16×16、y 0..255），所以局部 y=-4..-1 的
    // 地宫照样写进包围盒下方。本项目一次生成整座结构、x/z 不做裁剪，
    // 可写体积相应向下扩到地宫底部，语义等价于原版各区块写入的并集。
    const comp::ComponentBase base{
        .origin_x = origin_x,
        .origin_y = origin_y,
        .origin_z = origin_z,
        .box = structure::StructureBoundingBox{origin_x, origin_y - kBasementDepth, origin_z,
                                               origin_x + kWidth - 1, origin_y + kHeight - 1,
                                               origin_z + kDepth - 1}};

    bool placed_main_chest = false;
    bool placed_hidden_chest = false;
    bool placed_trap1 = false;
    bool placed_trap2 = false;

    // 地基与台基
    fill_with_randomized_blocks(target, base, rand, 0, -4, 0, kWidth - 1, 0, kDepth - 1);
    fill_with_randomized_blocks(target, base, rand, 2, 1, 2, 9, 2, 2);
    fill_with_randomized_blocks(target, base, rand, 2, 1, 12, 9, 2, 12);
    fill_with_randomized_blocks(target, base, rand, 2, 1, 3, 2, 2, 11);
    fill_with_randomized_blocks(target, base, rand, 9, 1, 3, 9, 2, 11);
    fill_with_randomized_blocks(target, base, rand, 1, 3, 1, 10, 6, 1);
    fill_with_randomized_blocks(target, base, rand, 1, 3, 13, 10, 6, 13);
    fill_with_randomized_blocks(target, base, rand, 1, 3, 2, 1, 6, 12);
    fill_with_randomized_blocks(target, base, rand, 10, 3, 2, 10, 6, 12);
    fill_with_randomized_blocks(target, base, rand, 2, 3, 2, 9, 3, 12);
    fill_with_randomized_blocks(target, base, rand, 2, 6, 2, 9, 6, 12);
    fill_with_randomized_blocks(target, base, rand, 3, 7, 3, 8, 7, 11);
    fill_with_randomized_blocks(target, base, rand, 4, 8, 4, 7, 8, 10);
    // 挖空
    fill_with_air(target, base, 3, 1, 3, 8, 2, 11);
    fill_with_air(target, base, 4, 3, 6, 7, 3, 9);
    fill_with_air(target, base, 2, 4, 2, 9, 5, 12);
    fill_with_air(target, base, 4, 6, 5, 7, 6, 9);
    fill_with_air(target, base, 5, 7, 6, 6, 7, 8);
    fill_with_air(target, base, 5, 1, 2, 6, 2, 2);
    fill_with_air(target, base, 5, 2, 12, 6, 2, 12);
    fill_with_air(target, base, 5, 5, 1, 6, 5, 1);
    fill_with_air(target, base, 5, 5, 13, 6, 5, 13);
    comp::set_block(target, base, kStateAir, 1, 5, 5);
    comp::set_block(target, base, kStateAir, 10, 5, 5);
    comp::set_block(target, base, kStateAir, 1, 5, 9);
    comp::set_block(target, base, kStateAir, 10, 5, 9);

    // 门廊立柱（z = 0 与 z = 14 两排）
    for (std::int32_t z = 0; z <= 14; z += 14) {
        fill_with_randomized_blocks(target, base, rand, 2, 4, z, 2, 5, z);
        fill_with_randomized_blocks(target, base, rand, 4, 4, z, 4, 5, z);
        fill_with_randomized_blocks(target, base, rand, 7, 4, z, 7, 5, z);
        fill_with_randomized_blocks(target, base, rand, 9, 4, z, 9, 5, z);
    }
    fill_with_randomized_blocks(target, base, rand, 5, 6, 0, 6, 6, 0);

    // 两侧立柱（x = 0 与 x = 11 两排）
    for (std::int32_t x = 0; x <= 11; x += 11) {
        for (std::int32_t z = 2; z <= 12; z += 2) {
            fill_with_randomized_blocks(target, base, rand, x, 4, z, x, 5, z);
        }
        fill_with_randomized_blocks(target, base, rand, x, 6, 5, x, 6, 5);
        fill_with_randomized_blocks(target, base, rand, x, 6, 9, x, 6, 9);
    }

    // 塔顶四角与门楣
    fill_with_randomized_blocks(target, base, rand, 2, 7, 2, 2, 9, 2);
    fill_with_randomized_blocks(target, base, rand, 9, 7, 2, 9, 9, 2);
    fill_with_randomized_blocks(target, base, rand, 2, 7, 12, 2, 9, 12);
    fill_with_randomized_blocks(target, base, rand, 9, 7, 12, 9, 9, 12);
    fill_with_randomized_blocks(target, base, rand, 4, 9, 4, 4, 9, 4);
    fill_with_randomized_blocks(target, base, rand, 7, 9, 4, 7, 9, 4);
    fill_with_randomized_blocks(target, base, rand, 4, 9, 10, 4, 9, 10);
    fill_with_randomized_blocks(target, base, rand, 7, 9, 10, 7, 9, 10);
    fill_with_randomized_blocks(target, base, rand, 5, 9, 7, 6, 9, 7);

    comp::set_block(target, base, kStairsFacingNorth, 5, 9, 6);
    comp::set_block(target, base, kStairsFacingNorth, 6, 9, 6);
    comp::set_block(target, base, kStairsFacingSouth, 5, 9, 8);
    comp::set_block(target, base, kStairsFacingSouth, 6, 9, 8);
    comp::set_block(target, base, kStairsFacingNorth, 4, 0, 0);
    comp::set_block(target, base, kStairsFacingNorth, 5, 0, 0);
    comp::set_block(target, base, kStairsFacingNorth, 6, 0, 0);
    comp::set_block(target, base, kStairsFacingNorth, 7, 0, 0);
    comp::set_block(target, base, kStairsFacingNorth, 4, 1, 8);
    comp::set_block(target, base, kStairsFacingNorth, 4, 2, 9);
    comp::set_block(target, base, kStairsFacingNorth, 4, 3, 10);
    comp::set_block(target, base, kStairsFacingNorth, 7, 1, 8);
    comp::set_block(target, base, kStairsFacingNorth, 7, 2, 9);
    comp::set_block(target, base, kStairsFacingNorth, 7, 3, 10);
    fill_with_randomized_blocks(target, base, rand, 4, 1, 9, 4, 1, 9);
    fill_with_randomized_blocks(target, base, rand, 7, 1, 9, 7, 1, 9);
    fill_with_randomized_blocks(target, base, rand, 4, 1, 10, 7, 2, 10);
    fill_with_randomized_blocks(target, base, rand, 5, 4, 5, 6, 4, 5);
    comp::set_block(target, base, kStairsFacingEast, 4, 4, 5);
    comp::set_block(target, base, kStairsFacingWest, 7, 4, 5);

    // 通往地宫的阶梯
    for (std::int32_t k = 0; k < 4; ++k) {
        comp::set_block(target, base, kStairsFacingSouth, 5, -k, 6 + k);
        comp::set_block(target, base, kStairsFacingSouth, 6, -k, 6 + k);
        fill_with_air(target, base, 5, -k, 7 + k, 6, -k, 9 + k);
    }

    // 地宫：先挖空三条走廊
    fill_with_air(target, base, 1, -3, 12, 10, -1, 13);
    fill_with_air(target, base, 1, -3, 1, 3, -1, 13);
    fill_with_air(target, base, 1, -3, 1, 9, -1, 5);

    for (std::int32_t z = 1; z <= 13; z += 2) {
        fill_with_randomized_blocks(target, base, rand, 1, -3, z, 1, -2, z);
    }
    for (std::int32_t z = 2; z <= 12; z += 2) {
        fill_with_randomized_blocks(target, base, rand, 1, -1, z, 3, -1, z);
    }
    fill_with_randomized_blocks(target, base, rand, 2, -2, 1, 5, -2, 1);
    fill_with_randomized_blocks(target, base, rand, 7, -2, 1, 9, -2, 1);
    fill_with_randomized_blocks(target, base, rand, 6, -3, 1, 6, -3, 1);
    fill_with_randomized_blocks(target, base, rand, 6, -1, 1, 6, -1, 1);

    // 第一组绊线陷阱：(5,-3,7) 一路铺红石到 (5,-3,1)
    comp::set_block(target, base, kTripwireHookEast, 1, -3, 8);
    comp::set_block(target, base, kTripwireHookWest, 4, -3, 8);
    comp::set_block(target, base, kTripwireAttached, 2, -3, 8);
    comp::set_block(target, base, kTripwireAttached, 3, -3, 8);
    for (std::int32_t z = 7; z >= 1; --z) {
        comp::set_block(target, base, kRedstoneWire, 5, -3, z);
    }
    comp::set_block(target, base, kRedstoneWire, 4, -3, 1);
    comp::set_block(target, base, kStateMossyCobblestone, 3, -3, 1);

    if (!placed_trap1) {
        placed_trap1 =
            create_dispenser(target, base, rand, 3, -2, 1, kDispenserFacingNorth);
    }
    comp::set_block(target, base, kVineSouth, 3, -2, 2);
    // 第二组绊线陷阱：(7,-3,1) 到 (7,-3,5) 两根钩子夹三段绊线
    comp::set_block(target, base, kTripwireHookNorth, 7, -3, 1);
    comp::set_block(target, base, kTripwireHookSouth, 7, -3, 5);
    comp::set_block(target, base, kTripwireAttached, 7, -3, 2);
    comp::set_block(target, base, kTripwireAttached, 7, -3, 3);
    comp::set_block(target, base, kTripwireAttached, 7, -3, 4);
    comp::set_block(target, base, kRedstoneWire, 8, -3, 6);
    comp::set_block(target, base, kRedstoneWire, 9, -3, 6);
    comp::set_block(target, base, kRedstoneWire, 9, -3, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 9, -3, 4);
    comp::set_block(target, base, kRedstoneWire, 9, -2, 4);

    if (!placed_trap2) {
        placed_trap2 = create_dispenser(target, base, rand, 9, -2, 3, kDispenserFacingWest);
    }
    comp::set_block(target, base, kVineEast, 8, -1, 3);
    comp::set_block(target, base, kVineEast, 8, -2, 3);

    if (!placed_main_chest) {
        placed_main_chest = generate_chest(target, base, rand, 8, -3, 3);
    }
    comp::set_block(target, base, kStateMossyCobblestone, 9, -3, 2);
    comp::set_block(target, base, kStateMossyCobblestone, 8, -3, 1);
    comp::set_block(target, base, kStateMossyCobblestone, 4, -3, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 5, -2, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 5, -1, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 6, -3, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 7, -2, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 7, -1, 5);
    comp::set_block(target, base, kStateMossyCobblestone, 8, -3, 5);
    fill_with_randomized_blocks(target, base, rand, 9, -1, 1, 9, -1, 5);

    // 暗室：凿制石砖、拉杆、粘性活塞、中继器
    fill_with_air(target, base, 8, -3, 8, 10, -1, 10);
    comp::set_block(target, base, kChiseledStoneBrick, 8, -2, 11);
    comp::set_block(target, base, kChiseledStoneBrick, 9, -2, 11);
    comp::set_block(target, base, kChiseledStoneBrick, 10, -2, 11);
    comp::set_block(target, base, kLeverFacingNorth, 8, -2, 12);
    comp::set_block(target, base, kLeverFacingNorth, 9, -2, 12);
    comp::set_block(target, base, kLeverFacingNorth, 10, -2, 12);
    fill_with_randomized_blocks(target, base, rand, 8, -3, 8, 8, -3, 10);
    fill_with_randomized_blocks(target, base, rand, 10, -3, 8, 10, -3, 10);
    comp::set_block(target, base, kStateMossyCobblestone, 10, -2, 9);
    comp::set_block(target, base, kRedstoneWire, 8, -2, 9);
    comp::set_block(target, base, kRedstoneWire, 8, -2, 10);
    comp::set_block(target, base, kRedstoneWire, 10, -1, 9);
    comp::set_block(target, base, kStickyPistonUp, 9, -2, 8);
    comp::set_block(target, base, kStickyPistonWest, 10, -2, 8);
    comp::set_block(target, base, kStickyPistonWest, 10, -1, 8);
    comp::set_block(target, base, kRepeaterFacingNorth, 10, -2, 10);

    if (!placed_hidden_chest) {
        placed_hidden_chest = generate_chest(target, base, rand, 9, -3, 10);
    }
    return true;
}

}  // namespace cyane::world::gen
