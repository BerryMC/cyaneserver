#pragma once

#include <algorithm>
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

// StructureMineshaftPieces / StructureMineshaftStart / MapGenMineshaft 的逐行转写。
//
// 与原版的对应关系：
//   * Corridor / Cross / Room / Stairs 四种零件的 buildComponent 与 addComponentParts 全部转写；
//   * 随机数调用顺序（nextInt / nextFloat / nextDouble / nextLong / nextBoolean）逐一照抄，
//     nextBoolean 用 next_int(2) 实现（同一次种子递推、同一位）；
//   * getXWithOffset / getYWithOffset / getZWithOffset 的 coordBaseMode 映射（含 WEST/EAST 的
//     反射）照抄；状态的 withMirror/withRotation 只影响火把朝向（BlockRailBase 没有覆写，
//     所以铁轨在任何朝向下都是 NORTH_SOUTH）；
//   * findCorridorSize / findCrossing / findStairs 的相交判定与 findIntersecting 一致。
//
// 三处等价替换（都不改变随机数消耗）：
//   1. 原版每个区块各跑一遍 addComponentParts，本项目一次生成整座结构：每个零件只跑一遍，
//      可写体积取该零件读写格子的并集（Piece::clip）。原版传入的"区块盒"在本项目中没有对应物，
//      用这个并集盒同时充当 setBlockState 的裁剪盒与 getBlockStateFromPos 的越界判据。
//   2. getSkyBrightness：盒外返回 15（EnumSkyBlock.SKY.defaultLightValue），盒内恒返回 0。
//      矿井生成在地表以下，盒内天光本来就是 0，与原版地下矿井的取值一致。
//   3. isFullBlock（铺铁轨的判据）按 1.12.2 的 isFullCube && isOpaqueCube 列出常见的非满方块。
//
// StructureStart.markAvailableHeight 只用海平面与自身包围盒，不读地形，故 NORMAL 型的垂直
// 搬移是完全照抄的；只有 MESA 型走 seaLevel 平移分支。

namespace cyane::world::gen {
namespace mineshaft {

// ============================================================================
// 1.12.2 方块状态常量（id << 4 | meta）
// ============================================================================

// Blocks.PLANKS（5）：BlockPlanks.EnumType OAK=0 / DARK_OAK=5
inline constexpr std::uint16_t kPlanksOak = 5 << 4;
inline constexpr std::uint16_t kPlanksDarkOak = (5 << 4) | 5;
// Blocks.OAK_FENCE（85）/ Blocks.DARK_OAK_FENCE（191）
inline constexpr std::uint16_t kFenceOak = 85 << 4;
inline constexpr std::uint16_t kFenceDarkOak = 191 << 4;
// Blocks.WEB（30）
inline constexpr std::uint16_t kWeb = 30 << 4;
// Blocks.RAIL（66）：BlockRailBase.EnumRailDirection NORTH_SOUTH=0 EAST_WEST=1
inline constexpr std::uint16_t kRailNorthSouth = 66 << 4;
inline constexpr std::uint16_t kRailEastWest = (66 << 4) | 1;
// Blocks.TORCH（50）：BlockTorch.getMetaFromState → EAST=1 WEST=2 SOUTH=3 NORTH=4
inline constexpr std::uint16_t kTorchEast = (50 << 4) | 1;
inline constexpr std::uint16_t kTorchWest = (50 << 4) | 2;
inline constexpr std::uint16_t kTorchSouth = (50 << 4) | 3;
inline constexpr std::uint16_t kTorchNorth = (50 << 4) | 4;
// Blocks.MOB_SPAWNER（52）
inline constexpr std::uint16_t kMobSpawner = 52 << 4;

// MapGenMineshaft.chance = 0.004D
inline constexpr double kChance = 0.004;
// World.getSeaLevel()（主世界）
inline constexpr std::int32_t kSeaLevel = 63;
// StructureMineshaftStart：Room 的 y 硬编码 50
inline constexpr std::int32_t kRoomStartY = 50;

// EnumFacing 序号（与 structure.hpp / blocks.hpp 的 face 序号一致）
enum class Facing : std::int32_t { down = 0, up = 1, north = 2, south = 3, west = 4, east = 5 };
// MapGenMineshaft.Type
enum class Type : std::uint8_t { normal, mesa };
// StructureMineshaftPieces 的四种零件
enum class Kind : std::uint8_t { room, corridor, cross, stairs };

[[nodiscard]] constexpr std::int32_t iabs(std::int32_t value) noexcept {
    return value < 0 ? -value : value;
}
[[nodiscard]] constexpr bool along_z(Facing facing) noexcept {
    return facing == Facing::north || facing == Facing::south;
}
[[nodiscard]] constexpr std::uint16_t planks_block(Type type) noexcept {
    return type == Type::mesa ? kPlanksDarkOak : kPlanksOak;
}
[[nodiscard]] constexpr std::uint16_t fence_block(Type type) noexcept {
    return type == Type::mesa ? kFenceDarkOak : kFenceOak;
}
// Material.isLiquid()
[[nodiscard]] constexpr bool is_liquid(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    return id == 8 || id == 9 || id == 10 || id == 11;
}
// Block.isFullBlock = isFullCube && isOpaqueCube。只用于"地面上能否铺铁轨"的判定：
// 木板/石头/泥土/矿石/沙砾等为 true；空气、液体、台阶、楼梯、栅栏、蛛网、玻璃、
// 树叶、箱子、刷怪笼等为 false（1.12.2 中 isOpaqueCube/isFullCube 返回 false 的常见块）。
[[nodiscard]] constexpr bool is_full_block(std::uint16_t state) noexcept {
    switch (block_id(state)) {
        case 0:    // 空气
        case 6:    // 树苗
        case 8: case 9:      // 水
        case 10: case 11:    // 岩浆
        case 18: case 161:   // 树叶
        case 20: case 95: case 102: case 160:  // 玻璃 / 染色玻璃
        case 26:   // 床
        case 27: case 28: case 66: case 157:   // 铁轨
        case 30:   // 蛛网
        case 31: case 32:    // 草 / 枯灌木
        case 34: case 36:    // 活塞头
        case 37: case 38: case 39: case 40:    // 花草、蘑菇
        case 44: case 126: case 182:           // 台阶
        case 50: case 75: case 76:             // 火把
        case 51:   // 火
        case 54:   // 箱子
        case 55:   // 红石线
        case 59: case 104: case 105: case 115: case 127: case 141: case 142: case 207: case 244:
        case 60:   // 耕地
        case 63: case 68:    // 告示牌
        case 64: case 71: case 193: case 194: case 195: case 196: case 197:  // 门
        case 65:   // 梯子
        case 69:   // 拉杆
        case 70: case 72: case 147: case 148:  // 压力板
        case 77: case 143:   // 按钮
        case 78:   // 雪层
        case 79:   // 冰
        case 83:   // 甘蔗
        case 85: case 113: case 188: case 189: case 190: case 191: case 192:  // 栅栏
        case 90: case 119:   // 传送门
        case 101:  // 铁栏杆
        case 106:  // 藤蔓
        case 111:  // 睡莲
        case 117:  // 酿造台
        case 118:  // 炼药锅
        case 131: case 132:  // 绊线钩 / 绊线
        case 139:  // 圆石墙
        case 140:  // 花盆
        case 154:  // 漏斗
        case 165:  // 粘液块
        case 171:  // 地毯
        case 175:  // 双植
        case 176: case 177:  // 旗帜
        case 183: case 184: case 185: case 186: case 187:  // 栅栏门
        case 211:  // 甜菜根（? 预留，1.12 为 207/244）
            return false;
        default:
            return true;
    }
}
// java.util.Random.nextBoolean() = next(1) != 0。next_int(2) 取 next(31) 的最高 1 位，
// 与 next(1) 走同一次种子递推、返回同一位，随机数消耗完全一致。
[[nodiscard]] inline bool next_boolean(JavaRandom& rand) { return rand.next_int(2) != 0; }

// ============================================================================
// 零件与坐标框架
// ============================================================================

struct Piece {
    Kind kind{Kind::corridor};
    std::int32_t component_type{0};          // StructureComponent.componentType
    std::optional<Facing> coord_base{};      // StructureComponent.coordBaseMode（null = 恒等映射）
    structure::StructureBoundingBox box{};   // this.boundingBox：放置重叠判定用
    // 本零件会读写的全部格子（= 原版"区块盒"裁剪在本项目的等价物，见文件末尾说明）
    structure::StructureBoundingBox clip{};

    // Corridor
    bool has_rails{false};
    bool has_spiders{false};
    bool spawner_placed{false};
    std::int32_t section_count{0};
    // Cross
    std::optional<Facing> corridor_direction{};
    bool multiple_floors{false};
    // Room
    std::vector<structure::StructureBoundingBox> connected_rooms{};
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

// 把局部长方体的 8 个角映射成世界包围盒（映射是轴对齐的旋转/反射）
[[nodiscard]] inline structure::StructureBoundingBox local_box(const Piece& piece,
                                                               std::int32_t x1, std::int32_t y1,
                                                               std::int32_t z1, std::int32_t x2,
                                                               std::int32_t y2,
                                                               std::int32_t z2) noexcept {
    structure::StructureBoundingBox out = structure::StructureBoundingBox::get_new_bounding_box();
    const std::int32_t xs[2] = {x1, x2};
    const std::int32_t zs[2] = {z1, z2};
    for (const std::int32_t lx : xs) {
        for (const std::int32_t lz : zs) {
            const std::int32_t wx = world_x(piece, lx, lz);
            const std::int32_t wz = world_z(piece, lx, lz);
            out.min_x = std::min(out.min_x, wx);
            out.max_x = std::max(out.max_x, wx);
            out.min_z = std::min(out.min_z, wz);
            out.max_z = std::max(out.max_z, wz);
        }
    }
    out.min_y = world_y(piece, std::min(y1, y2));
    out.max_y = world_y(piece, std::max(y1, y2));
    return out;
}

// StructureComponent.setBlockState（本体）+ 包围盒裁剪
inline void set_block(BlockTarget& target, const Piece& piece, std::uint16_t state,
                      std::int32_t x, std::int32_t y, std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (!piece.clip.contains(wx, wy, wz)) {
        return;
    }
    target.set(wx, wy, wz, state);
}

// StructureComponent.getBlockStateFromPos：盒外按空气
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

// StructureComponent.getSkyBrightness：盒外返回 EnumSkyBlock.SKY.defaultLightValue（15）。
// 矿井整体埋在地表以下，盒内天光恒为 0——这正是原版地下矿井的取值，
// 也是"地板铺木板 / 铺铁轨 / 结蛛网 / 放刷怪笼"这几处判定的实际分支。
[[nodiscard]] inline std::int32_t get_sky_brightness(const Piece& piece, std::int32_t x,
                                                     std::int32_t y, std::int32_t z) noexcept {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y + 1);
    const auto wz = world_z(piece, x, z);
    return piece.clip.contains(wx, wy, wz) ? 0 : 15;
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

// StructureComponent.generateMaybeBox
inline void generate_maybe_box(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                               float chance, std::int32_t x1, std::int32_t y1, std::int32_t z1,
                               std::int32_t x2, std::int32_t y2, std::int32_t z2,
                               std::uint16_t edge_state, std::uint16_t inside_state,
                               bool require_non_air, std::int32_t required_skylight) {
    for (std::int32_t y = y1; y <= y2; ++y) {
        for (std::int32_t x = x1; x <= x2; ++x) {
            for (std::int32_t z = z1; z <= z2; ++z) {
                // nextFloat 必须每格都掷，命中判定在其后 —— 顺序不能动
                if (rand.next_float() <= chance &&
                    (!require_non_air || get_block(target, piece, x, y, z) != kStateAir) &&
                    (required_skylight <= 0 || get_sky_brightness(piece, x, y, z) < required_skylight)) {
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

// StructureComponent.randomlyRareFillWithBlocks（挖出椭球空腔）
inline void randomly_rare_fill_with_blocks(BlockTarget& target, const Piece& piece,
                                           std::int32_t x_min, std::int32_t y_min,
                                           std::int32_t z_min, std::int32_t x_max,
                                           std::int32_t y_max, std::int32_t z_max,
                                           std::uint16_t state, bool exclude_air) {
    const float size_x = static_cast<float>(x_max - x_min + 1);
    const float size_y = static_cast<float>(y_max - y_min + 1);
    const float size_z = static_cast<float>(z_max - z_min + 1);
    const float mid_x = static_cast<float>(x_min) + size_x / 2.0F;
    const float mid_z = static_cast<float>(z_min) + size_z / 2.0F;
    for (std::int32_t y = y_min; y <= y_max; ++y) {
        const float ny = static_cast<float>(y - y_min) / size_y;
        for (std::int32_t x = x_min; x <= x_max; ++x) {
            const float nx = (static_cast<float>(x) - mid_x) / (size_x * 0.5F);
            for (std::int32_t z = z_min; z <= z_max; ++z) {
                const float nz = (static_cast<float>(z) - mid_z) / (size_z * 0.5F);
                if (exclude_air && get_block(target, piece, x, y, z) == kStateAir) {
                    continue;
                }
                const float distance = nx * nx + ny * ny + nz * nz;
                if (distance <= 1.05F) {
                    set_block(target, piece, state, x, y, z);
                }
            }
        }
    }
}

// StructureMineshaftPieces.Peice.isSupportingBox
[[nodiscard]] inline bool is_supporting_box(const BlockTarget& target, const Piece& piece,
                                           std::int32_t x1, std::int32_t x2, std::int32_t y,
                                           std::int32_t z) {
    for (std::int32_t x = x1; x <= x2; ++x) {
        if (get_block(target, piece, x, y + 1, z) == kStateAir) {
            return false;
        }
    }
    return true;
}

// StructureComponent.isLiquidInStructureBoundingBox（只查六个面的外壳）
[[nodiscard]] inline bool is_liquid_in_structure_bounding_box(
    const BlockTarget& target, const structure::StructureBoundingBox& box,
    const structure::StructureBoundingBox& clip) {
    const std::int32_t x1 = std::max(box.min_x - 1, clip.min_x);
    const std::int32_t y1 = std::max(box.min_y - 1, clip.min_y);
    const std::int32_t z1 = std::max(box.min_z - 1, clip.min_z);
    const std::int32_t x2 = std::min(box.max_x + 1, clip.max_x);
    const std::int32_t y2 = std::min(box.max_y + 1, clip.max_y);
    const std::int32_t z2 = std::min(box.max_z + 1, clip.max_z);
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

// ============================================================================
// 整体生长的中间结果（StructureStart + 组件列表）
// ============================================================================

struct Layout {
    Type type{Type::normal};
    std::deque<Piece> pieces{};
    structure::StructureBoundingBox box{};  // StructureStart.boundingBox
};

inline void offset_piece(Piece& piece, std::int32_t dy) {
    piece.box.offset(0, dy, 0);
    for (auto& room : piece.connected_rooms) {
        room.offset(0, dy, 0);
    }
}

// StructureMineshaftPieces.createRandomShaftPiece / generateAndAddPiece 的生长上下文
struct Builder {
    JavaRandom& rand;
    Type type;
    std::deque<Piece> pieces{};

    [[nodiscard]] Piece* find_intersecting(const structure::StructureBoundingBox& area) noexcept;
    [[nodiscard]] Piece& push(Piece piece);
    [[nodiscard]] Piece make_room(std::int32_t x, std::int32_t y, std::int32_t z);
    [[nodiscard]] std::optional<Piece> create_corridor(std::int32_t x, std::int32_t y,
                                                       std::int32_t z, Facing facing,
                                                       std::int32_t component_type);
    [[nodiscard]] std::optional<Piece> create_cross(std::int32_t x, std::int32_t y,
                                                    std::int32_t z, Facing facing,
                                                    std::int32_t component_type);
    [[nodiscard]] std::optional<Piece> create_stairs(std::int32_t x, std::int32_t y,
                                                     std::int32_t z, Facing facing,
                                                     std::int32_t component_type);
    [[nodiscard]] std::optional<Piece> create_random_shaft_piece(std::int32_t x, std::int32_t y,
                                                                 std::int32_t z, Facing facing,
                                                                 std::int32_t component_type);
    // 返回值在多数调用点被忽略（原版同样忽略），故不加 [[nodiscard]]
    Piece* generate_and_add_piece(const Piece& parent, std::int32_t x, std::int32_t y,
                                  std::int32_t z, Facing facing, std::int32_t component_type);
    void build_component(Piece& piece, const Piece& parent);
};

// ---- Corridor.findCorridorSize -------------------------------------------
[[nodiscard]] inline std::optional<structure::StructureBoundingBox> find_corridor_size(
    Builder& builder, std::int32_t x, std::int32_t y, std::int32_t z, Facing facing) {
    structure::StructureBoundingBox area{x, y, z, x, y + 2, z};
    std::int32_t i = 0;
    for (i = builder.rand.next_int(3) + 2; i > 0; --i) {
        const std::int32_t length = i * 5;
        switch (facing) {
            case Facing::north:
            default:
                area.max_x = x + 2;
                area.min_z = z - (length - 1);
                break;
            case Facing::south:
                area.max_x = x + 2;
                area.max_z = z + (length - 1);
                break;
            case Facing::west:
                area.min_x = x - (length - 1);
                area.max_z = z + 2;
                break;
            case Facing::east:
                area.max_x = x + (length - 1);
                area.max_z = z + 2;
                break;
        }
        if (builder.find_intersecting(area) == nullptr) {
            break;
        }
    }
    if (i <= 0) {
        return std::nullopt;
    }
    return area;
}

// ---- Cross.findCrossing ---------------------------------------------------
[[nodiscard]] inline std::optional<structure::StructureBoundingBox> find_crossing(
    Builder& builder, std::int32_t x, std::int32_t y, std::int32_t z, Facing facing) {
    structure::StructureBoundingBox area{x, y, z, x, y + 2, z};
    if (builder.rand.next_int(4) == 0) {
        area.max_y += 4;
    }
    switch (facing) {
        case Facing::north:
        default:
            area.min_x = x - 1;
            area.max_x = x + 3;
            area.min_z = z - 4;
            break;
        case Facing::south:
            area.min_x = x - 1;
            area.max_x = x + 3;
            area.max_z = z + 3 + 1;
            break;
        case Facing::west:
            area.min_x = x - 4;
            area.min_z = z - 1;
            area.max_z = z + 3;
            break;
        case Facing::east:
            area.max_x = x + 3 + 1;
            area.min_z = z - 1;
            area.max_z = z + 3;
            break;
    }
    if (builder.find_intersecting(area) != nullptr) {
        return std::nullopt;
    }
    return area;
}

// ---- Stairs.findStairs ----------------------------------------------------
[[nodiscard]] inline std::optional<structure::StructureBoundingBox> find_stairs(
    Builder& builder, std::int32_t x, std::int32_t y, std::int32_t z, Facing facing) {
    structure::StructureBoundingBox area{x, y - 5, z, x, y + 2, z};
    switch (facing) {
        case Facing::north:
        default:
            area.max_x = x + 2;
            area.min_z = z - 8;
            break;
        case Facing::south:
            area.max_x = x + 2;
            area.max_z = z + 8;
            break;
        case Facing::west:
            area.min_x = x - 8;
            area.max_z = z + 2;
            break;
        case Facing::east:
            area.max_x = x + 8;
            area.max_z = z + 2;
            break;
    }
    if (builder.find_intersecting(area) != nullptr) {
        return std::nullopt;
    }
    return area;
}

inline Piece* Builder::find_intersecting(const structure::StructureBoundingBox& area) noexcept {
    for (auto& piece : pieces) {
        if (piece.box.intersects(area)) {
            return &piece;
        }
    }
    return nullptr;
}

inline Piece& Builder::push(Piece piece) {
    pieces.push_back(std::move(piece));
    return pieces.back();
}

// Room(int, Random, int, int, Type)：boundingBox = (x, 50, z, x+7+nextInt(6), 54+nextInt(6), z+7+nextInt(6))
inline Piece Builder::make_room(std::int32_t x, std::int32_t y, std::int32_t z) {
    const std::int32_t max_x = x + 7 + rand.next_int(6);
    const std::int32_t max_y = y + 4 + rand.next_int(6);  // 原版字面量 54 = 50 + 4
    const std::int32_t max_z = z + 7 + rand.next_int(6);
    Piece piece;
    piece.kind = Kind::room;
    piece.component_type = 0;
    piece.box = structure::StructureBoundingBox{x, y, z, max_x, max_y, max_z};
    return piece;
}

inline std::optional<Piece> Builder::create_corridor(std::int32_t x, std::int32_t y,
                                                     std::int32_t z, Facing facing,
                                                     std::int32_t component_type) {
    const auto area = find_corridor_size(*this, x, y, z, facing);
    if (!area) {
        return std::nullopt;
    }
    Piece piece;
    piece.kind = Kind::corridor;
    piece.component_type = component_type;
    piece.coord_base = facing;
    piece.box = *area;
    piece.has_rails = rand.next_int(3) == 0;
    // 短路：有铁轨时不再掷 nextInt(23)
    piece.has_spiders = !piece.has_rails && rand.next_int(23) == 0;
    piece.section_count = along_z(facing) ? piece.box.get_z_size() / 5 : piece.box.get_x_size() / 5;
    return piece;
}

inline std::optional<Piece> Builder::create_cross(std::int32_t x, std::int32_t y, std::int32_t z,
                                                  Facing facing, std::int32_t component_type) {
    const auto area = find_crossing(*this, x, y, z, facing);
    if (!area) {
        return std::nullopt;
    }
    Piece piece;
    piece.kind = Kind::cross;
    piece.component_type = component_type;
    piece.corridor_direction = facing;
    piece.box = *area;
    piece.multiple_floors = piece.box.get_y_size() > 3;
    return piece;
}

inline std::optional<Piece> Builder::create_stairs(std::int32_t x, std::int32_t y, std::int32_t z,
                                                   Facing facing, std::int32_t component_type) {
    const auto area = find_stairs(*this, x, y, z, facing);
    if (!area) {
        return std::nullopt;
    }
    Piece piece;
    piece.kind = Kind::stairs;
    piece.component_type = component_type;
    piece.coord_base = facing;
    piece.box = *area;
    return piece;
}

// createRandomShaftPiece：nextInt(100) 决定零件种类，随后 find* 再消耗随机数
inline std::optional<Piece> Builder::create_random_shaft_piece(std::int32_t x, std::int32_t y,
                                                               std::int32_t z, Facing facing,
                                                               std::int32_t component_type) {
    const std::int32_t roll = rand.next_int(100);
    if (roll >= 80) {
        return create_cross(x, y, z, facing, component_type);
    }
    if (roll >= 70) {
        return create_stairs(x, y, z, facing, component_type);
    }
    return create_corridor(x, y, z, facing, component_type);
}

// generateAndAddPiece：先入列表，再递归生长
inline Piece* Builder::generate_and_add_piece(const Piece& parent, std::int32_t x,
                                              std::int32_t y, std::int32_t z, Facing facing,
                                              std::int32_t component_type) {
    if (component_type > 8) {
        return nullptr;
    }
    if (!(iabs(x - parent.box.min_x) <= 80 && iabs(z - parent.box.min_z) <= 80)) {
        return nullptr;
    }
    auto piece = create_random_shaft_piece(x, y, z, facing, component_type + 1);
    if (!piece) {
        return nullptr;
    }
    Piece& added = push(std::move(*piece));
    build_component(added, parent);
    return &added;
}

// ---- Corridor.buildComponent ---------------------------------------------
inline void build_corridor(Builder& builder, Piece& piece, const Piece& parent) {
    const std::int32_t type = piece.component_type;
    const std::int32_t roll = builder.rand.next_int(4);
    const auto& area = piece.box;
    const Facing facing = piece.coord_base.value_or(Facing::north);
    switch (facing) {
        case Facing::north:
        default:
            if (roll <= 1) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x, y, area.min_z - 1, facing, type);
            } else if (roll == 2) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x - 1, y, area.min_z, Facing::west,
                                               type);
            } else {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.max_x + 1, y, area.min_z, Facing::east,
                                               type);
            }
            break;
        case Facing::south:
            if (roll <= 1) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x, y, area.max_z + 1, facing, type);
            } else if (roll == 2) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x - 1, y, area.max_z - 3,
                                               Facing::west, type);
            } else {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.max_x + 1, y, area.max_z - 3,
                                               Facing::east, type);
            }
            break;
        case Facing::west:
            if (roll <= 1) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x - 1, y, area.min_z, facing, type);
            } else if (roll == 2) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x, y, area.min_z - 1, Facing::north,
                                               type);
            } else {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.min_x, y, area.max_z + 1, Facing::south,
                                               type);
            }
            break;
        case Facing::east:
            if (roll <= 1) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.max_x + 1, y, area.min_z, facing, type);
            } else if (roll == 2) {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.max_x - 3, y, area.min_z - 1,
                                               Facing::north, type);
            } else {
                const auto y = area.min_y - 1 + builder.rand.next_int(3);
                builder.generate_and_add_piece(parent, area.max_x - 3, y, area.max_z + 1,
                                               Facing::south, type);
            }
            break;
    }

    if (type < 8) {
        if (!along_z(facing)) {
            for (std::int32_t offset = area.min_x + 3; offset + 3 <= area.max_x; offset += 5) {
                const std::int32_t side_roll = builder.rand.next_int(5);
                if (side_roll == 0) {
                    builder.generate_and_add_piece(parent, offset, area.min_y, area.min_z - 1,
                                                   Facing::north, type + 1);
                } else if (side_roll == 1) {
                    builder.generate_and_add_piece(parent, offset, area.min_y, area.max_z + 1,
                                                   Facing::south, type + 1);
                }
            }
        } else {
            for (std::int32_t offset = area.min_z + 3; offset + 3 <= area.max_z; offset += 5) {
                const std::int32_t side_roll = builder.rand.next_int(5);
                if (side_roll == 0) {
                    builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y, offset,
                                                   Facing::west, type + 1);
                } else if (side_roll == 1) {
                    builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y, offset,
                                                   Facing::east, type + 1);
                }
            }
        }
    }
}

// ---- Cross.buildComponent ------------------------------------------------
inline void build_cross(Builder& builder, Piece& piece, const Piece& parent) {
    const std::int32_t type = piece.component_type;
    const auto& area = piece.box;
    switch (piece.corridor_direction.value_or(Facing::north)) {
        case Facing::north:
        default:
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.min_z - 1,
                                           Facing::north, type);
            builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y, area.min_z + 1,
                                           Facing::west, type);
            builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y, area.min_z + 1,
                                           Facing::east, type);
            break;
        case Facing::south:
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.max_z + 1,
                                           Facing::south, type);
            builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y, area.min_z + 1,
                                           Facing::west, type);
            builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y, area.min_z + 1,
                                           Facing::east, type);
            break;
        case Facing::west:
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.min_z - 1,
                                           Facing::north, type);
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.max_z + 1,
                                           Facing::south, type);
            builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y, area.min_z + 1,
                                           Facing::west, type);
            break;
        case Facing::east:
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.min_z - 1,
                                           Facing::north, type);
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y, area.max_z + 1,
                                           Facing::south, type);
            builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y, area.min_z + 1,
                                           Facing::east, type);
            break;
    }

    if (piece.multiple_floors) {
        if (next_boolean(builder.rand)) {
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y + 3 + 1,
                                           area.min_z - 1, Facing::north, type);
        }
        if (next_boolean(builder.rand)) {
            builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y + 3 + 1,
                                           area.min_z + 1, Facing::west, type);
        }
        if (next_boolean(builder.rand)) {
            builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y + 3 + 1,
                                           area.min_z + 1, Facing::east, type);
        }
        if (next_boolean(builder.rand)) {
            builder.generate_and_add_piece(parent, area.min_x + 1, area.min_y + 3 + 1,
                                           area.max_z + 1, Facing::south, type);
        }
    }
}

// ---- Room.buildComponent -------------------------------------------------
// 四组循环都用 "k = k + 4" 的步进并在体内改写 k，必须原样保留。
inline void build_room(Builder& builder, Piece& piece, const Piece& parent) {
    const std::int32_t type = piece.component_type;
    const auto& area = piece.box;
    std::int32_t height = area.get_y_size() - 3 - 1;
    if (height <= 0) {
        height = 1;
    }

    for (std::int32_t k = 0; k < area.get_x_size(); k = k + 4) {
        k = k + builder.rand.next_int(area.get_x_size());
        if (k + 3 > area.get_x_size()) {
            break;
        }
        const auto y = area.min_y + builder.rand.next_int(height) + 1;
        Piece* child = builder.generate_and_add_piece(parent, area.min_x + k, y, area.min_z - 1,
                                                      Facing::north, type);
        if (child != nullptr) {
            piece.connected_rooms.push_back(structure::StructureBoundingBox{
                child->box.min_x, child->box.min_y, area.min_z, child->box.max_x,
                child->box.max_y, area.min_z + 1});
        }
    }

    for (std::int32_t k = 0; k < area.get_x_size(); k = k + 4) {
        k = k + builder.rand.next_int(area.get_x_size());
        if (k + 3 > area.get_x_size()) {
            break;
        }
        const auto y = area.min_y + builder.rand.next_int(height) + 1;
        Piece* child = builder.generate_and_add_piece(parent, area.min_x + k, y, area.max_z + 1,
                                                      Facing::south, type);
        if (child != nullptr) {
            piece.connected_rooms.push_back(structure::StructureBoundingBox{
                child->box.min_x, child->box.min_y, area.max_z - 1, child->box.max_x,
                child->box.max_y, area.max_z});
        }
    }

    for (std::int32_t k = 0; k < area.get_z_size(); k = k + 4) {
        k = k + builder.rand.next_int(area.get_z_size());
        if (k + 3 > area.get_z_size()) {
            break;
        }
        const auto y = area.min_y + builder.rand.next_int(height) + 1;
        Piece* child = builder.generate_and_add_piece(parent, area.min_x - 1, y, area.min_z + k,
                                                      Facing::west, type);
        if (child != nullptr) {
            piece.connected_rooms.push_back(structure::StructureBoundingBox{
                area.min_x, child->box.min_y, child->box.min_z, area.min_x + 1, child->box.max_y,
                child->box.max_z});
        }
    }

    for (std::int32_t k = 0; k < area.get_z_size(); k = k + 4) {
        k = k + builder.rand.next_int(area.get_z_size());
        if (k + 3 > area.get_z_size()) {
            break;
        }
        const auto y = area.min_y + builder.rand.next_int(height) + 1;
        Piece* child = builder.generate_and_add_piece(parent, area.max_x + 1, y, area.min_z + k,
                                                      Facing::east, type);
        if (child != nullptr) {
            piece.connected_rooms.push_back(structure::StructureBoundingBox{
                area.max_x - 1, child->box.min_y, child->box.min_z, area.max_x,
                child->box.max_y, child->box.max_z});
        }
    }
}

// ---- Stairs.buildComponent -----------------------------------------------
inline void build_stairs(Builder& builder, Piece& piece, const Piece& parent) {
    const std::int32_t type = piece.component_type;
    const auto& area = piece.box;
    switch (piece.coord_base.value_or(Facing::north)) {
        case Facing::north:
        default:
            builder.generate_and_add_piece(parent, area.min_x, area.min_y, area.min_z - 1,
                                           Facing::north, type);
            break;
        case Facing::south:
            builder.generate_and_add_piece(parent, area.min_x, area.min_y, area.max_z + 1,
                                           Facing::south, type);
            break;
        case Facing::west:
            builder.generate_and_add_piece(parent, area.min_x - 1, area.min_y, area.min_z,
                                           Facing::west, type);
            break;
        case Facing::east:
            builder.generate_and_add_piece(parent, area.max_x + 1, area.min_y, area.min_z,
                                           Facing::east, type);
            break;
    }
}

inline void Builder::build_component(Piece& piece, const Piece& parent) {
    switch (piece.kind) {
        case Kind::room:
            build_room(*this, piece, parent);
            break;
        case Kind::corridor:
            build_corridor(*this, piece, parent);
            break;
        case Kind::cross:
            build_cross(*this, piece, parent);
            break;
        case Kind::stairs:
            build_stairs(*this, piece, parent);
            break;
    }
}

// ============================================================================
// addComponentParts
// ============================================================================

// 本零件会读写的格子集合（代替原版传入的"区块盒"）
[[nodiscard]] inline structure::StructureBoundingBox compute_clip(const Piece& piece) {
    switch (piece.kind) {
        case Kind::corridor: {
            const std::int32_t last = piece.section_count * 5 - 1;
            // y=3 是 isSupportingBox 向上探测的位置，y=-1 是地板/铁轨
            return local_box(piece, 0, -1, 0, 2, 3, last);
        }
        case Kind::stairs:
            return local_box(piece, 0, 0, 0, 2, 7, 8);
        case Kind::cross: {
            auto area = piece.box;
            area.min_y -= 1;  // 地板扫描写在 minY-1
            area.max_y += 1;  // placeSupportPillar 读 maxY+1
            return area;
        }
        case Kind::room: {
            auto area = piece.box;
            for (const auto& room : piece.connected_rooms) {
                area.expand_to(room);
            }
            return area;
        }
    }
    return piece.box;
}

// BlockTorch 的 withMirror/withRotation：setCoordBaseMode 设定的 mirror 先作用、
// rotation 后作用。矿井只放朝北/朝南的火把，故只需处理 Z 轴朝向。
[[nodiscard]] inline std::uint16_t torch_state(std::optional<Facing> coord_base,
                                               Facing facing) {
    const auto meta_of = [](Facing value) -> std::uint16_t {
        switch (value) {
            case Facing::east: return kTorchEast;
            case Facing::west: return kTorchWest;
            case Facing::south: return kTorchSouth;
            case Facing::north: return kTorchNorth;
            default: return (50 << 4) | 5;
        }
    };
    const auto rotate_cw90 = [](Facing value) -> Facing {
        switch (value) {
            case Facing::north: return Facing::east;
            case Facing::east: return Facing::south;
            case Facing::south: return Facing::west;
            case Facing::west: return Facing::north;
            default: return value;
        }
    };
    const auto mirror_left_right = [](Facing value) -> Facing {
        switch (value) {
            case Facing::north: return Facing::south;
            case Facing::south: return Facing::north;
            case Facing::east: return Facing::west;
            case Facing::west: return Facing::east;
            default: return value;
        }
    };
    Facing result = facing;
    if (coord_base) {
        switch (*coord_base) {
            case Facing::south:  // mirror LEFT_RIGHT + rotation NONE
                result = mirror_left_right(result);
                break;
            case Facing::west:  // mirror LEFT_RIGHT + rotation CLOCKWISE_90
                result = rotate_cw90(mirror_left_right(result));
                break;
            case Facing::east:  // mirror NONE + rotation CLOCKWISE_90
                result = rotate_cw90(result);
                break;
            default:
                break;
        }
    }
    return meta_of(result);
}

// Corridor.placeCobWeb
inline void place_cob_web(BlockTarget& target, const Piece& piece, JavaRandom& rand,
                          float chance, std::int32_t x, std::int32_t y, std::int32_t z) {
    if (get_sky_brightness(piece, x, y, z) < 8) {
        randomly_place_block(target, piece, rand, chance, x, y, z, kWeb);
    }
}

// Corridor.placeSupport
inline void place_support(BlockTarget& target, const Piece& piece, JavaRandom& rand, Type type,
                          std::int32_t x1, std::int32_t y, std::int32_t z, std::int32_t top,
                          std::int32_t x2) {
    if (!is_supporting_box(target, piece, x1, x2, top, z)) {
        return;
    }
    const std::uint16_t planks = planks_block(type);
    const std::uint16_t fence = fence_block(type);
    fill_with_blocks(target, piece, x1, y, z, x1, top - 1, z, fence, kStateAir);
    fill_with_blocks(target, piece, x2, y, z, x2, top - 1, z, fence, kStateAir);
    if (rand.next_int(4) == 0) {
        fill_with_blocks(target, piece, x1, top, z, x1, top, z, planks, kStateAir);
        fill_with_blocks(target, piece, x2, top, z, x2, top, z, planks, kStateAir);
    } else {
        fill_with_blocks(target, piece, x1, top, z, x2, top, z, planks, kStateAir);
        randomly_place_block(target, piece, rand, 0.05F, x1 + 1, top, z - 1,
                             torch_state(piece.coord_base, Facing::north));
        randomly_place_block(target, piece, rand, 0.05F, x1 + 1, top, z + 1,
                             torch_state(piece.coord_base, Facing::south));
    }
}

// Corridor.generateChest：矿车箱子（铁轨 + 实体），成功时消耗 nextLong
[[nodiscard]] inline bool generate_minecart_chest(BlockTarget& target, const Piece& piece,
                                                  JavaRandom& rand, std::int32_t x,
                                                  std::int32_t y, std::int32_t z) {
    const auto wx = world_x(piece, x, z);
    const auto wy = world_y(piece, y);
    const auto wz = world_z(piece, x, z);
    if (piece.clip.contains(wx, wy, wz) && target.get(wx, wy, wz) == kStateAir &&
        target.get(wx, wy - 1, wz) != kStateAir) {
        const std::uint16_t rail = next_boolean(rand) ? kRailNorthSouth : kRailEastWest;
        set_block(target, piece, rail, x, y, z);
        (void)rand.next_long();
        return true;
    }
    return false;
}

// Corridor.addComponentParts
[[nodiscard]] inline bool corridor_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                         Type type, const structure::StructureBoundingBox& clip) {
    if (is_liquid_in_structure_bounding_box(target, piece.box, clip)) {
        return false;
    }
    const std::int32_t last = piece.section_count * 5 - 1;
    const std::uint16_t planks = planks_block(type);
    fill_with_blocks(target, piece, 0, 0, 0, 2, 1, last, kStateAir, kStateAir);
    generate_maybe_box(target, piece, rand, 0.8F, 0, 2, 0, 2, 2, last, kStateAir, kStateAir, false,
                       0);
    if (piece.has_spiders) {
        generate_maybe_box(target, piece, rand, 0.6F, 0, 0, 0, 2, 1, last, kWeb, kStateAir, false,
                           8);
    }

    for (std::int32_t section = 0; section < piece.section_count; ++section) {
        const std::int32_t k1 = 2 + section * 5;
        place_support(target, piece, rand, type, 0, 0, k1, 2, 2);
        place_cob_web(target, piece, rand, 0.1F, 0, 2, k1 - 1);
        place_cob_web(target, piece, rand, 0.1F, 2, 2, k1 - 1);
        place_cob_web(target, piece, rand, 0.1F, 0, 2, k1 + 1);
        place_cob_web(target, piece, rand, 0.1F, 2, 2, k1 + 1);
        place_cob_web(target, piece, rand, 0.05F, 0, 2, k1 - 2);
        place_cob_web(target, piece, rand, 0.05F, 2, 2, k1 - 2);
        place_cob_web(target, piece, rand, 0.05F, 0, 2, k1 + 2);
        place_cob_web(target, piece, rand, 0.05F, 2, 2, k1 + 2);

        if (rand.next_int(100) == 0) {
            (void)generate_minecart_chest(target, piece, rand, 2, 0, k1 - 1);
        }
        if (rand.next_int(100) == 0) {
            (void)generate_minecart_chest(target, piece, rand, 0, 0, k1 + 1);
        }

        if (piece.has_spiders && !piece.spawner_placed) {
            const std::int32_t offset = k1 - 1 + rand.next_int(3);
            const auto wx = world_x(piece, 1, offset);
            const auto wy = world_y(piece, 0);
            const auto wz = world_z(piece, 1, offset);
            if (clip.contains(wx, wy, wz) && get_sky_brightness(piece, 1, 0, offset) < 8) {
                piece.spawner_placed = true;
                target.set(wx, wy, wz, kMobSpawner);
            }
        }
    }

    // 地板：空气格换成木板（天光 < 8 恒成立）
    for (std::int32_t x = 0; x <= 2; ++x) {
        for (std::int32_t z = 0; z <= last; ++z) {
            if (get_block(target, piece, x, -1, z) == kStateAir &&
                get_sky_brightness(piece, x, -1, z) < 8) {
                set_block(target, piece, planks, x, -1, z);
            }
        }
    }

    // 铁轨：地板是满方块才铺
    if (piece.has_rails) {
        for (std::int32_t z = 0; z <= last; ++z) {
            const auto floor = get_block(target, piece, 1, -1, z);
            if (floor != kStateAir && is_full_block(floor)) {
                const float chance = get_sky_brightness(piece, 1, 0, z) > 8 ? 0.9F : 0.7F;
                randomly_place_block(target, piece, rand, chance, 1, 0, z, kRailNorthSouth);
            }
        }
    }
    return true;
}

// Cross.placeSupportPillar
inline void place_support_pillar(BlockTarget& target, const Piece& piece, std::int32_t x,
                                 std::int32_t y, std::int32_t z, std::int32_t top,
                                 std::uint16_t planks) {
    if (get_block(target, piece, x, top + 1, z) != kStateAir) {
        fill_with_blocks(target, piece, x, y, z, x, top, z, planks, kStateAir);
    }
}

// Cross.addComponentParts
[[nodiscard]] inline bool cross_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                      Type type, const structure::StructureBoundingBox& clip) {
    if (is_liquid_in_structure_bounding_box(target, piece.box, clip)) {
        return false;
    }
    (void)rand;
    const std::uint16_t planks = planks_block(type);
    const auto& area = piece.box;
    if (piece.multiple_floors) {
        fill_with_blocks(target, piece, area.min_x + 1, area.min_y, area.min_z, area.max_x - 1,
                         area.min_y + 3 - 1, area.max_z, kStateAir, kStateAir);
        fill_with_blocks(target, piece, area.min_x, area.min_y, area.min_z + 1, area.max_x,
                         area.min_y + 3 - 1, area.max_z - 1, kStateAir, kStateAir);
        fill_with_blocks(target, piece, area.min_x + 1, area.max_y - 2, area.min_z, area.max_x - 1,
                         area.max_y, area.max_z, kStateAir, kStateAir);
        fill_with_blocks(target, piece, area.min_x, area.max_y - 2, area.min_z + 1, area.max_x,
                         area.max_y, area.max_z - 1, kStateAir, kStateAir);
        fill_with_blocks(target, piece, area.min_x + 1, area.min_y + 3, area.min_z + 1,
                         area.max_x - 1, area.min_y + 3, area.max_z - 1, kStateAir, kStateAir);
    } else {
        fill_with_blocks(target, piece, area.min_x + 1, area.min_y, area.min_z, area.max_x - 1,
                         area.max_y, area.max_z, kStateAir, kStateAir);
        fill_with_blocks(target, piece, area.min_x, area.min_y, area.min_z + 1, area.max_x,
                         area.max_y, area.max_z - 1, kStateAir, kStateAir);
    }

    place_support_pillar(target, piece, area.min_x + 1, area.min_y, area.min_z + 1, area.max_y,
                         planks);
    place_support_pillar(target, piece, area.min_x + 1, area.min_y, area.max_z - 1, area.max_y,
                         planks);
    place_support_pillar(target, piece, area.max_x - 1, area.min_y, area.min_z + 1, area.max_y,
                         planks);
    place_support_pillar(target, piece, area.max_x - 1, area.min_y, area.max_z - 1, area.max_y,
                         planks);

    for (std::int32_t x = area.min_x; x <= area.max_x; ++x) {
        for (std::int32_t z = area.min_z; z <= area.max_z; ++z) {
            if (get_block(target, piece, x, area.min_y - 1, z) == kStateAir &&
                get_sky_brightness(piece, x, area.min_y - 1, z) < 8) {
                set_block(target, piece, planks, x, area.min_y - 1, z);
            }
        }
    }
    return true;
}

// Room.addComponentParts
[[nodiscard]] inline bool room_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                     Type type, const structure::StructureBoundingBox& clip) {
    if (is_liquid_in_structure_bounding_box(target, piece.box, clip)) {
        return false;
    }
    (void)rand;
    (void)type;
    const auto& area = piece.box;
    fill_with_blocks(target, piece, area.min_x, area.min_y, area.min_z, area.max_x, area.min_y,
                     area.max_z, kStateDirt, kStateAir, true);
    fill_with_blocks(target, piece, area.min_x, area.min_y + 1, area.min_z, area.max_x,
                     std::min(area.min_y + 3, area.max_y), area.max_z, kStateAir, kStateAir);
    for (const auto& room : piece.connected_rooms) {
        fill_with_blocks(target, piece, room.min_x, room.max_y - 2, room.min_z, room.max_x,
                         room.max_y, room.max_z, kStateAir, kStateAir);
    }
    randomly_rare_fill_with_blocks(target, piece, area.min_x, area.min_y + 4, area.min_z, area.max_x,
                                   area.max_y, area.max_z, kStateAir, false);
    return true;
}

// Stairs.addComponentParts
[[nodiscard]] inline bool stairs_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                       Type type, const structure::StructureBoundingBox& clip) {
    if (is_liquid_in_structure_bounding_box(target, piece.box, clip)) {
        return false;
    }
    (void)rand;
    (void)type;
    fill_with_blocks(target, piece, 0, 5, 0, 2, 7, 1, kStateAir, kStateAir);
    fill_with_blocks(target, piece, 0, 0, 7, 2, 2, 8, kStateAir, kStateAir);
    for (std::int32_t i = 0; i < 5; ++i) {
        fill_with_blocks(target, piece, 0, 5 - i - (i < 4 ? 1 : 0), 2 + i, 2, 7 - i, 2 + i,
                         kStateAir, kStateAir);
    }
    return true;
}

[[nodiscard]] inline bool add_component_parts(BlockTarget& target, Piece& piece, JavaRandom& rand,
                                              Type type,
                                              const structure::StructureBoundingBox& clip) {
    piece.clip = compute_clip(piece);
    switch (piece.kind) {
        case Kind::room:
            return room_parts(target, piece, rand, type, clip);
        case Kind::corridor:
            return corridor_parts(target, piece, rand, type, clip);
        case Kind::cross:
            return cross_parts(target, piece, rand, type, clip);
        case Kind::stairs:
            return stairs_parts(target, piece, rand, type, clip);
    }
    return false;
}

// ============================================================================
// StructureMineshaftStart / MapGenMineshaft
// ============================================================================

// StructureStart.updateBoundingBox
inline void update_bounding_box(Layout& layout) {
    layout.box = structure::StructureBoundingBox::get_new_bounding_box();
    for (const auto& piece : layout.pieces) {
        layout.box.expand_to(piece.box);
    }
}

inline void relocate(Layout& layout, std::int32_t dy) {
    layout.box.offset(0, dy, 0);
    for (auto& piece : layout.pieces) {
        offset_piece(piece, dy);
    }
}

// StructureStart.markAvailableHeight(world, rand, 10)：把整座矿井压到海平面以下
inline void mark_available_height(JavaRandom& rand, Layout& layout, std::int32_t sea_level,
                                  std::int32_t margin) {
    const std::int32_t limit = sea_level - margin;
    std::int32_t height = layout.box.get_y_size() + 1;
    if (height < limit) {
        height += rand.next_int(limit - height);
    }
    relocate(layout, height - layout.box.max_y);
}

// 以指定原点建 Room 并递归生长（Room 最小角 = (room_x, room_y, room_z)）
[[nodiscard]] inline Layout build_layout(JavaRandom& rand, std::int32_t room_x,
                                         std::int32_t room_y, std::int32_t room_z,
                                         Type type = Type::normal) {
    Builder builder{rand, type, {}};
    Piece start = builder.make_room(room_x, room_y, room_z);
    Piece& room = builder.push(std::move(start));
    builder.build_component(room, room);

    Layout layout;
    layout.type = type;
    layout.pieces = std::move(builder.pieces);
    update_bounding_box(layout);
    return layout;
}

// StructureMineshaftStart：Room 落在 (chunkX<<4)+2, 50, (chunkZ<<4)+2，
// 之后按类型做垂直搬移（NORMAL 消耗一个 nextInt，MESA 不消耗）
[[nodiscard]] inline Layout build_layout_at_chunk(JavaRandom& rand, std::int32_t chunk_x,
                                                  std::int32_t chunk_z,
                                                  Type type = Type::normal,
                                                  std::int32_t sea_level = kSeaLevel) {
    Layout layout = build_layout(rand, (chunk_x << 4) + 2, kRoomStartY, (chunk_z << 4) + 2, type);
    if (type == Type::mesa) {
        const std::int32_t dy =
            sea_level - layout.box.max_y + layout.box.get_y_size() / 2 - (-5);
        relocate(layout, dy);
    } else {
        mark_available_height(rand, layout, sea_level, 10);
    }
    return layout;
}

// StructureStart.generateStructure：按组件列表顺序逐个 addComponentParts。
// 本项目一次生成整座结构，故原版"每个区块各跑一遍"退化为每零件一遍，
// 写入范围取各零件实际读写位置的并集（见文件末尾说明）。
[[nodiscard]] inline std::size_t place_mineshaft(BlockTarget& target, Layout& layout,
                                                 JavaRandom& rand) {
    std::size_t placed = 0;
    for (auto& piece : layout.pieces) {
        if (!piece.box.intersects(layout.box)) {
            continue;
        }
        if (add_component_parts(target, piece, rand, layout.type, layout.box)) {
            ++placed;
        }
    }
    return placed;
}

// MapGenMineshaft.canSpawnStructureAtCoords
[[nodiscard]] inline bool can_spawn_structure_at_coords(JavaRandom& rand, std::int32_t chunk_x,
                                                        std::int32_t chunk_z) {
    // 短路：第一个随机数没过就不消耗第二个
    if (!(rand.next_double() < kChance)) {
        return false;
    }
    return rand.next_int(80) < std::max(iabs(chunk_x), iabs(chunk_z));
}

// 在任意原点生成一座矿井（Room 最小角 = origin，不做 markAvailableHeight 搬移，
// y 由调用方决定；type 用来选木板/栅栏材质）
[[nodiscard]] inline bool generate_mineshaft(BlockTarget& target, JavaRandom& rand,
                                             std::int32_t origin_x, std::int32_t origin_y,
                                             std::int32_t origin_z,
                                             Type type = Type::normal) {
    Layout layout = build_layout(rand, origin_x, origin_y, origin_z, type);
    return place_mineshaft(target, layout, rand) > 0;
}

// 完整的 MapGenMineshaft 路径：canSpawnStructureAtCoords + createStructureStart + 放置
[[nodiscard]] inline bool generate_mineshaft_at_chunk(BlockTarget& target, JavaRandom& rand,
                                                      std::int32_t chunk_x, std::int32_t chunk_z,
                                                      Type type = Type::normal,
                                                      std::int32_t sea_level = kSeaLevel) {
    if (!can_spawn_structure_at_coords(rand, chunk_x, chunk_z)) {
        return false;
    }
    Layout layout = build_layout_at_chunk(rand, chunk_x, chunk_z, type, sea_level);
    return place_mineshaft(target, layout, rand) > 0;
}

}  // namespace mineshaft

using mineshaft::can_spawn_structure_at_coords;
using mineshaft::generate_mineshaft;
using mineshaft::generate_mineshaft_at_chunk;
using mineshaft::Layout;

}  // namespace cyane::world::gen
