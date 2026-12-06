#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"

// MapGenStronghold / StructureStrongholdPieces / StructureStart 的逐行转写。
//
// 与原版的对应关系：
//   * 11 种可生长零件（Straight / Prison / LeftTurn / RightTurn / RoomCrossing /
//     StairsStraight / Stairs / Crossing / ChestCorridor / Library / PortalRoom）+
//     Corridor 兜底零件 + Stairs2（Start）的 createPiece / buildComponent /
//     addComponentParts 全部转写；
//   * prepareStructurePieces / canAddStructurePieces 的权重表与淘汰、
//     generatePieceFromSmallDoor 的 5 次重试、canStrongholdGoDeeper、
//     findIntersecting 的重叠判定逐行照抄；
//   * 随机数调用（nextInt / nextFloat / nextLong / nextBoolean）顺序不变，
//     nextBoolean 用 next_int(2) 实现（同一次种子递推、同一位）；
//   * getXWithOffset / getYWithOffset / getZWithOffset 的 coordBaseMode 映射
//     （含 WEST/EAST 的反射）照抄；StructureComponent.setBlockState 里的
//     withMirror / withRotation 也照抄（mirrored_rotated），因此火把、楼梯、
//     门、按钮、梯子、末地传送门框架、箱子都会随零件朝向正确变换；
//   * StructureStart.markAvailableHeight 的海平面压平照抄（整座要塞一起下移）。
//
// 三处等价替换：
//   1. 原版每个区块各跑一遍 addComponentParts，本项目一次生成整座结构：每个零件只跑
//      一遍，可写体积取该零件.addComponentParts 读写格子的并集（Piece::clip，入口门按钮
//      那格在局部 z = -1，也包含在内）。原版传入的"区块盒"在本项目中没有对应物，用这个
//      并集盒充当 getBlockStateFromPos 的越界判据；generateChest / 刷怪笼的 isVecInside
//      检查改用整座结构的并集包围盒。随机数消耗与原版"单区块一次生成"完全一致。
//   2. isLiquidInStructureBoundingBox 的扫描盒：原版是 "零件盒 ±1 与区块盒的交集"，
//      本项目没有区块盒，直接扫 "零件盒 ±1"。该判定本身不消耗随机数，但会决定这个零件
//      是否整块跳过（连同它的 nextFloat / nextLong 一起跳），因此在实心地下岩层里与原版
//      的逐区块行为一致，在水下/含水层里可能与原版有出入。
//   3. 刷怪笼 / 箱子的方块实体（刷怪笼生物 id、战利品表）不在 BlockTarget 的表示范围内，
//      只写方块状态；箱子朝向按 BlockChest.correctFacing 逐行推算（它读四个水平邻居）。
//
// 未转写（明确缺口）：
//   * MapGenStronghold.generatePositions / canSpawnStructureAtCoords / getNearestStructurePos：
//     要塞选址要遍历 Biome 注册表并按环带撒点，依赖 BiomeProvider，不属于结构生成器本体。
//   * StructureStrongholdPieces.registerStrongholdPieces（MapGenStructureIO 名字注册）：
//     本项目不落盘结构，故无对应物。

namespace cyane::world::gen {
namespace stronghold {

using Box = structure::StructureBoundingBox;

// ============================================================================
// 1.12.2 方块状态常量（id << 4 | meta）
// ============================================================================

// Blocks.STONEBRICK（98）：DEFAULT=0 MOSSY=1 CRACKED=2 CHISELED=3
inline constexpr std::uint16_t kStoneBrick = 98 << 4;
inline constexpr std::uint16_t kStoneBrickMossy = (98 << 4) | 1;
inline constexpr std::uint16_t kStoneBrickCracked = (98 << 4) | 2;
// Stones.selectBlocks 不会产出 CHISELED，这里只为对齐 meta 表
inline constexpr std::uint16_t kStoneBrickChiseled = (98 << 4) | 3;
// Blocks.MONSTER_EGG（97）：BlockSilverfish.EnumType.STONEBRICK = 2
inline constexpr std::uint16_t kMonsterEggStoneBrick = (97 << 4) | 2;
// Blocks.STONE_SLAB（44）/ Blocks.DOUBLE_STONE_SLAB（43）：
// BlockStoneSlab.EnumType.STONE=0 SMOOTHBRICK=5
inline constexpr std::uint16_t kStoneSlab = 44 << 4;
inline constexpr std::uint16_t kStoneSlabSmoothBrick = (44 << 4) | 5;
inline constexpr std::uint16_t kDoubleStoneSlab = 43 << 4;
inline constexpr std::uint16_t kCobblestone = 4 << 4;
inline constexpr std::uint16_t kPlanks = 5 << 4;
inline constexpr std::uint16_t kBookshelf = 47 << 4;
inline constexpr std::uint16_t kOakFence = 85 << 4;
inline constexpr std::uint16_t kWeb = 30 << 4;
inline constexpr std::uint16_t kIronBars = 101 << 4;
inline constexpr std::uint16_t kMobSpawner = 52 << 4;
inline constexpr std::uint16_t kEndPortal = 119 << 4;
inline constexpr std::uint16_t kFlowingLava = 11 << 4;
inline constexpr std::uint16_t kFlowingWater = 9 << 4;

// World.getSeaLevel()（主世界）
inline constexpr std::int32_t kSeaLevel = 63;
// StructureStart.markAvailableHeight(world, rand, 10)
inline constexpr std::int32_t kHeightMargin = 10;
// StructureStart 起始零件的 y（Stairs 的 3 参构造里硬编码 64）
inline constexpr std::int32_t kStartY = 64;
// StructureStrongholdPieces.generateAndAddPiece 的深度上限
inline constexpr std::int32_t kMaxDepth = 50;
// 以起始零件最小角为原点的平面半径
inline constexpr std::int32_t kMaxHorizontalSpread = 112;
// MapGenStronghold.getStructureStart 的重试上限（原版是无界 for 循环；
// 这里只作为死循环护栏，正常种子一次就命中）
inline constexpr std::int32_t kStartAttempts = 64;

// ============================================================================
// 朝向 / 零件种类 / 门
// ============================================================================

// EnumFacing 序号（与 structure.hpp / blocks.hpp 的 face 序号一致）
enum class Facing : std::int32_t { down = 0, up = 1, north = 2, south = 3, west = 4, east = 5 };

enum class Kind : std::uint8_t {
    straight,
    prison,
    left_turn,
    right_turn,
    room_crossing,
    stairs,
    stairs_straight,
    crossing,
    chest_corridor,
    library,
    portal_room,
    corridor,
};

// StructureStrongholdPieces.Stronghold.Door
enum class Door : std::uint8_t { opening, wood_door, grates, iron_door };

[[nodiscard]] constexpr std::int32_t facing_index(Facing value) noexcept {
    return static_cast<std::int32_t>(value);
}

// EnumFacing.byIndex
[[nodiscard]] constexpr Facing facing_by_index(std::int32_t index) noexcept {
    switch (index) {
        case 0: return Facing::down;
        case 1: return Facing::up;
        case 2: return Facing::north;
        case 3: return Facing::south;
        case 4: return Facing::west;
        case 5: return Facing::east;
        default: return Facing::north;
    }
}

// EnumFacing.getHorizontalIndex：SOUTH=0 WEST=1 NORTH=2 EAST=3
[[nodiscard]] constexpr std::int32_t horizontal_index(Facing value) noexcept {
    switch (value) {
        case Facing::south: return 0;
        case Facing::west: return 1;
        case Facing::north: return 2;
        case Facing::east: return 3;
        default: return 0;
    }
}

// EnumFacing.byHorizontalIndex
[[nodiscard]] constexpr Facing facing_by_horizontal_index(std::int32_t index) noexcept {
    switch (index & 3) {
        case 0: return Facing::south;
        case 1: return Facing::west;
        case 2: return Facing::north;
        case 3: return Facing::east;
        default: return Facing::south;
    }
}

[[nodiscard]] constexpr bool along_z(Facing value) noexcept {
    return value == Facing::north || value == Facing::south;
}

// EnumFacing.getOpposite
[[nodiscard]] constexpr Facing opposite(Facing value) noexcept {
    switch (value) {
        case Facing::north: return Facing::south;
        case Facing::south: return Facing::north;
        case Facing::west: return Facing::east;
        case Facing::east: return Facing::west;
        case Facing::up: return Facing::down;
        case Facing::down: return Facing::up;
    }
    return value;
}

[[nodiscard]] constexpr std::int32_t facing_dx(Facing value) noexcept {
    return value == Facing::east ? 1 : (value == Facing::west ? -1 : 0);
}

[[nodiscard]] constexpr std::int32_t facing_dz(Facing value) noexcept {
    return value == Facing::south ? 1 : (value == Facing::north ? -1 : 0);
}

// ============================================================================
// 方块状态的 mirror / rotation（StructureComponent.setBlockState）
// ============================================================================

// EnumFacing.rotateY（Rotation.CLOCKWISE_90.rotate）
[[nodiscard]] constexpr Facing rotate_y(Facing value) noexcept {
    switch (value) {
        case Facing::north: return Facing::east;
        case Facing::east: return Facing::south;
        case Facing::south: return Facing::west;
        case Facing::west: return Facing::north;
        default: return value;
    }
}

[[nodiscard]] constexpr Facing rotate_yccw(Facing value) noexcept {
    switch (value) {
        case Facing::north: return Facing::west;
        case Facing::west: return Facing::south;
        case Facing::south: return Facing::east;
        case Facing::east: return Facing::north;
        default: return value;
    }
}

// Mirror.LEFT_RIGHT.mirror：NORTH<->SOUTH，EAST/WEST 不变；toRotation 对 Z 轴朝向往返 180°
[[nodiscard]] constexpr Facing mirror_left_right(Facing value) noexcept {
    if (value == Facing::north) {
        return Facing::south;
    }
    if (value == Facing::south) {
        return Facing::north;
    }
    return value;
}

// 先 withMirror(LEFT_RIGHT) 再 withRotation(CLOCKWISE_90)
[[nodiscard]] constexpr Facing transform_facing(Facing value, bool mirror, bool rotate) noexcept {
    Facing result = mirror ? mirror_left_right(value) : value;
    if (rotate) {
        result = rotate_y(result);
    }
    return result;
}

// BlockTorch.getMetaFromState：EAST=1 WEST=2 SOUTH=3 NORTH=4 UP=5
[[nodiscard]] constexpr std::uint16_t torch_state(Facing value) noexcept {
    switch (value) {
        case Facing::east: return static_cast<std::uint16_t>((50 << 4) | 1);
        case Facing::west: return static_cast<std::uint16_t>((50 << 4) | 2);
        case Facing::south: return static_cast<std::uint16_t>((50 << 4) | 3);
        case Facing::north: return static_cast<std::uint16_t>((50 << 4) | 4);
        default: return static_cast<std::uint16_t>((50 << 4) | 5);
    }
}

[[nodiscard]] constexpr Facing torch_facing(std::uint16_t meta) noexcept {
    switch (meta & 7) {
        case 1: return Facing::east;
        case 2: return Facing::west;
        case 3: return Facing::south;
        case 4: return Facing::north;
        default: return Facing::up;
    }
}

// BlockLadder：meta 就是 EnumFacing 序号
[[nodiscard]] constexpr std::uint16_t ladder_state(Facing value) noexcept {
    return static_cast<std::uint16_t>((65 << 4) | static_cast<std::uint16_t>(facing_index(value)));
}

// BlockStairs.getMetaFromState：meta = (HALF==TOP ? 4 : 0) | (5 - FACING.getIndex())
[[nodiscard]] constexpr std::uint16_t stairs_state(std::uint16_t id, Facing value) noexcept {
    return static_cast<std::uint16_t>((id << 4) | static_cast<std::uint16_t>(5 - facing_index(value)));
}

// BlockButton.getMetaFromState：DOWN=0 EAST=1 WEST=2 SOUTH=3 NORTH=4 UP=5
[[nodiscard]] constexpr std::uint16_t button_state(Facing value) noexcept {
    switch (value) {
        case Facing::down: return static_cast<std::uint16_t>(77 << 4);
        case Facing::east: return static_cast<std::uint16_t>((77 << 4) | 1);
        case Facing::west: return static_cast<std::uint16_t>((77 << 4) | 2);
        case Facing::south: return static_cast<std::uint16_t>((77 << 4) | 3);
        case Facing::north: return static_cast<std::uint16_t>((77 << 4) | 4);
        default: return static_cast<std::uint16_t>((77 << 4) | 5);
    }
}

[[nodiscard]] constexpr Facing button_facing(std::uint16_t meta) noexcept {
    switch (meta & 7) {
        case 0: return Facing::down;
        case 1: return Facing::east;
        case 2: return Facing::west;
        case 3: return Facing::south;
        case 4: return Facing::north;
        default: return Facing::up;
    }
}

// BlockEndPortalFrame.getMetaFromState：meta = FACING.getHorizontalIndex() | (EYE ? 4 : 0)
[[nodiscard]] constexpr std::uint16_t end_portal_frame_state(Facing value, bool eye) noexcept {
    return static_cast<std::uint16_t>((120 << 4) | static_cast<std::uint16_t>(horizontal_index(value)) |
                                      static_cast<std::uint16_t>(eye ? 4 : 0));
}

// BlockDoor.getMetaFromState：下半 = rotateY(FACING).getHorizontalIndex() | (OPEN ? 4 : 0)
[[nodiscard]] constexpr std::uint16_t door_lower_state(std::uint16_t id, Facing value) noexcept {
    return static_cast<std::uint16_t>((id << 4) | static_cast<std::uint16_t>(horizontal_index(rotate_y(value))));
}

// 上半 = 8 | (HINGE==RIGHT ? 1 : 0) | (POWERED ? 2 : 0)
[[nodiscard]] constexpr std::uint16_t door_upper_state(std::uint16_t id, bool hinge_right) noexcept {
    return static_cast<std::uint16_t>((id << 4) | 8 | static_cast<std::uint16_t>(hinge_right ? 1 : 0));
}

// BlockDoor.getStateFromMeta：FACING = byHorizontalIndex(meta & 3).rotateYCCW()
[[nodiscard]] constexpr Facing door_facing(std::uint16_t meta) noexcept {
    return rotate_yccw(facing_by_horizontal_index(meta & 3));
}

// StructureComponent.setBlockState 的 withMirror / withRotation。
// coordBaseMode 决定 mirror / rotation：SOUTH=左反(NONE 旋转)、WEST=左反+90°、EAST=90°。
[[nodiscard]] inline std::uint16_t mirrored_rotated(std::uint16_t state,
                                                     std::optional<Facing> coord_base) noexcept {
    if (!coord_base) {
        return state;
    }
    const bool mirror = *coord_base == Facing::south || *coord_base == Facing::west;
    const bool rotate = *coord_base == Facing::west || *coord_base == Facing::east;
    if (!mirror && !rotate) {
        return state;
    }
    const auto id = block_id(state);
    const auto meta = state_meta(state);
    switch (id) {
        case 50:  // BlockTorch
            return torch_state(transform_facing(torch_facing(meta), mirror, rotate));
        case 65:  // BlockLadder
            return ladder_state(
                transform_facing(facing_by_index(static_cast<std::int32_t>(meta & 7)), mirror, rotate));
        case 54: {  // BlockChest：meta 是 FACING.getIndex()（不是水平序号）
            Facing facing = facing_by_index(static_cast<std::int32_t>(meta & 7));
            if (facing == Facing::up || facing == Facing::down) {
                facing = Facing::north;  // getStateFromMeta 对 Y 轴的回退
            }
            return static_cast<std::uint16_t>(
                (54 << 4) | static_cast<std::uint16_t>(facing_index(transform_facing(facing, mirror, rotate))));
        }
        case 67:  // BlockStairs
        case 109: {
            const auto facing = facing_by_index(5 - static_cast<std::int32_t>(meta & 3));
            return stairs_state(id, transform_facing(facing, mirror, rotate));
        }
        case 77:  // BlockButton
            return button_state(transform_facing(button_facing(meta), mirror, rotate));
        case 120:  // BlockEndPortalFrame
            return end_portal_frame_state(
                transform_facing(facing_by_horizontal_index(meta & 3), mirror, rotate), (meta & 4) != 0);
        case 64:  // BlockDoor（橡木/铁门）
        case 71: {
            if ((meta & 8) != 0) {
                // 上半：withRotation 不改朝向，withMirror 只循环 HINGE
                return mirror ? static_cast<std::uint16_t>(state ^ 1U) : state;
            }
            return static_cast<std::uint16_t>(
                door_lower_state(id, transform_facing(door_facing(meta), mirror, rotate)) | (meta & 4));
        }
        default:
            // 铁栏杆（BlockPane 连接位默认全 false）、台阶/石块等无朝向属性，mirror/rotation 不改 meta
            return state;
    }
}

// ============================================================================
// 零件
// ============================================================================

struct Piece {
    Kind kind{Kind::corridor};
    std::int32_t component_type{0};     // StructureComponent.componentType
    std::optional<Facing> coord_base{};  // StructureComponent.coordBaseMode
    Box box{};                           // this.boundingBox：只用于重叠判定
    Box clip{};                          // 本零件实际读写的格子（代替原版"区块盒"）
    Door entry_door{Door::opening};

    // Straight
    bool expands_x{false};
    bool expands_z{false};
    // Crossing
    bool left_low{false};
    bool left_high{false};
    bool right_low{false};
    bool right_high{false};
    // RoomCrossing
    std::int32_t room_type{0};
    // Library
    bool tall{false};
    // ChestCorridor / PortalRoom / Stairs / Corridor
    bool has_made_chest{false};
    bool has_spawner{false};
    bool source{false};
    std::int32_t steps{0};
};

// StructureStrongholdPieces.PieceWeight（Library / PortalRoom 的匿名子类用 depth_limit 表达）
struct PieceWeight {
    Kind piece_class{Kind::straight};
    std::int32_t piece_weight{0};
    std::int32_t instances_spawned{0};
    std::int32_t instances_limit{0};
    std::int32_t depth_limit{0};
    bool removed{false};  // structurePieceList.remove(pieceweight)

    [[nodiscard]] constexpr bool can_spawn_more_structures_of_type(std::int32_t count) const noexcept {
        return (instances_limit == 0 || instances_spawned < instances_limit) &&
               (depth_limit == 0 || count > depth_limit);
    }
    [[nodiscard]] constexpr bool can_spawn_more_structures() const noexcept {
        return instances_limit == 0 || instances_spawned < instances_limit;
    }
};

// StructureStrongholdPieces.PIECE_WEIGHTS（顺序即权重表顺序，不能重排）
inline constexpr PieceWeight kPieceWeights[] = {
    {.piece_class = Kind::straight, .piece_weight = 40},
    {.piece_class = Kind::prison, .piece_weight = 5, .instances_limit = 5},
    {.piece_class = Kind::left_turn, .piece_weight = 20},
    {.piece_class = Kind::right_turn, .piece_weight = 20},
    {.piece_class = Kind::room_crossing, .piece_weight = 10, .instances_limit = 6},
    {.piece_class = Kind::stairs_straight, .piece_weight = 5, .instances_limit = 5},
    {.piece_class = Kind::stairs, .piece_weight = 5, .instances_limit = 5},
    {.piece_class = Kind::crossing, .piece_weight = 5, .instances_limit = 4},
    {.piece_class = Kind::chest_corridor, .piece_weight = 5, .instances_limit = 4},
    {.piece_class = Kind::library, .piece_weight = 10, .instances_limit = 2, .depth_limit = 4},
    {.piece_class = Kind::portal_room, .piece_weight = 20, .instances_limit = 1, .depth_limit = 5},
};

// ============================================================================
// 坐标映射与写入
// ============================================================================

[[nodiscard]] constexpr std::int32_t iabs(std::int32_t value) noexcept {
    return value < 0 ? -value : value;
}

// StructureComponent.getXWithOffset
[[nodiscard]] inline std::int32_t world_x(const Piece& piece, std::int32_t x,
                                          std::int32_t z) noexcept {
    if (!piece.coord_base) {
        return x;
    }
    switch (*piece.coord_base) {
        case Facing::north:
        case Facing::south:
            return piece.box.min_x + x;
        case Facing::west:
            return piece.box.max_x - z;
        case Facing::east:
            return piece.box.min_x + z;
        default:
            return x;
    }
}

// StructureComponent.getYWithOffset
[[nodiscard]] inline std::int32_t world_y(const Piece& piece, std::int32_t y) noexcept {
    return piece.coord_base ? y + piece.box.min_y : y;
}

// StructureComponent.getZWithOffset
[[nodiscard]] inline std::int32_t world_z(const Piece& piece, std::int32_t x,
                                          std::int32_t z) noexcept {
    if (!piece.coord_base) {
        return z;
    }
    switch (*piece.coord_base) {
        case Facing::north:
            return piece.box.max_z - z;
        case Facing::south:
            return piece.box.min_z + z;
        case Facing::west:
        case Facing::east:
            return piece.box.min_z + x;
        default:
            return z;
    }
}

// 把局部长方体映射成世界包围盒（映射是轴对齐的旋转/反射）
[[nodiscard]] inline Box local_box(const Piece& piece, std::int32_t x1, std::int32_t y1,
                                   std::int32_t z1, std::int32_t x2, std::int32_t y2,
                                   std::int32_t z2) noexcept {
    Box out = Box::get_new_bounding_box();
    const std::int32_t xs[2] = {x1, x2};
    const std::int32_t zs[2] = {z1, z2};
    for (const std::int32_t lx : xs) {
        for (const std::int32_t lz : zs) {
            const auto wx = world_x(piece, lx, lz);
            const auto wz = world_z(piece, lx, lz);
            out.min_x = wx < out.min_x ? wx : out.min_x;
            out.max_x = wx > out.max_x ? wx : out.max_x;
            out.min_z = wz < out.min_z ? wz : out.min_z;
            out.max_z = wz > out.max_z ? wz : out.max_z;
        }
    }
    out.min_y = world_y(piece, y1 < y2 ? y1 : y2);
    out.max_y = world_y(piece, y1 < y2 ? y2 : y1);
    return out;
}

// StructureBoundingBox.getComponentToAddBoundingBox
[[nodiscard]] inline Box ctb(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t x_min,
                             std::int32_t y_min, std::int32_t z_min, std::int32_t x_max,
                             std::int32_t y_max, std::int32_t z_max, Facing facing) noexcept {
    return Box::get_component_to_add_bounding_box(x, y, z, x_min, y_min, z_min, x_max, y_max,
                                                  z_max, facing_index(facing));
}

// StructureComponent.setBlockState：坐标映射 + 裁剪 + withMirror/withRotation
inline void set_block(BlockTarget& target, const Piece& piece, std::uint16_t state,
                      std::int32_t x, std::int32_t y, std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (!piece.clip.contains(wx, wy, wz)) {
        return;
    }
    target.set(wx, wy, wz, mirrored_rotated(state, piece.coord_base));
}

// StructureComponent.getBlockStateFromPos：裁剪盒外按空气
[[nodiscard]] inline std::uint16_t get_block(const BlockTarget& target, const Piece& piece,
                                             std::int32_t x, std::int32_t y, std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (!piece.clip.contains(wx, wy, wz)) {
        return kStateAir;
    }
    return target.get(wx, wy, wz);
}

// StructureComponent.fillWithBlocks
inline void fill_with_blocks(BlockTarget& target, const Piece& piece, std::int32_t x_min,
                             std::int32_t y_min, std::int32_t z_min, std::int32_t x_max,
                             std::int32_t y_max, std::int32_t z_max, std::uint16_t boundary,
                             std::uint16_t inside, bool existing_only = false) {
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                if (existing_only && get_block(target, piece, x, y, z) == kStateAir) {
                    continue;
                }
                const bool boundary_cell = y == y_min || y == y_max || x == x_min ||
                                           x == x_max || z == z_min || z == z_max;
                set_block(target, piece, boundary_cell ? boundary : inside, x, y, z);
            }
        }
    }
}

// StructureStrongholdPieces.Stones.selectBlocks（wall=false 时不消耗随机数）
[[nodiscard]] inline std::uint16_t select_stones(JavaRandom& rand, bool wall) {
    if (!wall) {
        return kStateAir;
    }
    const float f = rand.next_float();
    if (f < 0.2F) {
        return kStoneBrickCracked;
    }
    if (f < 0.5F) {
        return kStoneBrickMossy;
    }
    if (f < 0.55F) {
        return kMonsterEggStoneBrick;
    }
    return kStoneBrick;
}

// StructureComponent.fillWithRandomizedBlocks：
// alwaysReplace=true 时只覆盖"原本非空气"的格子（要塞外壳不向空气/洞穴外扩）
inline void fill_with_randomized_blocks(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                                        std::int32_t x_min, std::int32_t y_min, std::int32_t z_min,
                                        std::int32_t x_max, std::int32_t y_max, std::int32_t z_max,
                                        bool always_replace) {
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                if (always_replace && get_block(target, piece, x, y, z) == kStateAir) {
                    continue;
                }
                const bool wall = y == y_min || y == y_max || x == x_min || x == x_max ||
                                  z == z_min || z == z_max;
                set_block(target, piece, select_stones(rand, wall), x, y, z);
            }
        }
    }
}

// StructureComponent.generateMaybeBox（要塞只在 Library 里用它铺蜘蛛网：
// requireNonAir=false、requiredSkylight=0，故不读方块也不看天光）
inline void generate_maybe_box(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                               float chance, std::int32_t x1, std::int32_t y1, std::int32_t z1,
                               std::int32_t x2, std::int32_t y2, std::int32_t z2,
                               std::uint16_t edge_state, std::uint16_t inside_state,
                               bool require_non_air, std::int32_t required_skylight) {
    for (std::int32_t y = y1; y <= y2; ++y) {
        for (std::int32_t x = x1; x <= x2; ++x) {
            for (std::int32_t z = z1; z <= z2; ++z) {
                // nextFloat 每格都掷，命中判定在其后 —— 顺序不能动
                if (rand.next_float() <= chance &&
                    (!require_non_air || get_block(target, piece, x, y, z) != kStateAir) &&
                    required_skylight <= 0) {
                    const bool boundary_cell = y == y1 || y == y2 || x == x1 || x == x2 ||
                                               z == z1 || z == z2;
                    set_block(target, piece, boundary_cell ? edge_state : inside_state, x, y, z);
                }
            }
        }
    }
}

// StructureComponent.randomlyPlaceBlock
inline void randomly_place_block(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                                 float chance, std::int32_t x, std::int32_t y, std::int32_t z,
                                 std::uint16_t state) {
    if (rand.next_float() < chance) {
        set_block(target, piece, state, x, y, z);
    }
}

// Block.isFullBlock() = isFullCube() && isOpaqueCube()。只用于 BlockChest.correctFacing：
// 要塞里出现的实心方块（石砖/苔石砖/裂石砖/蠹虫石砖/木板/书架/圆石/双石台阶）返回 true，
// 其余（空气、液体、蛛网、火把、台阶、楼梯、栅栏、铁栏杆、门、按钮、梯子、传送门等）返回 false。
[[nodiscard]] constexpr bool is_full_block(std::uint16_t state) noexcept {
    switch (block_id(state)) {
        case 0:
        case 6:
        case 8:
        case 9:
        case 10:
        case 11:
        case 18:
        case 20:
        case 30:
        case 31:
        case 32:
        case 37:
        case 38:
        case 39:
        case 40:
        case 44:
        case 50:
        case 51:
        case 54:
        case 63:
        case 64:
        case 65:
        case 67:
        case 68:
        case 69:
        case 70:
        case 71:
        case 72:
        case 75:
        case 76:
        case 77:
        case 78:
        case 83:
        case 85:
        case 95:
        case 101:
        case 102:
        case 106:
        case 109:
        case 111:
        case 119:
        case 120:
        case 131:
        case 132:
        case 140:
        case 160:
        case 161:
        case 171:
            return false;
        default:
            return true;
    }
}

// BlockChest.correctFacing（逐行转写；邻居用原始世界状态，不受零件裁剪盒影响）
[[nodiscard]] inline Facing chest_facing(const BlockTarget& target, std::int32_t x, std::int32_t y,
                                         std::int32_t z) {
    // EnumFacing.Plane.HORIZONTAL：SOUTH / WEST / NORTH / EAST
    constexpr std::array<Facing, 4> kHorizontal = {Facing::south, Facing::west, Facing::north,
                                                   Facing::east};
    std::optional<Facing> full{};
    for (const Facing f : kHorizontal) {
        const auto neighbor = target.get(x + facing_dx(f), y, z + facing_dz(f));
        if (block_id(neighbor) == 54) {
            return Facing::north;  // 已相邻箱子：原样返回默认状态（FACING = NORTH）
        }
        if (is_full_block(neighbor)) {
            if (full) {
                full.reset();
                break;
            }
            full = f;
        }
    }
    if (full) {
        return opposite(*full);
    }
    const auto probe = [&](Facing f) {
        return is_full_block(target.get(x + facing_dx(f), y, z + facing_dz(f)));
    };
    Facing result = Facing::north;  // Blocks.CHEST.getDefaultState() 的 FACING
    if (probe(result)) {
        result = opposite(result);
    }
    if (probe(result)) {
        result = rotate_y(result);
    }
    if (probe(result)) {
        result = opposite(result);
    }
    return result;
}

// StructureComponent.generateChest：注意原版直接走 world.setBlockState，
// 因此箱子的朝向不做 withMirror/withRotation；只有放成功才消耗一次 nextLong。
[[nodiscard]] inline bool generate_chest(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                         const Box& area, std::int32_t x, std::int32_t y,
                                         std::int32_t z, std::string_view table) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (!area.contains(wx, wy, wz) || block_id(target.get(wx, wy, wz)) == 54) {
        return false;
    }
    // BlockChest.getMetaFromState：meta = FACING.getIndex()
    const auto facing = chest_facing(target, wx, wy, wz);
    target.set(wx, wy, wz,
               static_cast<std::uint16_t>((54 << 4) |
                                          static_cast<std::uint16_t>(facing_index(facing))));
    // generateChest：setLootTable(table, rand.nextLong())
    emit_loot_chest(wx, wy, wz, table, static_cast<std::int64_t>(rand.next_long()));
    return true;
}

// Material.isLiquid()
[[nodiscard]] constexpr bool is_liquid(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    return id == 8 || id == 9 || id == 10 || id == 11;
}

// StructureComponent.isLiquidInStructureBoundingBox（扫描零件盒 ±1 的六个面）
[[nodiscard]] inline bool is_liquid_in_box(const BlockTarget& target, const Box& box) {
    const auto x1 = box.min_x - 1;
    const auto y1 = box.min_y - 1;
    const auto z1 = box.min_z - 1;
    const auto x2 = box.max_x + 1;
    const auto y2 = box.max_y + 1;
    const auto z2 = box.max_z + 1;
    for (std::int32_t x = x1; x <= x2; ++x) {
        for (std::int32_t z = z1; z <= z2; ++z) {
            if (is_liquid(target.get(x, y1, z)) || is_liquid(target.get(x, y2, z))) {
                return true;
            }
        }
    }
    for (std::int32_t x = x1; x <= x2; ++x) {
        for (std::int32_t y = y1; y <= y2; ++y) {
            if (is_liquid(target.get(x, y, z1)) || is_liquid(target.get(x, y, z2))) {
                return true;
            }
        }
    }
    for (std::int32_t z = z1; z <= z2; ++z) {
        for (std::int32_t y = y1; y <= y2; ++y) {
            if (is_liquid(target.get(x1, y, z)) || is_liquid(target.get(x2, y, z))) {
                return true;
            }
        }
    }
    return false;
}

// StructureStrongholdPieces.Stronghold.placeDoor
inline void place_door(BlockTarget& target, const Piece& piece, Door door, std::int32_t x,
                       std::int32_t y, std::int32_t z) {
    switch (door) {
        case Door::opening:
            fill_with_blocks(target, piece, x, y, z, x + 2, y + 2, z, kStateAir, kStateAir);
            break;
        case Door::wood_door:
            set_block(target, piece, kStoneBrick, x, y, z);
            set_block(target, piece, kStoneBrick, x, y + 1, z);
            set_block(target, piece, kStoneBrick, x, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 1, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 2, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 2, y + 1, z);
            set_block(target, piece, kStoneBrick, x + 2, y, z);
            set_block(target, piece, door_lower_state(64, Facing::north), x + 1, y, z);
            set_block(target, piece, door_upper_state(64, false), x + 1, y + 1, z);
            break;
        case Door::grates:
            set_block(target, piece, kStateAir, x + 1, y, z);
            set_block(target, piece, kStateAir, x + 1, y + 1, z);
            set_block(target, piece, kIronBars, x, y, z);
            set_block(target, piece, kIronBars, x, y + 1, z);
            set_block(target, piece, kIronBars, x, y + 2, z);
            set_block(target, piece, kIronBars, x + 1, y + 2, z);
            set_block(target, piece, kIronBars, x + 2, y + 2, z);
            set_block(target, piece, kIronBars, x + 2, y + 1, z);
            set_block(target, piece, kIronBars, x + 2, y, z);
            break;
        case Door::iron_door:
            set_block(target, piece, kStoneBrick, x, y, z);
            set_block(target, piece, kStoneBrick, x, y + 1, z);
            set_block(target, piece, kStoneBrick, x, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 1, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 2, y + 2, z);
            set_block(target, piece, kStoneBrick, x + 2, y + 1, z);
            set_block(target, piece, kStoneBrick, x + 2, y, z);
            set_block(target, piece, door_lower_state(71, Facing::north), x + 1, y, z);
            set_block(target, piece, door_upper_state(71, false), x + 1, y + 1, z);
            set_block(target, piece, button_state(Facing::north), x + 2, y + 1, z + 1);
            set_block(target, piece, button_state(Facing::south), x + 2, y + 1, z - 1);
            break;
    }
}

// StructureStrongholdPieces.Stronghold.getRandomDoor
[[nodiscard]] inline Door random_door(JavaRandom& rand) {
    switch (rand.next_int(5)) {
        case 2:
            return Door::wood_door;
        case 3:
            return Door::grates;
        case 4:
            return Door::iron_door;
        default:
            return Door::opening;
    }
}

// StructureStrongholdPieces.Stronghold.canStrongholdGoDeeper
[[nodiscard]] constexpr bool can_go_deeper(const Box& box) noexcept {
    return box.min_y > 10;
}

// ============================================================================
// 生长上下文（StructureStrongholdPieces 的静态状态 + StructureStart）
// ============================================================================

struct Builder {
    JavaRandom& rand;
    Box start_box{};                     // Stairs2 的 boundingBox（112 格半径判定用）
    // deque：buildComponent 里持有 Piece& 的同时还可能 push 子零件，vector 会悬垂
    std::deque<Piece> pieces{};          // StructureStart.components
    std::vector<std::size_t> pending{};  // Stairs2.pendingChildren
    std::vector<PieceWeight> weights{};  // structurePieceList
    std::optional<std::size_t> last_placed{};  // Stairs2.lastPlaced
    std::optional<Kind> strong_component_type{};  // strongComponentType
    std::int32_t total_weight{0};
    std::optional<std::size_t> portal_room{};

    void prepare_structure_pieces();
    [[nodiscard]] bool can_add_structure_pieces();
    [[nodiscard]] Piece* find_intersecting(const Box& area) noexcept;
    [[nodiscard]] std::size_t push(Piece piece);
    [[nodiscard]] std::optional<Piece> find_and_create_piece_factory(Kind kind, std::int32_t x,
                                                                     std::int32_t y, std::int32_t z,
                                                                     Facing facing,
                                                                     std::int32_t depth);
    [[nodiscard]] std::optional<Box> find_piece_box(std::int32_t x, std::int32_t y, std::int32_t z,
                                                    Facing facing);
    [[nodiscard]] std::optional<Piece> generate_piece_from_small_door(std::int32_t x, std::int32_t y,
                                                                      std::int32_t z, Facing facing,
                                                                      std::int32_t depth);
    bool generate_and_add_piece(std::int32_t x, std::int32_t y, std::int32_t z, Facing facing,
                                std::int32_t depth);
    bool get_next_component_normal(const Piece& piece, std::int32_t dx, std::int32_t dy);
    bool get_next_component_x(const Piece& piece, std::int32_t dy, std::int32_t dz);
    bool get_next_component_z(const Piece& piece, std::int32_t dy, std::int32_t dz);
    void build_component(std::size_t index);
};

// 本零件实际读写的格子（代替原版传入的"区块盒"）。
// 入口门一律开在局部 z = 0：placeDoor(IRON_DOOR) 会在 z = -1 再放一个按钮，
// 那一格落在零件包围盒之外，但仍在原版的区块盒里，所以局部 z 下界取 -1。
[[nodiscard]] inline Box compute_clip(const Piece& piece) {
    switch (piece.kind) {
        case Kind::straight:
        case Kind::chest_corridor:
            return local_box(piece, 0, 0, -1, 4, 4, 6);
        case Kind::prison:
            return local_box(piece, 0, 0, -1, 8, 4, 10);
        case Kind::left_turn:
        case Kind::right_turn:
            return local_box(piece, 0, 0, -1, 4, 4, 4);
        case Kind::room_crossing:
            return local_box(piece, 0, 0, -1, 10, 6, 10);
        case Kind::stairs:
            return local_box(piece, 0, 0, -1, 4, 10, 4);
        case Kind::stairs_straight:
            return local_box(piece, 0, 0, -1, 4, 10, 7);
        case Kind::crossing:
            return local_box(piece, 0, 0, -1, 9, 8, 10);
        case Kind::library:
            return local_box(piece, 0, 0, -1, 13, piece.tall ? 10 : 5, 14);
        case Kind::portal_room:
            // 传送门房间的门是 GRATES，没有按钮，故不需要外扩
            return local_box(piece, 0, 0, 0, 10, 7, 15);
        case Kind::corridor:
            // 兜底走廊不放开洞门
            return local_box(piece, 0, 0, 0, 4, 4, piece.steps - 1);
    }
    return piece.box;
}

inline std::size_t Builder::push(Piece piece) {
    piece.clip = compute_clip(piece);
    pieces.push_back(std::move(piece));
    return pieces.size() - 1;
}

inline void Builder::prepare_structure_pieces() {
    weights.assign(std::begin(kPieceWeights), std::end(kPieceWeights));
    strong_component_type.reset();
    last_placed.reset();
}

// StructureStrongholdPieces.canAddStructurePieces
inline bool Builder::can_add_structure_pieces() {
    bool found = false;
    total_weight = 0;
    for (auto& weight : weights) {
        if (weight.removed) {
            continue;
        }
        if (weight.instances_limit > 0 && weight.instances_spawned < weight.instances_limit) {
            found = true;
        }
        total_weight += weight.piece_weight;
    }
    return found;
}

// StructureComponent.findIntersecting
inline Piece* Builder::find_intersecting(const Box& area) noexcept {
    for (auto& piece : pieces) {
        if (piece.box.intersects(area)) {
            return &piece;
        }
    }
    return nullptr;
}

[[nodiscard]] inline Piece make_base(Kind kind, std::int32_t depth, Facing facing, const Box& box) {
    Piece piece;
    piece.kind = kind;
    piece.component_type = depth;
    piece.coord_base = facing;
    piece.box = box;
    return piece;
}

// StructureStrongholdPieces.findAndCreatePieceFactory：每个 createPiece 先算包围盒，
// 只有 canStrongholdGoDeeper && findIntersecting == null 时才 new（才会消耗随机数）
inline std::optional<Piece> Builder::find_and_create_piece_factory(Kind kind, std::int32_t x,
                                                                   std::int32_t y, std::int32_t z,
                                                                   Facing facing,
                                                                   std::int32_t depth) {
    switch (kind) {
        case Kind::straight: {
            const auto box = ctb(x, y, z, -1, -1, 0, 5, 5, 7, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::straight, depth, facing, box);
            piece.entry_door = random_door(rand);
            piece.expands_x = rand.next_int(2) == 0;
            piece.expands_z = rand.next_int(2) == 0;
            return piece;
        }
        case Kind::prison: {
            const auto box = ctb(x, y, z, -1, -1, 0, 9, 5, 11, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::prison, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::left_turn: {
            const auto box = ctb(x, y, z, -1, -1, 0, 5, 5, 5, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::left_turn, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::right_turn: {
            // RightTurn 没有自己的构造器，继承 LeftTurn 的
            const auto box = ctb(x, y, z, -1, -1, 0, 5, 5, 5, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::right_turn, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::room_crossing: {
            const auto box = ctb(x, y, z, -4, -1, 0, 11, 7, 11, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::room_crossing, depth, facing, box);
            piece.entry_door = random_door(rand);
            piece.room_type = rand.next_int(5);
            return piece;
        }
        case Kind::stairs_straight: {
            const auto box = ctb(x, y, z, -1, -7, 0, 5, 11, 8, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::stairs_straight, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::stairs: {
            const auto box = ctb(x, y, z, -1, -7, 0, 5, 11, 5, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::stairs, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::crossing: {
            const auto box = ctb(x, y, z, -4, -3, 0, 10, 9, 11, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::crossing, depth, facing, box);
            piece.entry_door = random_door(rand);
            piece.left_low = rand.next_int(2) != 0;
            piece.left_high = rand.next_int(2) != 0;
            piece.right_low = rand.next_int(2) != 0;
            piece.right_high = rand.next_int(3) > 0;
            return piece;
        }
        case Kind::chest_corridor: {
            const auto box = ctb(x, y, z, -1, -1, 0, 5, 5, 7, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            Piece piece = make_base(Kind::chest_corridor, depth, facing, box);
            piece.entry_door = random_door(rand);
            return piece;
        }
        case Kind::library: {
            auto box = ctb(x, y, z, -4, -1, 0, 14, 11, 15, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                box = ctb(x, y, z, -4, -1, 0, 14, 6, 15, facing);
                if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                    return std::nullopt;
                }
            }
            Piece piece = make_base(Kind::library, depth, facing, box);
            piece.entry_door = random_door(rand);
            piece.tall = box.get_y_size() > 6;
            return piece;
        }
        case Kind::portal_room: {
            const auto box = ctb(x, y, z, -4, -1, 0, 11, 8, 16, facing);
            if (!can_go_deeper(box) || find_intersecting(box) != nullptr) {
                return std::nullopt;
            }
            // PortalRoom 的构造器不掷随机数（没有 entryDoor）
            return make_base(Kind::portal_room, depth, facing, box);
        }
        case Kind::corridor:
            break;
    }
    return std::nullopt;
}

// Corridor.findPieceBox
inline std::optional<Box> Builder::find_piece_box(std::int32_t x, std::int32_t y, std::int32_t z,
                                                  Facing facing) {
    auto box = ctb(x, y, z, -1, -1, 0, 5, 5, 4, facing);
    Piece* component = find_intersecting(box);
    if (component == nullptr) {
        return std::nullopt;
    }
    if (component->box.min_y == box.min_y) {
        for (std::int32_t j = 3; j >= 1; --j) {
            const auto inner = ctb(x, y, z, -1, -1, 0, 5, 5, j - 1, facing);
            if (!component->box.intersects(inner)) {
                return ctb(x, y, z, -1, -1, 0, 5, 5, j, facing);
            }
        }
    }
    return std::nullopt;
}

// StructureStrongholdPieces.generatePieceFromSmallDoor
inline std::optional<Piece> Builder::generate_piece_from_small_door(std::int32_t x, std::int32_t y,
                                                                    std::int32_t z, Facing facing,
                                                                    std::int32_t depth) {
    if (!can_add_structure_pieces()) {
        return std::nullopt;
    }
    if (strong_component_type) {
        auto piece = find_and_create_piece_factory(*strong_component_type, x, y, z, facing, depth);
        strong_component_type.reset();
        if (piece) {
            return piece;
        }
    }
    std::int32_t j = 0;
    while (j < 5) {
        ++j;
        std::int32_t i = rand.next_int(total_weight);
        for (std::size_t wi = 0; wi < weights.size(); ++wi) {
            auto& weight = weights[wi];
            if (weight.removed) {
                continue;
            }
            i -= weight.piece_weight;
            if (i < 0) {
                if (!weight.can_spawn_more_structures_of_type(depth) || last_placed == wi) {
                    break;
                }
                auto piece = find_and_create_piece_factory(weight.piece_class, x, y, z, facing, depth);
                if (piece) {
                    ++weight.instances_spawned;
                    last_placed = wi;
                    if (!weight.can_spawn_more_structures()) {
                        weight.removed = true;  // structurePieceList.remove(pieceweight)
                    }
                    return piece;
                }
            }
        }
    }
    // 五次都失败 → 用 Corridor 兜底
    const auto box = find_piece_box(x, y, z, facing);
    if (box && box->min_y > 1) {
        Piece piece = make_base(Kind::corridor, depth, facing, *box);
        piece.steps = along_z(facing) ? box->get_z_size() : box->get_x_size();
        return piece;
    }
    return std::nullopt;
}

// StructureStrongholdPieces.generateAndAddPiece
inline bool Builder::generate_and_add_piece(std::int32_t x, std::int32_t y, std::int32_t z,
                                            Facing facing, std::int32_t depth) {
    if (depth > kMaxDepth) {
        return false;
    }
    if (!(iabs(x - start_box.min_x) <= kMaxHorizontalSpread &&
          iabs(z - start_box.min_z) <= kMaxHorizontalSpread)) {
        return false;
    }
    auto piece = generate_piece_from_small_door(x, y, z, facing, depth + 1);
    if (!piece) {
        return false;
    }
    const std::size_t index = push(std::move(*piece));
    pending.push_back(index);
    return true;
}

// StructureStrongholdPieces.Stronghold.getNextComponentNormal
inline bool Builder::get_next_component_normal(const Piece& piece, std::int32_t dx,
                                               std::int32_t dy) {
    if (!piece.coord_base) {
        return false;
    }
    switch (*piece.coord_base) {
        case Facing::north:
            return generate_and_add_piece(piece.box.min_x + dx, piece.box.min_y + dy,
                                          piece.box.min_z - 1, Facing::north, piece.component_type);
        case Facing::south:
            return generate_and_add_piece(piece.box.min_x + dx, piece.box.min_y + dy,
                                          piece.box.max_z + 1, Facing::south, piece.component_type);
        case Facing::west:
            return generate_and_add_piece(piece.box.min_x - 1, piece.box.min_y + dy,
                                          piece.box.min_z + dx, Facing::west, piece.component_type);
        case Facing::east:
            return generate_and_add_piece(piece.box.max_x + 1, piece.box.min_y + dy,
                                          piece.box.min_z + dx, Facing::east, piece.component_type);
        default:
            return false;
    }
}

// StructureStrongholdPieces.Stronghold.getNextComponentX
inline bool Builder::get_next_component_x(const Piece& piece, std::int32_t dy, std::int32_t dz) {
    if (!piece.coord_base) {
        return false;
    }
    switch (*piece.coord_base) {
        case Facing::north:
        case Facing::south:
            return generate_and_add_piece(piece.box.min_x - 1, piece.box.min_y + dy,
                                          piece.box.min_z + dz, Facing::west, piece.component_type);
        case Facing::west:
        case Facing::east:
            return generate_and_add_piece(piece.box.min_x + dz, piece.box.min_y + dy,
                                          piece.box.min_z - 1, Facing::north, piece.component_type);
        default:
            return false;
    }
}

// StructureStrongholdPieces.Stronghold.getNextComponentZ
inline bool Builder::get_next_component_z(const Piece& piece, std::int32_t dy, std::int32_t dz) {
    if (!piece.coord_base) {
        return false;
    }
    switch (*piece.coord_base) {
        case Facing::north:
        case Facing::south:
            return generate_and_add_piece(piece.box.max_x + 1, piece.box.min_y + dy,
                                          piece.box.min_z + dz, Facing::east, piece.component_type);
        case Facing::west:
        case Facing::east:
            return generate_and_add_piece(piece.box.min_x + dz, piece.box.min_y + dy,
                                          piece.box.max_z + 1, Facing::south, piece.component_type);
        default:
            return false;
    }
}

// ---- 各零件的 buildComponent ----------------------------------------------

inline void build_straight(Builder& builder, const Piece& piece) {
    (void)builder.get_next_component_normal(piece, 1, 1);
    if (piece.expands_x) {
        (void)builder.get_next_component_x(piece, 1, 2);
    }
    if (piece.expands_z) {
        (void)builder.get_next_component_z(piece, 1, 2);
    }
}

inline void build_prison(Builder& builder, const Piece& piece) {
    (void)builder.get_next_component_normal(piece, 1, 1);
}

inline void build_left_turn(Builder& builder, const Piece& piece) {
    const auto facing = piece.coord_base.value_or(Facing::north);
    if (facing != Facing::north && facing != Facing::east) {
        (void)builder.get_next_component_z(piece, 1, 1);
    } else {
        (void)builder.get_next_component_x(piece, 1, 1);
    }
}

inline void build_right_turn(Builder& builder, const Piece& piece) {
    const auto facing = piece.coord_base.value_or(Facing::north);
    if (facing != Facing::north && facing != Facing::east) {
        (void)builder.get_next_component_x(piece, 1, 1);
    } else {
        (void)builder.get_next_component_z(piece, 1, 1);
    }
}

inline void build_room_crossing(Builder& builder, const Piece& piece) {
    (void)builder.get_next_component_normal(piece, 4, 1);
    (void)builder.get_next_component_x(piece, 1, 4);
    (void)builder.get_next_component_z(piece, 1, 4);
}

inline void build_stairs_straight(Builder& builder, const Piece& piece) {
    (void)builder.get_next_component_normal(piece, 1, 1);
}

inline void build_stairs(Builder& builder, const Piece& piece) {
    if (piece.source) {
        // Stairs2（起始零件）强制下一个零件为 Crossing
        builder.strong_component_type = Kind::crossing;
    }
    (void)builder.get_next_component_normal(piece, 1, 1);
}

inline void build_crossing(Builder& builder, const Piece& piece) {
    std::int32_t i = 3;
    std::int32_t j = 5;
    const auto facing = piece.coord_base.value_or(Facing::north);
    if (facing == Facing::west || facing == Facing::north) {
        i = 8 - i;
        j = 8 - j;
    }
    (void)builder.get_next_component_normal(piece, 5, 1);
    if (piece.left_low) {
        (void)builder.get_next_component_x(piece, i, 1);
    }
    if (piece.left_high) {
        (void)builder.get_next_component_x(piece, j, 7);
    }
    if (piece.right_low) {
        (void)builder.get_next_component_z(piece, i, 1);
    }
    if (piece.right_high) {
        (void)builder.get_next_component_z(piece, j, 7);
    }
}

inline void build_chest_corridor(Builder& builder, const Piece& piece) {
    (void)builder.get_next_component_normal(piece, 1, 1);
}

inline void build_portal_room(Builder& builder, std::size_t index) {
    builder.portal_room = index;
}

// StructureStrongholdPieces.Library / Corridor 没有覆写 buildComponent
inline void Builder::build_component(std::size_t index) {
    switch (pieces[index].kind) {
        case Kind::straight:
            build_straight(*this, pieces[index]);
            break;
        case Kind::prison:
            build_prison(*this, pieces[index]);
            break;
        case Kind::left_turn:
            build_left_turn(*this, pieces[index]);
            break;
        case Kind::right_turn:
            build_right_turn(*this, pieces[index]);
            break;
        case Kind::room_crossing:
            build_room_crossing(*this, pieces[index]);
            break;
        case Kind::stairs:
            build_stairs(*this, pieces[index]);
            break;
        case Kind::stairs_straight:
            build_stairs_straight(*this, pieces[index]);
            break;
        case Kind::crossing:
            build_crossing(*this, pieces[index]);
            break;
        case Kind::chest_corridor:
            build_chest_corridor(*this, pieces[index]);
            break;
        case Kind::portal_room:
            build_portal_room(*this, index);
            break;
        case Kind::library:
        case Kind::corridor:
            break;
    }
}

// ============================================================================
// addComponentParts
// ============================================================================

inline bool straight_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 4, 6, true);
    place_door(target, piece, piece.entry_door, 1, 1, 0);
    place_door(target, piece, Door::opening, 1, 1, 6);
    const auto torch_east = torch_state(Facing::east);
    const auto torch_west = torch_state(Facing::west);
    randomly_place_block(target, piece, rand, 0.1F, 1, 2, 1, torch_east);
    randomly_place_block(target, piece, rand, 0.1F, 3, 2, 1, torch_west);
    randomly_place_block(target, piece, rand, 0.1F, 1, 2, 5, torch_east);
    randomly_place_block(target, piece, rand, 0.1F, 3, 2, 5, torch_west);
    if (piece.expands_x) {
        fill_with_blocks(target, piece, 0, 1, 2, 0, 3, 4, kStateAir, kStateAir);
    }
    if (piece.expands_z) {
        fill_with_blocks(target, piece, 4, 1, 2, 4, 3, 4, kStateAir, kStateAir);
    }
    return true;
}

inline bool prison_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 8, 4, 10, true);
    place_door(target, piece, piece.entry_door, 1, 1, 0);
    fill_with_blocks(target, piece, 1, 1, 10, 3, 3, 10, kStateAir, kStateAir);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 1, 4, 3, 1, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 3, 4, 3, 3, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 7, 4, 3, 7, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 9, 4, 3, 9, false);
    fill_with_blocks(target, piece, 4, 1, 4, 4, 3, 6, kIronBars, kIronBars);
    fill_with_blocks(target, piece, 5, 1, 5, 7, 3, 5, kIronBars, kIronBars);
    set_block(target, piece, kIronBars, 4, 3, 2);
    set_block(target, piece, kIronBars, 4, 3, 8);
    set_block(target, piece, door_lower_state(71, Facing::west), 4, 1, 2);
    set_block(target, piece, door_upper_state(71, false), 4, 2, 2);
    set_block(target, piece, door_lower_state(71, Facing::west), 4, 1, 8);
    set_block(target, piece, door_upper_state(71, false), 4, 2, 8);
    return true;
}

inline bool left_turn_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 4, 4, true);
    place_door(target, piece, piece.entry_door, 1, 1, 0);
    const auto facing = piece.coord_base.value_or(Facing::north);
    if (facing != Facing::north && facing != Facing::east) {
        fill_with_blocks(target, piece, 4, 1, 1, 4, 3, 3, kStateAir, kStateAir);
    } else {
        fill_with_blocks(target, piece, 0, 1, 1, 0, 3, 3, kStateAir, kStateAir);
    }
    return true;
}

inline bool right_turn_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 4, 4, true);
    place_door(target, piece, piece.entry_door, 1, 1, 0);
    const auto facing = piece.coord_base.value_or(Facing::north);
    if (facing != Facing::north && facing != Facing::east) {
        fill_with_blocks(target, piece, 0, 1, 1, 0, 3, 3, kStateAir, kStateAir);
    } else {
        fill_with_blocks(target, piece, 4, 1, 1, 4, 3, 3, kStateAir, kStateAir);
    }
    return true;
}

inline bool crossing_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 9, 8, 10, true);
    place_door(target, piece, piece.entry_door, 4, 3, 0);
    if (piece.left_low) {
        fill_with_blocks(target, piece, 0, 3, 1, 0, 5, 3, kStateAir, kStateAir);
    }
    if (piece.right_low) {
        fill_with_blocks(target, piece, 9, 3, 1, 9, 5, 3, kStateAir, kStateAir);
    }
    if (piece.left_high) {
        fill_with_blocks(target, piece, 0, 5, 7, 0, 7, 9, kStateAir, kStateAir);
    }
    if (piece.right_high) {
        fill_with_blocks(target, piece, 9, 5, 7, 9, 7, 9, kStateAir, kStateAir);
    }
    fill_with_blocks(target, piece, 5, 1, 10, 7, 3, 10, kStateAir, kStateAir);
    fill_with_randomized_blocks(target, piece, rand, 1, 2, 1, 8, 2, 6, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 5, 4, 4, 9, false);
    fill_with_randomized_blocks(target, piece, rand, 8, 1, 5, 8, 4, 9, false);
    fill_with_randomized_blocks(target, piece, rand, 1, 4, 7, 3, 4, 9, false);
    fill_with_randomized_blocks(target, piece, rand, 1, 3, 5, 3, 3, 6, false);
    fill_with_blocks(target, piece, 1, 3, 4, 3, 3, 4, kStoneSlab, kStoneSlab);
    fill_with_blocks(target, piece, 1, 4, 6, 3, 4, 6, kStoneSlab, kStoneSlab);
    fill_with_randomized_blocks(target, piece, rand, 5, 1, 7, 7, 1, 8, false);
    fill_with_blocks(target, piece, 5, 1, 9, 7, 1, 9, kStoneSlab, kStoneSlab);
    fill_with_blocks(target, piece, 5, 2, 7, 7, 2, 7, kStoneSlab, kStoneSlab);
    fill_with_blocks(target, piece, 4, 5, 7, 4, 5, 9, kStoneSlab, kStoneSlab);
    fill_with_blocks(target, piece, 8, 5, 7, 8, 5, 9, kStoneSlab, kStoneSlab);
    fill_with_blocks(target, piece, 5, 5, 7, 7, 5, 9, kDoubleStoneSlab, kDoubleStoneSlab);
    set_block(target, piece, torch_state(Facing::south), 6, 5, 6);
    return true;
}

inline bool chest_corridor_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                 const Box& area) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 4, 6, true);
    place_door(target, piece, piece.entry_door, 1, 1, 0);
    place_door(target, piece, Door::opening, 1, 1, 6);
    fill_with_blocks(target, piece, 3, 1, 2, 3, 1, 4, kStoneBrick, kStoneBrick);
    set_block(target, piece, kStoneSlabSmoothBrick, 3, 1, 1);
    set_block(target, piece, kStoneSlabSmoothBrick, 3, 1, 5);
    set_block(target, piece, kStoneSlabSmoothBrick, 3, 2, 2);
    set_block(target, piece, kStoneSlabSmoothBrick, 3, 2, 4);
    for (std::int32_t i = 2; i <= 4; ++i) {
        set_block(target, piece, kStoneSlabSmoothBrick, 2, 1, i);
    }
    if (!piece.has_made_chest &&
        area.contains(world_x(piece, 3, 3), world_y(piece, 2), world_z(piece, 3, 3))) {
        piece.has_made_chest = true;
        (void)generate_chest(target, piece, rand, area, 3, 2, 3,
                             "minecraft:chests/stronghold_library");
    }
    return true;
}

inline bool room_crossing_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                const Box& area) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 10, 6, 10, true);
    place_door(target, piece, piece.entry_door, 4, 1, 0);
    fill_with_blocks(target, piece, 4, 1, 10, 6, 3, 10, kStateAir, kStateAir);
    fill_with_blocks(target, piece, 0, 1, 4, 0, 3, 6, kStateAir, kStateAir);
    fill_with_blocks(target, piece, 10, 1, 4, 10, 3, 6, kStateAir, kStateAir);
    switch (piece.room_type) {
        case 0:
            set_block(target, piece, kStoneBrick, 5, 1, 5);
            set_block(target, piece, kStoneBrick, 5, 2, 5);
            set_block(target, piece, kStoneBrick, 5, 3, 5);
            set_block(target, piece, torch_state(Facing::west), 4, 3, 5);
            set_block(target, piece, torch_state(Facing::east), 6, 3, 5);
            set_block(target, piece, torch_state(Facing::south), 5, 3, 4);
            set_block(target, piece, torch_state(Facing::north), 5, 3, 6);
            set_block(target, piece, kStoneSlab, 4, 1, 4);
            set_block(target, piece, kStoneSlab, 4, 1, 5);
            set_block(target, piece, kStoneSlab, 4, 1, 6);
            set_block(target, piece, kStoneSlab, 6, 1, 4);
            set_block(target, piece, kStoneSlab, 6, 1, 5);
            set_block(target, piece, kStoneSlab, 6, 1, 6);
            set_block(target, piece, kStoneSlab, 5, 1, 4);
            set_block(target, piece, kStoneSlab, 5, 1, 6);
            break;
        case 1:
            for (std::int32_t i = 0; i < 5; ++i) {
                set_block(target, piece, kStoneBrick, 3, 1, 3 + i);
                set_block(target, piece, kStoneBrick, 7, 1, 3 + i);
                set_block(target, piece, kStoneBrick, 3 + i, 1, 3);
                set_block(target, piece, kStoneBrick, 3 + i, 1, 7);
            }
            set_block(target, piece, kStoneBrick, 5, 1, 5);
            set_block(target, piece, kStoneBrick, 5, 2, 5);
            set_block(target, piece, kStoneBrick, 5, 3, 5);
            set_block(target, piece, kFlowingWater, 5, 4, 5);
            break;
        case 2:
            for (std::int32_t i = 1; i <= 9; ++i) {
                set_block(target, piece, kCobblestone, 1, 3, i);
                set_block(target, piece, kCobblestone, 9, 3, i);
            }
            for (std::int32_t j = 1; j <= 9; ++j) {
                set_block(target, piece, kCobblestone, j, 3, 1);
                set_block(target, piece, kCobblestone, j, 3, 9);
            }
            set_block(target, piece, kCobblestone, 5, 1, 4);
            set_block(target, piece, kCobblestone, 5, 1, 6);
            set_block(target, piece, kCobblestone, 5, 3, 4);
            set_block(target, piece, kCobblestone, 5, 3, 6);
            set_block(target, piece, kCobblestone, 4, 1, 5);
            set_block(target, piece, kCobblestone, 6, 1, 5);
            set_block(target, piece, kCobblestone, 4, 3, 5);
            set_block(target, piece, kCobblestone, 6, 3, 5);
            for (std::int32_t k = 1; k <= 3; ++k) {
                set_block(target, piece, kCobblestone, 4, k, 4);
                set_block(target, piece, kCobblestone, 6, k, 4);
                set_block(target, piece, kCobblestone, 4, k, 6);
                set_block(target, piece, kCobblestone, 6, k, 6);
            }
            set_block(target, piece, torch_state(Facing::up), 5, 3, 5);
            for (std::int32_t l = 2; l <= 8; ++l) {
                set_block(target, piece, kPlanks, 2, 3, l);
                set_block(target, piece, kPlanks, 3, 3, l);
                if (l <= 3 || l >= 7) {
                    set_block(target, piece, kPlanks, 4, 3, l);
                    set_block(target, piece, kPlanks, 5, 3, l);
                    set_block(target, piece, kPlanks, 6, 3, l);
                }
                set_block(target, piece, kPlanks, 7, 3, l);
                set_block(target, piece, kPlanks, 8, 3, l);
            }
            set_block(target, piece, ladder_state(Facing::west), 9, 1, 3);
            set_block(target, piece, ladder_state(Facing::west), 9, 2, 3);
            set_block(target, piece, ladder_state(Facing::west), 9, 3, 3);
            (void)generate_chest(target, piece, rand, area, 3, 4, 8,
                                 "minecraft:chests/stronghold_crossing");
            break;
        default:
            break;
    }
    return true;
}

inline bool stairs_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 10, 4, true);
    place_door(target, piece, piece.entry_door, 1, 7, 0);
    place_door(target, piece, Door::opening, 1, 1, 4);
    set_block(target, piece, kStoneBrick, 2, 6, 1);
    set_block(target, piece, kStoneBrick, 1, 5, 1);
    set_block(target, piece, kStoneSlab, 1, 6, 1);
    set_block(target, piece, kStoneBrick, 1, 5, 2);
    set_block(target, piece, kStoneBrick, 1, 4, 3);
    set_block(target, piece, kStoneSlab, 1, 5, 3);
    set_block(target, piece, kStoneBrick, 2, 4, 3);
    set_block(target, piece, kStoneBrick, 3, 3, 3);
    set_block(target, piece, kStoneSlab, 3, 4, 3);
    set_block(target, piece, kStoneBrick, 3, 3, 2);
    set_block(target, piece, kStoneBrick, 3, 2, 1);
    set_block(target, piece, kStoneSlab, 3, 3, 1);
    set_block(target, piece, kStoneBrick, 2, 2, 1);
    set_block(target, piece, kStoneBrick, 1, 1, 1);
    set_block(target, piece, kStoneSlab, 1, 2, 1);
    set_block(target, piece, kStoneBrick, 1, 1, 2);
    set_block(target, piece, kStoneSlab, 1, 1, 3);
    return true;
}

inline bool stairs_straight_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 4, 10, 7, true);
    place_door(target, piece, piece.entry_door, 1, 7, 0);
    place_door(target, piece, Door::opening, 1, 1, 7);
    const auto stair = stairs_state(67, Facing::south);
    for (std::int32_t i = 0; i < 6; ++i) {
        set_block(target, piece, stair, 1, 6 - i, 1 + i);
        set_block(target, piece, stair, 2, 6 - i, 1 + i);
        set_block(target, piece, stair, 3, 6 - i, 1 + i);
        if (i < 5) {
            set_block(target, piece, kStoneBrick, 1, 5 - i, 1 + i);
            set_block(target, piece, kStoneBrick, 2, 5 - i, 1 + i);
            set_block(target, piece, kStoneBrick, 3, 5 - i, 1 + i);
        }
    }
    return true;
}

inline bool library_parts(BlockTarget& target, Piece& piece, JavaRandom& rand, const Box& area) {
    const std::int32_t i = piece.tall ? 11 : 6;
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 13, i - 1, 14, true);
    place_door(target, piece, piece.entry_door, 4, 1, 0);
    generate_maybe_box(target, piece, rand, 0.07F, 2, 1, 1, 11, 4, 13, kWeb, kWeb, false, 0);
    for (std::int32_t l = 1; l <= 13; ++l) {
        if ((l - 1) % 4 == 0) {
            fill_with_blocks(target, piece, 1, 1, l, 1, 4, l, kPlanks, kPlanks);
            fill_with_blocks(target, piece, 12, 1, l, 12, 4, l, kPlanks, kPlanks);
            set_block(target, piece, torch_state(Facing::east), 2, 3, l);
            set_block(target, piece, torch_state(Facing::west), 11, 3, l);
            if (piece.tall) {
                fill_with_blocks(target, piece, 1, 6, l, 1, 9, l, kPlanks, kPlanks);
                fill_with_blocks(target, piece, 12, 6, l, 12, 9, l, kPlanks, kPlanks);
            }
        } else {
            fill_with_blocks(target, piece, 1, 1, l, 1, 4, l, kBookshelf, kBookshelf);
            fill_with_blocks(target, piece, 12, 1, l, 12, 4, l, kBookshelf, kBookshelf);
            if (piece.tall) {
                fill_with_blocks(target, piece, 1, 6, l, 1, 9, l, kBookshelf, kBookshelf);
                fill_with_blocks(target, piece, 12, 6, l, 12, 9, l, kBookshelf, kBookshelf);
            }
        }
    }
    for (std::int32_t k1 = 3; k1 < 12; k1 += 2) {
        fill_with_blocks(target, piece, 3, 1, k1, 4, 3, k1, kBookshelf, kBookshelf);
        fill_with_blocks(target, piece, 6, 1, k1, 7, 3, k1, kBookshelf, kBookshelf);
        fill_with_blocks(target, piece, 9, 1, k1, 10, 3, k1, kBookshelf, kBookshelf);
    }
    if (piece.tall) {
        fill_with_blocks(target, piece, 1, 5, 1, 3, 5, 13, kPlanks, kPlanks);
        fill_with_blocks(target, piece, 10, 5, 1, 12, 5, 13, kPlanks, kPlanks);
        fill_with_blocks(target, piece, 4, 5, 1, 9, 5, 2, kPlanks, kPlanks);
        fill_with_blocks(target, piece, 4, 5, 12, 9, 5, 13, kPlanks, kPlanks);
        set_block(target, piece, kPlanks, 9, 5, 11);
        set_block(target, piece, kPlanks, 8, 5, 11);
        set_block(target, piece, kPlanks, 9, 5, 10);
        fill_with_blocks(target, piece, 3, 6, 2, 3, 6, 12, kOakFence, kOakFence);
        fill_with_blocks(target, piece, 10, 6, 2, 10, 6, 10, kOakFence, kOakFence);
        fill_with_blocks(target, piece, 4, 6, 2, 9, 6, 2, kOakFence, kOakFence);
        fill_with_blocks(target, piece, 4, 6, 12, 8, 6, 12, kOakFence, kOakFence);
        set_block(target, piece, kOakFence, 9, 6, 11);
        set_block(target, piece, kOakFence, 8, 6, 11);
        set_block(target, piece, kOakFence, 9, 6, 10);
        const auto ladder = ladder_state(Facing::south);
        set_block(target, piece, ladder, 10, 1, 13);
        set_block(target, piece, ladder, 10, 2, 13);
        set_block(target, piece, ladder, 10, 3, 13);
        set_block(target, piece, ladder, 10, 4, 13);
        set_block(target, piece, ladder, 10, 5, 13);
        set_block(target, piece, ladder, 10, 6, 13);
        set_block(target, piece, ladder, 10, 7, 13);
        set_block(target, piece, kOakFence, 6, 9, 7);
        set_block(target, piece, kOakFence, 7, 9, 7);
        set_block(target, piece, kOakFence, 6, 8, 7);
        set_block(target, piece, kOakFence, 7, 8, 7);
        set_block(target, piece, kOakFence, 6, 7, 7);
        set_block(target, piece, kOakFence, 7, 7, 7);
        set_block(target, piece, kOakFence, 5, 7, 7);
        set_block(target, piece, kOakFence, 8, 7, 7);
        set_block(target, piece, kOakFence, 6, 7, 6);
        set_block(target, piece, kOakFence, 6, 7, 8);
        set_block(target, piece, kOakFence, 7, 7, 6);
        set_block(target, piece, kOakFence, 7, 7, 8);
        const auto torch_up = torch_state(Facing::up);
        set_block(target, piece, torch_up, 5, 8, 7);
        set_block(target, piece, torch_up, 8, 8, 7);
        set_block(target, piece, torch_up, 6, 8, 6);
        set_block(target, piece, torch_up, 6, 8, 8);
        set_block(target, piece, torch_up, 7, 8, 6);
        set_block(target, piece, torch_up, 7, 8, 8);
    }
    (void)generate_chest(target, piece, rand, area, 3, 3, 5,
                         "minecraft:chests/stronghold_corridor");
    if (piece.tall) {
        set_block(target, piece, kStateAir, 12, 9, 1);
        (void)generate_chest(target, piece, rand, area, 12, 8, 1,
                             "minecraft:chests/stronghold_corridor");
    }
    return true;
}

inline bool portal_room_parts(BlockTarget& target, Piece& piece, JavaRandom& rand, const Box& area) {
    fill_with_randomized_blocks(target, piece, rand, 0, 0, 0, 10, 7, 15, false);
    place_door(target, piece, Door::grates, 4, 1, 0);
    const std::int32_t i = 6;
    fill_with_randomized_blocks(target, piece, rand, 1, i, 1, 1, i, 14, false);
    fill_with_randomized_blocks(target, piece, rand, 9, i, 1, 9, i, 14, false);
    fill_with_randomized_blocks(target, piece, rand, 2, i, 1, 8, i, 2, false);
    fill_with_randomized_blocks(target, piece, rand, 2, i, 14, 8, i, 14, false);
    fill_with_randomized_blocks(target, piece, rand, 1, 1, 1, 2, 1, 4, false);
    fill_with_randomized_blocks(target, piece, rand, 8, 1, 1, 9, 1, 4, false);
    fill_with_blocks(target, piece, 1, 1, 1, 1, 1, 3, kFlowingLava, kFlowingLava);
    fill_with_blocks(target, piece, 9, 1, 1, 9, 1, 3, kFlowingLava, kFlowingLava);
    fill_with_randomized_blocks(target, piece, rand, 3, 1, 8, 7, 1, 12, false);
    fill_with_blocks(target, piece, 4, 1, 9, 6, 1, 11, kFlowingLava, kFlowingLava);
    for (std::int32_t j = 3; j < 14; j += 2) {
        fill_with_blocks(target, piece, 0, 3, j, 0, 4, j, kIronBars, kIronBars);
        fill_with_blocks(target, piece, 10, 3, j, 10, 4, j, kIronBars, kIronBars);
    }
    for (std::int32_t i1 = 2; i1 < 9; i1 += 2) {
        fill_with_blocks(target, piece, i1, 3, 15, i1, 4, 15, kIronBars, kIronBars);
    }
    const auto stair = stairs_state(109, Facing::north);
    fill_with_randomized_blocks(target, piece, rand, 4, 1, 5, 6, 1, 7, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 2, 6, 6, 2, 7, false);
    fill_with_randomized_blocks(target, piece, rand, 4, 3, 7, 6, 3, 7, false);
    for (std::int32_t k = 4; k <= 6; ++k) {
        set_block(target, piece, stair, k, 1, 4);
        set_block(target, piece, stair, k, 2, 5);
        set_block(target, piece, stair, k, 3, 6);
    }
    std::array<bool, 12> eyes{};
    bool all_eyes = true;
    for (std::size_t l = 0; l < eyes.size(); ++l) {
        eyes[l] = rand.next_float() > 0.9F;
        all_eyes = all_eyes && eyes[l];
    }
    set_block(target, piece, end_portal_frame_state(Facing::north, eyes[0]), 4, 3, 8);
    set_block(target, piece, end_portal_frame_state(Facing::north, eyes[1]), 5, 3, 8);
    set_block(target, piece, end_portal_frame_state(Facing::north, eyes[2]), 6, 3, 8);
    set_block(target, piece, end_portal_frame_state(Facing::south, eyes[3]), 4, 3, 12);
    set_block(target, piece, end_portal_frame_state(Facing::south, eyes[4]), 5, 3, 12);
    set_block(target, piece, end_portal_frame_state(Facing::south, eyes[5]), 6, 3, 12);
    set_block(target, piece, end_portal_frame_state(Facing::east, eyes[6]), 3, 3, 9);
    set_block(target, piece, end_portal_frame_state(Facing::east, eyes[7]), 3, 3, 10);
    set_block(target, piece, end_portal_frame_state(Facing::east, eyes[8]), 3, 3, 11);
    set_block(target, piece, end_portal_frame_state(Facing::west, eyes[9]), 7, 3, 9);
    set_block(target, piece, end_portal_frame_state(Facing::west, eyes[10]), 7, 3, 10);
    set_block(target, piece, end_portal_frame_state(Facing::west, eyes[11]), 7, 3, 11);
    if (all_eyes) {
        set_block(target, piece, kEndPortal, 4, 3, 9);
        set_block(target, piece, kEndPortal, 5, 3, 9);
        set_block(target, piece, kEndPortal, 6, 3, 9);
        set_block(target, piece, kEndPortal, 4, 3, 10);
        set_block(target, piece, kEndPortal, 5, 3, 10);
        set_block(target, piece, kEndPortal, 6, 3, 10);
        set_block(target, piece, kEndPortal, 4, 3, 11);
        set_block(target, piece, kEndPortal, 5, 3, 11);
        set_block(target, piece, kEndPortal, 6, 3, 11);
    }
    if (!piece.has_spawner) {
        const auto wx = world_x(piece, 5, 6);
        const auto wy = world_y(piece, 3);
        const auto wz = world_z(piece, 5, 6);
        // 原版这一处直接走 world.setBlockState（不经 setBlockState 的 mirror/rotation）
        if (area.contains(wx, wy, wz)) {
            piece.has_spawner = true;
            target.set(wx, wy, wz, kMobSpawner);
        }
    }
    return true;
}

inline bool corridor_parts(BlockTarget& target, const Piece& piece, JavaRandom& rand) {
    (void)rand;
    for (std::int32_t i = 0; i < piece.steps; ++i) {
        set_block(target, piece, kStoneBrick, 0, 0, i);
        set_block(target, piece, kStoneBrick, 1, 0, i);
        set_block(target, piece, kStoneBrick, 2, 0, i);
        set_block(target, piece, kStoneBrick, 3, 0, i);
        set_block(target, piece, kStoneBrick, 4, 0, i);
        for (std::int32_t j = 1; j <= 3; ++j) {
            set_block(target, piece, kStoneBrick, 0, j, i);
            set_block(target, piece, kStateAir, 1, j, i);
            set_block(target, piece, kStateAir, 2, j, i);
            set_block(target, piece, kStateAir, 3, j, i);
            set_block(target, piece, kStoneBrick, 4, j, i);
        }
        set_block(target, piece, kStoneBrick, 0, 4, i);
        set_block(target, piece, kStoneBrick, 1, 4, i);
        set_block(target, piece, kStoneBrick, 2, 4, i);
        set_block(target, piece, kStoneBrick, 3, 4, i);
        set_block(target, piece, kStoneBrick, 4, 4, i);
    }
    return true;
}

// StructureComponent.addComponentParts 的外层：等液的零件整块跳过（PortalRoom 没有这道检查）
inline bool add_component_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                const Box& area) {
    if (piece.kind != Kind::portal_room && is_liquid_in_box(target, piece.box)) {
        return false;
    }
    switch (piece.kind) {
        case Kind::straight:
            return straight_parts(target, piece, rand);
        case Kind::prison:
            return prison_parts(target, piece, rand);
        case Kind::left_turn:
            return left_turn_parts(target, piece, rand);
        case Kind::right_turn:
            return right_turn_parts(target, piece, rand);
        case Kind::room_crossing:
            return room_crossing_parts(target, piece, rand, area);
        case Kind::stairs:
            return stairs_parts(target, piece, rand);
        case Kind::stairs_straight:
            return stairs_straight_parts(target, piece, rand);
        case Kind::crossing:
            return crossing_parts(target, piece, rand);
        case Kind::chest_corridor:
            return chest_corridor_parts(target, piece, rand, area);
        case Kind::library:
            return library_parts(target, piece, rand, area);
        case Kind::portal_room:
            return portal_room_parts(target, piece, rand, area);
        case Kind::corridor:
            return corridor_parts(target, piece, rand);
    }
    return false;
}

// ============================================================================
// StructureStart / MapGenStronghold
// ============================================================================

struct Layout {
    std::deque<Piece> pieces{};
    Box box{};  // StructureStart.boundingBox
    std::optional<std::size_t> portal_room{};
};

// StructureStart.updateBoundingBox
inline void update_bounding_box(Layout& layout) {
    layout.box = Box::get_new_bounding_box();
    for (const auto& piece : layout.pieces) {
        layout.box.expand_to(piece.box);
    }
}

// StructureComponent.offset
inline void offset_piece(Piece& piece, std::int32_t dy) {
    piece.box.offset(0, dy, 0);
    piece.clip.offset(0, dy, 0);
}

// StructureStart.markAvailableHeight(world, rand, 10)
inline void mark_available_height(JavaRandom& rand, Layout& layout, std::int32_t sea_level,
                                  std::int32_t margin) {
    const std::int32_t limit = sea_level - margin;
    std::int32_t height = layout.box.get_y_size() + 1;
    if (height < limit) {
        height += rand.next_int(limit - height);
    }
    const std::int32_t dy = height - layout.box.max_y;
    layout.box.offset(0, dy, 0);
    for (auto& piece : layout.pieces) {
        offset_piece(piece, dy);
    }
}

// Stairs2 / Stairs(int, Random, int, int)：起始零件
[[nodiscard]] inline Piece make_start_piece(JavaRandom& rand, std::int32_t x, std::int32_t y,
                                            std::int32_t z) {
    constexpr std::array<Facing, 4> kHorizontal = {Facing::north, Facing::east, Facing::south,
                                                   Facing::west};
    const Facing facing = kHorizontal[static_cast<std::size_t>(rand.next_int(4))];
    Piece piece;
    piece.kind = Kind::stairs;
    piece.component_type = 0;
    piece.coord_base = facing;
    piece.entry_door = Door::opening;
    piece.box = Box{x, y, z, x + 5 - 1, y + 10, z + 5 - 1};
    piece.source = true;
    return piece;
}

// MapGenStronghold.Start 的构造器（不含 markAvailableHeight）
[[nodiscard]] inline Layout build_stronghold_layout(JavaRandom& rand, std::int32_t x,
                                                    std::int32_t y, std::int32_t z) {
    Builder builder{rand};
    builder.prepare_structure_pieces();
    Piece start = make_start_piece(rand, x, y, z);
    builder.start_box = start.box;
    const std::size_t start_index = builder.push(std::move(start));
    builder.build_component(start_index);

    while (!builder.pending.empty()) {
        const auto i = static_cast<std::size_t>(
            builder.rand.next_int(static_cast<int>(builder.pending.size())));
        const std::size_t index = builder.pending[i];
        builder.pending.erase(builder.pending.begin() + static_cast<std::ptrdiff_t>(i));
        builder.build_component(index);
    }

    Layout layout;
    layout.portal_room = builder.portal_room;
    layout.pieces = std::move(builder.pieces);
    update_bounding_box(layout);
    return layout;
}

// MapGenStronghold.getStructureStart：反复重掷，直到长出末地传送门房间
[[nodiscard]] inline Layout build_stronghold_layout_at_chunk(JavaRandom& rand,
                                                             std::int32_t chunk_x,
                                                             std::int32_t chunk_z,
                                                             std::int32_t sea_level = kSeaLevel) {
    Layout layout;
    for (std::int32_t attempt = 0; attempt < kStartAttempts; ++attempt) {
        layout = build_stronghold_layout(rand, (chunk_x << 4) + 2, kStartY, (chunk_z << 4) + 2);
        if (!layout.pieces.empty() && layout.portal_room) {
            break;
        }
    }
    mark_available_height(rand, layout, sea_level, kHeightMargin);
    return layout;
}

// StructureStart.generateStructure：按组件列表顺序逐个 addComponentParts
inline std::size_t place_stronghold(BlockTarget& target, Layout& layout, JavaRandom& rand) {
    std::size_t placed = 0;
    for (auto& piece : layout.pieces) {
        if (!piece.box.intersects(layout.box)) {
            continue;
        }
        if (add_component_parts(target, piece, rand, layout.box)) {
            ++placed;
        }
    }
    return placed;
}

// 在任意原点生成一座要塞（起始零件最小角 = origin，不做 markAvailableHeight 搬移）
inline bool generate_stronghold(BlockTarget& target, JavaRandom& rand, std::int32_t origin_x,
                                std::int32_t origin_y, std::int32_t origin_z) {
    Layout layout = build_stronghold_layout(rand, origin_x, origin_y, origin_z);
    return place_stronghold(target, layout, rand) > 0;
}

// 完整的 MapGenStronghold 路径：按区块坐标重掷到有传送门房间，再压到海平面 - 10 以下
inline bool generate_stronghold_at_chunk(BlockTarget& target, JavaRandom& rand,
                                         std::int32_t chunk_x, std::int32_t chunk_z,
                                         std::int32_t sea_level = kSeaLevel) {
    Layout layout = build_stronghold_layout_at_chunk(rand, chunk_x, chunk_z, sea_level);
    return place_stronghold(target, layout, rand) > 0;
}

}  // namespace stronghold

using stronghold::generate_stronghold;
using stronghold::generate_stronghold_at_chunk;

}  // namespace cyane::world::gen
