#include "test_framework.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_village.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::block_id;
using cyane::world::kStateAir;
using cyane::world::kStateCobblestone;
using cyane::world::kStateGrass;
using cyane::world::kStateSandstone;
using cyane::world::kStateStone;
using cyane::world::kStateWater;
using cyane::world::state_meta;
using cyane::world::gen::JavaRandom;
using namespace cyane::world::gen::village;

// 用 std::map 支撑 BlockTarget。未写过的坐标回落到「预置地形」：
// y < 63 石头、y == 63 草方块、其余空气——等价于一块 63 格高的平地。
// 这样 writes() 就只统计结构真正写入的方块数。
struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;

    [[nodiscard]] cyane::world::gen::BlockTarget target() {
        return {.get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                    return at(x, y, z);
                },
                .set = [this](std::int32_t x, std::int32_t y, std::int32_t z,
                              std::uint16_t state) { blocks[{x, y, z}] = state; }};
    }

    [[nodiscard]] std::uint16_t at(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto it = blocks.find({x, y, z});
        if (it != blocks.end()) {
            return it->second;
        }
        if (y < 63) {
            return kStateStone;
        }
        if (y == 63) {
            return kStateGrass;
        }
        return kStateAir;
    }

    [[nodiscard]] std::size_t writes() const { return blocks.size(); }
};

// 固定原点 = 区块 (8, 10) 的 (chunkX<<4)+2 / 64 / (chunkZ<<4)+2
constexpr std::int32_t kChunkX = 8;
constexpr std::int32_t kChunkZ = 10;
constexpr std::int32_t kOriginX = (kChunkX << 4) + 2;
constexpr std::int32_t kOriginY = 64;
constexpr std::int32_t kOriginZ = (kChunkZ << 4) + 2;
constexpr std::uint64_t kSeed = 1234;

// 方块状态常量直接复用 gen_village.hpp 里的定义（kStateCobblestone / kFlowingWater /
// kFenceOak / kLogOak / kPlanksOak / kGlassPane / kBookshelf / kFarmland / kTorchNorth /
// kOakDoorLower / kOakDoorUpper / kChest / kGrassPathId / kChestId ...）

// 在固定原点生成一座平原村庄（种子固定）
struct Placed {
    FakeWorld world;
    Layout layout;
    std::size_t placed{0};
};

[[nodiscard]] Placed place_plains_village(std::uint64_t seed) {
    Placed result;
    auto target = result.world.target();
    JavaRandom rand(seed);
    result.layout = build_layout_at(rand, kOriginX, kOriginY, kOriginZ, 0, /*biome_id=*/1);
    result.placed = place_village(target, result.layout, rand);
    return result;
}

[[nodiscard]] const Piece* find_kind(const Layout& layout, Kind kind) {
    for (const auto& piece : layout.pieces) {
        if (piece.kind == kind) {
            return &piece;
        }
    }
    return nullptr;
}

[[nodiscard]] std::uint16_t at_local(const FakeWorld& world, const Piece& piece, std::int32_t x,
                                     std::int32_t y, std::int32_t z) {
    return world.at(world_x(piece, x, z), world_y(piece, y), world_z(piece, x, z));
}

}  // namespace

// MapGenVillage.Start：水井盒子固定在 (origin)..(origin+5, 78, +5)，1 个 Start + 若干路/房
CYANE_TEST(village_layout_components) {
    JavaRandom rand(kSeed);
    const auto layout = build_layout(rand, kChunkX, kChunkZ, 0, 1);

    CYANE_CHECK(layout.pieces.size() >= 4);
    CYANE_CHECK(layout.pieces.front().kind == Kind::well);

    const auto& well = layout.pieces.front();
    CYANE_CHECK_EQ(well.box.min_x, kOriginX);
    CYANE_CHECK_EQ(well.box.min_y, 64);
    CYANE_CHECK_EQ(well.box.min_z, kOriginZ);
    CYANE_CHECK_EQ(well.box.max_x, kOriginX + 5);
    CYANE_CHECK_EQ(well.box.max_y, 78);
    CYANE_CHECK_EQ(well.box.max_z, kOriginZ + 5);
    CYANE_CHECK(well.component_type == 0);

    std::size_t roads = 0;
    std::size_t houses = 0;
    std::size_t torches = 0;
    bool well_once = true;
    for (const auto& piece : layout.pieces) {
        switch (piece.kind) {
        case Kind::well:
            if (&piece != &layout.pieces.front()) {
                well_once = false;
            }
            break;
        case Kind::path:
            ++roads;
            break;
        case Kind::torch:
            ++torches;
            break;
        default:
            ++houses;
            break;
        }
        // 生长期的两条硬约束：组件深度 <= 50、横向半径 <= 112
        CYANE_CHECK(piece.component_type <= 50);
        CYANE_CHECK(iabs(piece.box.min_x - well.box.min_x) <= 112);
        CYANE_CHECK(iabs(piece.box.min_z - well.box.min_z) <= 112);
    }
    CYANE_CHECK(well_once);
    CYANE_CHECK(torches >= 1);
    CYANE_CHECK(roads >= 4);  // 水井四个方向各引一条路
    CYANE_CHECK(houses >= 2);

    // StructureStart.updateBoundingBox 是所有组件盒子的并集
    CYANE_CHECK(layout.box.min_x <= well.box.min_x);
    CYANE_CHECK(layout.box.min_z <= well.box.min_z);
    CYANE_CHECK(layout.box.max_y >= well.box.max_y);
    CYANE_CHECK(layout.structure_type == StructureType::normal);
}

// 水井：4x4 圆石井底 + 内部流动水 + 顶部圆石盖 + 四角栅栏柱
CYANE_TEST(village_well_blocks) {
    const auto result = place_plains_village(kSeed);
    const auto& world = result.world;
    const auto& well = result.layout.pieces.front();

    CYANE_CHECK(result.placed == result.layout.pieces.size());
    CYANE_CHECK(world.writes() > 0);
    CYANE_CHECK_EQ(well.average_ground_lvl, 64);

    std::int32_t floor_bad = 0;
    for (std::int32_t x = 1; x <= 4; ++x) {
        for (std::int32_t z = 1; z <= 4; ++z) {
            if (at_local(world, well, x, 0, z) != kStateCobblestone) {
                ++floor_bad;
            }
        }
    }
    CYANE_CHECK_EQ(floor_bad, 0);

    CYANE_CHECK_EQ(at_local(world, well, 2, 1, 2), kFlowingWater);
    CYANE_CHECK_EQ(at_local(world, well, 3, 11, 3), kFlowingWater);
    CYANE_CHECK_EQ(at_local(world, well, 1, 15, 1), kStateCobblestone);
    CYANE_CHECK_EQ(at_local(world, well, 1, 13, 1), kFenceOak);
    CYANE_CHECK_EQ(at_local(world, well, 4, 14, 4), kFenceOak);
    // 井壁：局部 (0, ·, ·) 压在 6x6 盒子外沿，是未改动的石头
    CYANE_CHECK_EQ(at_local(world, well, 0, 1, 1), kStateStone);
}

// 房屋：House4Garden 的圆石地板/原木檐/火把，House1 的木门与书架
CYANE_TEST(village_house_blocks) {
    const auto result = place_plains_village(kSeed);
    const auto& world = result.world;

    const auto* garden = find_kind(result.layout, Kind::house4_garden);
    CYANE_CHECK(garden != nullptr);
    if (garden != nullptr) {
        std::int32_t floor_bad = 0;
        for (std::int32_t x = 0; x <= 4; ++x) {
            for (std::int32_t z = 0; z <= 4; ++z) {
                if (at_local(world, *garden, x, 0, z) != kStateCobblestone) {
                    ++floor_bad;
                }
            }
        }
        CYANE_CHECK_EQ(floor_bad, 0);
        CYANE_CHECK_EQ(at_local(world, *garden, 0, 4, 0), kLogOak);
        CYANE_CHECK_EQ(at_local(world, *garden, 1, 1, 0), kPlanksOak);
        CYANE_CHECK_EQ(at_local(world, *garden, 0, 2, 2), kGlassPane);
        CYANE_CHECK_EQ(at_local(world, *garden, 2, 3, 1), kTorchNorth);
        CYANE_CHECK_EQ(garden->average_ground_lvl, 64);
    }

    const auto* house1 = find_kind(result.layout, Kind::house1);
    CYANE_CHECK(house1 != nullptr);
    if (house1 != nullptr) {
        CYANE_CHECK_EQ(at_local(world, *house1, 1, 1, 0), kOakDoorLower);
        CYANE_CHECK_EQ(at_local(world, *house1, 1, 2, 0), kOakDoorUpper);
        CYANE_CHECK_EQ(at_local(world, *house1, 1, 3, 4), kBookshelf);
        CYANE_CHECK_EQ(at_local(world, *house1, 7, 3, 4), kBookshelf);
        CYANE_CHECK_EQ(at_local(world, *house1, 0, 2, 1), kPlanksOak);
        CYANE_CHECK_EQ(at_local(world, *house1, 1, 2, 5), kPlanksOak);
        CYANE_CHECK_EQ(at_local(world, *house1, 0, 0, 1), kStateCobblestone);
    }

    // 铁匠铺的箱子：generateChest 消耗一次 nextLong
    std::int32_t chests = 0;
    for (const auto& [pos, state] : world.blocks) {
        if (block_id(state) == kChestId) {
            ++chests;
            CYANE_CHECK_EQ(state, kChest);
        }
    }
    CYANE_CHECK_EQ(chests, 1);
}

// 农田（耕地 + 水渠 + 作物）与道路（草径）
CYANE_TEST(village_field_and_path_blocks) {
    const auto result = place_plains_village(kSeed);
    const auto& world = result.world;

    const auto* field = find_kind(result.layout, Kind::field1);
    CYANE_CHECK(field != nullptr);
    if (field != nullptr) {
        CYANE_CHECK_EQ(at_local(world, *field, 1, 0, 1), kFarmland);
        CYANE_CHECK_EQ(at_local(world, *field, 3, 0, 1), kStateWater);
        CYANE_CHECK_EQ(at_local(world, *field, 0, 0, 0), kLogOak);
        // 作物：方块 id 等于 crop_a，meta 落在 [maxAge/3, maxAge]
        const auto crop = at_local(world, *field, 1, 1, 1);
        const auto max_age = crop_max_age(field->crop_a);
        CYANE_CHECK_EQ(block_id(crop), field->crop_a);
        CYANE_CHECK(static_cast<std::int32_t>(state_meta(crop)) >= max_age / 3);
        CYANE_CHECK(static_cast<std::int32_t>(state_meta(crop)) <= max_age);
    }

    const auto* path = find_kind(result.layout, Kind::path);
    CYANE_CHECK(path != nullptr);
    if (path != nullptr) {
        std::size_t columns = 0;
        std::size_t grass_path = 0;
        for (std::int32_t x = path->box.min_x; x <= path->box.max_x; ++x) {
            for (std::int32_t z = path->box.min_z; z <= path->box.max_z; ++z) {
                ++columns;
                if (block_id(world.at(x, 63, z)) == kGrassPathId) {
                    ++grass_path;
                }
            }
        }
        CYANE_CHECK(columns > 0);
        // 少数列会被临街房门前的草方块覆盖（原版同样如此）
        CYANE_CHECK(grass_path + 16 >= columns);
        CYANE_CHECK(grass_path > 0);
    }
}

// 同种子两次生成完全一致；换种子结果不同
CYANE_TEST(village_same_seed_is_deterministic) {
    const auto first = place_plains_village(kSeed);
    const auto second = place_plains_village(kSeed);
    const auto other = place_plains_village(kSeed + 1);

    CYANE_CHECK_EQ(first.layout.pieces.size(), second.layout.pieces.size());
    CYANE_CHECK_EQ(first.world.writes(), second.world.writes());
    CYANE_CHECK(first.world.blocks == second.world.blocks);
    CYANE_CHECK(first.world.blocks != other.world.blocks);

    CYANE_CHECK(first.layout.box.min_x == second.layout.box.min_x);
    CYANE_CHECK(first.layout.box.max_z == second.layout.box.max_z);
    std::size_t same_kind = 0;
    for (std::size_t i = 0; i < first.layout.pieces.size(); ++i) {
        if (first.layout.pieces[i].kind == second.layout.pieces[i].kind) {
            ++same_kind;
        }
    }
    CYANE_CHECK_EQ(same_kind, first.layout.pieces.size());
}

// 沙漠变体：getBiomeSpecificBlockState 把圆石换砂岩、木板换平滑砂岩
CYANE_TEST(village_desert_variant) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand(kSeed);
    auto layout = build_layout_at(rand, kOriginX, kOriginY, kOriginZ, 0, /*biome_id=*/2);
    const auto placed = place_village(target, layout, rand);
    CYANE_CHECK(placed > 0);
    CYANE_CHECK(layout.structure_type == StructureType::desert);

    const auto& well = layout.pieces.front();
    CYANE_CHECK_EQ(at_local(world, well, 1, 0, 1), kStateSandstone);
    CYANE_CHECK_EQ(at_local(world, well, 1, 15, 1), kStateSandstone);

    const auto* garden = find_kind(layout, Kind::house4_garden);
    CYANE_CHECK(garden != nullptr);
    if (garden != nullptr) {
        CYANE_CHECK_EQ(at_local(world, *garden, 0, 0, 0), kStateSandstone);
        CYANE_CHECK_EQ(at_local(world, *garden, 0, 4, 0), kStateSandstone);
        CYANE_CHECK_EQ(at_local(world, *garden, 0, 1, 1), kSandstoneSmooth);
    }
}

// MapGenVillage.canSpawnStructureAtCoords：32 区块网格 + 群系过滤
CYANE_TEST(village_spawn_grid) {
    constexpr std::uint64_t world_seed = 424242;
    std::int32_t hits = 0;
    for (std::int32_t chunk_x = 0; chunk_x < 64; ++chunk_x) {
        for (std::int32_t chunk_z = 0; chunk_z < 64; ++chunk_z) {
            if (!can_spawn_structure_at_coords(chunk_x, chunk_z, world_seed, 1)) {
                continue;
            }
            ++hits;
            // 候选点落在每个 32x32 网格单元的前 32-8=24 格里
            CYANE_CHECK(chunk_x % 32 <= 23);
            CYANE_CHECK(chunk_z % 32 <= 23);
            // 非村庄群系一律否决
            CYANE_CHECK(!can_spawn_structure_at_coords(chunk_x, chunk_z, world_seed, 3));
        }
    }
    // 64x64 区块 = 2x2 个网格单元，每个单元恰好一个候选点
    CYANE_CHECK_EQ(hits, 4);
}

// 铁匠铺的战利品箱：generateChest 挂 minecraft:chests/village_blacksmith，
// 种子取一次 nextLong（House2.addComponentParts 在放箱子之前不消耗随机数，
// 所以这次 nextLong 就是本组件的第一次取数）
CYANE_TEST(village_blacksmith_chest_loot) {
    JavaRandom rand(kSeed);
    const auto layout = build_layout(rand, kChunkX, kChunkZ, 0, 1);
    const auto* house2 = find_kind(layout, Kind::house2);
    CYANE_CHECK(house2 != nullptr);
    if (house2 == nullptr) {
        return;
    }

    FakeWorld world;
    auto target = world.target();
    Piece piece = *house2;  // 副本：单独再跑一遍 addComponentParts
    piece.has_made_chest = false;
    piece.average_ground_lvl = -1;

    struct Chest {
        std::int32_t x;
        std::int32_t y;
        std::int32_t z;
        std::string table;
        std::int64_t seed;
    };
    std::vector<Chest> chests;
    cyane::world::gen::LootChestFn sink = [&chests](std::int32_t x, std::int32_t y,
                                                   std::int32_t z, std::string_view table,
                                                   std::int64_t seed) {
        chests.push_back(Chest{x, y, z, std::string(table), seed});
    };

    JavaRandom part_rand{9876};
    JavaRandom expected{9876};
    {
        cyane::world::gen::LootSinkScope scope{&sink};
        add_house2_parts(target, piece, part_rand);
    }

    CYANE_CHECK_EQ(chests.size(), std::size_t{1});
    if (chests.size() != 1) {
        return;
    }
    const auto& chest = chests.front();
    CYANE_CHECK_EQ(chest.table, std::string("minecraft:chests/village_blacksmith"));
    // 种子 = rand.nextLong()，且只消耗这一次
    CYANE_CHECK_EQ(static_cast<std::uint64_t>(chest.seed), expected.next_long());
    CYANE_CHECK(std::bit_cast<std::uint64_t>(part_rand) ==
                std::bit_cast<std::uint64_t>(expected));

    // 箱子方块落在组件局部 (5,1,5)，登记坐标与之一致
    const auto chest_x = world_x(piece, 5, 5);
    const auto chest_y = world_y(piece, 1);
    const auto chest_z = world_z(piece, 5, 5);
    CYANE_CHECK_EQ(chest.x, chest_x);
    CYANE_CHECK_EQ(chest.y, chest_y);
    CYANE_CHECK_EQ(chest.z, chest_z);
    CYANE_CHECK_EQ(block_id(world.at(chest_x, chest_y, chest_z)), kChestId);
    CYANE_CHECK(piece.has_made_chest);

    // 整座村庄只有这一口箱子
    const auto result = place_plains_village(kSeed);
    std::int32_t chest_blocks = 0;
    for (const auto& [pos, state] : result.world.blocks) {
        if (block_id(state) == kChestId) {
            ++chest_blocks;
        }
    }
    CYANE_CHECK_EQ(chest_blocks, 1);
}
