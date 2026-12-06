#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string_view>
#include <utility>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_fossil.hpp"  // TemplateStore
#include "cyane/world/gen_target.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure.hpp"
#include "cyane/world/structure_seed.hpp"
#include "cyane/world/template_place.hpp"

namespace cyane::world::gen {
namespace end_city {

// MapGenEndCity：citySpacing / minCitySeparation / 结构盐
inline constexpr std::int32_t kCitySpacing = 20;
inline constexpr std::int32_t kMinCitySeparation = 11;
inline constexpr std::int32_t kEndCitySalt = 10387313;
// StructureEndCityPieces.recursiveChildren 与 HOUSE_TOWER_GENERATOR 的深度上限
inline constexpr std::int32_t kMaxDepth = 8;
// TOWER_GENERATOR 里 "depth == 7 就收塔顶、否则转 fat tower" 的特判
inline constexpr std::int32_t kFatTowerDepth = 7;

// java.util.Random.nextInt()（无 bound）。JavaRandom 只公开了带 bound 的 next_int，
// 这里按它唯一的 uint64 状态位复现 next(32)，再用 next_int(1) 精确推进一格。
[[nodiscard]] inline std::int32_t java_next_int(JavaRandom& rand) {
    static_assert(sizeof(JavaRandom) == sizeof(std::uint64_t),
                  "JavaRandom 必须只有一个 uint64 状态");
    const auto state =
        (std::bit_cast<std::uint64_t>(rand) * 0x5DEECE66DULL + 0xBULL) & ((1ULL << 48) - 1);
    (void)rand.next_int(1);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(state >> 16));
}

// java.util.Random.nextBoolean() = next(1) != 0；bound=2 走 2 的幂分支，取的正是最高位
[[nodiscard]] inline bool next_boolean(JavaRandom& rand) {
    return rand.next_int(2) != 0;
}

// Rotation.add：Rotation.values() 的序数相加 mod 4（NONE, CW90, CW180, CCW90）
[[nodiscard]] constexpr tpl::Rotation add_rotation(tpl::Rotation first,
                                                   tpl::Rotation second) noexcept {
    const auto sum = static_cast<std::uint8_t>(first) + static_cast<std::uint8_t>(second);
    return static_cast<tpl::Rotation>(static_cast<std::uint8_t>(sum % 4));
}

// StructureEndCityPieces 用到的模板（TemplateManager 的 "endcity/" + pieceName）
enum class Kind : std::uint8_t {
    base_floor,
    base_roof,
    second_floor,
    second_floor_2,
    second_roof,
    third_floor,
    third_floor_c,
    third_roof,
    tower_base,
    tower_piece,
    tower_top,
    bridge_end,
    bridge_piece,
    bridge_steep_stairs,
    bridge_gentle_stairs,
    ship,
    fat_tower_base,
    fat_tower_middle,
    fat_tower_top,
    count,
};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(Kind::count)> kKindPaths{
    // 顺序必须与 Kind 一致
    "endcity/base_floor",
    "endcity/base_roof",
    "endcity/second_floor",
    "endcity/second_floor_2",
    "endcity/second_roof",
    "endcity/third_floor",
    "endcity/third_floor_c",
    "endcity/third_roof",
    "endcity/tower_base",
    "endcity/tower_piece",
    "endcity/tower_top",
    "endcity/bridge_end",
    "endcity/bridge_piece",
    "endcity/bridge_steep_stairs",
    "endcity/bridge_gentle_stairs",
    "endcity/ship",
    "endcity/fat_tower_base",
    "endcity/fat_tower_middle",
    "endcity/fat_tower_top",
};

[[nodiscard]] constexpr std::size_t kind_index(Kind kind) noexcept {
    return static_cast<std::size_t>(kind);
}

// TOWER_BRIDGES / FAT_TOWER_BRIDGES 的 (Rotation, BlockPos) 元组
struct Bridge {
    tpl::Rotation rotation;
    std::array<std::int32_t, 3> offset;
};

inline constexpr std::array<Bridge, 4> kTowerBridges{{
    {tpl::Rotation::none, {1, -1, 0}},
    {tpl::Rotation::clockwise_90, {6, -1, 1}},
    {tpl::Rotation::counterclockwise_90, {0, -1, 5}},
    {tpl::Rotation::clockwise_180, {5, -1, 6}},
}};

inline constexpr std::array<Bridge, 4> kFatTowerBridges{{
    {tpl::Rotation::none, {4, -1, 0}},
    {tpl::Rotation::clockwise_90, {12, -1, 4}},
    {tpl::Rotation::counterclockwise_90, {0, -1, 8}},
    {tpl::Rotation::clockwise_180, {8, -1, 12}},
}};

// StructureEndCityPieces.CityTemplate 的数据成员（kind 对应原版的 pieceName）
struct Piece {
    Kind kind{Kind::base_floor};
    const tpl::StructureTemplate* model{nullptr};
    std::array<std::int32_t, 3> pos{};  // templatePosition
    tpl::Rotation rotation{tpl::Rotation::none};
    bool overwrite{false};
    structure::StructureBoundingBox box{};
    std::int32_t component_type{0};
};

// StructureComponentTemplate.setBoundingBoxFromTemplate（mirror = NONE）：
// 尺寸按朝向变换后取 (0,0,0)..(sx, sy-1, sz)，再按朝向偏移并平移到 templatePosition。
[[nodiscard]] inline structure::StructureBoundingBox template_box(
    const tpl::StructureTemplate& model, std::array<std::int32_t, 3> pos,
    tpl::Rotation rotation) noexcept {
    auto size_x = model.size_x;
    auto size_z = model.size_z;
    tpl::transformed_size(size_x, size_z, rotation);
    structure::StructureBoundingBox box{0, 0, 0, size_x, model.size_y - 1, size_z};
    switch (rotation) {
        case tpl::Rotation::clockwise_90:
            box.offset(-size_x, 0, 0);
            break;
        case tpl::Rotation::counterclockwise_90:
            box.offset(0, 0, -size_z);
            break;
        case tpl::Rotation::clockwise_180:
            box.offset(-size_x, 0, -size_z);
            break;
        case tpl::Rotation::none:
            break;
    }
    box.offset(pos[0], pos[1], pos[2]);
    return box;
}

// Template.calculateConnectedPos(parentSettings, local, childSettings, ORIGIN)：
// 第二个参数是 BlockPos.ORIGIN，任何旋转/镜像都把它映回原点，所以只剩父侧一次变换。
[[nodiscard]] inline std::array<std::int32_t, 3> connected_offset(
    tpl::Rotation rotation, std::array<std::int32_t, 3> local) noexcept {
    tpl::transform_pos(local[0], local[1], local[2], tpl::Mirror::none, rotation);
    return local;
}

// LootTableList.CHESTS_END_CITY_TREASURE：末地城里唯一的战利品表
// （StructureEndCityPieces.CityTemplate.handleDataMarker 的 "Chest" 分支）
inline constexpr std::string_view kTableTreasure = "minecraft:chests/end_city_treasure";
// 模板里的箱子状态带朝向 meta，按方块 id 比较
inline constexpr std::uint16_t kChestBlockId = block_id(kStateChest);

// StructureComponentTemplate.addComponentParts：把整份模板按放置设置写进目标，再处理数据标记。
// OVERWRITE 模式（replacedBlock == null）连模板里的空气一起写（用于清空内部）；
// INSERT 模式（replacedBlock == AIR）跳过空气。structure_block 永不落地——包括承载
// Sentry / Elytra 标记的那些格，本生成器不生成实体。
// "Chest" 标记的处理（handleDataMarker）：标记正下方一格是模板里的箱子方块，给它挂上
// 掉落表 + 一次 nextLong 种子。1.12.2 的 19 份 endcity 模板里 Chest 标记与箱子方块严格
// 一一对应（ship 2、fat_tower_top 2、third_floor_c 1），而 tpl::StructureTemplate 不保留
// 数据标记，故这里直接按「模板里的箱子方块」识别，落点与原版逐格一致。
[[nodiscard]] inline std::size_t place_piece(BlockTarget& target, const Piece& piece,
                                            JavaRandom& rand) {
    std::size_t written = 0;
    for (const auto& block : piece.model->blocks) {
        auto x = block.x;
        auto y = block.y;
        auto z = block.z;
        tpl::transform_pos(x, y, z, tpl::Mirror::none, piece.rotation);
        const auto id = static_cast<std::int16_t>(block.state >> 4);
        if (tpl::kStructureBlockId >= 0 && id == tpl::kStructureBlockId) {
            continue;
        }
        if (!piece.overwrite && block.state == kStateAir) {
            continue;
        }
        const auto state = tpl::transform_state(block.state, tpl::Mirror::none, piece.rotation);
        const auto wx = piece.pos[0] + x;
        const auto wy = piece.pos[1] + y;
        const auto wz = piece.pos[2] + z;
        target.set(wx, wy, wz, state);
        ++written;
        if (block_id(block.state) == kChestBlockId) {
            emit_loot_chest(wx, wy, wz, kTableTreasure,
                            static_cast<std::int64_t>(rand.next_long()));
        }
    }
    return written;
}

enum class GeneratorKind : std::uint8_t { house_tower, tower, tower_bridge, fat_tower };

// StructureEndCityPieces 的组件构建器（对应 IGenerator 的四个匿名类 + Start.create）
class Builder {
public:
    // 一次性预载 19 份模板：任何一份缺失都在生成开始前失败，不消耗随机数、不写方块。
    // 注意 TemplateStore::kMaxTemplates == 32，调用方需保证已加载数 + 19 不超过上限。
    Builder(TemplateStore& store, JavaRandom& rand) : rand_(rand) {
        for (std::size_t i = 0; i < kKindPaths.size(); ++i) {
            models_[i] = store.get(kKindPaths[i]);
            ready_ = ready_ && models_[i] != nullptr;
        }
    }

    [[nodiscard]] bool ready() const noexcept { return ready_; }
    [[nodiscard]] const std::deque<Piece>& pieces() const noexcept { return pieces_; }

    // StructureEndCityPieces.startHouseTower：固定四层塔身，然后交给 TOWER_GENERATOR
    [[nodiscard]] bool start(std::int32_t origin_x, std::int32_t origin_y, std::int32_t origin_z,
                             tpl::Rotation rotation) {
        if (!ready_) {
            return false;
        }
        // 原版每次 new Start 都是干净状态；这里允许同一个 Builder 反复使用
        pieces_.clear();
        ship_created_ = false;

        Piece* piece = &add_root({origin_x, origin_y, origin_z}, Kind::base_floor, rotation, true);
        piece = &add_piece(pieces_, *piece, {-1, 0, -1}, Kind::second_floor, rotation, false);
        piece = &add_piece(pieces_, *piece, {-1, 4, -1}, Kind::third_floor, rotation, false);
        piece = &add_piece(pieces_, *piece, {-1, 8, -1}, Kind::third_roof, rotation, true);
        (void)recursive_children(GeneratorKind::tower, 1, *piece, {}, pieces_);
        return true;
    }

    // StructureStart.generateStructure：按组件列表顺序逐块落盘（战利品种子取自同一个 rand）
    [[nodiscard]] std::size_t place(BlockTarget& target) const {
        std::size_t written = 0;
        for (const auto& piece : pieces_) {
            written += place_piece(target, piece, rand_);
        }
        return written;
    }

    // StructureStart.updateBoundingBox
    [[nodiscard]] structure::StructureBoundingBox bounds() const noexcept {
        auto box = structure::StructureBoundingBox::get_new_bounding_box();
        for (const auto& piece : pieces_) {
            box.expand_to(piece.box);
        }
        return box;
    }

private:
    // 首块（startHouseTower 的 base_floor）直接以锚点为 templatePosition
    [[nodiscard]] Piece& add_root(std::array<std::int32_t, 3> pos, Kind kind,
                                  tpl::Rotation rotation, bool overwrite) {
        const auto& model = *models_[kind_index(kind)];
        pieces_.push_back(
            Piece{kind, &model, pos, rotation, overwrite, template_box(model, pos, rotation), 0});
        return pieces_.back();
    }

    // StructureEndCityPieces.addPiece：子锚点 = 父 templatePosition + 父朝向下的局部偏移
    [[nodiscard]] Piece& add_piece(std::deque<Piece>& out, const Piece& parent,
                                   std::array<std::int32_t, 3> local, Kind kind,
                                   tpl::Rotation rotation, bool overwrite) {
        const auto offset = connected_offset(parent.rotation, local);
        const auto pos = std::array<std::int32_t, 3>{parent.pos[0] + offset[0],
                                                     parent.pos[1] + offset[1],
                                                     parent.pos[2] + offset[2]};
        const auto& model = *models_[kind_index(kind)];
        out.push_back(
            Piece{kind, &model, pos, rotation, overwrite, template_box(model, pos, rotation), 0});
        return out.back();
    }

    // StructureComponent.findIntersecting：列表里第一个与给定包围盒相交的组件
    [[nodiscard]] static const Piece* find_intersecting(
        const std::deque<Piece>& list, const structure::StructureBoundingBox& box) noexcept {
        for (const auto& piece : list) {
            if (piece.box.intersects(box)) {
                return &piece;
            }
        }
        return nullptr;
    }

    // StructureEndCityPieces.recursiveChildren：整批生成 → 整批签发 componentType →
    // 与 enclosing（调用方传进来的那张 list）做重叠判定 → 通过才并入。
    // generate() 内部再递归时传的是当前 batch：原版的局部 list 变量遮蔽了参数同名变量，
    // 所以深层调用只与「本批已生成的组件」比较，而不是全局组件表。
    [[nodiscard]] bool recursive_children(GeneratorKind generator, std::int32_t depth,
                                          const Piece& parent, std::array<std::int32_t, 3> pos,
                                          std::deque<Piece>& enclosing) {
        if (depth > kMaxDepth) {
            return false;
        }
        std::deque<Piece> batch;
        if (!generate(generator, depth, parent, pos, batch)) {
            return false;
        }
        const auto type = java_next_int(rand_);
        bool rejected = false;
        for (auto& piece : batch) {
            piece.component_type = type;
            const auto* existing = find_intersecting(enclosing, piece.box);
            if (existing != nullptr && existing->component_type != parent.component_type) {
                rejected = true;
                break;
            }
        }
        if (rejected) {
            return false;
        }
        for (auto& piece : batch) {
            enclosing.push_back(std::move(piece));
        }
        return true;
    }

    [[nodiscard]] bool generate(GeneratorKind generator, std::int32_t depth, const Piece& parent,
                                std::array<std::int32_t, 3> pos, std::deque<Piece>& out) {
        switch (generator) {
            case GeneratorKind::house_tower:
                return house_tower(depth, parent, pos, out);
            case GeneratorKind::tower:
                return tower(depth, parent, out);
            case GeneratorKind::tower_bridge:
                return tower_bridge(depth, parent, out);
            case GeneratorKind::fat_tower:
                return fat_tower(depth, parent, out);
        }
        return false;
    }

    // HOUSE_TOWER_GENERATOR
    [[nodiscard]] bool house_tower(std::int32_t depth, const Piece& parent,
                                   std::array<std::int32_t, 3> pos, std::deque<Piece>& out) {
        if (depth > kMaxDepth) {
            return false;
        }
        const auto rotation = parent.rotation;
        Piece* piece = &add_piece(out, parent, pos, Kind::base_floor, rotation, true);
        const auto choice = rand_.next_int(3);
        if (choice == 0) {
            (void)add_piece(out, *piece, {-1, 4, -1}, Kind::base_roof, rotation, true);
        } else if (choice == 1) {
            piece = &add_piece(out, *piece, {-1, 0, -1}, Kind::second_floor_2, rotation, false);
            piece = &add_piece(out, *piece, {-1, 8, -1}, Kind::second_roof, rotation, false);
            (void)recursive_children(GeneratorKind::tower, depth + 1, *piece, {}, out);
        } else if (choice == 2) {
            piece = &add_piece(out, *piece, {-1, 0, -1}, Kind::second_floor_2, rotation, false);
            piece = &add_piece(out, *piece, {-1, 4, -1}, Kind::third_floor_c, rotation, false);
            piece = &add_piece(out, *piece, {-1, 8, -1}, Kind::third_roof, rotation, true);
            (void)recursive_children(GeneratorKind::tower, depth + 1, *piece, {}, out);
        }
        return true;
    }

    // TOWER_GENERATOR（pos 参数在原版里未被使用）
    [[nodiscard]] bool tower(std::int32_t depth, const Piece& parent, std::deque<Piece>& out) {
        const auto rotation = parent.rotation;
        const auto offset_x = 3 + rand_.next_int(2);
        const auto offset_z = 3 + rand_.next_int(2);
        Piece* piece =
            &add_piece(out, parent, {offset_x, -3, offset_z}, Kind::tower_base, rotation, true);
        piece = &add_piece(out, *piece, {0, 7, 0}, Kind::tower_piece, rotation, true);

        Piece* bridge_from = rand_.next_int(3) == 0 ? piece : nullptr;
        const auto floors = 1 + rand_.next_int(3);
        for (std::int32_t j = 0; j < floors; ++j) {
            piece = &add_piece(out, *piece, {0, 4, 0}, Kind::tower_piece, rotation, true);
            if (j < floors - 1 && next_boolean(rand_)) {
                bridge_from = piece;
            }
        }

        if (bridge_from != nullptr) {
            for (const auto& bridge : kTowerBridges) {
                if (!next_boolean(rand_)) {
                    continue;
                }
                Piece* end = &add_piece(out, *bridge_from, bridge.offset, Kind::bridge_end,
                                        add_rotation(rotation, bridge.rotation), true);
                (void)recursive_children(GeneratorKind::tower_bridge, depth + 1, *end, {}, out);
            }
            (void)add_piece(out, *piece, {-1, 4, -1}, Kind::tower_top, rotation, true);
        } else {
            if (depth != kFatTowerDepth) {
                return recursive_children(GeneratorKind::fat_tower, depth + 1, *piece, {}, out);
            }
            (void)add_piece(out, *piece, {-1, 4, -1}, Kind::tower_top, rotation, true);
        }
        return true;
    }

    // TOWER_BRIDGE_GENERATOR（shipCreated 是它的实例字段，init() 在 startHouseTower 里复位）
    [[nodiscard]] bool tower_bridge(std::int32_t depth, const Piece& parent,
                                    std::deque<Piece>& out) {
        const auto rotation = parent.rotation;
        const auto segments = rand_.next_int(4) + 1;
        Piece* piece = &add_piece(out, parent, {0, 0, -4}, Kind::bridge_piece, rotation, true);
        piece->component_type = -1;
        std::int32_t drop = 0;
        for (std::int32_t k = 0; k < segments; ++k) {
            if (next_boolean(rand_)) {
                piece = &add_piece(out, *piece, {0, drop, -4}, Kind::bridge_piece, rotation, true);
                drop = 0;
            } else {
                if (next_boolean(rand_)) {
                    piece = &add_piece(out, *piece, {0, drop, -4}, Kind::bridge_steep_stairs,
                                       rotation, true);
                } else {
                    piece = &add_piece(out, *piece, {0, drop, -8}, Kind::bridge_gentle_stairs,
                                       rotation, true);
                }
                drop = 4;
            }
        }

        // 10 - depth 恒 >= 2（深度上限 8 由 recursive_children 把住）
        if (!ship_created_ && rand_.next_int(10 - depth) == 0) {
            const auto ship_x = -8 + rand_.next_int(8);
            const auto ship_z = -70 + rand_.next_int(10);
            (void)add_piece(out, *piece, {ship_x, drop, ship_z}, Kind::ship, rotation, true);
            ship_created_ = true;
        } else if (!recursive_children(GeneratorKind::house_tower, depth + 1, *piece,
                                       {-3, drop + 1, -11}, out)) {
            return false;
        }

        piece = &add_piece(out, *piece, {4, drop, 0}, Kind::bridge_end,
                           add_rotation(rotation, tpl::Rotation::clockwise_180), true);
        piece->component_type = -1;
        return true;
    }

    // FAT_TOWER_GENERATOR
    [[nodiscard]] bool fat_tower(std::int32_t depth, const Piece& parent, std::deque<Piece>& out) {
        const auto rotation = parent.rotation;
        Piece* piece = &add_piece(out, parent, {-3, 4, -3}, Kind::fat_tower_base, rotation, true);
        piece = &add_piece(out, *piece, {0, 4, 0}, Kind::fat_tower_middle, rotation, true);

        for (std::int32_t i = 0; i < 2 && rand_.next_int(3) != 0; ++i) {
            piece = &add_piece(out, *piece, {0, 8, 0}, Kind::fat_tower_middle, rotation, true);
            for (const auto& bridge : kFatTowerBridges) {
                if (!next_boolean(rand_)) {
                    continue;
                }
                Piece* end = &add_piece(out, *piece, bridge.offset, Kind::bridge_end,
                                        add_rotation(rotation, bridge.rotation), true);
                (void)recursive_children(GeneratorKind::tower_bridge, depth + 1, *end, {}, out);
            }
        }

        (void)add_piece(out, *piece, {-2, 8, -2}, Kind::fat_tower_top, rotation, true);
        return true;
    }

    JavaRandom& rand_;
    std::array<const tpl::StructureTemplate*, static_cast<std::size_t>(Kind::count)> models_{};
    std::deque<Piece> pieces_;  // StructureStart.components
    bool ready_{true};
    bool ship_created_{false};  // TOWER_BRIDGE_GENERATOR.shipCreated
};

// MapGenEndCity.Start.create 的朝向：new Random(chunkX + chunkZ * 10387313)（int 回绕后转 long）
[[nodiscard]] inline tpl::Rotation rotation_for_chunk(std::int32_t chunk_x,
                                                      std::int32_t chunk_z) {
    const auto mixed = static_cast<std::uint32_t>(static_cast<std::uint32_t>(chunk_x) +
                                                  static_cast<std::uint32_t>(chunk_z) *
                                                      static_cast<std::uint32_t>(kEndCitySalt));
    JavaRandom rand{static_cast<std::uint64_t>(
        static_cast<std::int64_t>(static_cast<std::int32_t>(mixed)))};
    return gen::detail::kRotations[static_cast<std::size_t>(rand.next_int(4))];
}

// MapGenEndCity.canSpawnStructureAtCoords 的网格部分（岛屿判定与 y >= 60 属于末地地形生成器）。
// 每个 20×20 区块恰好一个起始区块，偏移取 (nextInt(9) + nextInt(9)) / 2。
[[nodiscard]] inline bool is_start(std::uint64_t world_seed, std::int32_t chunk_x,
                                   std::int32_t chunk_z) {
    const auto original_x = chunk_x;
    const auto original_z = chunk_z;
    if (chunk_x < 0) {
        chunk_x -= kCitySpacing - 1;
    }
    if (chunk_z < 0) {
        chunk_z -= kCitySpacing - 1;
    }
    auto k = chunk_x / kCitySpacing;
    auto l = chunk_z / kCitySpacing;

    JavaRandom rand{0};
    structure::set_structure_seed(rand, static_cast<std::int64_t>(world_seed), k, l, kEndCitySalt);

    k *= kCitySpacing;
    l *= kCitySpacing;
    k += (rand.next_int(9) + rand.next_int(9)) / 2;
    l += (rand.next_int(9) + rand.next_int(9)) / 2;
    return original_x == k && original_z == l;
}

}  // namespace end_city

// StructureEndCityPieces.startHouseTower + StructureStart.generateStructure。
// origin 是 MapGenEndCity.Start 的锚点 (chunkX*16+8, getYPosForStructure, chunkZ*16+8)，
// 朝向由该锚点反推的区块坐标决定（与原版 new Random(chunkX + chunkZ*10387313) 一致）。
inline bool generate_end_city(TemplateStore& store, BlockTarget& target, JavaRandom& rand,
                              std::int32_t origin_x, std::int32_t origin_y,
                              std::int32_t origin_z) {
    const auto chunk_x = (origin_x - 8) / 16;
    const auto chunk_z = (origin_z - 8) / 16;
    end_city::Builder builder{store, rand};
    if (!builder.start(origin_x, origin_y, origin_z,
                       end_city::rotation_for_chunk(chunk_x, chunk_z))) {
        return false;
    }
    (void)builder.place(target);
    return true;
}

}  // namespace cyane::world::gen
