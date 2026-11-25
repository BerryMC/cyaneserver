#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_stronghold.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::block_id;
using cyane::world::gen::BlockTarget;
using cyane::world::gen::JavaRandom;
using cyane::world::kStateAir;
using cyane::world::kStateStone;
using cyane::world::state_meta;
namespace stronghold = cyane::world::gen::stronghold;

using Blocks = std::map<std::array<std::int32_t, 3>, std::uint16_t>;

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kStoneBrick = 98 << 4;
constexpr std::uint16_t kStoneBrickMossy = (98 << 4) | 1;
constexpr std::uint16_t kStoneBrickCracked = (98 << 4) | 2;
constexpr std::uint16_t kMonsterEgg = (97 << 4) | 2;
constexpr std::uint16_t kChestWest = (54 << 4) | 4;  // FACING.getIndex() = WEST
constexpr std::uint16_t kMobSpawner = 52 << 4;
constexpr std::uint16_t kIronBars = 101 << 4;
constexpr std::uint16_t kWeb = 30 << 4;
constexpr std::uint16_t kBookshelf = 47 << 4;
constexpr std::uint16_t kPlanks = 5 << 4;
constexpr std::uint16_t kIronDoorSouth = (71 << 4) | 1;          // FACING = SOUTH
constexpr std::uint16_t kIronDoorWest = (71 << 4) | 2;           // FACING = WEST
constexpr std::uint16_t kIronDoorUpperMirrored = (71 << 4) | 9;  // 上半 + HINGE=RIGHT
constexpr std::uint16_t kStoneButtonSouth = (77 << 4) | 3;
constexpr std::uint16_t kStoneButtonNorth = (77 << 4) | 4;
constexpr std::uint16_t kStoneButtonEast = (77 << 4) | 1;
constexpr std::uint16_t kLadderWest = (65 << 4) | 4;
constexpr std::uint16_t kStoneBrickStairsSouth = (109 << 4) | 2;
constexpr std::uint16_t kFlowingLava = 11 << 4;
constexpr std::uint16_t kEndPortalFrame = 120 << 4;

// 用 std::map 支撑 BlockTarget；未写过的坐标按 terrain（默认石头）返回
struct FakeWorld {
    Blocks blocks;
    std::uint16_t terrain{kStateStone};

    [[nodiscard]] BlockTarget target() {
        return BlockTarget{
            .get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                const auto it = blocks.find({x, y, z});
                return it == blocks.end() ? terrain : it->second;
            },
            .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                blocks[{x, y, z}] = state;
            }};
    }

    [[nodiscard]] std::uint16_t at(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto it = blocks.find({x, y, z});
        return it == blocks.end() ? terrain : it->second;
    }

    [[nodiscard]] std::size_t count_id(std::uint16_t id) const {
        std::size_t total = 0;
        for (const auto& [pos, value] : blocks) {
            (void)pos;
            if (block_id(value) == id) {
                ++total;
            }
        }
        return total;
    }

    [[nodiscard]] std::size_t count_state(std::uint16_t state) const {
        std::size_t total = 0;
        for (const auto& [pos, value] : blocks) {
            (void)pos;
            if (value == state) {
                ++total;
            }
        }
        return total;
    }
};

constexpr std::int32_t kOriginX = 0;
constexpr std::int32_t kOriginY = 40;
constexpr std::int32_t kOriginZ = 0;
constexpr std::uint64_t kSeed = 2024;

}  // namespace

// 埋在地下（四周全是石头）的要塞：外壳只覆盖原有方块、内部掏空、随机石砖 meta。
// 断言的都是种子 2024、起始零件最小角 (0,40,0) 下的确定坐标。
CYANE_TEST(stronghold_layout_from_origin) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(target, rand, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{50885});

    // 起始零件（Stairs2，朝向 SOUTH）：外壳石砖 + 内部挖空
    CYANE_CHECK_EQ(world.at(0, 40, 0), kStoneBrick);
    CYANE_CHECK_EQ(world.at(1, 40, 0), kStoneBrickCracked);
    CYANE_CHECK_EQ(world.at(0, 41, 1), kStoneBrickMossy);
    CYANE_CHECK_EQ(world.at(2, 41, 2), kStateAir);
    CYANE_CHECK_EQ(world.at(2, 42, 2), kStateAir);

    // 石砖 meta 分布（Stones.selectBlocks：20% 裂 / 30% 苔 / 5% 蠹虫 / 45% 默认）
    CYANE_CHECK_EQ(world.count_state(kStoneBrick), std::size_t{14583});
    CYANE_CHECK_EQ(world.count_state(kStoneBrickMossy), std::size_t{8185});
    CYANE_CHECK_EQ(world.count_state(kStoneBrickCracked), std::size_t{5450});
    CYANE_CHECK_EQ(world.count_state(kMonsterEgg), std::size_t{1442});
    CYANE_CHECK_EQ(world.count_state((98 << 4) | 3), std::size_t{0});

    // 末地传送门房间：12 个框架 + 刷怪笼 + 铁栏杆（框架朝向随零件朝向旋转过）
    CYANE_CHECK_EQ(world.count_id(120), std::size_t{12});
    CYANE_CHECK_EQ(world.at(7, 47, 41), (120 << 4) | 3);
    CYANE_CHECK_EQ(world.at(5, 47, 42), kMobSpawner);
    CYANE_CHECK_EQ(world.at(2, 47, 37), kIronBars);

    // 箱子 / 蜘蛛网 / 梯子 / 楼梯 / 门
    CYANE_CHECK_EQ(world.count_id(54), std::size_t{8});
    CYANE_CHECK_EQ(world.at(25, 42, 1), kChestWest);
    CYANE_CHECK_EQ(world.at(49, 30, 4), kWeb);
    CYANE_CHECK_EQ(world.at(61, 29, 12), kLadderWest);
    CYANE_CHECK_EQ(world.count_id(101), std::size_t{454});
    CYANE_CHECK_EQ(world.count_id(30), std::size_t{51});
    CYANE_CHECK_EQ(world.count_id(67), std::size_t{90});
    CYANE_CHECK_EQ(world.count_id(71) + world.count_id(64), std::size_t{190});

    // 没有全眼 → 不生成末地传送门方块
    CYANE_CHECK_EQ(world.count_id(119), std::size_t{0});
}

// 同一颗种子两次生成必须逐方块一致
CYANE_TEST(stronghold_same_seed_is_deterministic) {
    FakeWorld first;
    auto first_target = first.target();
    JavaRandom first_rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(first_target, first_rand, kOriginX, kOriginY,
                                                       kOriginZ));

    FakeWorld second;
    auto second_target = second.target();
    JavaRandom second_rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(second_target, second_rand, kOriginX,
                                                       kOriginY, kOriginZ));

    CYANE_CHECK_EQ(first.blocks.size(), second.blocks.size());
    CYANE_CHECK(first.blocks == second.blocks);

    // 换种子必须得到不同的结构
    FakeWorld other;
    auto other_target = other.target();
    JavaRandom other_rand{kSeed + 1};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(other_target, other_rand, kOriginX,
                                                       kOriginY, kOriginZ));
    CYANE_CHECK(first.blocks != other.blocks);
}

// prepareStructurePieces / canAddStructurePieces 的权重表与实例上限
CYANE_TEST(stronghold_weight_limits) {
    JavaRandom rand{kSeed};
    const auto layout = stronghold::build_stronghold_layout(rand, kOriginX, kOriginY, kOriginZ);
    CYANE_CHECK(layout.portal_room.has_value());
    CYANE_CHECK(!layout.pieces.empty());
    CYANE_CHECK(layout.box.contains(kOriginX, kOriginY, kOriginZ));

    std::map<int, std::size_t> kinds;
    for (const auto& piece : layout.pieces) {
        ++kinds[static_cast<int>(piece.kind)];
    }
    const auto count = [&](stronghold::Kind kind) {
        const auto it = kinds.find(static_cast<int>(kind));
        return it == kinds.end() ? std::size_t{0} : it->second;
    };

    // 上限必须被遵守：Prison 5 / RoomCrossing 6 / Crossing 4 / ChestCorridor 4 / Library 2 / Portal 1
    CYANE_CHECK_EQ(count(stronghold::Kind::prison), std::size_t{5});
    CYANE_CHECK_EQ(count(stronghold::Kind::room_crossing), std::size_t{6});
    CYANE_CHECK_EQ(count(stronghold::Kind::chest_corridor), std::size_t{4});
    CYANE_CHECK_EQ(count(stronghold::Kind::library), std::size_t{2});
    CYANE_CHECK_EQ(count(stronghold::Kind::portal_room), std::size_t{1});
    // 起始零件是 Stairs2（Stairs，source=true）；Crossing 会多出一个由 strongComponentType 强制的
    CYANE_CHECK_EQ(count(stronghold::Kind::stairs), std::size_t{6});
    CYANE_CHECK_EQ(count(stronghold::Kind::crossing), std::size_t{5});
    CYANE_CHECK_EQ(count(stronghold::Kind::stairs_straight), std::size_t{5});
    // 无上限的零件：Straight / LeftTurn / RightTurn / Corridor
    CYANE_CHECK(count(stronghold::Kind::straight) > 0);
    CYANE_CHECK(count(stronghold::Kind::left_turn) > 0);
    CYANE_CHECK(count(stronghold::Kind::right_turn) > 0);
    CYANE_CHECK(count(stronghold::Kind::corridor) > 0);
    CYANE_CHECK_EQ(layout.pieces.size(), std::size_t{263});
    // 所有零件都在 generateAndAddPiece 的 51 层深度与 canStrongholdGoDeeper 的 y 下限内
    for (const auto& piece : layout.pieces) {
        CYANE_CHECK(piece.component_type <= 51);
        CYANE_CHECK(piece.box.min_y > 10);
    }
}

// 单个 Straight（coordBaseMode = SOUTH：坐标恒等映射 + Mirror.LEFT_RIGHT）
// 门/按钮的 meta 必须跟着镜像走，这是 StructureComponent.setBlockState 的语义。
CYANE_TEST(stronghold_piece_door_states_follow_orientation) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{7};
    auto piece = stronghold::make_base(stronghold::Kind::straight, 0, stronghold::Facing::south,
                                       stronghold::Box{0, 40, 0, 4, 44, 6});
    piece.entry_door = stronghold::Door::iron_door;
    piece.clip = stronghold::compute_clip(piece);
    CYANE_CHECK(stronghold::straight_parts(target, piece, rand));

    // 入口铁门：getDefaultState() 的 FACING = NORTH → meta 3；镜像后 FACING = SOUTH → meta 1
    CYANE_CHECK_EQ(world.at(2, 41, 0), kIronDoorSouth);
    CYANE_CHECK_EQ(world.at(2, 42, 0), kIronDoorUpperMirrored);
    // 按钮：NORTH(4) 镜像成 SOUTH(3)，SOUTH(3) 镜像成 NORTH(4)；
    // 后者落在局部 z = -1，位于零件包围盒之外，但仍在原版区块盒内
    CYANE_CHECK_EQ(world.at(3, 42, 1), kStoneButtonSouth);
    CYANE_CHECK_EQ(world.at(3, 42, -1), kStoneButtonNorth);
    // 门框石砖 + 背面出口（placeDoor OPENING）掏空 + 内腔掏空
    CYANE_CHECK(block_id(world.at(1, 41, 0)) == 98);
    CYANE_CHECK_EQ(world.at(2, 41, 6), kStateAir);
    CYANE_CHECK_EQ(world.at(2, 42, 6), kStateAir);
    CYANE_CHECK_EQ(world.at(2, 41, 3), kStateAir);

    // 同样的零件换成 coordBaseMode = WEST：镜像 + 顺时针 90°
    FakeWorld mirrored;
    auto mirrored_target = mirrored.target();
    JavaRandom mirrored_rand{7};
    auto piece2 = stronghold::make_base(stronghold::Kind::straight, 0, stronghold::Facing::west,
                                        stronghold::Box{0, 40, 0, 4, 44, 6});
    piece2.entry_door = stronghold::Door::iron_door;
    piece2.clip = stronghold::compute_clip(piece2);
    CYANE_CHECK(stronghold::straight_parts(mirrored_target, piece2, mirrored_rand));
    // WEST 的坐标映射是反射：局部 (2,1,0) → 世界 (max_x - 0, 41, min_z + 2) = (4,41,2)
    // NORTH 门 → 镜像 SOUTH → 旋转 90° WEST → meta 2
    CYANE_CHECK_EQ(mirrored.at(4, 41, 2), kIronDoorWest);
    // 按钮局部 (3,2,-1)（基础朝向 SOUTH）→ 世界 (max_x+1, 42, min_z+3) = (5,42,3)
    // SOUTH → 镜像 NORTH → 旋转 EAST → meta 1
    CYANE_CHECK_EQ(mirrored.at(5, 42, 3), kStoneButtonEast);
}

// Prison：4 扇固定 FACING = WEST 的铁门（镜像不改东西朝向）+ 铁栏杆隔间
CYANE_TEST(stronghold_prison_piece_states) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{11};
    auto piece = stronghold::make_base(stronghold::Kind::prison, 0, stronghold::Facing::south,
                                       stronghold::Box{0, 40, 0, 8, 44, 10});
    piece.entry_door = stronghold::Door::iron_door;
    piece.clip = stronghold::compute_clip(piece);
    CYANE_CHECK(stronghold::prison_parts(target, piece, rand));

    // 入口门（placeDoor IRON_DOOR）：NORTH → 镜像 SOUTH
    CYANE_CHECK_EQ(world.at(2, 41, 0), kIronDoorSouth);
    // 牢房门固定 FACING = WEST，LEFT_RIGHT 镜像不改变东西朝向；上半的门 HINGE 翻转
    CYANE_CHECK_EQ(world.at(4, 41, 2), kIronDoorWest);
    CYANE_CHECK_EQ(world.at(4, 42, 2), kIronDoorUpperMirrored);
    CYANE_CHECK_EQ(world.at(4, 41, 8), kIronDoorWest);
    CYANE_CHECK_EQ(world.at(4, 42, 8), kIronDoorUpperMirrored);
    // 栏杆隔断
    CYANE_CHECK_EQ(world.at(4, 41, 4), kIronBars);
    CYANE_CHECK_EQ(world.at(4, 43, 6), kIronBars);
    CYANE_CHECK_EQ(world.at(5, 42, 5), kIronBars);
    CYANE_CHECK_EQ(world.at(4, 43, 2), kIronBars);
    // 后墙开口（fillWithBlocks AIR）；外墙仍是石砖
    CYANE_CHECK_EQ(world.at(2, 42, 10), kStateAir);
    CYANE_CHECK(block_id(world.at(8, 40, 10)) == 98);
}

// PortalRoom：末地传送门框架（朝向随朝向旋转）、台阶、岩浆、刷怪笼、铁栏杆；
// 只有 12 只眼全亮才铺末地传送门方块。
CYANE_TEST(stronghold_portal_room_piece) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{99};
    const auto box = stronghold::ctb(0, 40, 0, -4, -1, 0, 11, 8, 16, stronghold::Facing::south);
    auto piece = stronghold::make_base(stronghold::Kind::portal_room, 0, stronghold::Facing::south,
                                       box);
    piece.clip = stronghold::compute_clip(piece);
    CYANE_CHECK(stronghold::portal_room_parts(target, piece, rand, piece.box));

    CYANE_CHECK(piece.has_spawner);
    // 局部 (5,3,6) → 世界 (1,42,6)
    CYANE_CHECK_EQ(world.at(1, 42, 6), kMobSpawner);
    // 局部 (1,1,1)..(1,1,3) 与 (4,1,9)..(6,1,11) 是岩浆
    CYANE_CHECK_EQ(world.at(-3, 40, 1), kFlowingLava);
    CYANE_CHECK_EQ(world.at(-3, 40, 3), kFlowingLava);
    CYANE_CHECK_EQ(world.at(0, 40, 9), kFlowingLava);
    CYANE_CHECK_EQ(world.at(1, 40, 10), kFlowingLava);
    CYANE_CHECK_EQ(world.at(2, 40, 11), kFlowingLava);
    // 局部 (0,3,3) 铁栏杆：世界 (-4,42,3)
    CYANE_CHECK_EQ(world.at(-4, 42, 3), kIronBars);
    // 局部 (4,1,4) 石砖楼梯：FACING = NORTH，SOUTH 朝向的镜像把它翻成 SOUTH（meta 2）
    CYANE_CHECK_EQ(world.at(0, 40, 4), kStoneBrickStairsSouth);
    // GRATES 门：局部 (5,1,0) 空气 + 两侧铁栏杆
    CYANE_CHECK_EQ(world.at(1, 40, 0), kStateAir);
    CYANE_CHECK_EQ(world.at(0, 40, 0), kIronBars);
    CYANE_CHECK_EQ(world.at(2, 40, 0), kIronBars);
    // 12 个末地传送门框架（EYE 位由 nextFloat() > 0.9 决定）
    std::size_t frames = 0;
    std::size_t eyes = 0;
    for (const auto& [pos, value] : world.blocks) {
        (void)pos;
        if (block_id(value) == 120) {
            ++frames;
            if ((state_meta(value) & 4) != 0) {
                ++eyes;
            }
        }
    }
    CYANE_CHECK_EQ(frames, std::size_t{12});
    CYANE_CHECK(eyes <= 12);
    // 局部 (4,3,8) 框架：FACING = NORTH 镜像成 SOUTH → 水平序号 0
    CYANE_CHECK_EQ(world.at(0, 42, 8) & ~std::uint16_t{4}, kEndPortalFrame);
    // 12 只眼全亮才铺 9 块传送门，否则一块都没有
    CYANE_CHECK_EQ(world.count_id(119), eyes == 12 ? std::size_t{9} : std::size_t{0});
}

// Library：木板/书架交替的隔断、火把、梯子、蛛网、箱子
CYANE_TEST(stronghold_library_piece) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{123};
    const auto box = stronghold::ctb(0, 40, 0, -4, -1, 0, 14, 11, 15, stronghold::Facing::south);
    auto piece = stronghold::make_base(stronghold::Kind::library, 0, stronghold::Facing::south, box);
    piece.entry_door = stronghold::Door::opening;
    piece.tall = box.get_y_size() > 6;
    CYANE_CHECK(piece.tall);
    piece.clip = stronghold::compute_clip(piece);
    CYANE_CHECK(stronghold::library_parts(target, piece, rand, piece.box));

    // 局部 (1,1,1) 木板（(l-1)%4==0 的立柱），(1,1,2) 书架
    CYANE_CHECK_EQ(world.at(-3, 40, 1), kPlanks);
    CYANE_CHECK_EQ(world.at(-3, 40, 2), kBookshelf);
    CYANE_CHECK_EQ(world.at(8, 40, 2), kBookshelf);
    // 局部 (3,1,3)..(4,3,3) 书架排
    CYANE_CHECK_EQ(world.at(-1, 42, 3), kBookshelf);
    // 局部 (10,1,13) 梯子 FACING = SOUTH → 镜像成 NORTH（meta 2）
    CYANE_CHECK_EQ(world.at(6, 40, 13), (65 << 4) | 2);
    CYANE_CHECK_EQ(world.at(6, 46, 13), (65 << 4) | 2);
    // 两个箱子（tall 房间在 (12,8,1) 还有一个）
    CYANE_CHECK_EQ(world.count_id(54), std::size_t{2});
    CYANE_CHECK(world.count_id(30) > 0);  // generateMaybeBox 铺的蛛网
}

// MapGenStronghold 的完整路径：重掷到有传送门房间，再压到海平面 - 10 以下
CYANE_TEST(stronghold_at_chunk_relocates_and_has_portal_room) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{424242};
    auto layout = stronghold::build_stronghold_layout_at_chunk(rand, 3, -2);
    CYANE_CHECK(layout.portal_room.has_value());
    CYANE_CHECK(!layout.pieces.empty());
    // markAvailableHeight(seaLevel=63, margin=10) → maxY <= 53 且不低于自身高度
    CYANE_CHECK(layout.box.max_y <= 53);
    CYANE_CHECK(layout.box.max_y >= layout.box.get_y_size() + 1);
    // 起始零件落在 (chunkX<<4)+2, 64, (chunkZ<<4)+2 附近（搬移之后高度会变）
    const auto& start = layout.pieces.front();
    CYANE_CHECK_EQ(start.box.min_x, (3 << 4) + 2);
    CYANE_CHECK_EQ(start.box.min_z, ((-2) << 4) + 2);
    CYANE_CHECK(start.box.get_y_size() == 11);

    const std::size_t placed = stronghold::place_stronghold(target, layout, rand);
    CYANE_CHECK_EQ(placed, layout.pieces.size());
    CYANE_CHECK(world.count_id(98) + world.count_id(97) > 1000);
    CYANE_CHECK_EQ(world.count_id(120), std::size_t{12});
    CYANE_CHECK_EQ(world.count_id(52), std::size_t{1});
    CYANE_CHECK(world.count_id(67) > 0);
}

// 全露天（target 全是空气）时外壳不写：alwaysReplace=true 只覆盖原有方块
CYANE_TEST(stronghold_shell_skips_air_terrain) {
    FakeWorld air_world;
    air_world.terrain = kStateAir;
    auto air_target = air_world.target();
    JavaRandom air_rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(air_target, air_rand, kOriginX, kOriginY,
                                                       kOriginZ));

    FakeWorld stone_world;
    auto stone_target = stone_world.target();
    JavaRandom stone_rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_stronghold(stone_target, stone_rand, kOriginX, kOriginY,
                                                       kOriginZ));

    // 空气地形里外壳（alwaysReplace=true）整片不写，只剩 PortalRoom 那种
    // alwaysReplace=false 的填充与 placeDoor 的显式石砖
    CYANE_CHECK(air_world.count_id(98) * 4 < stone_world.count_id(98));
    CYANE_CHECK(air_world.blocks.size() * 3 < stone_world.blocks.size());
    CYANE_CHECK(stone_world.count_id(98) > 20000);
}
