#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"

// StructureVillagePieces / MapGenVillage（1.12.2）的逐行转写。
//
// 与原版的对应关系：
//   * 组件体系：Start（= Well 子类，水井）+ House4Garden / Church / House1 /
//     House2（铁匠铺）/ House3 / Hall / WoodHut / Field1 / Field2 / Torch / Path，
//     每个零件的 addComponentParts 逐条转写（fillWithBlocks / setBlockState /
//     replaceAirAndLiquidDownwards / clearCurrentPositionBlocksUpwards / placeTorch /
//     createVillageDoor / generateChest 全部保留，顺序不变）；
//   * 生长：getStructureVillageWeightedPieceList 的 9 条权重 + nextInt 顺序照抄，
//     generateComponent 的 5 次重试、lastPlaced 淘汰、generateAndAddComponent 的
//     componentType > 50 与 ±112 格限制、generateAndAddRoadPiece 的
//     3 + size 深度限制、Path.buildComponent 的双向延伸全部照抄；
//   * 随机数：nextInt / nextBoolean（用 next_int(2)，同一比特）/ nextLong 的调用
//     位置与短路求值顺序逐一保留；MathHelper.getInt(rand,min,max) 在 min >= max
//     时不消耗随机数，这里用 rand_int 完全复刻。
//
// 三处等价替换（都不改变随机数消耗与方块结果）：
//   1. 原版每个区块各跑一遍 addComponentParts，本项目一次生成整座村庄：每个零件只跑
//      一遍，写入不做区块盒裁剪——逐区块写入的并集正好等于整座结构。
//      因此 setBlockState / getBlockStateFromPos 不再受「当前区块盒」限制。
//   2. getAverageGroundLevel 里 structurebb.isVecInside(BlockPos(x, 64, z)) 在原版
//      恒为真（区块盒 y 覆盖 0..255），这里直接省掉该判断，否则会漏掉整片地形统计。
//   3. spawnVillagers 只维护 villagersSpawned 计数，不生成实体：原版村民专业选择用的是
//      worldIn.rand（与结构 rand 不同的随机流），不消耗结构随机数。
//
// 未实现：实体（村民 / 僵尸村民）、村庄的 NBT 持久化（writeToNBT / readFromNBT）。
// 箱子：只在 House2 铁匠铺生成（原版村庄唯一的箱子），掉落表
// minecraft:chests/village_blacksmith，种子取一次 nextLong（见 generate_chest）。

namespace cyane::world::gen {
namespace village {

// ============================================================================
// 方块状态常量（id << 4 | meta）
// ============================================================================

[[nodiscard]] constexpr std::uint16_t st(std::int32_t id, std::int32_t meta = 0) noexcept {
    return static_cast<std::uint16_t>((id << 4) | (meta & 0x0F));
}

// BlockPlanks.EnumType：OAK=0 SPRUCE=1 ACACIA=4
inline constexpr std::uint16_t kPlanksOak = st(5);
inline constexpr std::uint16_t kPlanksSpruce = st(5, 1);
inline constexpr std::uint16_t kPlanksAcacia = st(5, 4);
// BlockLog / BlockNewLog：LOG2 的 VARIANT 从 4 起算，ACACIA=0
inline constexpr std::uint16_t kLogOak = st(17);
inline constexpr std::uint16_t kLogSpruce = st(17, 1);
inline constexpr std::uint16_t kLog2Acacia = st(162);
// BlockSandStone.EnumType.SMOOTH
inline constexpr std::uint16_t kSandstoneSmooth = st(24, 2);
inline constexpr std::uint16_t kGlassPane = st(102);
inline constexpr std::uint16_t kFenceOak = st(85);
inline constexpr std::uint16_t kFenceSpruce = st(188);
inline constexpr std::uint16_t kFenceAcacia = st(192);
// BlockStairs.getMetaFromState：meta = 5 - FACING.getIndex()（NORTH=2 起）
inline constexpr std::uint16_t kStairsOakNorth = st(53, 3);
inline constexpr std::uint16_t kStairsOakSouth = st(53, 2);
inline constexpr std::uint16_t kStairsOakWest = st(53, 1);
inline constexpr std::uint16_t kStairsOakEast = st(53, 0);
inline constexpr std::uint16_t kStairsStoneNorth = st(67, 3);
inline constexpr std::uint16_t kStairsStoneSouth = st(67, 2);
inline constexpr std::uint16_t kStairsStoneWest = st(67, 1);
inline constexpr std::uint16_t kStairsStoneEast = st(67, 0);
inline constexpr std::uint16_t kStairsSandstoneNorth = st(128, 3);
inline constexpr std::uint16_t kStairsSandstoneSouth = st(128, 2);
inline constexpr std::uint16_t kStairsSandstoneWest = st(128, 1);
inline constexpr std::uint16_t kStairsSandstoneEast = st(128, 0);
inline constexpr std::uint16_t kStairsSpruceNorth = st(134, 3);
inline constexpr std::uint16_t kStairsSpruceSouth = st(134, 2);
inline constexpr std::uint16_t kStairsSpruceWest = st(134, 1);
inline constexpr std::uint16_t kStairsSpruceEast = st(134, 0);
inline constexpr std::uint16_t kStairsAcaciaNorth = st(163, 3);
inline constexpr std::uint16_t kStairsAcaciaSouth = st(163, 2);
inline constexpr std::uint16_t kStairsAcaciaWest = st(163, 1);
inline constexpr std::uint16_t kStairsAcaciaEast = st(163, 0);
// BlockTorch.getMetaFromState：EAST=1 WEST=2 SOUTH=3 NORTH=4
inline constexpr std::uint16_t kTorchEast = st(50, 1);
inline constexpr std::uint16_t kTorchWest = st(50, 2);
inline constexpr std::uint16_t kTorchSouth = st(50, 3);
inline constexpr std::uint16_t kTorchNorth = st(50, 4);
// BlockLadder.getMetaFromState = FACING.getIndex()（WEST=4 SOUTH=3）
inline constexpr std::uint16_t kLadderSouth = st(65, 3);
inline constexpr std::uint16_t kLadderWest = st(65, 4);
// BlockDoor.getMetaFromState（LOWER）：meta = FACING.rotateY().getHorizontalIndex()，
// NORTH--rotateY-->EAST = 3；UPPER 再加 8
inline constexpr std::uint16_t kOakDoorLower = st(64, 3);
inline constexpr std::uint16_t kOakDoorUpper = st(64, 11);
inline constexpr std::uint16_t kSpruceDoorLower = st(193, 3);
inline constexpr std::uint16_t kSpruceDoorUpper = st(193, 11);
inline constexpr std::uint16_t kAcaciaDoorLower = st(196, 3);
inline constexpr std::uint16_t kAcaciaDoorUpper = st(196, 11);
inline constexpr std::uint16_t kFarmland = st(60);
inline constexpr std::uint16_t kFlowingWater = st(9);
inline constexpr std::uint16_t kFlowingLava = st(11);
inline constexpr std::uint16_t kGrassPath = st(208);
inline constexpr std::uint16_t kBookshelf = st(47);
inline constexpr std::uint16_t kPressurePlate = st(72);
inline constexpr std::uint16_t kDoubleStoneSlab = st(43);
inline constexpr std::uint16_t kStoneSlab = st(44);
inline constexpr std::uint16_t kWool = st(35);
inline constexpr std::uint16_t kRedSandstone = st(179);
inline constexpr std::uint16_t kChest = st(54, 2);  // FACING=NORTH

// 方块 id（用于比较）
inline constexpr std::uint16_t kGrassId = 2;
inline constexpr std::uint16_t kChestId = 54;
inline constexpr std::uint16_t kSandId = 12;
inline constexpr std::uint16_t kSandstoneId = 24;
inline constexpr std::uint16_t kRedSandstoneId = 179;
inline constexpr std::uint16_t kGrassPathId = 208;
// 作物方块 id（BlockCrops.getMaxAge：甜菜根 3，其余 7）
inline constexpr std::uint16_t kCropWheat = 59;
inline constexpr std::uint16_t kCropCarrots = 141;
inline constexpr std::uint16_t kCropPotatoes = 142;
inline constexpr std::uint16_t kCropBeetroots = 244;

// EnumFacing 序号（与 structure.hpp / blocks.hpp 的 face 序号一致）
enum class Facing : std::int32_t { down = 0, up = 1, north = 2, south = 3, west = 4, east = 5 };
// EnumFacing.Plane.HORIZONTAL.facings() = {NORTH, EAST, SOUTH, WEST}
inline constexpr Facing kHorizontalFacings[4] = {Facing::north, Facing::east, Facing::south,
                                                 Facing::west};

// Village.structureType：生物群系变体
enum class StructureType : std::uint8_t { normal = 0, desert = 1, savanna = 2, taiga = 3 };
// StructureVillagePieces 的零件种类
enum class Kind : std::uint8_t {
    well,
    house4_garden,
    church,
    house1,
    house2,
    house3,
    hall,
    wood_hut,
    field1,
    field2,
    torch,
    path,
};

inline constexpr std::int32_t kMaxWorldY = 255;
inline constexpr std::int32_t kSeaLevel = 63;
// WorldProvider.getAverageGroundLevel()（主世界）
inline constexpr std::int32_t kProviderAverageGroundLevel = 63;
// StructureVillagePieces.generateAndAddComponent 的横向半径
inline constexpr std::int32_t kMaxDistance = 112;
// Well 包围盒的 y 上界（原版硬编码 64..78）
inline constexpr std::int32_t kWellMinY = 64;
inline constexpr std::int32_t kWellMaxY = 78;
// MapGenVillage.distance（32 区块网格）
inline constexpr std::int32_t kVillageDistance = 32;
inline constexpr std::int32_t kVillageSeparation = 8;
inline constexpr std::uint64_t kVillageSalt = 10387312;

// 找 nextInt(4) 用的朝向表下标同样是 Plane.HORIZONTAL.facings()
[[nodiscard]] inline Facing horizontal_facing(JavaRandom& rand) {
    return kHorizontalFacings[static_cast<std::size_t>(rand.next_int(4))];
}

[[nodiscard]] constexpr std::int32_t iabs(std::int32_t value) noexcept {
    return value < 0 ? -value : value;
}
// java.util.Random.nextBoolean() = next(1) != 0；next_int(2) 走同一次种子递推、同一位
[[nodiscard]] inline bool next_boolean(JavaRandom& rand) {
    return rand.next_int(2) != 0;
}
// MathHelper.getInt(random, minimum, maximum)：minimum >= maximum 时不消耗随机数
[[nodiscard]] inline std::int32_t rand_int(JavaRandom& rand, std::int32_t minimum,
                                           std::int32_t maximum) {
    return minimum >= maximum ? minimum : rand.next_int(maximum - minimum + 1) + minimum;
}

// ============================================================================
// 零件
// ============================================================================

struct PieceWeight {
    Kind kind{Kind::house4_garden};
    std::int32_t weight{0};
    std::int32_t spawned{0};
    std::int32_t limit{0};
    std::int32_t id{0};

    // PieceWeight.canSpawnMoreVillagePiecesOfType / canSpawnMoreVillagePieces
    [[nodiscard]] constexpr bool can_spawn_more() const noexcept {
        return limit == 0 || spawned < limit;
    }
};

struct Piece {
    Kind kind{Kind::well};
    std::int32_t component_type{0};         // StructureComponent.componentType
    std::optional<Facing> coord_base{};     // StructureComponent.coordBaseMode（null = 恒等映射）
    structure::StructureBoundingBox box{};  // this.boundingBox（只用于生长期的重叠判定）
    StructureType structure_type{StructureType::normal};
    bool zombie_infested{false};
    std::int32_t average_ground_lvl{-1};  // Village.averageGroundLvl
    std::int32_t villagers_spawned{0};
    // House4Garden
    bool roof_accessible{false};
    // WoodHut
    bool tall_house{false};
    std::int32_t table_position{0};
    // House2
    bool has_made_chest{false};
    // Path
    std::int32_t length{0};
    // Field1 / Field2（存作物方块 id）
    std::uint16_t crop_a{kCropWheat};
    std::uint16_t crop_b{kCropWheat};
    std::uint16_t crop_c{kCropWheat};
    std::uint16_t crop_d{kCropWheat};

    [[nodiscard]] constexpr std::int32_t get_component_type() const noexcept {
        return component_type;
    }
};

// StructureComponent.getXWithOffset / getYWithOffset / getZWithOffset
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
[[nodiscard]] inline std::int32_t world_y(const Piece& piece, std::int32_t y) noexcept {
    return piece.coord_base ? y + piece.box.min_y : y;
}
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

// Material.isLiquid()
[[nodiscard]] constexpr bool is_liquid(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    return id == 8 || id == 9 || id == 10 || id == 11;
}
// Material.blocksMovement() 且非树叶/非植被（World.getTopSolidOrLiquidBlock 的判据）
[[nodiscard]] constexpr bool blocks_movement(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    // BlockLeaves.isLeaves / Block.isFoliage
    if (id == 18 || id == 161) {
        return false;
    }
    return is_solid(state);
}
[[nodiscard]] constexpr bool is_air_state(std::uint16_t state) noexcept {
    return block_id(state) == 0;
}

// ============================================================================
// getBiomeSpecificBlockState：生物群系材质替换
// ============================================================================

[[nodiscard]] constexpr std::uint16_t bio(const Piece& piece, std::uint16_t state) noexcept {
    const auto id = block_id(state);
    const auto meta = state_meta(state);
    switch (piece.structure_type) {
    case StructureType::desert:
        switch (id) {
        case 17:   // LOG
        case 162:  // LOG2
        case 4:    // COBBLESTONE
        case 13:   // GRAVEL
            return kStateSandstone;
        case 5:  // PLANKS
            return kSandstoneSmooth;
        case 53:  // OAK_STAIRS
        case 67:  // STONE_STAIRS
            return st(128, meta);
        default:
            return state;
        }
    case StructureType::taiga:
        switch (id) {
        case 17:
        case 162:
            return st(17, 1 | (meta & 0x0C));  // SPRUCE + 原 LOG_AXIS
        case 5:
            return kPlanksSpruce;
        case 53:
            return st(134, meta);
        case 85:
            return kFenceSpruce;
        default:
            return state;
        }
    case StructureType::savanna:
        switch (id) {
        case 17:
        case 162:
            return st(162, meta & 0x0C);  // ACACIA + 原 LOG_AXIS
        case 5:
            return kPlanksAcacia;
        case 53:
            return st(163, meta);
        case 4:
            return kLog2Acacia;  // ACACIA + LOG_AXIS.Y
        case 85:
            return kFenceAcacia;
        default:
            return state;
        }
    case StructureType::normal:
    default:
        return state;
    }
}

// Village.biomeDoor()
[[nodiscard]] constexpr std::uint16_t biome_door_lower(const Piece& piece) noexcept {
    switch (piece.structure_type) {
    case StructureType::savanna:
        return kAcaciaDoorLower;
    case StructureType::taiga:
        return kSpruceDoorLower;
    default:
        return kOakDoorLower;
    }
}
[[nodiscard]] constexpr std::uint16_t biome_door_upper(const Piece& piece) noexcept {
    switch (piece.structure_type) {
    case StructureType::savanna:
        return kAcaciaDoorUpper;
    case StructureType::taiga:
        return kSpruceDoorUpper;
    default:
        return kOakDoorUpper;
    }
}

// BlockCrops.getMaxAge()
[[nodiscard]] constexpr std::int32_t crop_max_age(std::uint16_t crop) noexcept {
    return crop == kCropBeetroots ? 3 : 7;
}
[[nodiscard]] constexpr std::uint16_t crop_state(std::uint16_t crop, std::int32_t age) noexcept {
    return static_cast<std::uint16_t>((crop << 4) | static_cast<std::uint16_t>(age & 0x0F));
}
// Field1 / Field2 的 getRandomCropType：nextInt(10)
[[nodiscard]] inline std::uint16_t random_crop_type(JavaRandom& rand) {
    switch (rand.next_int(10)) {
    case 0:
    case 1:
        return kCropCarrots;
    case 2:
    case 3:
        return kCropPotatoes;
    case 4:
        return kCropBeetroots;
    default:
        return kCropWheat;
    }
}

// ============================================================================
// 组件读写
// ============================================================================

// StructureComponent.setBlockState
inline void set_block(BlockTarget& target, const Piece& piece, std::uint16_t state, std::int32_t x,
                      std::int32_t y, std::int32_t z) {
    target.set(world_x(piece, x, z), world_y(piece, y), world_z(piece, x, z), state);
}

// StructureComponent.getBlockStateFromPos
[[nodiscard]] inline std::uint16_t get_block(const BlockTarget& target, const Piece& piece,
                                             std::int32_t x, std::int32_t y, std::int32_t z) {
    return target.get(world_x(piece, x, z), world_y(piece, y), world_z(piece, x, z));
}

[[nodiscard]] inline bool is_air_at(const BlockTarget& target, const Piece& piece, std::int32_t x,
                                    std::int32_t y, std::int32_t z) {
    return is_air_state(get_block(target, piece, x, y, z));
}

// StructureComponent.fillWithBlocks
inline void fill_with_blocks(BlockTarget& target, const Piece& piece, std::int32_t x_min,
                             std::int32_t y_min, std::int32_t z_min, std::int32_t x_max,
                             std::int32_t y_max, std::int32_t z_max, std::uint16_t boundary,
                             std::uint16_t inside, bool existing_only = false) {
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                if (existing_only && is_air_at(target, piece, x, y, z)) {
                    continue;
                }
                const bool boundary_cell = y == y_min || y == y_max || x == x_min || x == x_max ||
                                           z == z_min || z == z_max;
                set_block(target, piece, boundary_cell ? boundary : inside, x, y, z);
            }
        }
    }
}

// Village.replaceAirAndLiquidDownwards（先做生物群系替换）
inline void replace_air_and_liquid_downwards(BlockTarget& target, const Piece& piece,
                                             std::uint16_t state, std::int32_t x, std::int32_t y,
                                             std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wz = world_z(piece, x, z);
    auto wy = world_y(piece, y);
    const auto replaced = bio(piece, state);
    while (wy > 1) {
        const auto current = target.get(wx, wy, wz);
        if (!is_air_state(current) && !is_liquid(current)) {
            break;
        }
        target.set(wx, wy, wz, replaced);
        --wy;
    }
}

// StructureComponent.clearCurrentPositionBlocksUpwards
inline void clear_current_position_blocks_upwards(BlockTarget& target, const Piece& piece,
                                                  std::int32_t x, std::int32_t y, std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wz = world_z(piece, x, z);
    auto wy = world_y(piece, y);
    while (wy < kMaxWorldY && !is_air_state(target.get(wx, wy, wz))) {
        target.set(wx, wy, wz, kStateAir);
        ++wy;
    }
}

// Village.placeTorch
inline void place_torch(BlockTarget& target, const Piece& piece, Facing facing, std::int32_t x,
                        std::int32_t y, std::int32_t z) {
    if (piece.zombie_infested) {
        return;
    }
    std::uint16_t state = kTorchNorth;
    switch (facing) {
    case Facing::east:
        state = kTorchEast;
        break;
    case Facing::west:
        state = kTorchWest;
        break;
    case Facing::south:
        state = kTorchSouth;
        break;
    default:
        state = kTorchNorth;
        break;
    }
    set_block(target, piece, state, x, y, z);
}

// Village.createVillageDoor：原版忽略传入朝向，固定用 EnumFacing.NORTH
inline void create_village_door(BlockTarget& target, const Piece& piece, std::int32_t x,
                                std::int32_t y, std::int32_t z) {
    if (piece.zombie_infested) {
        return;
    }
    set_block(target, piece, biome_door_lower(piece), x, y, z);
    set_block(target, piece, biome_door_upper(piece), x, y + 1, z);
}

// BlockChest.correctFacing：四邻恰有一个满方块时朝向它
[[nodiscard]] inline std::uint16_t correct_chest_facing(const BlockTarget& target, std::int32_t x,
                                                        std::int32_t y, std::int32_t z) {
    std::optional<Facing> found;
    for (const Facing facing : kHorizontalFacings) {
        std::int32_t dx = 0;
        std::int32_t dz = 0;
        switch (facing) {
        case Facing::north:
            dz = -1;
            break;
        case Facing::east:
            dx = 1;
            break;
        case Facing::south:
            dz = 1;
            break;
        default:
            dx = -1;
            break;
        }
        const auto neighbour = target.get(x + dx, y, z + dz);
        if (block_id(neighbour) == kChestId) {
            return kChest;
        }
        if (is_solid(neighbour)) {
            if (found) {
                return kChest;
            }
            found = facing;
        }
    }
    if (!found) {
        return kChest;
    }
    // 朝向该满方块的反方向
    switch (*found) {
    case Facing::north:
        return st(54, 3);  // FACING=SOUTH
    case Facing::east:
        return st(54, 4);  // FACING=WEST
    case Facing::south:
        return kChest;  // FACING=NORTH
    default:
        return st(54, 5);  // FACING=EAST
    }
}

// LootTableList.CHESTS_VILLAGE_BLACKSMITH（村庄唯一的箱子：House2 铁匠铺）
inline constexpr std::string_view kTableBlacksmith = "minecraft:chests/village_blacksmith";

// StructureComponent.generateChest：盒内且当前不是箱子才放，
// 放完 TileEntityChest.setLootTable(loot, rand.nextLong())（种子只在真的放箱子时才消耗）
inline bool generate_chest(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                           std::int32_t x, std::int32_t y, std::int32_t z,
                           std::string_view table) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (!piece.box.contains(wx, wy, wz) || block_id(target.get(wx, wy, wz)) == kChestId) {
        return false;
    }
    target.set(wx, wy, wz, correct_chest_facing(target, wx, wy, wz));
    const auto seed = static_cast<std::int64_t>(rand.next_long());
    emit_loot_chest(wx, wy, wz, table, seed);
    return true;
}

// Village.spawnVillagers：只维护计数（实体生成不在本模块范围）
inline void spawn_villagers(Piece& piece, std::int32_t x, std::int32_t y, std::int32_t z,
                            std::int32_t count) {
    if (piece.villagers_spawned >= count) {
        return;
    }
    for (std::int32_t i = piece.villagers_spawned; i < count; ++i) {
        const auto wx = world_x(piece, x + i, z);
        const auto wy = world_y(piece, y);
        const auto wz = world_z(piece, x + i, z);
        if (!piece.box.contains(wx, wy, wz)) {
            break;
        }
        ++piece.villagers_spawned;
    }
}

[[nodiscard]] inline bool inside_box(const Piece& piece, std::int32_t x, std::int32_t y,
                                     std::int32_t z) {
    return piece.box.contains(world_x(piece, x, z), world_y(piece, y), world_z(piece, x, z));
}

// ============================================================================
// 地形查询：World.getTopSolidOrLiquidBlock / Village.getAverageGroundLevel
// ============================================================================

// 返回「最高实心方块的上方一格」的 y（与原版 getTopSolidOrLiquidBlock 一致）
[[nodiscard]] inline std::int32_t top_solid_or_liquid(const BlockTarget& target, std::int32_t x,
                                                      std::int32_t z) {
    for (std::int32_t y = kMaxWorldY; y >= 0; --y) {
        if (blocks_movement(target.get(x, y, z))) {
            return y + 1;
        }
    }
    return 0;
}

// Village.getAverageGroundLevel：包围盒水平范围内逐列取 max(顶面, 62) 的算术平均
[[nodiscard]] inline std::int32_t average_ground_level(const BlockTarget& target,
                                                       const Piece& piece) {
    std::int32_t total = 0;
    std::int32_t count = 0;
    for (std::int32_t z = piece.box.min_z; z <= piece.box.max_z; ++z) {
        for (std::int32_t x = piece.box.min_x; x <= piece.box.max_x; ++x) {
            total += std::max(top_solid_or_liquid(target, x, z), kProviderAverageGroundLevel - 1);
            ++count;
        }
    }
    return count == 0 ? -1 : total / count;
}

// 每个 addComponentParts 开头的「沉到地表」处理：
//   averageGroundLvl = getAverageGroundLevel(...); boundingBox.offset(0, avg - maxY + h - 1, 0)
[[nodiscard]] inline std::int32_t apply_average_ground_level(const BlockTarget& target,
                                                             Piece& piece, std::int32_t height,
                                                             std::int32_t delta = -1) {
    if (piece.average_ground_lvl >= 0) {
        return piece.average_ground_lvl;
    }
    piece.average_ground_lvl = average_ground_level(target, piece);
    if (piece.average_ground_lvl < 0) {
        return -1;
    }
    piece.box.offset(0, piece.average_ground_lvl - piece.box.max_y + height + delta, 0);
    return piece.average_ground_lvl;
}

// ---- StructureVillagePieces.Well.addComponentParts（6x15x6）
inline void add_well_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 3, 0) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 1, 0, 1, 4, 12, 4, s0, kFlowingWater);
    set_block(t, p, kStateAir, 2, 12, 2);
    set_block(t, p, kStateAir, 3, 12, 2);
    set_block(t, p, kStateAir, 2, 12, 3);
    set_block(t, p, kStateAir, 3, 12, 3);
    set_block(t, p, s1, 1, 13, 1);
    set_block(t, p, s1, 1, 14, 1);
    set_block(t, p, s1, 4, 13, 1);
    set_block(t, p, s1, 4, 14, 1);
    set_block(t, p, s1, 1, 13, 4);
    set_block(t, p, s1, 1, 14, 4);
    set_block(t, p, s1, 4, 13, 4);
    set_block(t, p, s1, 4, 14, 4);
    fill_with_blocks(t, p, 1, 15, 1, 4, 15, 4, s0, s0);
    for (std::int32_t i = 0; i <= 5; ++i) {
        for (std::int32_t j = 0; j <= 5; ++j) {
            if (j == 0 || j == 5 || i == 0 || i == 5) {
                set_block(t, p, s0, j, 11, i);
                clear_current_position_blocks_upwards(t, p, j, 12, i);
            }
        }
    }
}

// ---- StructureVillagePieces.House4Garden.addComponentParts（5x6x5）
inline void add_house4_garden_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 6, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kPlanksOak);
    const auto s2 = bio(p, kStairsStoneNorth);
    const auto s3 = bio(p, kLogOak);
    const auto s4 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 0, 0, 0, 4, 0, 4, s0, s0);
    fill_with_blocks(t, p, 0, 4, 0, 4, 4, 4, s3, s3);
    fill_with_blocks(t, p, 1, 4, 1, 3, 4, 3, s1, s1);
    set_block(t, p, s0, 0, 1, 0);
    set_block(t, p, s0, 0, 2, 0);
    set_block(t, p, s0, 0, 3, 0);
    set_block(t, p, s0, 4, 1, 0);
    set_block(t, p, s0, 4, 2, 0);
    set_block(t, p, s0, 4, 3, 0);
    set_block(t, p, s0, 0, 1, 4);
    set_block(t, p, s0, 0, 2, 4);
    set_block(t, p, s0, 0, 3, 4);
    set_block(t, p, s0, 4, 1, 4);
    set_block(t, p, s0, 4, 2, 4);
    set_block(t, p, s0, 4, 3, 4);
    fill_with_blocks(t, p, 0, 1, 1, 0, 3, 3, s1, s1);
    fill_with_blocks(t, p, 4, 1, 1, 4, 3, 3, s1, s1);
    fill_with_blocks(t, p, 1, 1, 4, 3, 3, 4, s1, s1);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 2, 2, 4);
    set_block(t, p, kGlassPane, 4, 2, 2);
    set_block(t, p, s1, 1, 1, 0);
    set_block(t, p, s1, 1, 2, 0);
    set_block(t, p, s1, 1, 3, 0);
    set_block(t, p, s1, 2, 3, 0);
    set_block(t, p, s1, 3, 3, 0);
    set_block(t, p, s1, 3, 2, 0);
    set_block(t, p, s1, 3, 1, 0);
    if (is_air_at(t, p, 2, 0, -1) && !is_air_at(t, p, 2, -1, -1)) {
        set_block(t, p, s2, 2, 0, -1);
        if (block_id(get_block(t, p, 2, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 2, -1, -1);
        }
    }
    fill_with_blocks(t, p, 1, 1, 1, 3, 3, 3, kStateAir, kStateAir);
    if (p.roof_accessible) {
        set_block(t, p, s4, 0, 5, 0);
        set_block(t, p, s4, 1, 5, 0);
        set_block(t, p, s4, 2, 5, 0);
        set_block(t, p, s4, 3, 5, 0);
        set_block(t, p, s4, 4, 5, 0);
        set_block(t, p, s4, 0, 5, 4);
        set_block(t, p, s4, 1, 5, 4);
        set_block(t, p, s4, 2, 5, 4);
        set_block(t, p, s4, 3, 5, 4);
        set_block(t, p, s4, 4, 5, 4);
        set_block(t, p, s4, 4, 5, 1);
        set_block(t, p, s4, 4, 5, 2);
        set_block(t, p, s4, 4, 5, 3);
        set_block(t, p, s4, 0, 5, 1);
        set_block(t, p, s4, 0, 5, 2);
        set_block(t, p, s4, 0, 5, 3);
    }
    if (p.roof_accessible) {
        const auto s5 = kLadderSouth;
        set_block(t, p, s5, 3, 1, 3);
        set_block(t, p, s5, 3, 2, 3);
        set_block(t, p, s5, 3, 3, 3);
        set_block(t, p, s5, 3, 4, 3);
    }
    place_torch(t, p, Facing::north, 2, 3, 1);
    for (std::int32_t j = 0; j < 5; ++j) {
        for (std::int32_t i = 0; i < 5; ++i) {
            clear_current_position_blocks_upwards(t, p, i, 6, j);
            replace_air_and_liquid_downwards(t, p, s0, i, -1, j);
        }
    }
    spawn_villagers(p, 1, 1, 2, 1);
}

// ---- StructureVillagePieces.Church.addComponentParts（5x12x9）
inline void add_church_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 12, -1) < 0) {
        return;
    }
    const auto s0 = kStateCobblestone;
    const auto s1 = bio(p, kStairsStoneNorth);
    const auto s2 = bio(p, kStairsStoneWest);
    const auto s3 = bio(p, kStairsStoneEast);
    fill_with_blocks(t, p, 1, 1, 1, 3, 3, 7, kStateAir, kStateAir);
    fill_with_blocks(t, p, 1, 5, 1, 3, 9, 3, kStateAir, kStateAir);
    fill_with_blocks(t, p, 1, 0, 0, 3, 0, 8, s0, s0);
    fill_with_blocks(t, p, 1, 1, 0, 3, 10, 0, s0, s0);
    fill_with_blocks(t, p, 0, 1, 1, 0, 10, 3, s0, s0);
    fill_with_blocks(t, p, 4, 1, 1, 4, 10, 3, s0, s0);
    fill_with_blocks(t, p, 0, 0, 4, 0, 4, 7, s0, s0);
    fill_with_blocks(t, p, 4, 0, 4, 4, 4, 7, s0, s0);
    fill_with_blocks(t, p, 1, 1, 8, 3, 4, 8, s0, s0);
    fill_with_blocks(t, p, 1, 5, 4, 3, 10, 4, s0, s0);
    fill_with_blocks(t, p, 1, 5, 5, 3, 5, 7, s0, s0);
    fill_with_blocks(t, p, 0, 9, 0, 4, 9, 4, s0, s0);
    fill_with_blocks(t, p, 0, 4, 0, 4, 4, 4, s0, s0);
    set_block(t, p, s0, 0, 11, 2);
    set_block(t, p, s0, 4, 11, 2);
    set_block(t, p, s0, 2, 11, 0);
    set_block(t, p, s0, 2, 11, 4);
    set_block(t, p, s0, 1, 1, 6);
    set_block(t, p, s0, 1, 1, 7);
    set_block(t, p, s0, 2, 1, 7);
    set_block(t, p, s0, 3, 1, 6);
    set_block(t, p, s0, 3, 1, 7);
    set_block(t, p, s1, 1, 1, 5);
    set_block(t, p, s1, 2, 1, 6);
    set_block(t, p, s1, 3, 1, 5);
    set_block(t, p, s2, 1, 2, 7);
    set_block(t, p, s3, 3, 2, 7);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 0, 3, 2);
    set_block(t, p, kGlassPane, 4, 2, 2);
    set_block(t, p, kGlassPane, 4, 3, 2);
    set_block(t, p, kGlassPane, 0, 6, 2);
    set_block(t, p, kGlassPane, 0, 7, 2);
    set_block(t, p, kGlassPane, 4, 6, 2);
    set_block(t, p, kGlassPane, 4, 7, 2);
    set_block(t, p, kGlassPane, 2, 6, 0);
    set_block(t, p, kGlassPane, 2, 7, 0);
    set_block(t, p, kGlassPane, 2, 6, 4);
    set_block(t, p, kGlassPane, 2, 7, 4);
    set_block(t, p, kGlassPane, 0, 3, 6);
    set_block(t, p, kGlassPane, 4, 3, 6);
    set_block(t, p, kGlassPane, 2, 3, 8);
    place_torch(t, p, Facing::south, 2, 4, 7);
    place_torch(t, p, Facing::east, 1, 4, 6);
    place_torch(t, p, Facing::west, 3, 4, 6);
    place_torch(t, p, Facing::north, 2, 4, 5);
    const auto s4 = kLadderWest;
    for (std::int32_t i = 1; i <= 9; ++i) {
        set_block(t, p, s4, 3, i, 3);
    }
    set_block(t, p, kStateAir, 2, 1, 0);
    set_block(t, p, kStateAir, 2, 2, 0);
    create_village_door(t, p, 2, 1, 0);  // door facing north
    if (is_air_at(t, p, 2, 0, -1) && !is_air_at(t, p, 2, -1, -1)) {
        set_block(t, p, s1, 2, 0, -1);
        if (block_id(get_block(t, p, 2, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 2, -1, -1);
        }
    }
    for (std::int32_t k = 0; k < 9; ++k) {
        for (std::int32_t j = 0; j < 5; ++j) {
            clear_current_position_blocks_upwards(t, p, j, 12, k);
            replace_air_and_liquid_downwards(t, p, s0, j, -1, k);
        }
    }
    spawn_villagers(p, 2, 1, 2, 1);
}

// ---- StructureVillagePieces.House1.addComponentParts（9x9x6）
inline void add_house1_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 9, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kStairsOakNorth);
    const auto s2 = bio(p, kStairsOakSouth);
    const auto s3 = bio(p, kStairsOakEast);
    const auto s4 = bio(p, kPlanksOak);
    const auto s5 = bio(p, kStairsStoneNorth);
    const auto s6 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 1, 1, 1, 7, 5, 4, kStateAir, kStateAir);
    fill_with_blocks(t, p, 0, 0, 0, 8, 0, 5, s0, s0);
    fill_with_blocks(t, p, 0, 5, 0, 8, 5, 5, s0, s0);
    fill_with_blocks(t, p, 0, 6, 1, 8, 6, 4, s0, s0);
    fill_with_blocks(t, p, 0, 7, 2, 8, 7, 3, s0, s0);
    for (std::int32_t i = -1; i <= 2; ++i) {
        for (std::int32_t j = 0; j <= 8; ++j) {
            set_block(t, p, s1, j, 6 + i, i);
            set_block(t, p, s2, j, 6 + i, 5 - i);
        }
    }
    fill_with_blocks(t, p, 0, 1, 0, 0, 1, 5, s0, s0);
    fill_with_blocks(t, p, 1, 1, 5, 8, 1, 5, s0, s0);
    fill_with_blocks(t, p, 8, 1, 0, 8, 1, 4, s0, s0);
    fill_with_blocks(t, p, 2, 1, 0, 7, 1, 0, s0, s0);
    fill_with_blocks(t, p, 0, 2, 0, 0, 4, 0, s0, s0);
    fill_with_blocks(t, p, 0, 2, 5, 0, 4, 5, s0, s0);
    fill_with_blocks(t, p, 8, 2, 5, 8, 4, 5, s0, s0);
    fill_with_blocks(t, p, 8, 2, 0, 8, 4, 0, s0, s0);
    fill_with_blocks(t, p, 0, 2, 1, 0, 4, 4, s4, s4);
    fill_with_blocks(t, p, 1, 2, 5, 7, 4, 5, s4, s4);
    fill_with_blocks(t, p, 8, 2, 1, 8, 4, 4, s4, s4);
    fill_with_blocks(t, p, 1, 2, 0, 7, 4, 0, s4, s4);
    set_block(t, p, kGlassPane, 4, 2, 0);
    set_block(t, p, kGlassPane, 5, 2, 0);
    set_block(t, p, kGlassPane, 6, 2, 0);
    set_block(t, p, kGlassPane, 4, 3, 0);
    set_block(t, p, kGlassPane, 5, 3, 0);
    set_block(t, p, kGlassPane, 6, 3, 0);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 0, 2, 3);
    set_block(t, p, kGlassPane, 0, 3, 2);
    set_block(t, p, kGlassPane, 0, 3, 3);
    set_block(t, p, kGlassPane, 8, 2, 2);
    set_block(t, p, kGlassPane, 8, 2, 3);
    set_block(t, p, kGlassPane, 8, 3, 2);
    set_block(t, p, kGlassPane, 8, 3, 3);
    set_block(t, p, kGlassPane, 2, 2, 5);
    set_block(t, p, kGlassPane, 3, 2, 5);
    set_block(t, p, kGlassPane, 5, 2, 5);
    set_block(t, p, kGlassPane, 6, 2, 5);
    fill_with_blocks(t, p, 1, 4, 1, 7, 4, 1, s4, s4);
    fill_with_blocks(t, p, 1, 4, 4, 7, 4, 4, s4, s4);
    fill_with_blocks(t, p, 1, 3, 4, 7, 3, 4, kBookshelf, kBookshelf);
    set_block(t, p, s4, 7, 1, 4);
    set_block(t, p, s3, 7, 1, 3);
    set_block(t, p, s1, 6, 1, 4);
    set_block(t, p, s1, 5, 1, 4);
    set_block(t, p, s1, 4, 1, 4);
    set_block(t, p, s1, 3, 1, 4);
    set_block(t, p, s6, 6, 1, 3);
    set_block(t, p, kPressurePlate, 6, 2, 3);
    set_block(t, p, s6, 4, 1, 3);
    set_block(t, p, kPressurePlate, 4, 2, 3);
    set_block(t, p, kStateCraftingTable, 7, 1, 1);
    set_block(t, p, kStateAir, 1, 1, 0);
    set_block(t, p, kStateAir, 1, 2, 0);
    create_village_door(t, p, 1, 1, 0);  // door facing north
    if (is_air_at(t, p, 1, 0, -1) && !is_air_at(t, p, 1, -1, -1)) {
        set_block(t, p, s5, 1, 0, -1);
        if (block_id(get_block(t, p, 1, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 1, -1, -1);
        }
    }
    for (std::int32_t l = 0; l < 6; ++l) {
        for (std::int32_t k = 0; k < 9; ++k) {
            clear_current_position_blocks_upwards(t, p, k, 9, l);
            replace_air_and_liquid_downwards(t, p, s0, k, -1, l);
        }
    }
    spawn_villagers(p, 2, 1, 2, 1);
}

// ---- StructureVillagePieces.House2.addComponentParts（10x6x7）
inline void add_house2_parts(BlockTarget& t, Piece& p, JavaRandom& rand) {
    if (apply_average_ground_level(t, p, 6, -1) < 0) {
        return;
    }
    const auto s0 = kStateCobblestone;
    const auto s1 = bio(p, kStairsOakNorth);
    const auto s2 = bio(p, kStairsOakWest);
    const auto s3 = bio(p, kPlanksOak);
    const auto s4 = bio(p, kStairsStoneNorth);
    const auto s5 = bio(p, kLogOak);
    const auto s6 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 0, 1, 0, 9, 4, 6, kStateAir, kStateAir);
    fill_with_blocks(t, p, 0, 0, 0, 9, 0, 6, s0, s0);
    fill_with_blocks(t, p, 0, 4, 0, 9, 4, 6, s0, s0);
    fill_with_blocks(t, p, 0, 5, 0, 9, 5, 6, kStoneSlab, kStoneSlab);
    fill_with_blocks(t, p, 1, 5, 1, 8, 5, 5, kStateAir, kStateAir);
    fill_with_blocks(t, p, 1, 1, 0, 2, 3, 0, s3, s3);
    fill_with_blocks(t, p, 0, 1, 0, 0, 4, 0, s5, s5);
    fill_with_blocks(t, p, 3, 1, 0, 3, 4, 0, s5, s5);
    fill_with_blocks(t, p, 0, 1, 6, 0, 4, 6, s5, s5);
    set_block(t, p, s3, 3, 3, 1);
    fill_with_blocks(t, p, 3, 1, 2, 3, 3, 2, s3, s3);
    fill_with_blocks(t, p, 4, 1, 3, 5, 3, 3, s3, s3);
    fill_with_blocks(t, p, 0, 1, 1, 0, 3, 5, s3, s3);
    fill_with_blocks(t, p, 1, 1, 6, 5, 3, 6, s3, s3);
    fill_with_blocks(t, p, 5, 1, 0, 5, 3, 0, s6, s6);
    fill_with_blocks(t, p, 9, 1, 0, 9, 3, 0, s6, s6);
    fill_with_blocks(t, p, 6, 1, 4, 9, 4, 6, s0, s0);
    set_block(t, p, kFlowingLava, 7, 1, 5);
    set_block(t, p, kFlowingLava, 8, 1, 5);
    set_block(t, p, kStateIronBars, 9, 2, 5);
    set_block(t, p, kStateIronBars, 9, 2, 4);
    fill_with_blocks(t, p, 7, 2, 4, 8, 2, 5, kStateAir, kStateAir);
    set_block(t, p, s0, 6, 1, 3);
    set_block(t, p, kStateFurnace, 6, 2, 3);
    set_block(t, p, kStateFurnace, 6, 3, 3);
    set_block(t, p, kDoubleStoneSlab, 8, 1, 1);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 0, 2, 4);
    set_block(t, p, kGlassPane, 2, 2, 6);
    set_block(t, p, kGlassPane, 4, 2, 6);
    set_block(t, p, s6, 2, 1, 4);
    set_block(t, p, kPressurePlate, 2, 2, 4);
    set_block(t, p, s3, 1, 1, 5);
    set_block(t, p, s1, 2, 1, 5);
    set_block(t, p, s2, 1, 1, 4);
    // House2（铁匠铺）的藏宝：generateChest(..., 5, 1, 5, LootTableList.CHESTS_VILLAGE_BLACKSMITH)
    if (!p.has_made_chest && inside_box(p, 5, 1, 5)) {
        p.has_made_chest = true;
        generate_chest(t, p, rand, 5, 1, 5, kTableBlacksmith);
    }
    for (std::int32_t i = 6; i <= 8; ++i) {
        if (is_air_at(t, p, i, 0, -1) && !is_air_at(t, p, i, -1, -1)) {
            set_block(t, p, s4, i, 0, -1);
            if (block_id(get_block(t, p, i, -1, -1)) == kGrassPathId) {
                set_block(t, p, kStateGrass, i, -1, -1);
            }
        }
    }
    for (std::int32_t k = 0; k < 7; ++k) {
        for (std::int32_t j = 0; j < 10; ++j) {
            clear_current_position_blocks_upwards(t, p, j, 6, k);
            replace_air_and_liquid_downwards(t, p, s0, j, -1, k);
        }
    }
    spawn_villagers(p, 7, 1, 1, 1);
}

// ---- StructureVillagePieces.House3.addComponentParts（9x7x12）
inline void add_house3_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 7, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kStairsOakNorth);
    const auto s2 = bio(p, kStairsOakSouth);
    const auto s3 = bio(p, kStairsOakEast);
    const auto s4 = bio(p, kStairsOakWest);
    const auto s5 = bio(p, kPlanksOak);
    const auto s6 = bio(p, kLogOak);
    fill_with_blocks(t, p, 1, 1, 1, 7, 4, 4, kStateAir, kStateAir);
    fill_with_blocks(t, p, 2, 1, 6, 8, 4, 10, kStateAir, kStateAir);
    fill_with_blocks(t, p, 2, 0, 5, 8, 0, 10, s5, s5);
    fill_with_blocks(t, p, 1, 0, 1, 7, 0, 4, s5, s5);
    fill_with_blocks(t, p, 0, 0, 0, 0, 3, 5, s0, s0);
    fill_with_blocks(t, p, 8, 0, 0, 8, 3, 10, s0, s0);
    fill_with_blocks(t, p, 1, 0, 0, 7, 2, 0, s0, s0);
    fill_with_blocks(t, p, 1, 0, 5, 2, 1, 5, s0, s0);
    fill_with_blocks(t, p, 2, 0, 6, 2, 3, 10, s0, s0);
    fill_with_blocks(t, p, 3, 0, 10, 7, 3, 10, s0, s0);
    fill_with_blocks(t, p, 1, 2, 0, 7, 3, 0, s5, s5);
    fill_with_blocks(t, p, 1, 2, 5, 2, 3, 5, s5, s5);
    fill_with_blocks(t, p, 0, 4, 1, 8, 4, 1, s5, s5);
    fill_with_blocks(t, p, 0, 4, 4, 3, 4, 4, s5, s5);
    fill_with_blocks(t, p, 0, 5, 2, 8, 5, 3, s5, s5);
    set_block(t, p, s5, 0, 4, 2);
    set_block(t, p, s5, 0, 4, 3);
    set_block(t, p, s5, 8, 4, 2);
    set_block(t, p, s5, 8, 4, 3);
    set_block(t, p, s5, 8, 4, 4);
    const auto s7 = s1;
    const auto s8 = s2;
    const auto s9 = s4;
    const auto s10 = s3;
    for (std::int32_t i = -1; i <= 2; ++i) {
        for (std::int32_t j = 0; j <= 8; ++j) {
            set_block(t, p, s7, j, 4 + i, i);
            if ((i > -1 || j <= 1) && (i > 0 || j <= 3) && (i > 1 || j <= 4 || j >= 6)) {
                set_block(t, p, s8, j, 4 + i, 5 - i);
            }
        }
    }
    fill_with_blocks(t, p, 3, 4, 5, 3, 4, 10, s5, s5);
    fill_with_blocks(t, p, 7, 4, 2, 7, 4, 10, s5, s5);
    fill_with_blocks(t, p, 4, 5, 4, 4, 5, 10, s5, s5);
    fill_with_blocks(t, p, 6, 5, 4, 6, 5, 10, s5, s5);
    fill_with_blocks(t, p, 5, 6, 3, 5, 6, 10, s5, s5);
    for (std::int32_t k = 4; k >= 1; --k) {
        set_block(t, p, s5, k, 2 + k, 7 - k);
        for (std::int32_t k1 = 8 - k; k1 <= 10; ++k1) {
            set_block(t, p, s10, k, 2 + k, k1);
        }
    }
    set_block(t, p, s5, 6, 6, 3);
    set_block(t, p, s5, 7, 5, 4);
    set_block(t, p, s4, 6, 6, 4);
    for (std::int32_t l = 6; l <= 8; ++l) {
        for (std::int32_t l1 = 5; l1 <= 10; ++l1) {
            set_block(t, p, s9, l, 12 - l, l1);
        }
    }
    set_block(t, p, s6, 0, 2, 1);
    set_block(t, p, s6, 0, 2, 4);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 0, 2, 3);
    set_block(t, p, s6, 4, 2, 0);
    set_block(t, p, kGlassPane, 5, 2, 0);
    set_block(t, p, s6, 6, 2, 0);
    set_block(t, p, s6, 8, 2, 1);
    set_block(t, p, kGlassPane, 8, 2, 2);
    set_block(t, p, kGlassPane, 8, 2, 3);
    set_block(t, p, s6, 8, 2, 4);
    set_block(t, p, s5, 8, 2, 5);
    set_block(t, p, s6, 8, 2, 6);
    set_block(t, p, kGlassPane, 8, 2, 7);
    set_block(t, p, kGlassPane, 8, 2, 8);
    set_block(t, p, s6, 8, 2, 9);
    set_block(t, p, s6, 2, 2, 6);
    set_block(t, p, kGlassPane, 2, 2, 7);
    set_block(t, p, kGlassPane, 2, 2, 8);
    set_block(t, p, s6, 2, 2, 9);
    set_block(t, p, s6, 4, 4, 10);
    set_block(t, p, kGlassPane, 5, 4, 10);
    set_block(t, p, s6, 6, 4, 10);
    set_block(t, p, s5, 5, 5, 10);
    set_block(t, p, kStateAir, 2, 1, 0);
    set_block(t, p, kStateAir, 2, 2, 0);
    place_torch(t, p, Facing::north, 2, 3, 1);
    create_village_door(t, p, 2, 1, 0);  // door facing north
    fill_with_blocks(t, p, 1, 0, -1, 3, 2, -1, kStateAir, kStateAir);
    if (is_air_at(t, p, 2, 0, -1) && !is_air_at(t, p, 2, -1, -1)) {
        set_block(t, p, s7, 2, 0, -1);
        if (block_id(get_block(t, p, 2, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 2, -1, -1);
        }
    }
    for (std::int32_t i1 = 0; i1 < 5; ++i1) {
        for (std::int32_t i2 = 0; i2 < 9; ++i2) {
            clear_current_position_blocks_upwards(t, p, i2, 7, i1);
            replace_air_and_liquid_downwards(t, p, s0, i2, -1, i1);
        }
    }
    for (std::int32_t j1 = 5; j1 < 11; ++j1) {
        for (std::int32_t j2 = 2; j2 < 9; ++j2) {
            clear_current_position_blocks_upwards(t, p, j2, 7, j1);
            replace_air_and_liquid_downwards(t, p, s0, j2, -1, j1);
        }
    }
    spawn_villagers(p, 4, 1, 2, 2);
}

// ---- StructureVillagePieces.Hall.addComponentParts（9x7x11）
inline void add_hall_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 7, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kStairsOakNorth);
    const auto s2 = bio(p, kStairsOakSouth);
    const auto s3 = bio(p, kStairsOakWest);
    const auto s4 = bio(p, kPlanksOak);
    const auto s5 = bio(p, kLogOak);
    const auto s6 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 1, 1, 1, 7, 4, 4, kStateAir, kStateAir);
    fill_with_blocks(t, p, 2, 1, 6, 8, 4, 10, kStateAir, kStateAir);
    fill_with_blocks(t, p, 2, 0, 6, 8, 0, 10, kStateDirt, kStateDirt);
    set_block(t, p, s0, 6, 0, 6);
    fill_with_blocks(t, p, 2, 1, 6, 2, 1, 10, s6, s6);
    fill_with_blocks(t, p, 8, 1, 6, 8, 1, 10, s6, s6);
    fill_with_blocks(t, p, 3, 1, 10, 7, 1, 10, s6, s6);
    fill_with_blocks(t, p, 1, 0, 1, 7, 0, 4, s4, s4);
    fill_with_blocks(t, p, 0, 0, 0, 0, 3, 5, s0, s0);
    fill_with_blocks(t, p, 8, 0, 0, 8, 3, 5, s0, s0);
    fill_with_blocks(t, p, 1, 0, 0, 7, 1, 0, s0, s0);
    fill_with_blocks(t, p, 1, 0, 5, 7, 1, 5, s0, s0);
    fill_with_blocks(t, p, 1, 2, 0, 7, 3, 0, s4, s4);
    fill_with_blocks(t, p, 1, 2, 5, 7, 3, 5, s4, s4);
    fill_with_blocks(t, p, 0, 4, 1, 8, 4, 1, s4, s4);
    fill_with_blocks(t, p, 0, 4, 4, 8, 4, 4, s4, s4);
    fill_with_blocks(t, p, 0, 5, 2, 8, 5, 3, s4, s4);
    set_block(t, p, s4, 0, 4, 2);
    set_block(t, p, s4, 0, 4, 3);
    set_block(t, p, s4, 8, 4, 2);
    set_block(t, p, s4, 8, 4, 3);
    const auto s7 = s1;
    const auto s8 = s2;
    for (std::int32_t i = -1; i <= 2; ++i) {
        for (std::int32_t j = 0; j <= 8; ++j) {
            set_block(t, p, s7, j, 4 + i, i);
            set_block(t, p, s8, j, 4 + i, 5 - i);
        }
    }
    set_block(t, p, s5, 0, 2, 1);
    set_block(t, p, s5, 0, 2, 4);
    set_block(t, p, s5, 8, 2, 1);
    set_block(t, p, s5, 8, 2, 4);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 0, 2, 3);
    set_block(t, p, kGlassPane, 8, 2, 2);
    set_block(t, p, kGlassPane, 8, 2, 3);
    set_block(t, p, kGlassPane, 2, 2, 5);
    set_block(t, p, kGlassPane, 3, 2, 5);
    set_block(t, p, kGlassPane, 5, 2, 0);
    set_block(t, p, kGlassPane, 6, 2, 5);
    set_block(t, p, s6, 2, 1, 3);
    set_block(t, p, kPressurePlate, 2, 2, 3);
    set_block(t, p, s4, 1, 1, 4);
    set_block(t, p, s7, 2, 1, 4);
    set_block(t, p, s3, 1, 1, 3);
    fill_with_blocks(t, p, 5, 0, 1, 7, 0, 3, kDoubleStoneSlab, kDoubleStoneSlab);
    set_block(t, p, kDoubleStoneSlab, 6, 1, 1);
    set_block(t, p, kDoubleStoneSlab, 6, 1, 2);
    set_block(t, p, kStateAir, 2, 1, 0);
    set_block(t, p, kStateAir, 2, 2, 0);
    place_torch(t, p, Facing::north, 2, 3, 1);
    create_village_door(t, p, 2, 1, 0);  // door facing north
    if (is_air_at(t, p, 2, 0, -1) && !is_air_at(t, p, 2, -1, -1)) {
        set_block(t, p, s7, 2, 0, -1);
        if (block_id(get_block(t, p, 2, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 2, -1, -1);
        }
    }
    set_block(t, p, kStateAir, 6, 1, 5);
    set_block(t, p, kStateAir, 6, 2, 5);
    place_torch(t, p, Facing::south, 6, 3, 4);
    create_village_door(t, p, 6, 1, 5);  // door facing south
    for (std::int32_t k = 0; k < 5; ++k) {
        for (std::int32_t l = 0; l < 9; ++l) {
            clear_current_position_blocks_upwards(t, p, l, 7, k);
            replace_air_and_liquid_downwards(t, p, s0, l, -1, k);
        }
    }
    spawn_villagers(p, 4, 1, 2, 2);
}

// ---- StructureVillagePieces.WoodHut.addComponentParts（4x6x5）
inline void add_wood_hut_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 6, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kStateCobblestone);
    const auto s1 = bio(p, kPlanksOak);
    const auto s2 = bio(p, kStairsStoneNorth);
    const auto s3 = bio(p, kLogOak);
    const auto s4 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 1, 1, 1, 3, 5, 4, kStateAir, kStateAir);
    fill_with_blocks(t, p, 0, 0, 0, 3, 0, 4, s0, s0);
    fill_with_blocks(t, p, 1, 0, 1, 2, 0, 3, kStateDirt, kStateDirt);
    if (p.tall_house) {
        fill_with_blocks(t, p, 1, 4, 1, 2, 4, 3, s3, s3);
    } else {
        fill_with_blocks(t, p, 1, 5, 1, 2, 5, 3, s3, s3);
    }
    set_block(t, p, s3, 1, 4, 0);
    set_block(t, p, s3, 2, 4, 0);
    set_block(t, p, s3, 1, 4, 4);
    set_block(t, p, s3, 2, 4, 4);
    set_block(t, p, s3, 0, 4, 1);
    set_block(t, p, s3, 0, 4, 2);
    set_block(t, p, s3, 0, 4, 3);
    set_block(t, p, s3, 3, 4, 1);
    set_block(t, p, s3, 3, 4, 2);
    set_block(t, p, s3, 3, 4, 3);
    fill_with_blocks(t, p, 0, 1, 0, 0, 3, 0, s3, s3);
    fill_with_blocks(t, p, 3, 1, 0, 3, 3, 0, s3, s3);
    fill_with_blocks(t, p, 0, 1, 4, 0, 3, 4, s3, s3);
    fill_with_blocks(t, p, 3, 1, 4, 3, 3, 4, s3, s3);
    fill_with_blocks(t, p, 0, 1, 1, 0, 3, 3, s1, s1);
    fill_with_blocks(t, p, 3, 1, 1, 3, 3, 3, s1, s1);
    fill_with_blocks(t, p, 1, 1, 0, 2, 3, 0, s1, s1);
    fill_with_blocks(t, p, 1, 1, 4, 2, 3, 4, s1, s1);
    set_block(t, p, kGlassPane, 0, 2, 2);
    set_block(t, p, kGlassPane, 3, 2, 2);
    if (p.table_position > 0) {
        set_block(t, p, s4, p.table_position, 1, 3);
        set_block(t, p, kPressurePlate, p.table_position, 2, 3);
    }
    set_block(t, p, kStateAir, 1, 1, 0);
    set_block(t, p, kStateAir, 1, 2, 0);
    create_village_door(t, p, 1, 1, 0);  // door facing north
    if (is_air_at(t, p, 1, 0, -1) && !is_air_at(t, p, 1, -1, -1)) {
        set_block(t, p, s2, 1, 0, -1);
        if (block_id(get_block(t, p, 1, -1, -1)) == kGrassPathId) {
            set_block(t, p, kStateGrass, 1, -1, -1);
        }
    }
    for (std::int32_t i = 0; i < 5; ++i) {
        for (std::int32_t j = 0; j < 4; ++j) {
            clear_current_position_blocks_upwards(t, p, j, 6, i);
            replace_air_and_liquid_downwards(t, p, s0, j, -1, i);
        }
    }
    spawn_villagers(p, 1, 1, 2, 1);
}

// ---- StructureVillagePieces.Field1.addComponentParts（13x4x9）
inline void add_field1_parts(BlockTarget& t, Piece& p, JavaRandom& rand) {
    if (apply_average_ground_level(t, p, 4, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kLogOak);
    fill_with_blocks(t, p, 0, 1, 0, 12, 4, 8, kStateAir, kStateAir);
    fill_with_blocks(t, p, 1, 0, 1, 2, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 4, 0, 1, 5, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 7, 0, 1, 8, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 10, 0, 1, 11, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 0, 0, 0, 0, 0, 8, s0, s0);
    fill_with_blocks(t, p, 6, 0, 0, 6, 0, 8, s0, s0);
    fill_with_blocks(t, p, 12, 0, 0, 12, 0, 8, s0, s0);
    fill_with_blocks(t, p, 1, 0, 0, 11, 0, 0, s0, s0);
    fill_with_blocks(t, p, 1, 0, 8, 11, 0, 8, s0, s0);
    fill_with_blocks(t, p, 3, 0, 1, 3, 0, 7, kStateWater, kStateWater);
    fill_with_blocks(t, p, 9, 0, 1, 9, 0, 7, kStateWater, kStateWater);
    for (std::int32_t i = 1; i <= 7; ++i) {
        const std::int32_t j = crop_max_age(p.crop_a);
        const std::int32_t k = j / 3;
        set_block(t, p, crop_state(p.crop_a, rand_int(rand, k, j)), 1, 1, i);
        set_block(t, p, crop_state(p.crop_a, rand_int(rand, k, j)), 2, 1, i);
        const std::int32_t l = crop_max_age(p.crop_b);
        const std::int32_t i1 = l / 3;
        set_block(t, p, crop_state(p.crop_b, rand_int(rand, i1, l)), 4, 1, i);
        set_block(t, p, crop_state(p.crop_b, rand_int(rand, i1, l)), 5, 1, i);
        const std::int32_t j1 = crop_max_age(p.crop_c);
        const std::int32_t k1 = j1 / 3;
        set_block(t, p, crop_state(p.crop_c, rand_int(rand, k1, j1)), 7, 1, i);
        set_block(t, p, crop_state(p.crop_c, rand_int(rand, k1, j1)), 8, 1, i);
        const std::int32_t l1 = crop_max_age(p.crop_d);
        const std::int32_t i2 = l1 / 3;
        set_block(t, p, crop_state(p.crop_d, rand_int(rand, i2, l1)), 10, 1, i);
        set_block(t, p, crop_state(p.crop_d, rand_int(rand, i2, l1)), 11, 1, i);
    }
    for (std::int32_t j2 = 0; j2 < 9; ++j2) {
        for (std::int32_t k2 = 0; k2 < 13; ++k2) {
            clear_current_position_blocks_upwards(t, p, k2, 4, j2);
            replace_air_and_liquid_downwards(t, p, kStateDirt, k2, -1, j2);
        }
    }
}

// ---- StructureVillagePieces.Field2.addComponentParts（7x4x9）
inline void add_field2_parts(BlockTarget& t, Piece& p, JavaRandom& rand) {
    if (apply_average_ground_level(t, p, 4, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kLogOak);
    fill_with_blocks(t, p, 0, 1, 0, 6, 4, 8, kStateAir, kStateAir);
    fill_with_blocks(t, p, 1, 0, 1, 2, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 4, 0, 1, 5, 0, 7, kFarmland, kFarmland);
    fill_with_blocks(t, p, 0, 0, 0, 0, 0, 8, s0, s0);
    fill_with_blocks(t, p, 6, 0, 0, 6, 0, 8, s0, s0);
    fill_with_blocks(t, p, 1, 0, 0, 5, 0, 0, s0, s0);
    fill_with_blocks(t, p, 1, 0, 8, 5, 0, 8, s0, s0);
    fill_with_blocks(t, p, 3, 0, 1, 3, 0, 7, kStateWater, kStateWater);
    for (std::int32_t i = 1; i <= 7; ++i) {
        const std::int32_t j = crop_max_age(p.crop_a);
        const std::int32_t k = j / 3;
        set_block(t, p, crop_state(p.crop_a, rand_int(rand, k, j)), 1, 1, i);
        set_block(t, p, crop_state(p.crop_a, rand_int(rand, k, j)), 2, 1, i);
        const std::int32_t l = crop_max_age(p.crop_b);
        const std::int32_t i1 = l / 3;
        set_block(t, p, crop_state(p.crop_b, rand_int(rand, i1, l)), 4, 1, i);
        set_block(t, p, crop_state(p.crop_b, rand_int(rand, i1, l)), 5, 1, i);
    }
    for (std::int32_t j1 = 0; j1 < 9; ++j1) {
        for (std::int32_t k1 = 0; k1 < 7; ++k1) {
            clear_current_position_blocks_upwards(t, p, k1, 4, j1);
            replace_air_and_liquid_downwards(t, p, kStateDirt, k1, -1, j1);
        }
    }
}

// ---- StructureVillagePieces.Torch.addComponentParts（3x4x2）
inline void add_torch_parts(BlockTarget& t, Piece& p) {
    if (apply_average_ground_level(t, p, 4, -1) < 0) {
        return;
    }
    const auto s0 = bio(p, kFenceOak);
    fill_with_blocks(t, p, 0, 0, 0, 2, 3, 1, kStateAir, kStateAir);
    set_block(t, p, s0, 1, 0, 0);
    set_block(t, p, s0, 1, 1, 0);
    set_block(t, p, s0, 1, 2, 0);
    set_block(t, p, kWool, 1, 3, 0);
    place_torch(t, p, Facing::east, 2, 3, 0);
    place_torch(t, p, Facing::north, 1, 3, 1);
    place_torch(t, p, Facing::west, 0, 3, 0);
    place_torch(t, p, Facing::south, 1, 3, -1);
}

// ---- StructureVillagePieces.Path.addComponentParts
// 原版直接走 worldIn.setBlockState（不经结构盒裁剪），并且靠 worldIn.getTopSolidOrLiquidBlock
// 找地表：草地→草径、液体→木板、沙/砂岩→砂砾+圆石，其余向下逐格重试到海平面以下 1 格。
inline void add_path_parts(BlockTarget& t, Piece& p) {
    const auto path_state = bio(p, kGrassPath);
    const auto planks_state = bio(p, kPlanksOak);
    const auto gravel_state = bio(p, kStateGravel);
    const auto cobble_state = bio(p, kStateCobblestone);
    for (std::int32_t i = p.box.min_x; i <= p.box.max_x; ++i) {
        for (std::int32_t j = p.box.min_z; j <= p.box.max_z; ++j) {
            auto y = top_solid_or_liquid(t, i, j) - 1;
            if (y < kSeaLevel) {
                y = kSeaLevel - 1;
            }
            while (y >= kSeaLevel - 1) {
                const auto current = t.get(i, y, j);
                if (block_id(current) == kGrassId && is_air_state(t.get(i, y + 1, j))) {
                    t.set(i, y, j, path_state);
                    break;
                }
                if (is_liquid(current)) {
                    t.set(i, y, j, planks_state);
                    break;
                }
                const auto id = block_id(current);
                if (id == kSandId || id == kSandstoneId || id == kRedSandstoneId) {
                    t.set(i, y, j, gravel_state);
                    t.set(i, y - 1, j, cobble_state);
                    break;
                }
                --y;
            }
        }
    }
}

// StructureStart.generateStructure：按组件列表顺序逐个 addComponentParts。
// 本项目一次生成整座村庄，原版「每个区块各跑一遍」退化为每零件一遍。
inline bool add_component_parts(BlockTarget& target, Piece& piece, JavaRandom& rand) {
    switch (piece.kind) {
    case Kind::well:
        add_well_parts(target, piece);
        break;
    case Kind::house4_garden:
        add_house4_garden_parts(target, piece);
        break;
    case Kind::church:
        add_church_parts(target, piece);
        break;
    case Kind::house1:
        add_house1_parts(target, piece);
        break;
    case Kind::house2:
        add_house2_parts(target, piece, rand);
        break;
    case Kind::house3:
        add_house3_parts(target, piece);
        break;
    case Kind::hall:
        add_hall_parts(target, piece);
        break;
    case Kind::wood_hut:
        add_wood_hut_parts(target, piece);
        break;
    case Kind::field1:
        add_field1_parts(target, piece, rand);
        break;
    case Kind::field2:
        add_field2_parts(target, piece, rand);
        break;
    case Kind::torch:
        add_torch_parts(target, piece);
        break;
    case Kind::path:
        add_path_parts(target, piece);
        break;
    }
    return true;
}

// 零件名（测试与日志用）
[[nodiscard]] constexpr std::string_view kind_name(Kind kind) noexcept {
    switch (kind) {
    case Kind::well:
        return "well";
    case Kind::house4_garden:
        return "house4_garden";
    case Kind::church:
        return "church";
    case Kind::house1:
        return "house1";
    case Kind::house2:
        return "house2";
    case Kind::house3:
        return "house3";
    case Kind::hall:
        return "hall";
    case Kind::wood_hut:
        return "wood_hut";
    case Kind::field1:
        return "field1";
    case Kind::field2:
        return "field2";
    case Kind::torch:
        return "torch";
    case Kind::path:
        return "path";
    }
    return "unknown";
}

// ============================================================================
// 生长期：权重表 + 组件队列（MapGenVillage.Start / StructureVillagePieces）
// ============================================================================

inline constexpr std::size_t kNoPiece = static_cast<std::size_t>(-1);

struct Builder {
    JavaRandom& rand;
    std::int32_t size{0};  // MapGenVillage.size，同时也是 Village.terrainType
    StructureType structure_type{StructureType::normal};
    bool zombie_infested{false};
    std::vector<PieceWeight> weights{};
    std::vector<Piece> pieces{};  // StructureStart.components（下标即组件句柄）
    std::vector<std::size_t> pending_houses{};
    std::vector<std::size_t> pending_roads{};
    std::int32_t last_placed_id{-1};
};

[[nodiscard]] constexpr std::int32_t facing_index(Facing facing) noexcept {
    return static_cast<std::int32_t>(facing);
}

// Village.canVillageGoDeeper
[[nodiscard]] constexpr bool
can_village_go_deeper(const structure::StructureBoundingBox& box) noexcept {
    return box.min_y > 10;
}

// StructureComponent.findIntersecting
[[nodiscard]] inline const Piece*
find_intersecting(const Builder& builder, const structure::StructureBoundingBox& area) noexcept {
    for (const auto& piece : builder.pieces) {
        if (piece.box.intersects(area)) {
            return &piece;
        }
    }
    return nullptr;
}

[[nodiscard]] inline Piece make_piece(const Builder& builder, Kind kind, std::int32_t type,
                                      Facing facing, const structure::StructureBoundingBox& box) {
    Piece piece;
    piece.kind = kind;
    piece.component_type = type;
    piece.coord_base = facing;
    piece.box = box;
    piece.structure_type = builder.structure_type;
    piece.zombie_infested = builder.zombie_infested;
    return piece;
}

// 各 createPiece：先算 getComponentToAddBoundingBox，再过 canVillageGoDeeper / findIntersecting，
// 通过后才在构造函数里掷随机数（House4Garden 的 nextBoolean、WoodHut 的 nextBoolean+nextInt(3)、
// Field 的 4x/2x nextInt(10)）。

inline std::optional<Piece> create_house4_garden(Builder& builder, std::int32_t x, std::int32_t y,
                                                 std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 5, 6, 5, facing_index(facing));
    if (find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    Piece piece = make_piece(builder, Kind::house4_garden, type, facing, box);
    piece.roof_accessible = next_boolean(builder.rand);
    return piece;
}

inline std::optional<Piece> create_church(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 5, 12, 9, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::church, type, facing, box);
}

inline std::optional<Piece> create_house1(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 9, 9, 6, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::house1, type, facing, box);
}

inline std::optional<Piece> create_house2(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 10, 6, 7, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::house2, type, facing, box);
}

inline std::optional<Piece> create_house3(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 9, 7, 12, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::house3, type, facing, box);
}

inline std::optional<Piece> create_hall(Builder& builder, std::int32_t x, std::int32_t y,
                                        std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 9, 7, 11, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::hall, type, facing, box);
}

inline std::optional<Piece> create_wood_hut(Builder& builder, std::int32_t x, std::int32_t y,
                                            std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 4, 6, 5, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    Piece piece = make_piece(builder, Kind::wood_hut, type, facing, box);
    piece.tall_house = next_boolean(builder.rand);
    piece.table_position = builder.rand.next_int(3);
    return piece;
}

inline std::optional<Piece> create_field1(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 13, 4, 9, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    Piece piece = make_piece(builder, Kind::field1, type, facing, box);
    piece.crop_a = random_crop_type(builder.rand);
    piece.crop_b = random_crop_type(builder.rand);
    piece.crop_c = random_crop_type(builder.rand);
    piece.crop_d = random_crop_type(builder.rand);
    return piece;
}

inline std::optional<Piece> create_field2(Builder& builder, std::int32_t x, std::int32_t y,
                                          std::int32_t z, Facing facing, std::int32_t type) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 7, 4, 9, facing_index(facing));
    if (!can_village_go_deeper(box) || find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    Piece piece = make_piece(builder, Kind::field2, type, facing, box);
    piece.crop_a = random_crop_type(builder.rand);
    piece.crop_b = random_crop_type(builder.rand);
    return piece;
}

// Torch.findPieceBox
[[nodiscard]] inline std::optional<structure::StructureBoundingBox>
torch_find_piece_box(const Builder& builder, std::int32_t x, std::int32_t y, std::int32_t z,
                     Facing facing) {
    const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
        x, y, z, 0, 0, 0, 3, 4, 2, facing_index(facing));
    if (find_intersecting(builder, box) != nullptr) {
        return std::nullopt;
    }
    return box;
}

// Path.findPieceBox：长度 7*nextInt(3..5)，逐次减 7 直到放得下
[[nodiscard]] inline std::optional<structure::StructureBoundingBox>
path_find_piece_box(const Builder& builder, JavaRandom& rand, std::int32_t x, std::int32_t y,
                    std::int32_t z, Facing facing) {
    for (std::int32_t i = 7 * rand_int(rand, 3, 5); i >= 7; i -= 7) {
        const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
            x, y, z, 0, 0, 0, 3, 3, i, facing_index(facing));
        if (find_intersecting(builder, box) == nullptr) {
            return box;
        }
    }
    return std::nullopt;
}

// StructureVillagePieces.getStructureVillageWeightedPieceList
[[nodiscard]] inline std::vector<PieceWeight> weighted_piece_list(JavaRandom& rand,
                                                                  std::int32_t size) {
    std::vector<PieceWeight> list;
    std::int32_t next_id = 0;
    const auto add = [&list, &next_id](Kind kind, std::int32_t weight, std::int32_t limit) {
        list.push_back(PieceWeight{kind, weight, 0, limit, next_id++});
    };
    add(Kind::house4_garden, 4, rand_int(rand, 2 + size, 4 + size * 2));
    add(Kind::church, 20, rand_int(rand, 0 + size, 1 + size));
    add(Kind::house1, 20, rand_int(rand, 0 + size, 2 + size));
    add(Kind::wood_hut, 3, rand_int(rand, 2 + size, 5 + size * 3));
    add(Kind::hall, 15, rand_int(rand, 0 + size, 2 + size));
    add(Kind::field1, 3, rand_int(rand, 1 + size, 4 + size));
    add(Kind::field2, 3, rand_int(rand, 2 + size, 4 + size * 2));
    add(Kind::house2, 15, rand_int(rand, 0, 1 + size));
    add(Kind::house3, 8, rand_int(rand, 0 + size, 3 + size * 2));
    // VillagerRegistry.addExtraVillageComponents：本项目无额外注册，等价于空操作
    std::erase_if(list, [](const PieceWeight& weight) { return weight.limit == 0; });
    return list;
}

// StructureVillagePieces.updatePieceWeight
[[nodiscard]] inline std::int32_t update_piece_weight(const Builder& builder) {
    bool any = false;
    std::int32_t total = 0;
    for (const auto& weight : builder.weights) {
        if (weight.limit > 0 && weight.spawned < weight.limit) {
            any = true;
        }
        total += weight.weight;
    }
    return any ? total : -1;
}

// StructureVillagePieces.findAndCreateComponentFactory
[[nodiscard]] inline std::optional<Piece>
find_and_create_component_factory(Builder& builder, const PieceWeight& weight, std::int32_t x,
                                  std::int32_t y, std::int32_t z, Facing facing,
                                  std::int32_t type) {
    switch (weight.kind) {
    case Kind::house4_garden:
        return create_house4_garden(builder, x, y, z, facing, type);
    case Kind::church:
        return create_church(builder, x, y, z, facing, type);
    case Kind::house1:
        return create_house1(builder, x, y, z, facing, type);
    case Kind::wood_hut:
        return create_wood_hut(builder, x, y, z, facing, type);
    case Kind::hall:
        return create_hall(builder, x, y, z, facing, type);
    case Kind::field1:
        return create_field1(builder, x, y, z, facing, type);
    case Kind::field2:
        return create_field2(builder, x, y, z, facing, type);
    case Kind::house2:
        return create_house2(builder, x, y, z, facing, type);
    case Kind::house3:
        return create_house3(builder, x, y, z, facing, type);
    default:
        return std::nullopt;
    }
}

// StructureVillagePieces.generateComponent：最多 5 次 nextInt(total) 重试，最后退化成火把
[[nodiscard]] inline std::optional<Piece> generate_component(Builder& builder, std::int32_t x,
                                                             std::int32_t y, std::int32_t z,
                                                             Facing facing,
                                                             std::int32_t component_type) {
    const std::int32_t total = update_piece_weight(builder);
    if (total <= 0) {
        return std::nullopt;
    }
    for (std::int32_t attempt = 0; attempt < 5; ++attempt) {
        std::int32_t roll = builder.rand.next_int(total);
        for (std::size_t i = 0; i < builder.weights.size(); ++i) {
            roll -= builder.weights[i].weight;
            if (roll < 0) {
                if (!builder.weights[i].can_spawn_more() ||
                    (builder.weights[i].id == builder.last_placed_id &&
                     builder.weights.size() > 1)) {
                    break;
                }
                auto piece = find_and_create_component_factory(builder, builder.weights[i], x, y, z,
                                                               facing, component_type);
                if (piece) {
                    ++builder.weights[i].spawned;
                    builder.last_placed_id = builder.weights[i].id;
                    if (!builder.weights[i].can_spawn_more()) {
                        builder.weights.erase(builder.weights.begin() +
                                              static_cast<std::ptrdiff_t>(i));
                    }
                    return piece;
                }
            }
        }
    }
    const auto box = torch_find_piece_box(builder, x, y, z, facing);
    if (!box) {
        return std::nullopt;
    }
    return make_piece(builder, Kind::torch, component_type, facing, *box);
}

// StructureVillagePieces.generateAndAddComponent
// 返回值在多数调用点被忽略（原版同样忽略），故不加 [[nodiscard]]
inline std::size_t generate_and_add_component(Builder& builder, std::int32_t x, std::int32_t y,
                                              std::int32_t z, Facing facing,
                                              std::int32_t component_type) {
    if (component_type > 50) {
        return kNoPiece;
    }
    const auto start = builder.pieces.front().box;
    if (!(iabs(x - start.min_x) <= kMaxDistance && iabs(z - start.min_z) <= kMaxDistance)) {
        return kNoPiece;
    }
    auto piece = generate_component(builder, x, y, z, facing, component_type + 1);
    if (!piece) {
        return kNoPiece;
    }
    builder.pieces.push_back(std::move(*piece));
    const auto index = builder.pieces.size() - 1;
    builder.pending_houses.push_back(index);
    return index;
}

// StructureVillagePieces.generateAndAddRoadPiece
// 返回值多数调用点被忽略（原版同样忽略），故不加 [[nodiscard]]
inline std::size_t generate_and_add_road_piece(Builder& builder, std::int32_t x, std::int32_t y,
                                               std::int32_t z, Facing facing,
                                               std::int32_t component_type) {
    if (component_type > 3 + builder.size) {
        return kNoPiece;
    }
    const auto start = builder.pieces.front().box;
    if (!(iabs(x - start.min_x) <= kMaxDistance && iabs(z - start.min_z) <= kMaxDistance)) {
        return kNoPiece;
    }
    const auto box = path_find_piece_box(builder, builder.rand, x, y, z, facing);
    if (!box || box->min_y <= 10) {
        return kNoPiece;
    }
    Piece piece = make_piece(builder, Kind::path, component_type, facing, *box);
    piece.length = std::max(piece.box.get_x_size(), piece.box.get_z_size());
    builder.pieces.push_back(std::move(piece));
    const auto index = builder.pieces.size() - 1;
    builder.pending_roads.push_back(index);
    return index;
}

// Village.getNextComponentNN：包围盒朝 -X/-Z 侧伸出
[[nodiscard]] inline std::size_t get_next_component_nn(Builder& builder, const Piece& piece,
                                                       std::int32_t y_offset, std::int32_t offset) {
    const auto& box = piece.box;
    switch (piece.coord_base.value_or(Facing::north)) {
    case Facing::west:
    case Facing::east:
        return generate_and_add_component(builder, box.min_x + offset, box.min_y + y_offset,
                                          box.min_z - 1, Facing::north, piece.component_type);
    case Facing::north:
    case Facing::south:
    default:
        return generate_and_add_component(builder, box.min_x - 1, box.min_y + y_offset,
                                          box.min_z + offset, Facing::west, piece.component_type);
    }
}

// Village.getNextComponentPP：包围盒朝 +X/+Z 侧伸出
[[nodiscard]] inline std::size_t get_next_component_pp(Builder& builder, const Piece& piece,
                                                       std::int32_t y_offset, std::int32_t offset) {
    const auto& box = piece.box;
    switch (piece.coord_base.value_or(Facing::north)) {
    case Facing::west:
    case Facing::east:
        return generate_and_add_component(builder, box.min_x + offset, box.min_y + y_offset,
                                          box.max_z + 1, Facing::south, piece.component_type);
    case Facing::north:
    case Facing::south:
    default:
        return generate_and_add_component(builder, box.max_x + 1, box.min_y + y_offset,
                                          box.min_z + offset, Facing::east, piece.component_type);
    }
}

// Well.buildComponent：四个方向各引出一条路
inline void build_well_component(Builder& builder, const Piece& piece) {
    const auto& box = piece.box;
    const auto type = piece.component_type;
    generate_and_add_road_piece(builder, box.min_x - 1, box.max_y - 4, box.min_z + 1, Facing::west,
                                type);
    generate_and_add_road_piece(builder, box.max_x + 1, box.max_y - 4, box.min_z + 1, Facing::east,
                                type);
    generate_and_add_road_piece(builder, box.min_x + 1, box.max_y - 4, box.min_z - 1, Facing::north,
                                type);
    generate_and_add_road_piece(builder, box.min_x + 1, box.max_y - 4, box.max_z + 1, Facing::south,
                                type);
}

// Path.buildComponent：两侧交替延伸，再按朝向接岔路
inline void build_path_component(Builder& builder, const Piece& piece) {
    bool flag = false;
    for (std::int32_t i = builder.rand.next_int(5); i < piece.length - 8;
         i += 2 + builder.rand.next_int(5)) {
        const auto child = get_next_component_nn(builder, piece, 0, i);
        if (child != kNoPiece) {
            i += std::max(builder.pieces[child].box.get_x_size(),
                          builder.pieces[child].box.get_z_size());
            flag = true;
        }
    }
    for (std::int32_t j = builder.rand.next_int(5); j < piece.length - 8;
         j += 2 + builder.rand.next_int(5)) {
        const auto child = get_next_component_pp(builder, piece, 0, j);
        if (child != kNoPiece) {
            j += std::max(builder.pieces[child].box.get_x_size(),
                          builder.pieces[child].box.get_z_size());
            flag = true;
        }
    }
    const auto facing = piece.coord_base;
    if (flag && builder.rand.next_int(3) > 0 && facing) {
        const auto& box = piece.box;
        switch (*facing) {
        case Facing::south:
            generate_and_add_road_piece(builder, box.min_x - 1, box.min_y, box.max_z - 2,
                                        Facing::west, piece.component_type);
            break;
        case Facing::west:
            generate_and_add_road_piece(builder, box.min_x, box.min_y, box.min_z - 1, Facing::north,
                                        piece.component_type);
            break;
        case Facing::east:
            generate_and_add_road_piece(builder, box.max_x - 2, box.min_y, box.min_z - 1,
                                        Facing::north, piece.component_type);
            break;
        case Facing::north:
        default:
            generate_and_add_road_piece(builder, box.min_x - 1, box.min_y, box.min_z, Facing::west,
                                        piece.component_type);
            break;
        }
    }
    if (flag && builder.rand.next_int(3) > 0 && facing) {
        const auto& box = piece.box;
        switch (*facing) {
        case Facing::south:
            generate_and_add_road_piece(builder, box.max_x + 1, box.min_y, box.max_z - 2,
                                        Facing::east, piece.component_type);
            break;
        case Facing::west:
            generate_and_add_road_piece(builder, box.min_x, box.min_y, box.max_z + 1, Facing::south,
                                        piece.component_type);
            break;
        case Facing::east:
            generate_and_add_road_piece(builder, box.max_x - 2, box.min_y, box.max_z + 1,
                                        Facing::south, piece.component_type);
            break;
        case Facing::north:
        default:
            generate_and_add_road_piece(builder, box.max_x + 1, box.min_y, box.min_z, Facing::east,
                                        piece.component_type);
            break;
        }
    }
}

// StructureComponent.buildComponent 的分派：只有 Well（含 Start）与 Path 会生长
inline void build_component(Builder& builder, std::size_t index) {
    const Piece piece = builder.pieces[index];
    switch (piece.kind) {
    case Kind::well:
        build_well_component(builder, piece);
        break;
    case Kind::path:
        build_path_component(builder, piece);
        break;
    default:
        break;
    }
}

// ============================================================================
// StructureStart + MapGenVillage
// ============================================================================

struct Layout {
    StructureType structure_type{StructureType::normal};
    std::vector<Piece> pieces{};
    structure::StructureBoundingBox box{};  // StructureStart.boundingBox（所有组件的并集）
};

// StructureType：BiomeDesert / BiomeSavanna / BiomeTaiga
[[nodiscard]] constexpr StructureType structure_type_for_biome(std::int32_t biome_id) noexcept {
    switch (biome_id) {
    case 2:
        return StructureType::desert;
    case 5:
    case 30:
    case 32:
        return StructureType::taiga;
    case 35:
    case 36:
    case 163:
        return StructureType::savanna;
    default:
        return StructureType::normal;
    }
}

// MapGenVillage.VILLAGE_SPAWN_BIOMES = {PLAINS, DESERT, SAVANNA, TAIGA}
[[nodiscard]] constexpr bool is_village_spawn_biome(std::int32_t biome_id) noexcept {
    return biome_id == 1 || biome_id == 2 || biome_id == 5 || biome_id == 35;
}

// StructureStart.updateBoundingBox
inline void update_bounding_box(Layout& layout) {
    layout.box = structure::StructureBoundingBox::get_new_bounding_box();
    for (const auto& piece : layout.pieces) {
        layout.box.expand_to(piece.box);
    }
}

// MapGenVillage.Start 的构造 + 生长队列
[[nodiscard]] inline Layout build_layout_at(JavaRandom& rand, std::int32_t origin_x,
                                            std::int32_t origin_y, std::int32_t origin_z,
                                            std::int32_t size = 0, std::int32_t biome_id = 1) {
    Builder builder{rand};
    builder.size = size;
    builder.structure_type = structure_type_for_biome(biome_id);
    builder.weights = weighted_piece_list(rand, size);

    // Well(start=null, 0, rand, x, z)：先掷朝向，再建 6x15x6 的盒子
    Piece start;
    start.kind = Kind::well;
    start.component_type = 0;
    start.coord_base = horizontal_facing(rand);
    start.box = structure::StructureBoundingBox(origin_x, origin_y, origin_z, origin_x + 5,
                                                origin_y + 14, origin_z + 5);
    start.structure_type = builder.structure_type;
    // Start(...)：生物群系决定 structureType，随后 nextInt(50) 决定僵尸村
    start.zombie_infested = rand.next_int(50) == 0;
    builder.zombie_infested = start.zombie_infested;
    builder.pieces.push_back(start);
    build_component(builder, 0);

    while (!builder.pending_roads.empty() || !builder.pending_houses.empty()) {
        if (builder.pending_roads.empty()) {
            const auto pick = static_cast<std::size_t>(
                rand.next_int(static_cast<std::int32_t>(builder.pending_houses.size())));
            const auto index = builder.pending_houses[pick];
            builder.pending_houses.erase(builder.pending_houses.begin() +
                                         static_cast<std::ptrdiff_t>(pick));
            build_component(builder, index);
        } else {
            const auto pick = static_cast<std::size_t>(
                rand.next_int(static_cast<std::int32_t>(builder.pending_roads.size())));
            const auto index = builder.pending_roads[pick];
            builder.pending_roads.erase(builder.pending_roads.begin() +
                                        static_cast<std::ptrdiff_t>(pick));
            build_component(builder, index);
        }
    }

    Layout layout;
    layout.structure_type = builder.structure_type;
    layout.pieces = std::move(builder.pieces);
    update_bounding_box(layout);
    return layout;
}

// 原版入口：区块坐标 (chunkX<<4)+2 / 64 / (chunkZ<<4)+2
[[nodiscard]] inline Layout build_layout(JavaRandom& rand, std::int32_t chunk_x,
                                         std::int32_t chunk_z, std::int32_t size = 0,
                                         std::int32_t biome_id = 1) {
    return build_layout_at(rand, (chunk_x << 4) + 2, kWellMinY, (chunk_z << 4) + 2, size, biome_id);
}

// StructureStart.generateStructure：按组件顺序放置
[[nodiscard]] inline std::size_t place_village(BlockTarget& target, Layout& layout,
                                               JavaRandom& rand) {
    std::size_t placed = 0;
    for (auto& piece : layout.pieces) {
        if (add_component_parts(target, piece, rand)) {
            ++placed;
        }
    }
    return placed;
}

// 在任意原点生成一座村庄（origin = 水井包围盒最小角，原版固定 y=64 且 x/z = 区块角+2）
[[nodiscard]] inline bool generate_village(BlockTarget& target, JavaRandom& rand,
                                           std::int32_t origin_x, std::int32_t origin_y,
                                           std::int32_t origin_z, std::int32_t biome_id = 1,
                                           std::int32_t size = 0) {
    Layout layout = build_layout_at(rand, origin_x, origin_y, origin_z, size, biome_id);
    return place_village(target, layout, rand) > 0;
}

// World.setRandomSeed(x, y, z)
[[nodiscard]] inline JavaRandom chunk_seed_random(std::uint64_t world_seed, std::int32_t k,
                                                  std::int32_t l) {
    const auto seed = static_cast<std::int64_t>(k) * 341873128712LL +
                      static_cast<std::int64_t>(l) * 132897987541LL +
                      static_cast<std::int64_t>(world_seed) +
                      static_cast<std::int64_t>(kVillageSalt);
    return JavaRandom(static_cast<std::uint64_t>(seed));
}

// MapGenVillage.canSpawnStructureAtCoords：32 区块网格 + 群系过滤
[[nodiscard]] inline bool can_spawn_structure_at_coords(std::int32_t chunk_x, std::int32_t chunk_z,
                                                        std::uint64_t world_seed,
                                                        std::int32_t biome_id) {
    const std::int32_t i = chunk_x;
    const std::int32_t j = chunk_z;
    auto kx = chunk_x;
    auto lz = chunk_z;
    if (kx < 0) {
        kx -= kVillageDistance - 1;
    }
    if (lz < 0) {
        lz -= kVillageDistance - 1;
    }
    std::int32_t k = kx / kVillageDistance;
    std::int32_t l = lz / kVillageDistance;
    JavaRandom random = chunk_seed_random(world_seed, k, l);
    k = k * kVillageDistance + random.next_int(kVillageDistance - kVillageSeparation);
    l = l * kVillageDistance + random.next_int(kVillageDistance - kVillageSeparation);
    if (i != k || j != l) {
        return false;
    }
    return is_village_spawn_biome(biome_id);
}

// 完整的 MapGenVillage 路径：canSpawnStructureAtCoords + getStructureStart + 放置
[[nodiscard]] inline bool generate_village_at_chunk(BlockTarget& target, JavaRandom& rand,
                                                    std::int32_t chunk_x, std::int32_t chunk_z,
                                                    std::uint64_t world_seed, std::int32_t size = 0,
                                                    std::int32_t biome_id = 1) {
    if (!can_spawn_structure_at_coords(chunk_x, chunk_z, world_seed, biome_id)) {
        return false;
    }
    Layout layout = build_layout(rand, chunk_x, chunk_z, size, biome_id);
    return place_village(target, layout, rand) > 0;
}

}  // namespace village

using village::add_component_parts;  // 其余入口用 gen::village:: 限定，避免与矿井同名符号冲突
using village::generate_village;
using village::generate_village_at_chunk;
using village::place_village;
using village::weighted_piece_list;

}  // namespace cyane::world::gen
