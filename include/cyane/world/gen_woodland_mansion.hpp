#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_fossil.hpp"  // TemplateStore
#include "cyane/world/gen_target.hpp"
#include "cyane/world/nbt.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"
#include "cyane/world/structure_template.hpp"
#include "cyane/world/template_place.hpp"

// WoodlandMansionPieces / WoodlandMansion.Start 的逐行转写。
//
// 与原版的对应关系：
//   * SimpleGrid（width x height + valueIfOutside，grid[x][y]）逐行照抄；
//   * Grid 的构造序列（baseGrid 的 9 次 set → 4 次 recursiveCorridor → cleanEdges 循环
//     → floorRooms[0..2] → identifyRooms x2 → 入口 8388608 → thirdFloorGrid
//     → setupThirdFloor → identifyRooms）保持原顺序；
//   * identifyRooms 的 Collections.shuffle（ArrayList 走 RandomAccess 分支：
//     for (i = size; i > 1; --i) swap(list[i-1], list[rand.nextInt(i)])）、7 个房间矩形分支、
//     4 次 edgesTo 回退与两次 nextBoolean 的落点全部照抄；
//   * recursiveCorridor 的 nextInt(4)（EnumFacing.byHorizontalIndex）与
//     "不是反向 && (不是 EAST || !nextBoolean())" 的短路求值顺序照抄；
//   * Placer.createMansion 的三段式（外墙 / 屋顶 / 三层房间）以及 traverseOuterWalls、
//     traverseTurn、traverseInnerTurn、traverseWallPiece、entrance、createRoof、
//     addRoom1x1 / addRoom1x2 / addRoom2x2 / addRoom2x2Secret 的每个锚点偏移、
//     Rotation.add 与 Mirror 组合逐行照抄；
//   * RoomCollection 的三个实现（FirstFloor / SecondFloor / ThirdFloor extends SecondFloor）
//     的 nextInt 参数与条件随机（SecondFloor 的 1x2_c_stairs / 1x2_d_stairs 在 stairs
//     为真时不消耗随机数；1x2_se 走 nextInt(1) 仍然消耗一次）照抄；
//   * MansionTemplate：PlacementSettings 为 new PlacementSettings()（replacedBlock == null、
//     ignoreStructureBlock == true、integrity == 1.0F、ignoreEntities == true），所以
//     模板里的空气也会落盘、structure_block 不落盘、不消耗随机数；数据标记在整份模板
//     落盘之后处理（StructureComponentTemplate.addComponentParts 的顺序）；
//   * 组件写入顺序 = 组件加入列表的顺序（StructureStart.generateStructure 遍历顺序）。
//
// 已知缺口（不影响方块与随机数顺序）：
//   1. 实体不生成：数据标记 "Mage"（EntityEvoker）/ "Warrior"（EntityVindicator）只把该格
//      置为空气（与原版 handleDataMarker 的 setBlockState(pos, AIR) 一致），不 spawnEntity；
//   2. 箱子按原版 generateChest 处理：写箱子方块（朝向 rotation.rotate(WEST/EAST/SOUTH/NORTH)）
//      并登记掉落表 minecraft:chests/woodland_mansion，种子取一次 nextLong（见
//      handle_data_marker）。注意数据标记只有 MansionPack 能解析，走 TemplateStore 的重载
//      拿不到标记，因此那条路径既不写箱子也不消耗随机数；
//   3. WoodlandMansion.Start.generateStructure 末尾"地基补圆石"需要按区块包围盒逐列判断
//      上方是否非空气，属于 MapGen 层，本文件不实现；
//   4. 方块朝向沿用既有基础设施的两处限制（与 gen_end_city.hpp / gen_fossil.hpp 一致）：
//      a) tpl::resolve_state 只从 palette 还原 stairs(facing+half) / 柱体(axis) / 颜色 / variant，
//         火把、梯子、旗帜、铁砧、栅栏门的 facing 会退化成 meta 0（府邸里 152 火把、67 梯子、
//         4 旗帜、2 铁砧、2 栅栏门受影响）。箱子不受影响：它的朝向由 handleDataMarker 重写；
//      b) tpl::transform_state 只旋转楼梯与柱体，rotation != NONE 时上述方块的朝向不会跟着转。
//
// 模板规模：府邸需要 73 份 mansion/*.nbt，TemplateStore::kMaxTemplates == 32 装不下，
// 因此这里提供本地缓存 MansionPack（同构接口、容量不受限、额外解析数据标记）。
// generate_woodland_mansion(TemplateStore&, ...) 仍然提供（任务约定的签名），但在超过
// 32 份模板时会返回 false 并记录缺失模板名。

namespace cyane::world::gen {
namespace mansion {

// ============================================================================
// EnumFacing（VALUES 顺序 D-U-N-S-W-E，horizontalIndex 顺序 S-W-N-E）
// ============================================================================

enum class Facing : std::uint8_t { down, up, north, south, west, east };

[[nodiscard]] constexpr std::int32_t offset_x(Facing facing) noexcept {
    switch (facing) {
        case Facing::west:
            return -1;
        case Facing::east:
            return 1;
        default:
            return 0;
    }
}

[[nodiscard]] constexpr std::int32_t offset_y(Facing facing) noexcept {
    switch (facing) {
        case Facing::up:
            return 1;
        case Facing::down:
            return -1;
        default:
            return 0;
    }
}

[[nodiscard]] constexpr std::int32_t offset_z(Facing facing) noexcept {
    switch (facing) {
        case Facing::north:
            return -1;
        case Facing::south:
            return 1;
        default:
            return 0;
    }
}

[[nodiscard]] constexpr Facing opposite(Facing facing) noexcept {
    switch (facing) {
        case Facing::north:
            return Facing::south;
        case Facing::south:
            return Facing::north;
        case Facing::west:
            return Facing::east;
        case Facing::east:
            return Facing::west;
        case Facing::up:
            return Facing::down;
        case Facing::down:
            return Facing::up;
    }
    return facing;
}

// EnumFacing.rotateY：NORTH => EAST => SOUTH => WEST => NORTH
[[nodiscard]] constexpr Facing rotate_y(Facing facing) noexcept {
    switch (facing) {
        case Facing::north:
            return Facing::east;
        case Facing::east:
            return Facing::south;
        case Facing::south:
            return Facing::west;
        case Facing::west:
            return Facing::north;
        default:
            return facing;
    }
}

// EnumFacing.rotateYCCW：NORTH => WEST => SOUTH => EAST => NORTH
[[nodiscard]] constexpr Facing rotate_y_ccw(Facing facing) noexcept {
    switch (facing) {
        case Facing::north:
            return Facing::west;
        case Facing::west:
            return Facing::south;
        case Facing::south:
            return Facing::east;
        case Facing::east:
            return Facing::north;
        default:
            return facing;
    }
}

// EnumFacing.getHorizontalIndex：SOUTH=0 WEST=1 NORTH=2 EAST=3
[[nodiscard]] constexpr std::int32_t horizontal_index(Facing facing) noexcept {
    switch (facing) {
        case Facing::south:
            return 0;
        case Facing::west:
            return 1;
        case Facing::north:
            return 2;
        case Facing::east:
            return 3;
        default:
            return -1;
    }
}

// EnumFacing.byHorizontalIndex（HORIZONTALS 顺序 S-W-N-E）
[[nodiscard]] constexpr Facing by_horizontal_index(std::int32_t index) noexcept {
    constexpr std::array<Facing, 4> kHorizontals{Facing::south, Facing::west, Facing::north,
                                                 Facing::east};
    return kHorizontals[static_cast<std::size_t>(index & 3)];
}

// EnumFacing.Plane.HORIZONTAL.facings()：{NORTH, EAST, SOUTH, WEST}
inline constexpr std::array<Facing, 4> kHorizontalFacings{Facing::north, Facing::east,
                                                          Facing::south, Facing::west};

// Rotation.values()：NONE / CLOCKWISE_90 / CLOCKWISE_180 / COUNTERCLOCKWISE_90
inline constexpr std::array<tpl::Rotation, 4> kRotationValues{
    tpl::Rotation::none, tpl::Rotation::clockwise_90, tpl::Rotation::clockwise_180,
    tpl::Rotation::counterclockwise_90};

// Rotation.add：序数相加 mod 4（1.12.2 的 switch 等价于取模）
[[nodiscard]] constexpr tpl::Rotation add_rotation(tpl::Rotation first,
                                                   tpl::Rotation second) noexcept {
    return static_cast<tpl::Rotation>((static_cast<unsigned>(first) +
                                       static_cast<unsigned>(second)) %
                                      4U);
}

// Rotation.rotate(EnumFacing)
[[nodiscard]] constexpr Facing rotate_facing(tpl::Rotation rotation, Facing facing) noexcept {
    if (facing == Facing::up || facing == Facing::down) {
        return facing;
    }
    switch (rotation) {
        case tpl::Rotation::clockwise_90:
            return rotate_y(facing);
        case tpl::Rotation::clockwise_180:
            return opposite(facing);
        case tpl::Rotation::counterclockwise_90:
            return rotate_y_ccw(facing);
        case tpl::Rotation::none:
            return facing;
    }
    return facing;
}

// java.util.Random.nextBoolean() = next(1) != 0；bound=2 走 2 的幂分支，取的是同一位
[[nodiscard]] inline bool next_boolean(JavaRandom& rand) { return rand.next_int(2) != 0; }

// ============================================================================
// BlockPos
// ============================================================================

struct BlockPos {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};

    [[nodiscard]] constexpr BlockPos offset(Facing facing, std::int32_t n = 1) const noexcept {
        return {x + offset_x(facing) * n, y + offset_y(facing) * n, z + offset_z(facing) * n};
    }
    [[nodiscard]] constexpr BlockPos offset(std::int32_t dx, std::int32_t dy,
                                            std::int32_t dz) const noexcept {
        return {x + dx, y + dy, z + dz};
    }
    [[nodiscard]] constexpr BlockPos up(std::int32_t n = 1) const noexcept { return {x, y + n, z}; }

    // BlockPos.rotate(Rotation)：绕原点旋转（只动 X/Z）
    [[nodiscard]] constexpr BlockPos rotate(tpl::Rotation rotation) const noexcept {
        switch (rotation) {
            case tpl::Rotation::clockwise_90:
                return {-z, y, x};
            case tpl::Rotation::clockwise_180:
                return {-x, y, -z};
            case tpl::Rotation::counterclockwise_90:
                return {z, y, -x};
            case tpl::Rotation::none:
                return *this;
        }
        return *this;
    }

    [[nodiscard]] constexpr bool operator==(const BlockPos&) const noexcept = default;
};

// ============================================================================
// 方块状态 / 数据标记
// ============================================================================

// Blocks.CHEST（54）：BlockChest.getMetaFromState = facing.getHorizontalIndex()
inline constexpr std::uint16_t kChestId = static_cast<std::uint16_t>(54);

// BlockChest.getMetaFromState：meta = FACING.getIndex()，即 EnumFacing 的序数
// （NORTH=2 SOUTH=3 WEST=4 EAST=5），不是 getHorizontalIndex
[[nodiscard]] constexpr std::uint16_t chest_state(Facing facing) noexcept {
    return static_cast<std::uint16_t>((kChestId << 4) | static_cast<std::uint16_t>(facing));
}

// Template.BlockInfo 里的 structure_block + tileentityData{mode=DATA, metadata=<name>}
struct DataMarker {
    BlockPos pos{};            // 模板内坐标（放置时再按 mirror/rotation 变换）
    std::string metadata{};    // "ChestWest" / "Mage" / "Warrior" ...
};

// 一份府邸模板：方块 + 数据标记（原版 Template 的两部分）
struct MansionModel {
    const tpl::StructureTemplate* tpl{nullptr};
    const std::vector<DataMarker>* markers{nullptr};

    [[nodiscard]] explicit operator bool() const noexcept { return tpl != nullptr; }
};

using ModelLookup = std::function<MansionModel(std::string_view)>;

namespace detail {

[[nodiscard]] inline const nbt::List& as_list(const nbt::Value& value) noexcept {
    static const nbt::List kEmpty{};
    const auto* list = value.get_if<nbt::List>();
    return list != nullptr ? *list : kEmpty;
}

// Template.getDataBlocks 的等价物：只收 structure_block 且 mode == DATA 的格
[[nodiscard]] inline std::vector<DataMarker> read_data_markers(const nbt::Value& root) {
    std::vector<DataMarker> markers;
    const auto* blocks = root.find("blocks");
    if (blocks == nullptr) {
        return markers;
    }
    for (const auto& entry : as_list(*blocks)) {
        const auto* data = entry.find("nbt");
        if (data == nullptr) {
            continue;
        }
        const auto* mode = data->find("mode");
        if (mode == nullptr || mode->text().value_or(std::string_view{}) != "DATA") {
            continue;
        }
        const auto* metadata = data->find("metadata");
        if (metadata == nullptr) {
            continue;
        }
        const auto text = metadata->text();
        if (!text.has_value() || text->empty()) {
            continue;
        }
        DataMarker marker;
        if (const auto* pos = entry.find("pos"); pos != nullptr) {
            const auto& coords = as_list(*pos);
            if (coords.size() >= 3) {
                marker.pos.x = static_cast<std::int32_t>(coords[0].scalar().value_or(0));
                marker.pos.y = static_cast<std::int32_t>(coords[1].scalar().value_or(0));
                marker.pos.z = static_cast<std::int32_t>(coords[2].scalar().value_or(0));
            }
        }
        marker.metadata = std::string(*text);
        markers.push_back(std::move(marker));
    }
    return markers;
}

}  // namespace detail

// ============================================================================
// MansionPack：本地模板缓存（73 份模板 > TemplateStore::kMaxTemplates）
// ============================================================================

// 与 TemplateStore 同构（get(name)，name 形如 "mansion/1x1_a1"），但容量不受限，
// 并且额外解析 structure_block 的数据标记。std::map 保证返回的地址在后续加载后仍有效。
class MansionPack {
public:
    explicit MansionPack(std::filesystem::path root) : root_{std::move(root)} {}

    [[nodiscard]] MansionModel get(std::string_view name) {
        const auto key = std::string(name);
        if (const auto it = entries_.find(key); it != entries_.end()) {
            return MansionModel{&it->second.tpl, &it->second.markers};
        }
        std::ifstream stream{root_ / (key + ".nbt"), std::ios::binary};
        if (!stream) {
            return {};
        }
        std::ostringstream contents;
        contents << stream.rdbuf();
        const auto text = contents.str();
        const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
        auto parsed = nbt::parse_compressed(ByteSpan{bytes, text.size()});
        if (!parsed) {
            return {};
        }
        auto& entry = entries_[key];
        entry.tpl = tpl::from_nbt(*parsed);
        entry.markers = detail::read_data_markers(*parsed);
        return MansionModel{&entry.tpl, &entry.markers};
    }

    [[nodiscard]] std::size_t loaded() const noexcept { return entries_.size(); }

private:
    struct Entry {
        tpl::StructureTemplate tpl;
        std::vector<DataMarker> markers;
    };

    std::filesystem::path root_;
    std::map<std::string, Entry> entries_;
};

// TemplateStore 适配：模板由 store 持有（地址稳定），数据标记不可得（TemplateStore 的
// tpl::StructureTemplate 不保留 tile entity NBT），因此箱子/Mage/Warrior 标记不会落地。
class StoreModels {
public:
    explicit StoreModels(TemplateStore& store) : store_{store} {}

    [[nodiscard]] MansionModel get(std::string_view name) {
        const auto* model = store_.get(name);
        if (model == nullptr) {
            return {};
        }
        return MansionModel{model, &kNoMarkers};
    }

private:
    inline static const std::vector<DataMarker> kNoMarkers{};
    TemplateStore& store_;
};

// ============================================================================
// SimpleGrid（WoodlandMansionPieces.SimpleGrid）
// ============================================================================

class SimpleGrid {
public:
    SimpleGrid() = default;
    SimpleGrid(std::int32_t width, std::int32_t height, std::int32_t value_if_outside)
        : width_{width}
        , height_{height}
        , value_if_outside_{value_if_outside}
        , cells_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0) {}

    [[nodiscard]] std::int32_t width() const noexcept { return width_; }
    [[nodiscard]] std::int32_t height() const noexcept { return height_; }
    [[nodiscard]] std::int32_t value_if_outside() const noexcept { return value_if_outside_; }

    void set(std::int32_t x, std::int32_t y, std::int32_t value) {
        if (x >= 0 && x < width_ && y >= 0 && y < height_) {
            cells_[index(x, y)] = value;
        }
    }

    void set(std::int32_t x1, std::int32_t y1, std::int32_t x2, std::int32_t y2,
             std::int32_t value) {
        for (auto i = y1; i <= y2; ++i) {
            for (auto j = x1; j <= x2; ++j) {
                set(j, i, value);
            }
        }
    }

    [[nodiscard]] std::int32_t get(std::int32_t x, std::int32_t y) const noexcept {
        if (x >= 0 && x < width_ && y >= 0 && y < height_) {
            return cells_[index(x, y)];
        }
        return value_if_outside_;
    }

    void set_if(std::int32_t x, std::int32_t y, std::int32_t expect, std::int32_t value) {
        if (get(x, y) == expect) {
            set(x, y, value);
        }
    }

    [[nodiscard]] bool edges_to(std::int32_t x, std::int32_t y, std::int32_t value) const noexcept {
        return get(x - 1, y) == value || get(x + 1, y) == value || get(x, y + 1) == value ||
               get(x, y - 1) == value;
    }

private:
    [[nodiscard]] std::size_t index(std::int32_t x, std::int32_t y) const noexcept {
        return static_cast<std::size_t>(x) * static_cast<std::size_t>(height_) +
               static_cast<std::size_t>(y);
    }

    std::int32_t width_{0};
    std::int32_t height_{0};
    std::int32_t value_if_outside_{5};
    std::vector<std::int32_t> cells_;
};

// 房间单元里的位掩码（identifyRooms / setupThirdFloor）
inline constexpr std::int32_t kRoomSizeMask = 983040;      // 0x0F0000
inline constexpr std::int32_t kRoomIdMask = 65535;         // 0x00FFFF
inline constexpr std::int32_t kUnit1x1 = 65536;            // 0x010000
inline constexpr std::int32_t kUnit1x2 = 131072;           // 0x020000
inline constexpr std::int32_t kUnit2x2 = 262144;           // 0x040000
// 1048576：该格是房间的门/中心格（identifyRooms 选出来的那一格）
inline constexpr std::int32_t kFlagCenter = 1048576;       // 0x100000
// 2097152：房间能通到走廊（identifyRooms 的 l2，找不到入口时归零）
inline constexpr std::int32_t kFlagAccess = 2097152;       // 0x200000
// 4194304：setupThirdFloor 选中的 1x2 房间 → 用 1x2_c_stairs / 1x2_d_stairs
inline constexpr std::int32_t kFlagTop = 4194304;          // 0x400000
// 8388608：入口/顶层房间的走廊标记（floorRooms 上的 kFlagCorridor）
inline constexpr std::int32_t kFlagCorridor = 8388608;     // 0x800000

// ============================================================================
// Grid（WoodlandMansionPieces.Grid）
// ============================================================================

class Grid {
public:
    explicit Grid(JavaRandom& rand);

    [[nodiscard]] static bool is_house(const SimpleGrid& grid, std::int32_t x,
                                       std::int32_t y) noexcept {
        const auto value = grid.get(x, y);
        return value == 1 || value == 2 || value == 3 || value == 4;
    }

    [[nodiscard]] bool is_room_id(std::int32_t floor, std::int32_t x, std::int32_t y,
                                  std::int32_t room_id) const noexcept {
        return (floor_rooms[static_cast<std::size_t>(floor)].get(x, y) & kRoomIdMask) == room_id;
    }

    // get1x2RoomDirection：第一个与本房间同 id 的水平邻居方向
    [[nodiscard]] std::optional<Facing> one_by_two_direction(const SimpleGrid& grid, std::int32_t x,
                                                             std::int32_t y, std::int32_t floor,
                                                             std::int32_t room_id) const {
        (void)grid;  // 原版 isRoomId 忽略传入的网格，只看 this.floorRooms[floor]
        for (const auto facing : kHorizontalFacings) {
            if (is_room_id(floor, x + offset_x(facing), y + offset_z(facing), room_id)) {
                return facing;
            }
        }
        return std::nullopt;
    }

    SimpleGrid base_grid;
    SimpleGrid third_floor_grid;
    std::array<SimpleGrid, 3> floor_rooms{};
    std::int32_t entrance_x{7};
    std::int32_t entrance_y{4};

private:
    void recursive_corridor(SimpleGrid& grid, std::int32_t x, std::int32_t z, Facing facing,
                            std::int32_t depth);
    bool clean_edges(SimpleGrid& grid);
    void setup_third_floor();
    void identify_rooms(const SimpleGrid& source, SimpleGrid& rooms);

    JavaRandom* rand_;
};

inline Grid::Grid(JavaRandom& rand) : rand_{&rand} {
    constexpr std::int32_t kGridSize = 11;
    entrance_x = 7;
    entrance_y = 4;
    base_grid = SimpleGrid{kGridSize, kGridSize, 5};
    base_grid.set(entrance_x, entrance_y, entrance_x + 1, entrance_y + 1, 3);
    base_grid.set(entrance_x - 1, entrance_y, entrance_x - 1, entrance_y + 1, 2);
    base_grid.set(entrance_x + 2, entrance_y - 2, entrance_x + 3, entrance_y + 3, 5);
    base_grid.set(entrance_x + 1, entrance_y - 2, entrance_x + 1, entrance_y - 1, 1);
    base_grid.set(entrance_x + 1, entrance_y + 2, entrance_x + 1, entrance_y + 3, 1);
    base_grid.set(entrance_x - 1, entrance_y - 1, 1);
    base_grid.set(entrance_x - 1, entrance_y + 2, 1);
    base_grid.set(0, 0, 11, 1, 5);
    base_grid.set(0, 9, 11, 11, 5);
    recursive_corridor(base_grid, entrance_x, entrance_y - 2, Facing::west, 6);
    recursive_corridor(base_grid, entrance_x, entrance_y + 3, Facing::west, 6);
    recursive_corridor(base_grid, entrance_x - 2, entrance_y - 1, Facing::west, 3);
    recursive_corridor(base_grid, entrance_x - 2, entrance_y + 2, Facing::west, 3);

    while (clean_edges(base_grid)) {
    }

    floor_rooms[0] = SimpleGrid{kGridSize, kGridSize, 5};
    floor_rooms[1] = SimpleGrid{kGridSize, kGridSize, 5};
    floor_rooms[2] = SimpleGrid{kGridSize, kGridSize, 5};
    identify_rooms(base_grid, floor_rooms[0]);
    identify_rooms(base_grid, floor_rooms[1]);
    floor_rooms[0].set(entrance_x + 1, entrance_y, entrance_x + 1, entrance_y + 1, kFlagCorridor);
    floor_rooms[1].set(entrance_x + 1, entrance_y, entrance_x + 1, entrance_y + 1, kFlagCorridor);
    third_floor_grid = SimpleGrid{base_grid.width(), base_grid.height(), 5};
    setup_third_floor();
    identify_rooms(third_floor_grid, floor_rooms[2]);
}

inline void Grid::recursive_corridor(SimpleGrid& grid, std::int32_t x, std::int32_t z, Facing facing,
                                    std::int32_t depth) {
    if (depth <= 0) {
        return;
    }
    grid.set(x, z, 1);
    grid.set_if(x + offset_x(facing), z + offset_z(facing), 0, 1);

    for (std::int32_t i = 0; i < 8; ++i) {
        const auto candidate = by_horizontal_index(rand_->next_int(4));

        if (candidate != opposite(facing) &&
            (candidate != Facing::east || !next_boolean(*rand_))) {
            const auto j = x + offset_x(facing);
            const auto k = z + offset_z(facing);
            if (grid.get(j + offset_x(candidate), k + offset_z(candidate)) == 0 &&
                grid.get(j + offset_x(candidate) * 2, k + offset_z(candidate) * 2) == 0) {
                recursive_corridor(grid, x + offset_x(facing) + offset_x(candidate),
                                   z + offset_z(facing) + offset_z(candidate), candidate,
                                   depth - 1);
                break;
            }
        }
    }

    const auto side1 = rotate_y(facing);
    const auto side2 = rotate_y_ccw(facing);
    grid.set_if(x + offset_x(side1), z + offset_z(side1), 0, 2);
    grid.set_if(x + offset_x(side2), z + offset_z(side2), 0, 2);
    grid.set_if(x + offset_x(facing) + offset_x(side1), z + offset_z(facing) + offset_z(side1), 0,
                2);
    grid.set_if(x + offset_x(facing) + offset_x(side2), z + offset_z(facing) + offset_z(side2), 0,
                2);
    grid.set_if(x + offset_x(facing) * 2, z + offset_z(facing) * 2, 0, 2);
    grid.set_if(x + offset_x(side1) * 2, z + offset_z(side1) * 2, 0, 2);
    grid.set_if(x + offset_x(side2) * 2, z + offset_z(side2) * 2, 0, 2);
}

inline bool Grid::clean_edges(SimpleGrid& grid) {
    bool flag = false;

    for (std::int32_t i = 0; i < grid.height(); ++i) {
        for (std::int32_t j = 0; j < grid.width(); ++j) {
            if (grid.get(j, i) != 0) {
                continue;
            }
            std::int32_t k = 0;
            k += is_house(grid, j + 1, i) ? 1 : 0;
            k += is_house(grid, j - 1, i) ? 1 : 0;
            k += is_house(grid, j, i + 1) ? 1 : 0;
            k += is_house(grid, j, i - 1) ? 1 : 0;

            if (k >= 3) {
                grid.set(j, i, 2);
                flag = true;
            } else if (k == 2) {
                std::int32_t l = 0;
                l += is_house(grid, j + 1, i + 1) ? 1 : 0;
                l += is_house(grid, j - 1, i + 1) ? 1 : 0;
                l += is_house(grid, j + 1, i - 1) ? 1 : 0;
                l += is_house(grid, j - 1, i - 1) ? 1 : 0;

                if (l <= 1) {
                    grid.set(j, i, 2);
                    flag = true;
                }
            }
        }
    }

    return flag;
}

inline void Grid::setup_third_floor() {
    std::vector<std::array<std::int32_t, 2>> list;
    auto& rooms = floor_rooms[1];

    for (std::int32_t i = 0; i < third_floor_grid.height(); ++i) {
        for (std::int32_t j = 0; j < third_floor_grid.width(); ++j) {
            const auto k = rooms.get(j, i);
            const auto l = k & kRoomSizeMask;

            if (l == kUnit1x2 && (k & kFlagAccess) == kFlagAccess) {
                list.push_back({j, i});
            }
        }
    }

    if (list.empty()) {
        third_floor_grid.set(0, 0, third_floor_grid.width(), third_floor_grid.height(), 5);
        return;
    }

    const auto pick =
        list[static_cast<std::size_t>(rand_->next_int(static_cast<int>(list.size())))];
    const auto room_x = pick[0];
    const auto room_y = pick[1];
    const auto room_bits = rooms.get(room_x, room_y);
    rooms.set(room_x, room_y, room_bits | kFlagTop);
    const auto direction =
        one_by_two_direction(base_grid, room_x, room_y, 1, room_bits & kRoomIdMask);
    if (!direction.has_value()) {
        // 原版此处对 null 直接 NPE。1x2 房间必有同 id 的水平邻居，正常数据不会走到这里；
        // 真走到这里时按"没有可选方向"分支收尾，保持网格自洽。
        rooms.set(room_x, room_y, room_bits);
        third_floor_grid.set(0, 0, third_floor_grid.width(), third_floor_grid.height(), 5);
        return;
    }
    const auto neighbour_x = room_x + offset_x(*direction);
    const auto neighbour_y = room_y + offset_z(*direction);

    for (std::int32_t j = 0; j < third_floor_grid.height(); ++j) {
        for (std::int32_t k = 0; k < third_floor_grid.width(); ++k) {
            if (!is_house(base_grid, k, j)) {
                third_floor_grid.set(k, j, 5);
            } else if (k == room_x && j == room_y) {
                third_floor_grid.set(k, j, 3);
            } else if (k == neighbour_x && j == neighbour_y) {
                third_floor_grid.set(k, j, 3);
                floor_rooms[2].set(k, j, kFlagCorridor);
            }
        }
    }

    std::vector<Facing> directions;
    for (const auto facing : kHorizontalFacings) {
        if (third_floor_grid.get(neighbour_x + offset_x(facing),
                                 neighbour_y + offset_z(facing)) == 0) {
            directions.push_back(facing);
        }
    }

    if (directions.empty()) {
        third_floor_grid.set(0, 0, third_floor_grid.width(), third_floor_grid.height(), 5);
        rooms.set(room_x, room_y, room_bits);
        return;
    }

    const auto chosen =
        directions[static_cast<std::size_t>(rand_->next_int(static_cast<int>(directions.size())))];
    recursive_corridor(third_floor_grid, neighbour_x + offset_x(chosen),
                       neighbour_y + offset_z(chosen), chosen, 4);

    while (clean_edges(third_floor_grid)) {
    }
}

inline void Grid::identify_rooms(const SimpleGrid& source, SimpleGrid& rooms) {
    std::vector<std::array<std::int32_t, 2>> list;

    for (std::int32_t i = 0; i < source.height(); ++i) {
        for (std::int32_t j = 0; j < source.width(); ++j) {
            if (source.get(j, i) == 2) {
                list.push_back({j, i});
            }
        }
    }

    // Collections.shuffle(List, Random)：ArrayList 走 RandomAccess 分支
    for (std::size_t i = list.size(); i > 1; --i) {
        const auto j = static_cast<std::size_t>(rand_->next_int(static_cast<int>(i)));
        std::swap(list[i - 1], list[j]);
    }

    std::int32_t room_number = 10;

    for (const auto& cell : list) {
        const auto k = cell[0];
        const auto l = cell[1];

        if (rooms.get(k, l) != 0) {
            continue;
        }
        auto x_min = k;
        auto x_max = k;
        auto y_min = l;
        auto y_max = l;
        std::int32_t size = kUnit1x1;

        if (rooms.get(k + 1, l) == 0 && rooms.get(k, l + 1) == 0 && rooms.get(k + 1, l + 1) == 0 &&
            source.get(k + 1, l) == 2 && source.get(k, l + 1) == 2 && source.get(k + 1, l + 1) == 2) {
            x_max = k + 1;
            y_max = l + 1;
            size = kUnit2x2;
        } else if (rooms.get(k - 1, l) == 0 && rooms.get(k, l + 1) == 0 &&
                   rooms.get(k - 1, l + 1) == 0 && source.get(k - 1, l) == 2 &&
                   source.get(k, l + 1) == 2 && source.get(k - 1, l + 1) == 2) {
            x_min = k - 1;
            y_max = l + 1;
            size = kUnit2x2;
        } else if (rooms.get(k - 1, l) == 0 && rooms.get(k, l - 1) == 0 &&
                   rooms.get(k - 1, l - 1) == 0 && source.get(k - 1, l) == 2 &&
                   source.get(k, l - 1) == 2 && source.get(k - 1, l - 1) == 2) {
            x_min = k - 1;
            y_min = l - 1;
            size = kUnit2x2;
        } else if (rooms.get(k + 1, l) == 0 && source.get(k + 1, l) == 2) {
            x_max = k + 1;
            size = kUnit1x2;
        } else if (rooms.get(k, l + 1) == 0 && source.get(k, l + 1) == 2) {
            y_max = l + 1;
            size = kUnit1x2;
        } else if (rooms.get(k - 1, l) == 0 && source.get(k - 1, l) == 2) {
            x_min = k - 1;
            size = kUnit1x2;
        } else if (rooms.get(k, l - 1) == 0 && source.get(k, l - 1) == 2) {
            y_min = l - 1;
            size = kUnit1x2;
        }

        auto door_x = next_boolean(*rand_) ? x_min : x_max;
        auto door_y = next_boolean(*rand_) ? y_min : y_max;
        std::int32_t center = kFlagAccess;

        if (!source.edges_to(door_x, door_y, 1)) {
            door_x = door_x == x_min ? x_max : x_min;
            door_y = door_y == y_min ? y_max : y_min;

            if (!source.edges_to(door_x, door_y, 1)) {
                door_y = door_y == y_min ? y_max : y_min;

                if (!source.edges_to(door_x, door_y, 1)) {
                    door_x = door_x == x_min ? x_max : x_min;
                    door_y = door_y == y_min ? y_max : y_min;

                    if (!source.edges_to(door_x, door_y, 1)) {
                        center = 0;
                        door_x = x_min;
                        door_y = y_min;
                    }
                }
            }
        }

        for (auto y = y_min; y <= y_max; ++y) {
            for (auto x = x_min; x <= x_max; ++x) {
                if (x == door_x && y == door_y) {
                    rooms.set(x, y, kFlagCenter | center | size | room_number);
                } else {
                    rooms.set(x, y, size | room_number);
                }
            }
        }

        ++room_number;
    }
}

// ============================================================================
// RoomCollection（FirstFloor / SecondFloor / ThirdFloor extends SecondFloor）
// ============================================================================

enum class RoomKind : std::uint8_t {
    one_by_one,
    one_by_one_secret,
    one_by_two_side,
    one_by_two_front,
    one_by_two_secret,
    two_by_two,
    two_by_two_secret,
};

// floor: 0 = FirstFloor，1 = SecondFloor，2 = ThirdFloor（继承 SecondFloor）
[[nodiscard]] inline std::string room_template(std::int32_t floor, RoomKind kind, JavaRandom& rand,
                                               bool stairs) {
    const bool first = floor == 0;

    switch (kind) {
        case RoomKind::one_by_one:
            return first ? "1x1_a" + std::to_string(rand.next_int(5) + 1)
                         : "1x1_b" + std::to_string(rand.next_int(4) + 1);
        case RoomKind::one_by_one_secret:
            return "1x1_as" + std::to_string(rand.next_int(4) + 1);
        case RoomKind::one_by_two_side:
            if (first) {
                return "1x2_a" + std::to_string(rand.next_int(9) + 1);
            }
            return stairs ? std::string{"1x2_c_stairs"}
                          : "1x2_c" + std::to_string(rand.next_int(4) + 1);
        case RoomKind::one_by_two_front:
            if (first) {
                return "1x2_b" + std::to_string(rand.next_int(5) + 1);
            }
            return stairs ? std::string{"1x2_d_stairs"}
                          : "1x2_d" + std::to_string(rand.next_int(5) + 1);
        case RoomKind::one_by_two_secret:
            return first ? "1x2_s" + std::to_string(rand.next_int(2) + 1)
                         : "1x2_se" + std::to_string(rand.next_int(1) + 1);
        case RoomKind::two_by_two:
            return first ? "2x2_a" + std::to_string(rand.next_int(4) + 1)
                         : "2x2_b" + std::to_string(rand.next_int(5) + 1);
        case RoomKind::two_by_two_secret:
            return "2x2_s1";
    }
    return {};
}

// ============================================================================
// MansionTemplate / 放置
// ============================================================================

struct Piece {
    std::string name;                                  // 模板相对名（不含 "mansion/"）
    MansionModel model{};
    BlockPos pos{};                                    // templatePosition
    tpl::Rotation rotation{tpl::Rotation::none};
    tpl::Mirror mirror{tpl::Mirror::none};
};

namespace detail {

// StructureComponentTemplate.setBoundingBoxFromTemplate：模板 8 个角在 world 中的 AABB
[[nodiscard]] inline structure::StructureBoundingBox piece_box(const Piece& piece) noexcept {
    auto box = structure::StructureBoundingBox::get_new_bounding_box();
    if (piece.model.tpl == nullptr) {
        return box;
    }
    const auto max_x = piece.model.tpl->size_x - 1;
    const auto max_y = piece.model.tpl->size_y - 1;
    const auto max_z = piece.model.tpl->size_z - 1;
    for (const auto x : {0, max_x}) {
        for (const auto y : {0, max_y}) {
            for (const auto z : {0, max_z}) {
                auto tx = x;
                auto ty = y;
                auto tz = z;
                tpl::transform_pos(tx, ty, tz, piece.mirror, piece.rotation);
                const auto wx = piece.pos.x + tx;
                const auto wy = piece.pos.y + ty;
                const auto wz = piece.pos.z + tz;
                box.min_x = std::min(box.min_x, wx);
                box.min_y = std::min(box.min_y, wy);
                box.min_z = std::min(box.min_z, wz);
                box.max_x = std::max(box.max_x, wx);
                box.max_y = std::max(box.max_y, wy);
                box.max_z = std::max(box.max_z, wz);
            }
        }
    }
    return box;
}

// MansionTemplate.handleDataMarker：箱子按 rotation 定向并挂上战利品表；
// Mage/Warrior 只清空该格（原版还会 spawnEntity，本实现不生成实体）。
inline bool handle_data_marker(BlockTarget& target, JavaRandom& rand, std::string_view function,
                               tpl::Rotation rotation, std::int32_t x, std::int32_t y,
                               std::int32_t z) {
    if (function.starts_with("Chest")) {
        auto facing = Facing::north;  // Blocks.CHEST.getDefaultState() 的默认朝向
        if (function == "ChestWest") {
            facing = rotate_facing(rotation, Facing::west);
        } else if (function == "ChestEast") {
            facing = rotate_facing(rotation, Facing::east);
        } else if (function == "ChestSouth") {
            facing = rotate_facing(rotation, Facing::south);
        } else if (function == "ChestNorth") {
            facing = rotate_facing(rotation, Facing::north);
        }

        // StructureComponent.generateChest：该格已经是箱子就不写、也不消耗 nextLong
        if (block_id(target.get(x, y, z)) == kChestId) {
            return false;
        }
        const auto state = chest_state(facing);
        target.set(x, y, z, state);
        // TileEntityChest.setLootTable(LootTableList.CHESTS_WOODLAND_MANSION, rand.nextLong())
        // （JavaRandom 以 uint64 承载 long 的位模式，落到表种子里保持同一组比特）
        emit_loot_chest(x, y, z, "minecraft:chests/woodland_mansion",
                        static_cast<std::int64_t>(rand.next_long()));
        return true;
    }
    if (function == "Mage" || function == "Warrior") {
        target.set(x, y, z, kStateAir);
        return true;
    }
    return false;
}

}  // namespace detail

// MansionTemplate.addComponentParts：整份模板落盘（含空气、跳过 structure_block），
// 然后再处理数据标记。返回写入的方块数。
[[nodiscard]] inline std::size_t place_piece(BlockTarget& target, const Piece& piece,
                                             JavaRandom& rand,
                                             const structure::StructureBoundingBox& clip) {
    if (piece.model.tpl == nullptr) {
        return 0;
    }
    std::size_t written = 0;
    for (const auto& block : piece.model.tpl->blocks) {
        auto x = block.x;
        auto y = block.y;
        auto z = block.z;
        tpl::transform_pos(x, y, z, piece.mirror, piece.rotation);

        const auto id = static_cast<std::int16_t>(block.state >> 4);
        // PlacementSettings 默认 ignoreStructureBlock = true
        if (tpl::kStructureBlockId >= 0 && id == tpl::kStructureBlockId) {
            continue;
        }
        const auto wx = piece.pos.x + x;
        const auto wy = piece.pos.y + y;
        const auto wz = piece.pos.z + z;
        if (!clip.contains(wx, wy, wz)) {
            continue;
        }
        // replacedBlock == null → 连空气一起写
        target.set(wx, wy, wz, tpl::transform_state(block.state, piece.mirror, piece.rotation));
        ++written;
    }

    if (piece.model.markers != nullptr) {
        for (const auto& marker : *piece.model.markers) {
            auto x = marker.pos.x;
            auto y = marker.pos.y;
            auto z = marker.pos.z;
            tpl::transform_pos(x, y, z, piece.mirror, piece.rotation);
            const auto wx = piece.pos.x + x;
            const auto wy = piece.pos.y + y;
            const auto wz = piece.pos.z + z;
            if (!clip.contains(wx, wy, wz)) {
                continue;
            }
            if (detail::handle_data_marker(target, rand, marker.metadata, piece.rotation, wx, wy,
                                           wz)) {
                ++written;
            }
        }
    }
    return written;
}

// ============================================================================
// Placer（WoodlandMansionPieces.Placer）
// ============================================================================

class Placer {
public:
    Placer(const ModelLookup& lookup, JavaRandom& rand) : lookup_{lookup}, rand_{rand} {}

    void create_mansion(BlockPos origin, tpl::Rotation rotation, Grid& grid);

    [[nodiscard]] const std::vector<Piece>& pieces() const noexcept { return pieces_; }
    [[nodiscard]] bool complete() const noexcept { return missing_.empty(); }
    [[nodiscard]] const std::vector<std::string>& missing() const noexcept { return missing_; }

    // StructureStart.updateBoundingBox：所有组件包围盒的并集
    [[nodiscard]] structure::StructureBoundingBox bounds() const noexcept {
        auto box = structure::StructureBoundingBox::get_new_bounding_box();
        for (const auto& piece : pieces_) {
            box.expand_to(detail::piece_box(piece));
        }
        return box;
    }

    // StructureStart.generateStructure：按组件列表顺序落盘（裁剪盒 = 并集，不会截掉方块）
    [[nodiscard]] std::size_t place(BlockTarget& target, JavaRandom& rand) const {
        if (pieces_.empty()) {
            return 0;
        }
        const auto clip = bounds();
        std::size_t written = 0;
        for (const auto& piece : pieces_) {
            written += place_piece(target, piece, rand, clip);
        }
        return written;
    }

private:
    struct PlacementData {
        BlockPos position{};
        tpl::Rotation rotation{tpl::Rotation::none};
        std::string wall_type{"wall_flat"};
    };

    Piece& add(std::vector<Piece>& out, std::string name, BlockPos pos, tpl::Rotation rotation,
               tpl::Mirror mirror = tpl::Mirror::none);

    void entrance(std::vector<Piece>& out, PlacementData& data);
    void traverse_wall_piece(std::vector<Piece>& out, PlacementData& data);
    void traverse_turn(std::vector<Piece>& out, PlacementData& data);
    void traverse_inner_turn(std::vector<Piece>& out, PlacementData& data);
    void traverse_outer_walls(std::vector<Piece>& out, PlacementData& data, const SimpleGrid& grid,
                              Facing facing, std::int32_t start_i, std::int32_t start_j,
                              std::int32_t end_i, std::int32_t end_j);
    void create_roof(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                     const SimpleGrid& grid, const SimpleGrid* mask);
    void add_room_1x1(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                      std::optional<Facing> door, std::int32_t floor);
    void add_room_1x2(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation, Facing room,
                      Facing door, std::int32_t floor, bool stairs);
    void add_room_2x2(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation, Facing room,
                      Facing door, std::int32_t floor);
    void add_room_2x2_secret(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                             std::int32_t floor);

    ModelLookup lookup_;
    JavaRandom& rand_;
    std::int32_t start_x_{0};
    std::int32_t start_y_{0};
    std::vector<Piece> pieces_;
    std::vector<std::string> missing_;
};

inline Piece& Placer::add(std::vector<Piece>& out, std::string name, BlockPos pos,
                          tpl::Rotation rotation, tpl::Mirror mirror) {
    const auto model = lookup_("mansion/" + name);
    if (!model) {
        if (std::find(missing_.begin(), missing_.end(), name) == missing_.end()) {
            missing_.push_back(name);
        }
    }
    out.push_back(Piece{name, model, pos, rotation, mirror});
    return out.back();
}

inline void Placer::entrance(std::vector<Piece>& out, PlacementData& data) {
    const auto facing = rotate_facing(data.rotation, Facing::west);
    (void)add(out, "entrance", data.position.offset(facing, 9), data.rotation);
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::south), 16);
}

inline void Placer::traverse_wall_piece(std::vector<Piece>& out, PlacementData& data) {
    (void)add(out, data.wall_type,
              data.position.offset(rotate_facing(data.rotation, Facing::east), 7), data.rotation);
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::south), 8);
}

inline void Placer::traverse_turn(std::vector<Piece>& out, PlacementData& data) {
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::south), -1);
    (void)add(out, "wall_corner", data.position, data.rotation);
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::south), -7);
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::west), -6);
    data.rotation = add_rotation(data.rotation, tpl::Rotation::clockwise_90);
}

inline void Placer::traverse_inner_turn(std::vector<Piece>& out, PlacementData& data) {
    (void)out;
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::south), 6);
    data.position = data.position.offset(rotate_facing(data.rotation, Facing::east), 8);
    data.rotation = add_rotation(data.rotation, tpl::Rotation::counterclockwise_90);
}

inline void Placer::traverse_outer_walls(std::vector<Piece>& out, PlacementData& data,
                                         const SimpleGrid& grid, Facing facing,
                                         std::int32_t start_i, std::int32_t start_j,
                                         std::int32_t end_i, std::int32_t end_j) {
    auto i = start_i;
    auto j = start_j;
    auto direction = facing;
    const auto initial = facing;

    while (true) {
        if (!Grid::is_house(grid, i + offset_x(direction), j + offset_z(direction))) {
            traverse_turn(out, data);
            direction = rotate_y(direction);

            if (i != end_i || j != end_j || initial != direction) {
                traverse_wall_piece(out, data);
            }
        } else if (Grid::is_house(grid, i + offset_x(direction), j + offset_z(direction)) &&
                   Grid::is_house(grid,
                                  i + offset_x(direction) + offset_x(rotate_y_ccw(direction)),
                                  j + offset_z(direction) + offset_z(rotate_y_ccw(direction)))) {
            traverse_inner_turn(out, data);
            i += offset_x(direction);
            j += offset_z(direction);
            direction = rotate_y_ccw(direction);
        } else {
            i += offset_x(direction);
            j += offset_z(direction);

            if (i != end_i || j != end_j || initial != direction) {
                traverse_wall_piece(out, data);
            }
        }

        if (i == end_i && j == end_j && initial == direction) {
            break;
        }
    }
}

inline void Placer::create_roof(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                                const SimpleGrid& grid, const SimpleGrid* mask) {
    for (std::int32_t i = 0; i < grid.height(); ++i) {
        for (std::int32_t j = 0; j < grid.width(); ++j) {
            auto base = pos.offset(rotate_facing(rotation, Facing::south),
                                   8 + (i - start_y_) * 8);
            base = base.offset(rotate_facing(rotation, Facing::east), (j - start_x_) * 8);
            const bool covered = mask != nullptr && Grid::is_house(*mask, j, i);

            if (Grid::is_house(grid, j, i) && !covered) {
                (void)add(out, "roof", base.up(3), rotation);

                if (!Grid::is_house(grid, j + 1, i)) {
                    const auto front = base.offset(rotate_facing(rotation, Facing::east), 6);
                    (void)add(out, "roof_front", front, rotation);
                }

                if (!Grid::is_house(grid, j - 1, i)) {
                    auto front = base.offset(rotate_facing(rotation, Facing::east), 0);
                    front = front.offset(rotate_facing(rotation, Facing::south), 7);
                    (void)add(out, "roof_front", front,
                              add_rotation(rotation, tpl::Rotation::clockwise_180));
                }

                if (!Grid::is_house(grid, j, i - 1)) {
                    const auto front = base.offset(rotate_facing(rotation, Facing::west), 1);
                    (void)add(out, "roof_front", front,
                              add_rotation(rotation, tpl::Rotation::counterclockwise_90));
                }

                if (!Grid::is_house(grid, j, i + 1)) {
                    auto front = base.offset(rotate_facing(rotation, Facing::east), 6);
                    front = front.offset(rotate_facing(rotation, Facing::south), 6);
                    (void)add(out, "roof_front", front,
                              add_rotation(rotation, tpl::Rotation::clockwise_90));
                }
            }
        }
    }

    if (mask != nullptr) {
        for (std::int32_t k = 0; k < grid.height(); ++k) {
            for (std::int32_t i1 = 0; i1 < grid.width(); ++i1) {
                auto base = pos.offset(rotate_facing(rotation, Facing::south),
                                       8 + (k - start_y_) * 8);
                base = base.offset(rotate_facing(rotation, Facing::east), (i1 - start_x_) * 8);
                const bool covered = Grid::is_house(*mask, i1, k);

                if (Grid::is_house(grid, i1, k) && covered) {
                    if (!Grid::is_house(grid, i1 + 1, k)) {
                        const auto wall = base.offset(rotate_facing(rotation, Facing::east), 7);
                        (void)add(out, "small_wall", wall, rotation);
                    }

                    if (!Grid::is_house(grid, i1 - 1, k)) {
                        auto wall = base.offset(rotate_facing(rotation, Facing::west), 1);
                        wall = wall.offset(rotate_facing(rotation, Facing::south), 6);
                        (void)add(out, "small_wall", wall,
                                  add_rotation(rotation, tpl::Rotation::clockwise_180));
                    }

                    if (!Grid::is_house(grid, i1, k - 1)) {
                        auto wall = base.offset(rotate_facing(rotation, Facing::west), 0);
                        wall = wall.offset(rotate_facing(rotation, Facing::north), 1);
                        (void)add(out, "small_wall", wall,
                                  add_rotation(rotation, tpl::Rotation::counterclockwise_90));
                    }

                    if (!Grid::is_house(grid, i1, k + 1)) {
                        auto wall = base.offset(rotate_facing(rotation, Facing::east), 6);
                        wall = wall.offset(rotate_facing(rotation, Facing::south), 7);
                        (void)add(out, "small_wall", wall,
                                  add_rotation(rotation, tpl::Rotation::clockwise_90));
                    }

                    if (!Grid::is_house(grid, i1 + 1, k)) {
                        if (!Grid::is_house(grid, i1, k - 1)) {
                            auto corner = base.offset(rotate_facing(rotation, Facing::east), 7);
                            corner = corner.offset(rotate_facing(rotation, Facing::north), 2);
                            (void)add(out, "small_wall_corner", corner, rotation);
                        }

                        if (!Grid::is_house(grid, i1, k + 1)) {
                            auto corner = base.offset(rotate_facing(rotation, Facing::east), 8);
                            corner = corner.offset(rotate_facing(rotation, Facing::south), 7);
                            (void)add(out, "small_wall_corner", corner,
                                      add_rotation(rotation, tpl::Rotation::clockwise_90));
                        }
                    }

                    if (!Grid::is_house(grid, i1 - 1, k)) {
                        if (!Grid::is_house(grid, i1, k - 1)) {
                            auto corner = base.offset(rotate_facing(rotation, Facing::west), 2);
                            corner = corner.offset(rotate_facing(rotation, Facing::north), 1);
                            (void)add(out, "small_wall_corner", corner,
                                      add_rotation(rotation, tpl::Rotation::counterclockwise_90));
                        }

                        if (!Grid::is_house(grid, i1, k + 1)) {
                            auto corner = base.offset(rotate_facing(rotation, Facing::west), 1);
                            corner = corner.offset(rotate_facing(rotation, Facing::south), 8);
                            (void)add(out, "small_wall_corner", corner,
                                      add_rotation(rotation, tpl::Rotation::clockwise_180));
                        }
                    }
                }
            }
        }
    }

    for (std::int32_t l = 0; l < grid.height(); ++l) {
        for (std::int32_t j1 = 0; j1 < grid.width(); ++j1) {
            auto base = pos.offset(rotate_facing(rotation, Facing::south), 8 + (l - start_y_) * 8);
            base = base.offset(rotate_facing(rotation, Facing::east), (j1 - start_x_) * 8);
            const bool covered = mask != nullptr && Grid::is_house(*mask, j1, l);

            if (!Grid::is_house(grid, j1, l) || covered) {
                continue;
            }
            if (!Grid::is_house(grid, j1 + 1, l)) {
                const auto east = base.offset(rotate_facing(rotation, Facing::east), 6);

                if (!Grid::is_house(grid, j1, l + 1)) {
                    const auto corner = east.offset(rotate_facing(rotation, Facing::south), 6);
                    (void)add(out, "roof_corner", corner, rotation);
                } else if (Grid::is_house(grid, j1 + 1, l + 1)) {
                    const auto corner = east.offset(rotate_facing(rotation, Facing::south), 5);
                    (void)add(out, "roof_inner_corner", corner, rotation);
                }

                if (!Grid::is_house(grid, j1, l - 1)) {
                    (void)add(out, "roof_corner", east,
                              add_rotation(rotation, tpl::Rotation::counterclockwise_90));
                } else if (Grid::is_house(grid, j1 + 1, l - 1)) {
                    auto corner = base.offset(rotate_facing(rotation, Facing::east), 9);
                    corner = corner.offset(rotate_facing(rotation, Facing::north), 2);
                    (void)add(out, "roof_inner_corner", corner,
                              add_rotation(rotation, tpl::Rotation::clockwise_90));
                }
            }

            if (!Grid::is_house(grid, j1 - 1, l)) {
                auto west = base.offset(rotate_facing(rotation, Facing::east), 0);
                west = west.offset(rotate_facing(rotation, Facing::south), 0);

                if (!Grid::is_house(grid, j1, l + 1)) {
                    const auto corner = west.offset(rotate_facing(rotation, Facing::south), 6);
                    (void)add(out, "roof_corner", corner,
                              add_rotation(rotation, tpl::Rotation::clockwise_90));
                } else if (Grid::is_house(grid, j1 - 1, l + 1)) {
                    auto corner = west.offset(rotate_facing(rotation, Facing::south), 8);
                    corner = corner.offset(rotate_facing(rotation, Facing::west), 3);
                    (void)add(out, "roof_inner_corner", corner,
                              add_rotation(rotation, tpl::Rotation::counterclockwise_90));
                }

                if (!Grid::is_house(grid, j1, l - 1)) {
                    (void)add(out, "roof_corner", west,
                              add_rotation(rotation, tpl::Rotation::clockwise_180));
                } else if (Grid::is_house(grid, j1 - 1, l - 1)) {
                    const auto corner = west.offset(rotate_facing(rotation, Facing::south), 1);
                    (void)add(out, "roof_inner_corner", corner,
                              add_rotation(rotation, tpl::Rotation::clockwise_180));
                }
            }
        }
    }
}

inline void Placer::add_room_1x1(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                                 std::optional<Facing> door, std::int32_t floor) {
    auto local = tpl::Rotation::none;
    auto name = room_template(floor, RoomKind::one_by_one, rand_, false);

    // 原版 enumfacing1 为 null 时走 else 分支（与 UP 相同：取 secret 模板）
    if (door != Facing::east) {
        if (door == Facing::north) {
            local = add_rotation(local, tpl::Rotation::counterclockwise_90);
        } else if (door == Facing::west) {
            local = add_rotation(local, tpl::Rotation::clockwise_180);
        } else if (door == Facing::south) {
            local = add_rotation(local, tpl::Rotation::clockwise_90);
        } else {
            name = room_template(floor, RoomKind::one_by_one_secret, rand_, false);
        }
    }

    const auto zero = tpl::zero_position_with_transform(1, 0, 0, tpl::Mirror::none, local, 7, 7);
    const auto piece_rotation = add_rotation(local, rotation);
    const auto offset = BlockPos{zero[0], 0, zero[2]}.rotate(rotation);
    (void)add(out, name, BlockPos{pos.x + offset.x, pos.y, pos.z + offset.z}, piece_rotation);
}

inline void Placer::add_room_1x2(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                                 Facing room, Facing door, std::int32_t floor, bool stairs) {
    if (door == Facing::east && room == Facing::south) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  rotation);
    } else if (door == Facing::east && room == Facing::north) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 6);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  rotation, tpl::Mirror::left_right);
    } else if (door == Facing::west && room == Facing::north) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 7);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 6);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_180));
    } else if (door == Facing::west && room == Facing::south) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 7);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  rotation, tpl::Mirror::front_back);
    } else if (door == Facing::south && room == Facing::east) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_90), tpl::Mirror::left_right);
    } else if (door == Facing::south && room == Facing::west) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 7);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_90));
    } else if (door == Facing::north && room == Facing::west) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 7);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 6);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_90), tpl::Mirror::front_back);
    } else if (door == Facing::north && room == Facing::east) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 6);
        (void)add(out, room_template(floor, RoomKind::one_by_two_side, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::counterclockwise_90));
    } else if (door == Facing::south && room == Facing::north) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        anchor = anchor.offset(rotate_facing(rotation, Facing::north), 8);
        (void)add(out, room_template(floor, RoomKind::one_by_two_front, rand_, stairs), anchor,
                  rotation);
    } else if (door == Facing::north && room == Facing::south) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 7);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 14);
        (void)add(out, room_template(floor, RoomKind::one_by_two_front, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_180));
    } else if (door == Facing::west && room == Facing::east) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 15);
        (void)add(out, room_template(floor, RoomKind::one_by_two_front, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_90));
    } else if (door == Facing::east && room == Facing::west) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::west), 7);
        anchor = anchor.offset(rotate_facing(rotation, Facing::south), 6);
        (void)add(out, room_template(floor, RoomKind::one_by_two_front, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::counterclockwise_90));
    } else if (door == Facing::up && room == Facing::east) {
        const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 15);
        (void)add(out, room_template(floor, RoomKind::one_by_two_secret, rand_, stairs), anchor,
                  add_rotation(rotation, tpl::Rotation::clockwise_90));
    } else if (door == Facing::up && room == Facing::south) {
        auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
        anchor = anchor.offset(rotate_facing(rotation, Facing::north), 0);
        (void)add(out, room_template(floor, RoomKind::one_by_two_secret, rand_, stairs), anchor,
                  rotation);
    }
}

inline void Placer::add_room_2x2(std::vector<Piece>& out, BlockPos pos, tpl::Rotation rotation,
                                 Facing room, Facing door, std::int32_t floor) {
    std::int32_t dx = 0;
    std::int32_t dz = 0;
    auto local = rotation;
    auto mirror = tpl::Mirror::none;

    if (door == Facing::east && room == Facing::south) {
        dx = -7;
    } else if (door == Facing::east && room == Facing::north) {
        dx = -7;
        dz = 6;
        mirror = tpl::Mirror::left_right;
    } else if (door == Facing::north && room == Facing::east) {
        dx = 1;
        dz = 14;
        local = add_rotation(rotation, tpl::Rotation::counterclockwise_90);
    } else if (door == Facing::north && room == Facing::west) {
        dx = 7;
        dz = 14;
        local = add_rotation(rotation, tpl::Rotation::counterclockwise_90);
        mirror = tpl::Mirror::left_right;
    } else if (door == Facing::south && room == Facing::west) {
        dx = 7;
        dz = -8;
        local = add_rotation(rotation, tpl::Rotation::clockwise_90);
    } else if (door == Facing::south && room == Facing::east) {
        dx = 1;
        dz = -8;
        local = add_rotation(rotation, tpl::Rotation::clockwise_90);
        mirror = tpl::Mirror::left_right;
    } else if (door == Facing::west && room == Facing::north) {
        dx = 15;
        dz = 6;
        local = add_rotation(rotation, tpl::Rotation::clockwise_180);
    } else if (door == Facing::west && room == Facing::south) {
        dx = 15;
        mirror = tpl::Mirror::front_back;
    }

    auto anchor = pos.offset(rotate_facing(rotation, Facing::east), dx);
    anchor = anchor.offset(rotate_facing(rotation, Facing::south), dz);
    (void)add(out, room_template(floor, RoomKind::two_by_two, rand_, false), anchor, local, mirror);
}

inline void Placer::add_room_2x2_secret(std::vector<Piece>& out, BlockPos pos,
                                        tpl::Rotation rotation, std::int32_t floor) {
    const auto anchor = pos.offset(rotate_facing(rotation, Facing::east), 1);
    (void)add(out, room_template(floor, RoomKind::two_by_two_secret, rand_, false), anchor,
              rotation, tpl::Mirror::none);
}

inline void Placer::create_mansion(BlockPos origin, tpl::Rotation rotation, Grid& grid) {
    pieces_.clear();
    missing_.clear();

    PlacementData data;
    data.position = origin;
    data.rotation = rotation;
    data.wall_type = "wall_flat";
    PlacementData upper;
    entrance(pieces_, data);
    upper.position = data.position.up(8);
    upper.rotation = data.rotation;
    upper.wall_type = "wall_window";

    const auto& base = grid.base_grid;
    const auto& third = grid.third_floor_grid;
    start_x_ = grid.entrance_x + 1;
    start_y_ = grid.entrance_y + 1;
    const auto entrance_i = grid.entrance_x + 1;
    const auto entrance_j = grid.entrance_y;
    traverse_outer_walls(pieces_, data, base, Facing::south, start_x_, start_y_, entrance_i,
                         entrance_j);
    traverse_outer_walls(pieces_, upper, base, Facing::south, start_x_, start_y_, entrance_i,
                         entrance_j);

    PlacementData top;
    top.position = data.position.up(19);
    top.rotation = data.rotation;
    top.wall_type = "wall_window";
    bool found = false;

    for (std::int32_t k = 0; k < third.height() && !found; ++k) {
        for (std::int32_t l = third.width() - 1; l >= 0 && !found; --l) {
            if (Grid::is_house(third, l, k)) {
                top.position =
                    top.position.offset(rotate_facing(rotation, Facing::south),
                                        8 + (k - start_y_) * 8);
                top.position =
                    top.position.offset(rotate_facing(rotation, Facing::east), (l - start_x_) * 8);
                traverse_wall_piece(pieces_, top);
                traverse_outer_walls(pieces_, top, third, Facing::south, l, k, l, k);
                found = true;
            }
        }
    }

    create_roof(pieces_, origin.up(16), rotation, base, &third);
    create_roof(pieces_, origin.up(27), rotation, third, nullptr);

    for (std::int32_t floor = 0; floor < 3; ++floor) {
        const auto floor_origin = origin.up(8 * floor + (floor == 2 ? 3 : 0));
        const auto& rooms = grid.floor_rooms[static_cast<std::size_t>(floor)];
        const auto& shape = floor == 2 ? third : base;
        const std::string carpet_north_south = floor == 0 ? "carpet_south" : "carpet_south_2";
        const std::string carpet_west = floor == 0 ? "carpet_west" : "carpet_west_2";

        for (std::int32_t i1 = 0; i1 < shape.height(); ++i1) {
            for (std::int32_t j1 = 0; j1 < shape.width(); ++j1) {
                if (shape.get(j1, i1) == 1) {
                    auto base_pos = floor_origin.offset(rotate_facing(rotation, Facing::south),
                                                        8 + (i1 - start_y_) * 8);
                    base_pos = base_pos.offset(rotate_facing(rotation, Facing::east),
                                               (j1 - start_x_) * 8);
                    (void)add(pieces_, "corridor_floor", base_pos, rotation);

                    if (shape.get(j1, i1 - 1) == 1 ||
                        (rooms.get(j1, i1 - 1) & kFlagCorridor) == kFlagCorridor) {
                        (void)add(pieces_, "carpet_north",
                                  base_pos.offset(rotate_facing(rotation, Facing::east), 1).up(),
                                  rotation);
                    }

                    if (shape.get(j1 + 1, i1) == 1 ||
                        (rooms.get(j1 + 1, i1) & kFlagCorridor) == kFlagCorridor) {
                        auto carpet = base_pos.offset(rotate_facing(rotation, Facing::south), 1);
                        carpet = carpet.offset(rotate_facing(rotation, Facing::east), 5);
                        (void)add(pieces_, "carpet_east", carpet.up(), rotation);
                    }

                    if (shape.get(j1, i1 + 1) == 1 ||
                        (rooms.get(j1, i1 + 1) & kFlagCorridor) == kFlagCorridor) {
                        auto carpet = base_pos.offset(rotate_facing(rotation, Facing::south), 5);
                        carpet = carpet.offset(rotate_facing(rotation, Facing::west), 1);
                        (void)add(pieces_, carpet_north_south, carpet, rotation);
                    }

                    if (shape.get(j1 - 1, i1) == 1 ||
                        (rooms.get(j1 - 1, i1) & kFlagCorridor) == kFlagCorridor) {
                        auto carpet = base_pos.offset(rotate_facing(rotation, Facing::west), 1);
                        carpet = carpet.offset(rotate_facing(rotation, Facing::north), 1);
                        (void)add(pieces_, carpet_west, carpet, rotation);
                    }
                }
            }
        }

        const std::string wall = floor == 0 ? "indoors_wall" : "indoors_wall_2";
        const std::string door = floor == 0 ? "indoors_door" : "indoors_door_2";
        std::vector<Facing> doors;

        for (std::int32_t k1 = 0; k1 < shape.height(); ++k1) {
            for (std::int32_t l1 = 0; l1 < shape.width(); ++l1) {
                bool has_top = floor == 2 && shape.get(l1, k1) == 3;

                if (shape.get(l1, k1) != 2 && !has_top) {
                    continue;
                }
                const auto bits = rooms.get(l1, k1);
                const auto unit = bits & kRoomSizeMask;
                const auto room_id = bits & kRoomIdMask;
                has_top = has_top && (bits & kFlagCorridor) == kFlagCorridor;
                doors.clear();

                if ((bits & kFlagAccess) == kFlagAccess) {
                    for (const auto facing : kHorizontalFacings) {
                        if (shape.get(l1 + offset_x(facing), k1 + offset_z(facing)) == 1) {
                            doors.push_back(facing);
                        }
                    }
                }

                std::optional<Facing> door_dir;
                if (!doors.empty()) {
                    door_dir = doors[static_cast<std::size_t>(
                        rand_.next_int(static_cast<int>(doors.size())))];
                } else if ((bits & kFlagCenter) == kFlagCenter) {
                    door_dir = Facing::up;
                }

                auto anchor = floor_origin.offset(rotate_facing(rotation, Facing::south),
                                                  8 + (k1 - start_y_) * 8);
                anchor = anchor.offset(rotate_facing(rotation, Facing::east),
                                       -1 + (l1 - start_x_) * 8);

                if (Grid::is_house(shape, l1 - 1, k1) &&
                    !grid.is_room_id(floor, l1 - 1, k1, room_id)) {
                    (void)add(pieces_, door_dir == Facing::west ? door : wall, anchor, rotation);
                }

                if (shape.get(l1 + 1, k1) == 1 && !has_top) {
                    const auto east = anchor.offset(rotate_facing(rotation, Facing::east), 8);
                    (void)add(pieces_, door_dir == Facing::east ? door : wall, east, rotation);
                }

                if (Grid::is_house(shape, l1, k1 + 1) &&
                    !grid.is_room_id(floor, l1, k1 + 1, room_id)) {
                    auto south = anchor.offset(rotate_facing(rotation, Facing::south), 7);
                    south = south.offset(rotate_facing(rotation, Facing::east), 7);
                    (void)add(pieces_, door_dir == Facing::south ? door : wall, south,
                              add_rotation(rotation, tpl::Rotation::clockwise_90));
                }

                if (shape.get(l1, k1 - 1) == 1 && !has_top) {
                    auto north = anchor.offset(rotate_facing(rotation, Facing::north), 1);
                    north = north.offset(rotate_facing(rotation, Facing::east), 7);
                    (void)add(pieces_, door_dir == Facing::north ? door : wall, north,
                              add_rotation(rotation, tpl::Rotation::clockwise_90));
                }

                if (unit == kUnit1x1) {
                    add_room_1x1(pieces_, anchor, rotation, door_dir, floor);
                } else if (unit == kUnit1x2 && door_dir.has_value()) {
                    const auto direction =
                        grid.one_by_two_direction(shape, l1, k1, floor, room_id);
                    const bool stairs = (bits & kFlagTop) == kFlagTop;
                    if (direction.has_value()) {
                        add_room_1x2(pieces_, anchor, rotation, *direction, *door_dir, floor,
                                     stairs);
                    }
                } else if (unit == kUnit2x2 && door_dir.has_value() && *door_dir != Facing::up) {
                    auto side = rotate_y(*door_dir);

                    if (!grid.is_room_id(floor, l1 + offset_x(side), k1 + offset_z(side), room_id)) {
                        side = opposite(side);
                    }

                    add_room_2x2(pieces_, anchor, rotation, side, *door_dir, floor);
                } else if (unit == kUnit2x2 && door_dir == Facing::up) {
                    add_room_2x2_secret(pieces_, anchor, rotation, floor);
                }
            }
        }
    }
}

// ============================================================================
// 入口
// ============================================================================

// WoodlandMansionPieces.generateMansion：先建网格，再放置。
// 返回 false 表示有模板解析失败（缺文件或 TemplateStore 容量不足），此时已写入的部分仍然
// 是确定性的，但整体不完整。
[[nodiscard]] inline bool generate_woodland_mansion(const ModelLookup& lookup, BlockTarget& target,
                                                    JavaRandom& rand, std::int32_t origin_x,
                                                    std::int32_t origin_y,
                                                    std::int32_t origin_z,
                                                    tpl::Rotation rotation) {
    Grid grid{rand};
    Placer placer{lookup, rand};
    placer.create_mansion(BlockPos{origin_x, origin_y, origin_z}, rotation, grid);
    (void)placer.place(target, rand);
    return placer.complete();
}

// WoodlandMansion.Start.create 的 rotation 选择：Rotation.values()[rand.nextInt(4)]
[[nodiscard]] inline bool generate_woodland_mansion(const ModelLookup& lookup, BlockTarget& target,
                                                    JavaRandom& rand, std::int32_t origin_x,
                                                    std::int32_t origin_y,
                                                    std::int32_t origin_z) {
    const auto rotation =
        kRotationValues[static_cast<std::size_t>(rand.next_int(4))];
    return generate_woodland_mansion(lookup, target, rand, origin_x, origin_y, origin_z, rotation);
}

[[nodiscard]] inline bool generate_woodland_mansion(MansionPack& pack, BlockTarget& target,
                                                    JavaRandom& rand, std::int32_t origin_x,
                                                    std::int32_t origin_y,
                                                    std::int32_t origin_z,
                                                    tpl::Rotation rotation) {
    const ModelLookup lookup = [&pack](std::string_view name) { return pack.get(name); };
    return generate_woodland_mansion(lookup, target, rand, origin_x, origin_y, origin_z, rotation);
}

[[nodiscard]] inline bool generate_woodland_mansion(MansionPack& pack, BlockTarget& target,
                                                    JavaRandom& rand, std::int32_t origin_x,
                                                    std::int32_t origin_y,
                                                    std::int32_t origin_z) {
    const ModelLookup lookup = [&pack](std::string_view name) { return pack.get(name); };
    return generate_woodland_mansion(lookup, target, rand, origin_x, origin_y, origin_z);
}

// 任务约定的签名。注意 TemplateStore::kMaxTemplates == 32 < 府邸需要的 73，
// 超出后 store.get() 返回 nullptr，此时返回 false 并且 missing() 里能查到缺哪些模板。
// 需要完整府邸时请用 MansionPack 重载。
[[nodiscard]] inline bool generate_woodland_mansion(TemplateStore& store, BlockTarget& target,
                                                    JavaRandom& rand, std::int32_t origin_x,
                                                    std::int32_t origin_y,
                                                    std::int32_t origin_z) {
    StoreModels models{store};
    const ModelLookup lookup = [&models](std::string_view name) { return models.get(name); };
    return generate_woodland_mansion(lookup, target, rand, origin_x, origin_y, origin_z);
}

// 用 structures 根目录自建 MansionPack（容量不受 32 限制）
[[nodiscard]] inline bool generate_woodland_mansion(const std::filesystem::path& structures_root,
                                                    BlockTarget& target, JavaRandom& rand,
                                                    std::int32_t origin_x, std::int32_t origin_y,
                                                    std::int32_t origin_z,
                                                    tpl::Rotation rotation) {
    MansionPack pack{structures_root};
    return generate_woodland_mansion(pack, target, rand, origin_x, origin_y, origin_z, rotation);
}

[[nodiscard]] inline bool generate_woodland_mansion(const std::filesystem::path& structures_root,
                                                    BlockTarget& target, JavaRandom& rand,
                                                    std::int32_t origin_x, std::int32_t origin_y,
                                                    std::int32_t origin_z) {
    MansionPack pack{structures_root};
    return generate_woodland_mansion(pack, target, rand, origin_x, origin_y, origin_z);
}

}  // namespace mansion
}  // namespace cyane::world::gen

// ============================================================================
// 公开入口（与 gen_mineshaft.hpp / gen_end_city.hpp 一致，直接放在 cyane::world::gen 下）
// ============================================================================

namespace cyane::world::gen {

using mansion::generate_woodland_mansion;
using mansion::MansionModel;
using mansion::MansionPack;
using mansion::ModelLookup;

}  // namespace cyane::world::gen
