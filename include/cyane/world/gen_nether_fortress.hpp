#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"

namespace cyane::world::gen {
namespace nether_fortress {

using cyane::world::block_id;
using cyane::world::kStateAir;

// 方块状态（id << 4 | meta）
inline constexpr std::uint16_t kNetherBrick = static_cast<std::uint16_t>(112 << 4);
inline constexpr std::uint16_t kNetherBrickFence = static_cast<std::uint16_t>(113 << 4);
// Blocks.NETHER_BRICK_STAIRS（114）：BlockStairs.getMetaFromState
//   meta = (HALF == TOP ? 4 : 0) | (5 - FACING.getIndex())，EnumFacing 序号 NORTH=2 SOUTH=3 WEST=4 EAST=5
inline constexpr std::uint16_t kNetherBrickStairsEast = static_cast<std::uint16_t>((114 << 4) | 0);
inline constexpr std::uint16_t kNetherBrickStairsWest = static_cast<std::uint16_t>((114 << 4) | 1);
inline constexpr std::uint16_t kNetherBrickStairsSouth = static_cast<std::uint16_t>((114 << 4) | 2);
inline constexpr std::uint16_t kNetherBrickStairsNorth = static_cast<std::uint16_t>((114 << 4) | 3);
// Blocks.FLOWING_LAVA（10，LEVEL=0）
inline constexpr std::uint16_t kFlowingLava = static_cast<std::uint16_t>(10 << 4);
// Blocks.SOUL_SAND（88）
inline constexpr std::uint16_t kSoulSand = static_cast<std::uint16_t>(88 << 4);
// Blocks.NETHER_WART（115，AGE=0）
inline constexpr std::uint16_t kNetherWart = static_cast<std::uint16_t>(115 << 4);
// Blocks.MOB_SPAWNER（52）
inline constexpr std::uint16_t kMobSpawner = static_cast<std::uint16_t>(52 << 4);
// Blocks.CHEST（54）：BlockChest.getMetaFromState = FACING.getIndex()。生成的箱位旁
// 至少两面墙是满方块，correctFacing 不会改朝向，保持默认 NORTH
inline constexpr std::uint16_t kChestNorth = static_cast<std::uint16_t>((54 << 4) | 2);

// EnumFacing 序号：DOWN=0 UP=1 NORTH=2 SOUTH=3 WEST=4 EAST=5
inline constexpr std::int32_t kFacingNorth = 2;
inline constexpr std::int32_t kFacingSouth = 3;
inline constexpr std::int32_t kFacingWest = 4;
inline constexpr std::int32_t kFacingEast = 5;

// StructureNetherBridgePieces 里的零件（类名一一对应）
enum class Kind : std::uint8_t {
    corridor,           // Corridor       "NeSCLT"
    corridor2,          // Corridor2      "NeSCRT"
    corridor3,          // Corridor3      "NeCCS"
    corridor4,          // Corridor4      "NeCTB"
    corridor5,          // Corridor5      "NeSC"
    crossing,           // Crossing       "NeRC"
    crossing2,          // Crossing2      "NeSCSC"
    crossing3,          // Crossing3      "NeBCr"
    straight,           // Straight       "NeBS"
    stairs,             // Stairs         "NeSR"
    throne,             // Throne         "NeMT"
    entrance,           // Entrance       "NeCE"
    nether_stalk_room,  // NetherStalkRoom "NeCSR"
    end,                // End            "NeBEF"
};

// StructureNetherBridgePieces.PieceWeight
struct PieceWeight {
    Kind kind{Kind::end};
    int weight{0};
    int max_place_count{0};
    bool allow_in_row{false};
    int place_count{0};

    [[nodiscard]] constexpr bool do_place() const noexcept {
        return max_place_count == 0 || place_count < max_place_count;
    }
    [[nodiscard]] constexpr bool is_valid() const noexcept {
        return max_place_count == 0 || place_count < max_place_count;
    }
};

// PRIMARY_COMPONENTS / SECONDARY_COMPONENTS（权重与放置上限逐项照抄）
inline constexpr PieceWeight kPrimaryComponents[] = {
    {Kind::straight, 30, 0, true, 0},   {Kind::crossing3, 10, 4, false, 0},
    {Kind::crossing, 10, 4, false, 0},  {Kind::stairs, 10, 3, false, 0},
    {Kind::throne, 5, 2, false, 0},     {Kind::entrance, 5, 1, false, 0},
};
inline constexpr PieceWeight kSecondaryComponents[] = {
    {Kind::corridor5, 25, 0, true, 0},         {Kind::crossing2, 15, 5, false, 0},
    {Kind::corridor2, 5, 10, false, 0},        {Kind::corridor, 5, 10, false, 0},
    {Kind::corridor3, 10, 3, true, 0},         {Kind::corridor4, 7, 2, false, 0},
    {Kind::nether_stalk_room, 5, 2, false, 0},
};

struct SpawnerPos {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};
};

struct PieceInfo {
    Kind kind{Kind::end};
    std::int32_t facing{0};
    structure::StructureBoundingBox box;
};

// 生成结果（可选输出）：最终包围盒、整体 y 平移量、全部零件、烈焰人刷怪笼位置
struct Result {
    structure::StructureBoundingBox box{};
    std::int32_t y_shift{0};
    std::vector<PieceInfo> pieces;
    std::vector<SpawnerPos> blaze_spawners;
};

struct Fortress;

// StructureNetherBridgePieces.Piece（以及各子类的数据成员）。
// box 为 Java 坐标系下的组件包围盒（原点在 Start 的锚点、y 以原版 64 计），
// 世界 y 还要加上 Fortress::y_shift。
struct Piece {
    Kind kind{Kind::end};
    std::int32_t facing{kFacingNorth};
    structure::StructureBoundingBox box{};
    std::int32_t component_type{0};
    bool chest{false};         // Corridor / Corridor2
    std::int32_t fill_seed{0}; // End
    bool has_spawner{false};   // Throne

    void build_component(Fortress& fortress);
    void add_parts(Fortress& fortress);
};

// java.util.Random.nextInt()（无 bound）。JavaRandom 只公开了带 bound 的 next_int，
// 这里按它唯一的 uint64 状态位复现 next(32)，并用 next_int(1) 精确推进一格
//（bound=1 走 2 的幂分支，只调用一次 next(31)，与 nextInt() 的步进相同）。
[[nodiscard]] inline std::int32_t java_next_int(JavaRandom& rand) {
    static_assert(sizeof(JavaRandom) == sizeof(std::uint64_t),
                  "JavaRandom 必须只有一个 uint64 状态");
    const auto state =
        (std::bit_cast<std::uint64_t>(rand) * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48) - 1);
    (void)rand.next_int(1);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(state >> 16));
}

// StructureNetherBridgePieces 的整体生成器（对应 StructureStart + 组件列表）
struct Fortress {
    Fortress(BlockTarget& target_in, JavaRandom& rand_in) : target(target_in), rand(rand_in) {
        for (const auto& spec : kPrimaryComponents) {
            primary.push_back(std::make_unique<PieceWeight>(spec));
        }
        for (const auto& spec : kSecondaryComponents) {
            secondary.push_back(std::make_unique<PieceWeight>(spec));
        }
    }

    BlockTarget& target;
    JavaRandom& rand;
    std::deque<Piece> components;  // this.components
    std::vector<Piece*> pending;   // Start.pendingChildren
    std::vector<std::unique_ptr<PieceWeight>> primary;
    std::vector<std::unique_ptr<PieceWeight>> secondary;
    PieceWeight* last_placed{nullptr};  // Start.lastPlaced
    Piece* start{nullptr};              // Start 自身
    std::int32_t y_shift{0};
    std::vector<SpawnerPos> blaze_spawners;

    // ---- 坐标变换（StructureComponent.getXWithOffset / getZWithOffset） ----
    [[nodiscard]] static std::int32_t world_x(const Piece& piece, std::int32_t x,
                                              std::int32_t z) noexcept {
        switch (piece.facing) {
            case kFacingNorth:
            case kFacingSouth:
                return piece.box.min_x + x;
            case kFacingWest:
                return piece.box.max_x - z;
            case kFacingEast:
                return piece.box.min_x + z;
            default:
                return x;
        }
    }

    [[nodiscard]] static std::int32_t world_z(const Piece& piece, std::int32_t x,
                                              std::int32_t z) noexcept {
        switch (piece.facing) {
            case kFacingNorth:
                return piece.box.max_z - z;
            case kFacingSouth:
                return piece.box.min_z + z;
            case kFacingWest:
            case kFacingEast:
                return piece.box.min_z + x;
            default:
                return z;
        }
    }

    // 原版 setBlockState 校验的是区块盒（x/z 16×16、y 0..255）。本项目一次生成整座
    // 结构，可写体积取「组件自身在 x/z 上的投影 + y 0..maxY」= 所有实际写入位置的并集：
    // 这样既不会裁掉向下延伸的地基，也不会让 isVecInside 失败而少消耗随机数。
    [[nodiscard]] static bool write_contains(const Piece& piece, std::int32_t x, std::int32_t y,
                                             std::int32_t z) noexcept {
        return y >= 0 && y <= piece.box.max_y && x >= piece.box.min_x && x <= piece.box.max_x &&
               z >= piece.box.min_z && z <= piece.box.max_z;
    }

    [[nodiscard]] bool inside(const Piece& piece, std::int32_t x, std::int32_t y,
                              std::int32_t z) const noexcept {
        return write_contains(piece, world_x(piece, x, z), piece.box.min_y + y,
                              world_z(piece, x, z));
    }

    // ---- StructureComponent.setBlockState ----
    void put(const Piece& piece, std::uint16_t state, std::int32_t x, std::int32_t y,
             std::int32_t z) {
        const auto wx = world_x(piece, x, z);
        const auto wy = piece.box.min_y + y;
        const auto wz = world_z(piece, x, z);
        if (!write_contains(piece, wx, wy, wz)) {
            return;
        }
        target.set(wx, wy + y_shift, wz, state);
    }

    // ---- StructureComponent.fillWithBlocks ----
    void fill(const Piece& piece, std::int32_t x1, std::int32_t y1, std::int32_t z1,
              std::int32_t x2, std::int32_t y2, std::int32_t z2, std::uint16_t boundary,
              std::uint16_t inside_state, bool existing_only = false) {
        for (std::int32_t y = y1; y <= y2; ++y) {
            for (std::int32_t x = x1; x <= x2; ++x) {
                for (std::int32_t z = z1; z <= z2; ++z) {
                    if (existing_only && target.get(world_x(piece, x, z),
                                                   piece.box.min_y + y + y_shift,
                                                   world_z(piece, x, z)) == kStateAir) {
                        continue;
                    }
                    const bool boundary_cell = y == y1 || y == y2 || x == x1 || x == x2 ||
                                               z == z1 || z == z2;
                    put(piece, boundary_cell ? boundary : inside_state, x, y, z);
                }
            }
        }
    }

    // ---- StructureComponent.replaceAirAndLiquidDownwards ----
    void fill_downwards(const Piece& piece, std::uint16_t state, std::int32_t x, std::int32_t y,
                        std::int32_t z) {
        const auto wx = world_x(piece, x, z);
        const auto wz = world_z(piece, x, z);
        auto wy = piece.box.min_y + y;
        if (!write_contains(piece, wx, wy, wz)) {
            return;
        }
        while (wy > 1) {
            const auto current = target.get(wx, wy + y_shift, wz);
            const auto id = block_id(current);
            const bool liquid = id == 8 || id == 9 || id == 10 || id == 11;
            if (current != kStateAir && !liquid) {
                break;
            }
            target.set(wx, wy + y_shift, wz, state);
            --wy;
        }
    }

    // ---- StructureComponent.generateChest（战利品表种子照抄 nextLong） ----
    [[nodiscard]] bool chest_at(const Piece& piece, std::int32_t x, std::int32_t y,
                                std::int32_t z) {
        const auto wx = world_x(piece, x, z);
        const auto wy = piece.box.min_y + y;
        const auto wz = world_z(piece, x, z);
        if (!write_contains(piece, wx, wy, wz) || block_id(target.get(wx, wy + y_shift, wz)) == 54) {
            return false;
        }
        target.set(wx, wy + y_shift, wz, kChestNorth);
        // generateChest：setLootTable(LootTableList.CHESTS_NETHER_BRIDGE, rand.nextLong())
        emit_loot_chest(wx, wy + y_shift, wz, "minecraft:chests/nether_bridge", static_cast<std::int64_t>(rand.next_long()));
        return true;
    }

    // ---- Throne 的 TileEntityMobSpawner（EntityBlaze） ----
    void spawner_at(const Piece& piece, std::int32_t x, std::int32_t y, std::int32_t z) {
        const auto wx = world_x(piece, x, z);
        const auto wy = piece.box.min_y + y;
        const auto wz = world_z(piece, x, z);
        if (!write_contains(piece, wx, wy, wz)) {
            return;
        }
        target.set(wx, wy + y_shift, wz, kMobSpawner);
        blaze_spawners.push_back(SpawnerPos{wx, wy + y_shift, wz});
    }

    // ---- StructureComponent.findIntersecting / isAboveGround ----
    [[nodiscard]] bool intersects_any(const structure::StructureBoundingBox& box) const noexcept {
        for (const auto& piece : components) {
            if (piece.box.intersects(box)) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static bool is_above_ground(
        const structure::StructureBoundingBox& box) noexcept {
        return box.min_y > 10;
    }

    // getComponentToAddBoundingBox + isAboveGround + findIntersecting
    [[nodiscard]] std::optional<Piece> make_box_piece(Kind kind, std::int32_t x, std::int32_t y,
                                                      std::int32_t z, std::int32_t x_min,
                                                      std::int32_t y_min, std::int32_t z_min,
                                                      std::int32_t width, std::int32_t height,
                                                      std::int32_t depth, std::int32_t facing,
                                                      std::int32_t component_type) const {
        const auto box = structure::StructureBoundingBox::get_component_to_add_bounding_box(
            x, y, z, x_min, y_min, z_min, width, height, depth, facing);
        if (!is_above_ground(box) || intersects_any(box)) {
            return std::nullopt;
        }
        Piece piece;
        piece.kind = kind;
        piece.facing = facing;
        piece.box = box;
        piece.component_type = component_type;
        return piece;
    }

    // ---- 各 createPiece ----
    [[nodiscard]] std::unique_ptr<Piece> create_piece(Kind kind, std::int32_t x, std::int32_t y,
                                                      std::int32_t z, std::int32_t facing,
                                                      std::int32_t component_type) {
        std::optional<Piece> piece;
        switch (kind) {
            case Kind::corridor:
            case Kind::corridor2:
                piece = make_box_piece(kind, x, y, z, -1, 0, 0, 5, 7, 5, facing, component_type);
                if (piece) {
                    piece->chest = rand.next_int(3) == 0;
                }
                break;
            case Kind::corridor3:
                piece = make_box_piece(kind, x, y, z, -1, -7, 0, 5, 14, 10, facing, component_type);
                break;
            case Kind::corridor4:
                piece = make_box_piece(kind, x, y, z, -3, 0, 0, 9, 7, 9, facing, component_type);
                break;
            case Kind::corridor5:
                piece = make_box_piece(kind, x, y, z, -1, 0, 0, 5, 7, 5, facing, component_type);
                break;
            case Kind::crossing:
                piece = make_box_piece(kind, x, y, z, -2, 0, 0, 7, 9, 7, facing, component_type);
                break;
            case Kind::crossing2:
                piece = make_box_piece(kind, x, y, z, -1, 0, 0, 5, 7, 5, facing, component_type);
                break;
            case Kind::crossing3:
                piece = make_box_piece(kind, x, y, z, -8, -3, 0, 19, 10, 19, facing, component_type);
                break;
            case Kind::straight:
                piece = make_box_piece(kind, x, y, z, -1, -3, 0, 5, 10, 19, facing, component_type);
                break;
            case Kind::stairs:
                piece = make_box_piece(kind, x, y, z, -2, 0, 0, 7, 11, 7, facing, component_type);
                break;
            case Kind::throne:
                piece = make_box_piece(kind, x, y, z, -2, 0, 0, 7, 8, 9, facing, component_type);
                break;
            case Kind::entrance:
            case Kind::nether_stalk_room:
                piece = make_box_piece(kind, x, y, z, -5, -3, 0, 13, 14, 13, facing, component_type);
                break;
            case Kind::end:
                return create_end(x, y, z, facing, component_type);
        }
        if (!piece) {
            return nullptr;
        }
        return std::make_unique<Piece>(std::move(*piece));
    }

    [[nodiscard]] std::unique_ptr<Piece> create_end(std::int32_t x, std::int32_t y, std::int32_t z,
                                                    std::int32_t facing,
                                                    std::int32_t component_type) {
        auto piece = make_box_piece(Kind::end, x, y, z, -1, -3, 0, 5, 10, 8, facing, component_type);
        if (!piece) {
            return nullptr;
        }
        piece->fill_seed = java_next_int(rand);
        return std::make_unique<Piece>(std::move(*piece));
    }

    // ---- Start（Crossing3 的子类） ----
    void create_start(std::int32_t base_x, std::int32_t base_z) {
        // EnumFacing.Plane.HORIZONTAL.facings() = {NORTH, EAST, SOUTH, WEST}
        static constexpr std::int32_t kHorizontal[4] = {kFacingNorth, kFacingEast, kFacingSouth,
                                                        kFacingWest};
        const auto facing = kHorizontal[static_cast<std::size_t>(rand.next_int(4))];
        Piece piece;
        piece.kind = Kind::crossing3;
        piece.facing = facing;
        piece.component_type = 0;
        piece.box =
            structure::StructureBoundingBox{base_x, 64, base_z, base_x + 19 - 1, 73, base_z + 19 - 1};
        components.push_back(piece);
        start = &components.back();
    }

    // ---- Piece.getTotalWeight ----
    [[nodiscard]] static int total_weight(
        const std::vector<std::unique_ptr<PieceWeight>>& weights) noexcept {
        bool flag = false;
        int total = 0;
        for (const auto& weight : weights) {
            if (weight->max_place_count > 0 && weight->place_count < weight->max_place_count) {
                flag = true;
            }
            total += weight->weight;
        }
        return flag ? total : -1;
    }

    // ---- Piece.generatePiece ----
    [[nodiscard]] std::unique_ptr<Piece> generate_piece(
        std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t facing, std::int32_t depth,
        std::vector<std::unique_ptr<PieceWeight>>& weights) {
        const int total = total_weight(weights);
        const bool flag = total > 0 && depth <= 30;
        int attempt = 0;
        while (attempt < 5 && flag) {
            ++attempt;
            int roll = rand.next_int(total);
            for (std::size_t i = 0; i < weights.size(); ++i) {
                PieceWeight& weight = *weights[i];
                roll -= weight.weight;
                if (roll < 0) {
                    if (!weight.do_place() ||
                        (&weight == last_placed && !weight.allow_in_row)) {
                        break;
                    }
                    auto piece = create_piece(weight.kind, x, y, z, facing, depth);
                    if (piece) {
                        ++weight.place_count;
                        last_placed = &weight;
                        if (!weight.is_valid()) {
                            weights.erase(weights.begin() + static_cast<std::ptrdiff_t>(i));
                        }
                        return piece;
                    }
                }
            }
        }
        return create_end(x, y, z, facing, depth);
    }

    // ---- Piece.generateAndAddPiece ----
    [[nodiscard]] Piece* generate_and_add_piece(std::int32_t x, std::int32_t y, std::int32_t z,
                                                std::int32_t facing,
                                                std::int32_t component_type, bool use_secondary) {
        if (std::abs(x - start->box.min_x) <= 112 && std::abs(z - start->box.min_z) <= 112) {
            auto& weights = use_secondary ? secondary : primary;
            auto piece = generate_piece(x, y, z, facing, component_type + 1, weights);
            if (!piece) {
                return nullptr;
            }
            Piece* raw = &components.emplace_back(std::move(*piece));
            pending.push_back(raw);
            return raw;
        }
        // 超出 112 格：原版返回一个不加入 components/pending 的 End 零件（仍消耗随机数）
        (void)create_end(x, y, z, facing, component_type);
        return nullptr;
    }

    // ---- Piece.getNextComponentNormal ----
    Piece* get_next_component_normal(Piece& self, std::int32_t a, std::int32_t b,
                                                   bool use_secondary) {
        switch (self.facing) {
            case kFacingNorth:
                return generate_and_add_piece(self.box.min_x + a, self.box.min_y + b,
                                              self.box.min_z - 1, kFacingNorth,
                                              self.component_type, use_secondary);
            case kFacingSouth:
                return generate_and_add_piece(self.box.min_x + a, self.box.min_y + b,
                                              self.box.max_z + 1, kFacingSouth,
                                              self.component_type, use_secondary);
            case kFacingWest:
                return generate_and_add_piece(self.box.min_x - 1, self.box.min_y + b,
                                              self.box.min_z + a, kFacingWest, self.component_type,
                                              use_secondary);
            case kFacingEast:
                return generate_and_add_piece(self.box.max_x + 1, self.box.min_y + b,
                                              self.box.min_z + a, kFacingEast, self.component_type,
                                              use_secondary);
            default:
                return nullptr;
        }
    }

    // ---- Piece.getNextComponentX ----
    Piece* get_next_component_x(Piece& self, std::int32_t a, std::int32_t b,
                                              bool use_secondary) {
        switch (self.facing) {
            case kFacingNorth:
            case kFacingSouth:
                return generate_and_add_piece(self.box.min_x - 1, self.box.min_y + a,
                                              self.box.min_z + b, kFacingWest,
                                              self.component_type, use_secondary);
            case kFacingWest:
            case kFacingEast:
                return generate_and_add_piece(self.box.min_x + b, self.box.min_y + a,
                                              self.box.min_z - 1, kFacingNorth,
                                              self.component_type, use_secondary);
            default:
                return nullptr;
        }
    }

    // ---- Piece.getNextComponentZ ----
    Piece* get_next_component_z(Piece& self, std::int32_t a, std::int32_t b,
                                              bool use_secondary) {
        switch (self.facing) {
            case kFacingNorth:
            case kFacingSouth:
                return generate_and_add_piece(self.box.max_x + 1, self.box.min_y + a,
                                              self.box.min_z + b, kFacingEast,
                                              self.component_type, use_secondary);
            case kFacingWest:
            case kFacingEast:
                return generate_and_add_piece(self.box.min_x + b, self.box.min_y + a,
                                              self.box.max_z + 1, kFacingSouth,
                                              self.component_type, use_secondary);
            default:
                return nullptr;
        }
    }
};

// StructureNetherBridgePieces.Piece.buildComponent 逐零件转写
inline void Piece::build_component(Fortress& fortress) {
    switch (kind) {
        case Kind::corridor:
            fortress.get_next_component_x(*this, 0, 1, true);
            break;
        case Kind::corridor2:
            fortress.get_next_component_z(*this, 0, 1, true);
            break;
        case Kind::corridor3:
            fortress.get_next_component_normal(*this, 1, 0, true);
            break;
        case Kind::corridor4: {
            std::int32_t offset = 1;
            if (facing == kFacingWest || facing == kFacingNorth) {
                offset = 5;
            }
            fortress.get_next_component_x(*this, 0, offset, fortress.rand.next_int(8) > 0);
            fortress.get_next_component_z(*this, 0, offset, fortress.rand.next_int(8) > 0);
            break;
        }
        case Kind::corridor5:
            fortress.get_next_component_normal(*this, 1, 0, true);
            break;
        case Kind::crossing:
            fortress.get_next_component_normal(*this, 2, 0, false);
            fortress.get_next_component_x(*this, 0, 2, false);
            fortress.get_next_component_z(*this, 0, 2, false);
            break;
        case Kind::crossing2:
            fortress.get_next_component_normal(*this, 1, 0, true);
            fortress.get_next_component_x(*this, 0, 1, true);
            fortress.get_next_component_z(*this, 0, 1, true);
            break;
        case Kind::crossing3:
            fortress.get_next_component_normal(*this, 8, 3, false);
            fortress.get_next_component_x(*this, 3, 8, false);
            fortress.get_next_component_z(*this, 3, 8, false);
            break;
        case Kind::entrance:
            fortress.get_next_component_normal(*this, 5, 3, true);
            break;
        case Kind::nether_stalk_room:
            fortress.get_next_component_normal(*this, 5, 3, true);
            fortress.get_next_component_normal(*this, 5, 11, true);
            break;
        case Kind::stairs:
            fortress.get_next_component_z(*this, 6, 2, false);
            break;
        case Kind::straight:
            fortress.get_next_component_normal(*this, 1, 3, false);
            break;
        case Kind::throne:
        case Kind::end:
            break;
    }
}

// StructureNetherBridgePieces.addComponentParts 逐行转写
inline void Piece::add_parts(Fortress& fortress) {
    switch (kind) {
        case Kind::corridor: {
            fortress.fill(*this, 0, 0, 0, 4, 1, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 4, 5, 4, kStateAir, kStateAir);
            fortress.fill(*this, 4, 2, 0, 4, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 3, 1, 4, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 3, 3, 4, 4, 3, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 2, 0, 0, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 4, 3, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 3, 4, 1, 4, 4, kNetherBrickFence, kNetherBrick);
            fortress.fill(*this, 3, 3, 4, 3, 4, 4, kNetherBrickFence, kNetherBrick);
            if (chest && fortress.inside(*this, 3, 2, 3)) {
                chest = false;
                (void)fortress.chest_at(*this, 3, 2, 3);
            }
            fortress.fill(*this, 0, 6, 0, 4, 6, 4, kNetherBrick, kNetherBrick);
            for (std::int32_t x = 0; x <= 4; ++x) {
                for (std::int32_t z = 0; z <= 4; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::corridor2: {
            fortress.fill(*this, 0, 0, 0, 4, 1, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 4, 5, 4, kStateAir, kStateAir);
            fortress.fill(*this, 0, 2, 0, 0, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 3, 1, 0, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 3, 0, 4, 3, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 2, 0, 4, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 2, 4, 4, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 3, 4, 1, 4, 4, kNetherBrickFence, kNetherBrick);
            fortress.fill(*this, 3, 3, 4, 3, 4, 4, kNetherBrickFence, kNetherBrick);
            if (chest && fortress.inside(*this, 1, 2, 3)) {
                chest = false;
                (void)fortress.chest_at(*this, 1, 2, 3);
            }
            fortress.fill(*this, 0, 6, 0, 4, 6, 4, kNetherBrick, kNetherBrick);
            for (std::int32_t x = 0; x <= 4; ++x) {
                for (std::int32_t z = 0; z <= 4; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::corridor3: {
            for (std::int32_t i = 0; i <= 9; ++i) {
                const std::int32_t j = std::max(1, 7 - i);
                const std::int32_t k = std::min(std::max(j + 5, 14 - i), 13);
                const std::int32_t l = i;
                fortress.fill(*this, 0, 0, i, 4, j, i, kNetherBrick, kNetherBrick);
                fortress.fill(*this, 1, j + 1, i, 3, k - 1, i, kStateAir, kStateAir);
                if (i <= 6) {
                    fortress.put(*this, kNetherBrickStairsSouth, 1, j + 1, i);
                    fortress.put(*this, kNetherBrickStairsSouth, 2, j + 1, i);
                    fortress.put(*this, kNetherBrickStairsSouth, 3, j + 1, i);
                }
                fortress.fill(*this, 0, k, i, 4, k, i, kNetherBrick, kNetherBrick);
                fortress.fill(*this, 0, j + 1, i, 0, k - 1, i, kNetherBrick, kNetherBrick);
                fortress.fill(*this, 4, j + 1, i, 4, k - 1, i, kNetherBrick, kNetherBrick);
                if ((i & 1) == 0) {
                    fortress.fill(*this, 0, j + 2, i, 0, j + 3, i, kNetherBrickFence,
                                  kNetherBrickFence);
                    fortress.fill(*this, 4, j + 2, i, 4, j + 3, i, kNetherBrickFence,
                                  kNetherBrickFence);
                }
                for (std::int32_t i1 = 0; i1 <= 4; ++i1) {
                    fortress.fill_downwards(*this, kNetherBrick, i1, -1, l);
                }
            }
            break;
        }
        case Kind::corridor4: {
            fortress.fill(*this, 0, 0, 0, 8, 1, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 8, 5, 8, kStateAir, kStateAir);
            fortress.fill(*this, 0, 6, 0, 8, 6, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 2, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 2, 0, 8, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 3, 0, 1, 4, 0, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 7, 3, 0, 7, 4, 0, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 2, 4, 8, 2, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 1, 4, 2, 2, 4, kStateAir, kStateAir);
            fortress.fill(*this, 6, 1, 4, 7, 2, 4, kStateAir, kStateAir);
            fortress.fill(*this, 0, 3, 8, 8, 3, 8, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 6, 0, 3, 7, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 8, 3, 6, 8, 3, 7, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 4, 0, 5, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 3, 4, 8, 5, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 3, 5, 2, 5, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 3, 5, 7, 5, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 4, 5, 1, 5, 5, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 7, 4, 5, 7, 5, 5, kNetherBrickFence, kNetherBrickFence);
            for (std::int32_t i = 0; i <= 5; ++i) {
                for (std::int32_t j = 0; j <= 8; ++j) {
                    fortress.fill_downwards(*this, kNetherBrick, j, -1, i);
                }
            }
            break;
        }
        case Kind::corridor5: {
            fortress.fill(*this, 0, 0, 0, 4, 1, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 4, 5, 4, kStateAir, kStateAir);
            fortress.fill(*this, 0, 2, 0, 0, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 2, 0, 4, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 3, 1, 0, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 3, 0, 4, 3, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 3, 1, 4, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 3, 3, 4, 4, 3, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 6, 0, 4, 6, 4, kNetherBrick, kNetherBrick);
            for (std::int32_t x = 0; x <= 4; ++x) {
                for (std::int32_t z = 0; z <= 4; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::crossing: {
            fortress.fill(*this, 0, 0, 0, 6, 1, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 6, 7, 6, kStateAir, kStateAir);
            fortress.fill(*this, 0, 2, 0, 1, 6, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 6, 1, 6, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 2, 0, 6, 6, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 2, 6, 6, 6, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 0, 6, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 5, 0, 6, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 2, 0, 6, 6, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 2, 5, 6, 6, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 6, 0, 4, 6, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 0, 4, 5, 0, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 2, 6, 6, 4, 6, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 6, 4, 5, 6, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 6, 2, 0, 6, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 2, 0, 5, 4, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 6, 6, 2, 6, 6, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 5, 2, 6, 5, 4, kNetherBrickFence, kNetherBrickFence);
            for (std::int32_t x = 0; x <= 6; ++x) {
                for (std::int32_t z = 0; z <= 6; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::crossing2: {
            fortress.fill(*this, 0, 0, 0, 4, 1, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 4, 5, 4, kStateAir, kStateAir);
            fortress.fill(*this, 0, 2, 0, 0, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 2, 0, 4, 5, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 4, 0, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 2, 4, 4, 5, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 6, 0, 4, 6, 4, kNetherBrick, kNetherBrick);
            for (std::int32_t x = 0; x <= 4; ++x) {
                for (std::int32_t z = 0; z <= 4; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::crossing3: {
            fortress.fill(*this, 7, 3, 0, 11, 4, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 3, 7, 18, 4, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 5, 0, 10, 7, 18, kStateAir, kStateAir);
            fortress.fill(*this, 0, 5, 8, 18, 7, 10, kStateAir, kStateAir);
            fortress.fill(*this, 7, 5, 0, 7, 5, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 7, 5, 11, 7, 5, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 0, 11, 5, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 11, 11, 5, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 7, 7, 5, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 7, 18, 5, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 11, 7, 5, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 11, 18, 5, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 7, 2, 0, 11, 2, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 7, 2, 13, 11, 2, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 7, 0, 0, 11, 1, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 7, 0, 15, 11, 1, 18, kNetherBrick, kNetherBrick);
            for (std::int32_t i = 7; i <= 11; ++i) {
                for (std::int32_t j = 0; j <= 2; ++j) {
                    fortress.fill_downwards(*this, kNetherBrick, i, -1, j);
                    fortress.fill_downwards(*this, kNetherBrick, i, -1, 18 - j);
                }
            }
            fortress.fill(*this, 0, 2, 7, 5, 2, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 13, 2, 7, 18, 2, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 0, 7, 3, 1, 11, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 15, 0, 7, 18, 1, 11, kNetherBrick, kNetherBrick);
            for (std::int32_t k = 0; k <= 2; ++k) {
                for (std::int32_t l = 7; l <= 11; ++l) {
                    fortress.fill_downwards(*this, kNetherBrick, k, -1, l);
                    fortress.fill_downwards(*this, kNetherBrick, 18 - k, -1, l);
                }
            }
            break;
        }
        case Kind::end: {
            JavaRandom local{static_cast<std::uint64_t>(static_cast<std::int64_t>(fill_seed))};
            for (std::int32_t i = 0; i <= 4; ++i) {
                for (std::int32_t j = 3; j <= 4; ++j) {
                    const std::int32_t k = local.next_int(8);
                    fortress.fill(*this, i, j, 0, i, j, k, kNetherBrick, kNetherBrick);
                }
            }
            std::int32_t l = local.next_int(8);
            fortress.fill(*this, 0, 5, 0, 0, 5, l, kNetherBrick, kNetherBrick);
            l = local.next_int(8);
            fortress.fill(*this, 4, 5, 0, 4, 5, l, kNetherBrick, kNetherBrick);
            for (std::int32_t i1 = 0; i1 <= 4; ++i1) {
                const std::int32_t k1 = local.next_int(5);
                fortress.fill(*this, i1, 2, 0, i1, 2, k1, kNetherBrick, kNetherBrick);
            }
            for (std::int32_t j1 = 0; j1 <= 4; ++j1) {
                for (std::int32_t l1 = 0; l1 <= 1; ++l1) {
                    const std::int32_t i2 = local.next_int(3);
                    fortress.fill(*this, j1, l1, 0, j1, l1, i2, kNetherBrick, kNetherBrick);
                }
            }
            break;
        }
        case Kind::entrance: {
            fortress.fill(*this, 0, 3, 0, 12, 4, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 0, 12, 13, 12, kStateAir, kStateAir);
            fortress.fill(*this, 0, 5, 0, 1, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 0, 12, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 11, 4, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 5, 11, 10, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 9, 11, 7, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 0, 4, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 5, 0, 10, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 9, 0, 7, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 11, 2, 10, 12, 10, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 8, 0, 7, 8, 0, kNetherBrickFence, kNetherBrickFence);
            for (std::int32_t i = 1; i <= 11; i += 2) {
                fortress.fill(*this, i, 10, 0, i, 11, 0, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, i, 10, 12, i, 11, 12, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 0, 10, i, 0, 11, i, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 12, 10, i, 12, 11, i, kNetherBrickFence, kNetherBrickFence);
                fortress.put(*this, kNetherBrick, i, 13, 0);
                fortress.put(*this, kNetherBrick, i, 13, 12);
                fortress.put(*this, kNetherBrick, 0, 13, i);
                fortress.put(*this, kNetherBrick, 12, 13, i);
                fortress.put(*this, kNetherBrickFence, i + 1, 13, 0);
                fortress.put(*this, kNetherBrickFence, i + 1, 13, 12);
                fortress.put(*this, kNetherBrickFence, 0, 13, i + 1);
                fortress.put(*this, kNetherBrickFence, 12, 13, i + 1);
            }
            fortress.put(*this, kNetherBrickFence, 0, 13, 0);
            fortress.put(*this, kNetherBrickFence, 0, 13, 12);
            fortress.put(*this, kNetherBrickFence, 0, 13, 0);
            fortress.put(*this, kNetherBrickFence, 12, 13, 0);
            for (std::int32_t k = 3; k <= 9; k += 2) {
                fortress.fill(*this, 1, 7, k, 1, 8, k, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 11, 7, k, 11, 8, k, kNetherBrickFence, kNetherBrickFence);
            }
            fortress.fill(*this, 4, 2, 0, 8, 2, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 4, 12, 2, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 0, 0, 8, 1, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 0, 9, 8, 1, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 0, 4, 3, 1, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 9, 0, 4, 12, 1, 8, kNetherBrick, kNetherBrick);
            for (std::int32_t l = 4; l <= 8; ++l) {
                for (std::int32_t j = 0; j <= 2; ++j) {
                    fortress.fill_downwards(*this, kNetherBrick, l, -1, j);
                    fortress.fill_downwards(*this, kNetherBrick, l, -1, 12 - j);
                }
            }
            for (std::int32_t i1 = 0; i1 <= 2; ++i1) {
                for (std::int32_t j1 = 4; j1 <= 8; ++j1) {
                    fortress.fill_downwards(*this, kNetherBrick, i1, -1, j1);
                    fortress.fill_downwards(*this, kNetherBrick, 12 - i1, -1, j1);
                }
            }
            fortress.fill(*this, 5, 5, 5, 7, 5, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 1, 6, 6, 4, 6, kStateAir, kStateAir);
            fortress.put(*this, kNetherBrick, 6, 0, 6);
            fortress.put(*this, kFlowingLava, 6, 5, 6);
            // 原版随后 immediateBlockTick(6,5,6, FLOWING_LAVA)：只是调度流体更新，
            // 不产生方块写入，本实现的目标接口没有 tick 队列，故略去。
            break;
        }
        case Kind::nether_stalk_room: {
            fortress.fill(*this, 0, 3, 0, 12, 4, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 0, 12, 13, 12, kStateAir, kStateAir);
            fortress.fill(*this, 0, 5, 0, 1, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 11, 5, 0, 12, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 11, 4, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 5, 11, 10, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 9, 11, 7, 12, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 0, 4, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 8, 5, 0, 10, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 9, 0, 7, 12, 1, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 11, 2, 10, 12, 10, kNetherBrick, kNetherBrick);
            for (std::int32_t i = 1; i <= 11; i += 2) {
                fortress.fill(*this, i, 10, 0, i, 11, 0, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, i, 10, 12, i, 11, 12, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 0, 10, i, 0, 11, i, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 12, 10, i, 12, 11, i, kNetherBrickFence, kNetherBrickFence);
                fortress.put(*this, kNetherBrick, i, 13, 0);
                fortress.put(*this, kNetherBrick, i, 13, 12);
                fortress.put(*this, kNetherBrick, 0, 13, i);
                fortress.put(*this, kNetherBrick, 12, 13, i);
                fortress.put(*this, kNetherBrickFence, i + 1, 13, 0);
                fortress.put(*this, kNetherBrickFence, i + 1, 13, 12);
                fortress.put(*this, kNetherBrickFence, 0, 13, i + 1);
                fortress.put(*this, kNetherBrickFence, 12, 13, i + 1);
            }
            fortress.put(*this, kNetherBrickFence, 0, 13, 0);
            fortress.put(*this, kNetherBrickFence, 0, 13, 12);
            fortress.put(*this, kNetherBrickFence, 0, 13, 0);
            fortress.put(*this, kNetherBrickFence, 12, 13, 0);
            for (std::int32_t j1 = 3; j1 <= 9; j1 += 2) {
                fortress.fill(*this, 1, 7, j1, 1, 8, j1, kNetherBrickFence, kNetherBrickFence);
                fortress.fill(*this, 11, 7, j1, 11, 8, j1, kNetherBrickFence, kNetherBrickFence);
            }
            for (std::int32_t j = 0; j <= 6; ++j) {
                const std::int32_t k = j + 4;
                for (std::int32_t l = 5; l <= 7; ++l) {
                    fortress.put(*this, kNetherBrickStairsNorth, l, 5 + j, k);
                }
                if (k >= 5 && k <= 8) {
                    fortress.fill(*this, 5, 5, k, 7, j + 4, k, kNetherBrick, kNetherBrick);
                } else if (k >= 9 && k <= 10) {
                    fortress.fill(*this, 5, 8, k, 7, j + 4, k, kNetherBrick, kNetherBrick);
                }
                if (j >= 1) {
                    fortress.fill(*this, 5, 6 + j, k, 7, 9 + j, k, kStateAir, kStateAir);
                }
            }
            for (std::int32_t k1 = 5; k1 <= 7; ++k1) {
                fortress.put(*this, kNetherBrickStairsNorth, k1, 12, 11);
            }
            fortress.fill(*this, 5, 6, 7, 5, 7, 7, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 7, 6, 7, 7, 7, 7, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 5, 13, 12, 7, 13, 12, kStateAir, kStateAir);
            fortress.fill(*this, 2, 5, 2, 3, 5, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 9, 3, 5, 10, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 4, 2, 5, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 9, 5, 2, 10, 5, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 9, 5, 9, 10, 5, 10, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 10, 5, 4, 10, 5, 8, kNetherBrick, kNetherBrick);
            fortress.put(*this, kNetherBrickStairsWest, 4, 5, 2);
            fortress.put(*this, kNetherBrickStairsWest, 4, 5, 3);
            fortress.put(*this, kNetherBrickStairsWest, 4, 5, 9);
            fortress.put(*this, kNetherBrickStairsWest, 4, 5, 10);
            fortress.put(*this, kNetherBrickStairsEast, 8, 5, 2);
            fortress.put(*this, kNetherBrickStairsEast, 8, 5, 3);
            fortress.put(*this, kNetherBrickStairsEast, 8, 5, 9);
            fortress.put(*this, kNetherBrickStairsEast, 8, 5, 10);
            fortress.fill(*this, 3, 4, 4, 4, 4, 8, kSoulSand, kSoulSand);
            fortress.fill(*this, 8, 4, 4, 9, 4, 8, kSoulSand, kSoulSand);
            fortress.fill(*this, 3, 5, 4, 4, 5, 8, kNetherWart, kNetherWart);
            fortress.fill(*this, 8, 5, 4, 9, 5, 8, kNetherWart, kNetherWart);
            fortress.fill(*this, 4, 2, 0, 8, 2, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 4, 12, 2, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 0, 0, 8, 1, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 0, 9, 8, 1, 12, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 0, 4, 3, 1, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 9, 0, 4, 12, 1, 8, kNetherBrick, kNetherBrick);
            for (std::int32_t l1 = 4; l1 <= 8; ++l1) {
                for (std::int32_t i1 = 0; i1 <= 2; ++i1) {
                    fortress.fill_downwards(*this, kNetherBrick, l1, -1, i1);
                    fortress.fill_downwards(*this, kNetherBrick, l1, -1, 12 - i1);
                }
            }
            for (std::int32_t i2 = 0; i2 <= 2; ++i2) {
                for (std::int32_t j2 = 4; j2 <= 8; ++j2) {
                    fortress.fill_downwards(*this, kNetherBrick, i2, -1, j2);
                    fortress.fill_downwards(*this, kNetherBrick, 12 - i2, -1, j2);
                }
            }
            break;
        }
        case Kind::stairs: {
            fortress.fill(*this, 0, 0, 0, 6, 1, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 6, 10, 6, kStateAir, kStateAir);
            fortress.fill(*this, 0, 2, 0, 1, 8, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 2, 0, 6, 8, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 1, 0, 8, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 2, 1, 6, 8, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 2, 6, 5, 8, 6, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 3, 2, 0, 5, 4, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 6, 3, 2, 6, 5, 2, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 6, 3, 4, 6, 5, 4, kNetherBrickFence, kNetherBrickFence);
            fortress.put(*this, kNetherBrick, 5, 2, 5);
            fortress.fill(*this, 4, 2, 5, 4, 3, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 3, 2, 5, 3, 4, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 2, 5, 2, 5, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 2, 5, 1, 6, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 7, 1, 5, 7, 4, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 8, 2, 6, 8, 4, kStateAir, kStateAir);
            fortress.fill(*this, 2, 6, 0, 4, 8, 0, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 2, 5, 0, 4, 5, 0, kNetherBrickFence, kNetherBrickFence);
            for (std::int32_t x = 0; x <= 6; ++x) {
                for (std::int32_t z = 0; z <= 6; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::throne: {
            fortress.fill(*this, 0, 2, 0, 6, 7, 7, kStateAir, kStateAir);
            fortress.fill(*this, 1, 0, 0, 5, 1, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 2, 1, 5, 2, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 3, 2, 5, 3, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 4, 3, 5, 4, 7, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 2, 0, 1, 4, 2, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 2, 0, 5, 4, 2, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 5, 2, 1, 5, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 5, 5, 2, 5, 5, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 5, 3, 0, 5, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 6, 5, 3, 6, 5, 8, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 5, 8, 5, 5, 8, kNetherBrick, kNetherBrick);
            fortress.put(*this, kNetherBrickFence, 1, 6, 3);
            fortress.put(*this, kNetherBrickFence, 5, 6, 3);
            fortress.fill(*this, 0, 6, 3, 0, 6, 8, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 6, 6, 3, 6, 6, 8, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 1, 6, 8, 5, 7, 8, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 2, 8, 8, 4, 8, 8, kNetherBrickFence, kNetherBrickFence);
            if (!has_spawner && fortress.inside(*this, 3, 5, 5)) {
                has_spawner = true;
                fortress.spawner_at(*this, 3, 5, 5);
            }
            for (std::int32_t x = 0; x <= 6; ++x) {
                for (std::int32_t z = 0; z <= 6; ++z) {
                    fortress.fill_downwards(*this, kNetherBrick, x, -1, z);
                }
            }
            break;
        }
        case Kind::straight: {
            fortress.fill(*this, 0, 3, 0, 4, 4, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 1, 5, 0, 3, 7, 18, kStateAir, kStateAir);
            fortress.fill(*this, 0, 5, 0, 0, 5, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 4, 5, 0, 4, 5, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 0, 4, 2, 5, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 2, 13, 4, 2, 18, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 0, 0, 4, 1, 3, kNetherBrick, kNetherBrick);
            fortress.fill(*this, 0, 0, 15, 4, 1, 18, kNetherBrick, kNetherBrick);
            for (std::int32_t i = 0; i <= 4; ++i) {
                for (std::int32_t j = 0; j <= 2; ++j) {
                    fortress.fill_downwards(*this, kNetherBrick, i, -1, j);
                    fortress.fill_downwards(*this, kNetherBrick, i, -1, 18 - j);
                }
            }
            fortress.fill(*this, 0, 1, 1, 0, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 4, 0, 4, 4, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 3, 14, 0, 4, 14, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 0, 1, 17, 0, 4, 17, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 1, 1, 4, 4, 1, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 3, 4, 4, 4, 4, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 3, 14, 4, 4, 14, kNetherBrickFence, kNetherBrickFence);
            fortress.fill(*this, 4, 1, 17, 4, 4, 17, kNetherBrickFence, kNetherBrickFence);
            break;
        }
    }
}

}  // namespace nether_fortress

// MapGenNetherBridge.canSpawnStructureAtCoords：先把 rand 重置成该区块的种子再做三次判定。
// 返回 true 时 rand 正好停在 getStructureStart 需要的状态，可直接交给 generate_nether_fortress。
[[nodiscard]] inline bool can_spawn_at_coords(JavaRandom& rand, std::uint64_t world_seed,
                                              std::int32_t chunk_x, std::int32_t chunk_z) {
    const std::int32_t cell_x = chunk_x >> 4;
    const std::int32_t cell_z = chunk_z >> 4;
    // (long)(i ^ j << 4) ^ worldSeed：按 32 位补码符号扩展后与种子异或
    const auto mixed =
        static_cast<std::uint32_t>(cell_x) ^ (static_cast<std::uint32_t>(cell_z) << 4);
    rand = JavaRandom{static_cast<std::uint64_t>(static_cast<std::int64_t>(
                          static_cast<std::int32_t>(mixed))) ^
                      world_seed};
    (void)nether_fortress::java_next_int(rand);
    if (rand.next_int(3) != 0) {
        return false;
    }
    if (chunk_x != cell_x * 16 + 4 + rand.next_int(8)) {
        return false;
    }
    return chunk_z == cell_z * 16 + 4 + rand.next_int(8);
}

// Start 的锚点 (chunkX << 4) + 2，直接对应 generate_nether_fortress 的 origin_x/origin_z
[[nodiscard]] inline std::int32_t nether_fortress_start_anchor(std::int32_t chunk) noexcept {
    return chunk * 16 + 2;
}

// MapGenNetherBridge.Start + StructureStart.updateBoundingBox/setRandomHeight 逐行转写。
// origin_x/origin_z 是 Start 的锚点（原版 (chunkX << 4) + 2 / (chunkZ << 4) + 2），
// origin_y 对应原版 Start 包围盒的 y = 64；生成完毕按 setRandomHeight(48, 70) 整体平移后
// 再叠加 origin_y - 64，因此 origin_y = 64 时结构与原版同高。
inline bool generate_nether_fortress(BlockTarget& target, JavaRandom& rand, std::int32_t origin_x,
                                     std::int32_t origin_y, std::int32_t origin_z,
                                     nether_fortress::Result* result = nullptr) {
    using namespace nether_fortress;

    Fortress fortress{target, rand};

    // Start(Random, (chunkX << 4) + 2, (chunkZ << 4) + 2)
    fortress.create_start(origin_x, origin_z);
    // structurenetherbridgepieces$start.buildComponent(start, components, random)
    fortress.start->build_component(fortress);

    // while (!list.isEmpty()) { int i = random.nextInt(list.size()); list.remove(i).buildComponent(...); }
    while (!fortress.pending.empty()) {
        const auto index = static_cast<std::size_t>(
            fortress.rand.next_int(static_cast<int>(fortress.pending.size())));
        Piece* child = fortress.pending[index];
        fortress.pending.erase(fortress.pending.begin() + static_cast<std::ptrdiff_t>(index));
        child->build_component(fortress);
    }

    // StructureStart.updateBoundingBox
    auto box = structure::StructureBoundingBox::get_new_bounding_box();
    for (const auto& piece : fortress.components) {
        box.expand_to(piece.box);
    }

    // StructureStart.setRandomHeight(world, random, 48, 70)
    const std::int32_t span = 70 - 48 + 1 - (box.max_y - box.min_y + 1);
    const std::int32_t target_min_y = span > 1 ? 48 + rand.next_int(span) : 48;
    const std::int32_t shift = target_min_y - box.min_y;

    fortress.y_shift = shift + (origin_y - 64);

    for (auto& piece : fortress.components) {
        piece.add_parts(fortress);
    }

    if (result != nullptr) {
        box.offset(0, fortress.y_shift, 0);
        result->box = box;
        result->y_shift = fortress.y_shift;
        result->pieces.clear();
        result->pieces.reserve(fortress.components.size());
        for (const auto& piece : fortress.components) {
            auto piece_box = piece.box;
            piece_box.offset(0, fortress.y_shift, 0);
            result->pieces.push_back(PieceInfo{piece.kind, piece.facing, piece_box});
        }
        result->blaze_spawners = fortress.blaze_spawners;
    }
    return true;
}

}  // namespace cyane::world::gen
