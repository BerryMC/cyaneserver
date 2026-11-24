#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_nether_fortress.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::block_id;
using cyane::world::kStateAir;
namespace nf = cyane::world::gen::nether_fortress;

// 用 std::map 支撑 BlockTarget 的读写；未写过的坐标按空气处理
struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;

    [[nodiscard]] cyane::world::gen::BlockTarget target() {
        return cyane::world::gen::BlockTarget{
            .get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                const auto it = blocks.find({x, y, z});
                return it == blocks.end() ? kStateAir : it->second;
            },
            .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                blocks[{x, y, z}] = state;
            }};
    }

    [[nodiscard]] std::uint16_t at(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto it = blocks.find({x, y, z});
        return it == blocks.end() ? kStateAir : it->second;
    }
};

constexpr std::int32_t kOriginX = 100;
constexpr std::int32_t kOriginY = 64;
constexpr std::int32_t kOriginZ = 200;
constexpr std::uint64_t kSeed = 123456789ULL;

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kBrick = 112 << 4;
constexpr std::uint16_t kFence = 113 << 4;
constexpr std::uint16_t kStairsEast = (114 << 4) | 0;
constexpr std::uint16_t kStairsWest = (114 << 4) | 1;
constexpr std::uint16_t kStairsSouth = (114 << 4) | 2;
constexpr std::uint16_t kStairsNorth = (114 << 4) | 3;
constexpr std::uint16_t kLava = 10 << 4;
constexpr std::uint16_t kSoulSand = 88 << 4;
constexpr std::uint16_t kNetherWart = 115 << 4;
constexpr std::uint16_t kMobSpawner = 52 << 4;
constexpr std::uint16_t kChestNorth = (54 << 4) | 2;

bool run(FakeWorld& world, std::uint64_t seed, std::int32_t origin_y, nf::Result* result,
         std::int32_t origin_x = kOriginX, std::int32_t origin_z = kOriginZ) {
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{seed};
    return cyane::world::gen::generate_nether_fortress(target, rand, origin_x, origin_y, origin_z,
                                                      result);
}

// 各零件在局部坐标系下的尺寸（getComponentToAddBoundingBox 的宽/高/深）
struct Dims {
    nf::Kind kind;
    std::int32_t width;
    std::int32_t height;
    std::int32_t depth;
};

constexpr Dims kDims[] = {
    {nf::Kind::corridor, 5, 7, 5},       {nf::Kind::corridor2, 5, 7, 5},
    {nf::Kind::corridor3, 5, 14, 10},    {nf::Kind::corridor4, 9, 7, 9},
    {nf::Kind::corridor5, 5, 7, 5},      {nf::Kind::crossing, 7, 9, 7},
    {nf::Kind::crossing2, 5, 7, 5},      {nf::Kind::crossing3, 19, 10, 19},
    {nf::Kind::straight, 5, 10, 19},     {nf::Kind::stairs, 7, 11, 7},
    {nf::Kind::throne, 7, 8, 9},         {nf::Kind::entrance, 13, 14, 13},
    {nf::Kind::nether_stalk_room, 13, 14, 13}, {nf::Kind::end, 5, 10, 8},
};

}  // namespace

// 起点十字（Crossing3）、直廊、入口岩浆池、地狱疣房与烈焰人刷怪笼都落在
// 原版算出来的位置：世界坐标 = 组件包围盒 + getXWithOffset/getZWithOffset
CYANE_TEST(nether_fortress_layout) {
    FakeWorld world;
    nf::Result result;
    CYANE_CHECK(run(world, kSeed, kOriginY, &result));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{317358});

    // 首零件是 Start（Crossing3）：19×19 的十字，朝向 SOUTH
    CYANE_CHECK_EQ(result.pieces.size(), std::size_t{150});
    CYANE_CHECK(result.pieces.front().kind == nf::Kind::crossing3);
    CYANE_CHECK_EQ(result.pieces.front().facing, 3);
    CYANE_CHECK_EQ(result.pieces.front().box.min_x, kOriginX);
    CYANE_CHECK_EQ(result.pieces.front().box.min_y, 49);
    CYANE_CHECK_EQ(result.pieces.front().box.min_z, kOriginZ);
    CYANE_CHECK_EQ(result.pieces.front().box.max_x, kOriginX + 18);
    CYANE_CHECK_EQ(result.pieces.front().box.max_y, 58);
    CYANE_CHECK_EQ(result.pieces.front().box.max_z, kOriginZ + 18);

    // 十字地面（局部 7,3,0 / 9,3,9）与中央空腔（局部 9,5,9）
    CYANE_CHECK_EQ(world.at(107, 52, 200), kBrick);
    CYANE_CHECK_EQ(world.at(109, 52, 209), kBrick);
    CYANE_CHECK_EQ(world.at(109, 54, 209), kStateAir);
    // 十字臂上的矮墙（局部 7,5,3）
    CYANE_CHECK_EQ(world.at(107, 54, 203), kBrick);

    // 北向直廊（第二个零件）的地面与栅栏（局部 0,1,1）
    CYANE_CHECK_EQ(world.at(109, 52, 225), kBrick);
    CYANE_CHECK_EQ(world.at(107, 50, 220), kFence);

    // Entrance 的中央岩浆（局部 6,5,6）与 NetherStalkRoom 的魂沙/地狱疣（局部 3,4,4 / 3,5,4）
    CYANE_CHECK_EQ(world.at(160, 60, 219), kLava);
    CYANE_CHECK_EQ(world.at(157, 59, 230), kSoulSand);
    CYANE_CHECK_EQ(world.at(157, 60, 230), kNetherWart);

    // Throne 的烈焰人刷怪笼（局部 3,5,5），两个王座都已生成
    CYANE_CHECK_EQ(result.blaze_spawners.size(), std::size_t{2});
    CYANE_CHECK_EQ(world.at(result.blaze_spawners[0].x, result.blaze_spawners[0].y,
                            result.blaze_spawners[0].z),
                   kMobSpawner);
    CYANE_CHECK_EQ(world.at(109, 57, 262), kMobSpawner);

    // 箱子（Corridor/Corridor2 的 chest 标志为真时才放）
    CYANE_CHECK_EQ(world.at(154, 53, 267), kChestNorth);

    // 四种楼梯朝向都出现过（Corridor3 朝南，NetherStalkRoom 朝北/东/西）
    bool south = false;
    bool north = false;
    bool east = false;
    bool west = false;
    for (const auto& [pos, state] : world.blocks) {
        (void)pos;
        south = south || state == kStairsSouth;
        north = north || state == kStairsNorth;
        east = east || state == kStairsEast;
        west = west || state == kStairsWest;
    }
    CYANE_CHECK(south);
    CYANE_CHECK(north);
    CYANE_CHECK(east);
    CYANE_CHECK(west);
}

// 零件清单的几何不变量：每个零件的 x/z 尺寸与朝向一致、互不相交、全部围绕 Start
CYANE_TEST(nether_fortress_piece_geometry) {
    FakeWorld world;
    nf::Result result;
    CYANE_CHECK(run(world, kSeed, kOriginY, &result));

    for (const auto& piece : result.pieces) {
        const Dims* dims = nullptr;
        for (const auto& candidate : kDims) {
            if (candidate.kind == piece.kind) {
                dims = &candidate;
            }
        }
        CYANE_CHECK(dims != nullptr);
        if (dims == nullptr) {
            continue;
        }
        const std::int32_t size_x = piece.box.max_x - piece.box.min_x + 1;
        const std::int32_t size_y = piece.box.max_y - piece.box.min_y + 1;
        const std::int32_t size_z = piece.box.max_z - piece.box.min_z + 1;
        const bool along_z = piece.facing == 2 || piece.facing == 3;
        CYANE_CHECK_EQ(size_y, dims->height);
        CYANE_CHECK_EQ(size_x, along_z ? dims->width : dims->depth);
        CYANE_CHECK_EQ(size_z, along_z ? dims->depth : dims->width);
        // generateAndAddPiece 的 112 格限制（以零件锚点计，故放宽一个零件尺寸）
        CYANE_CHECK(std::abs(piece.box.min_x - kOriginX) <= 112 + 19);
        CYANE_CHECK(std::abs(piece.box.min_z - kOriginZ) <= 112 + 19);
    }

    // findIntersecting 保证任意两个零件包围盒都不相交
    for (std::size_t i = 0; i < result.pieces.size(); ++i) {
        for (std::size_t j = i + 1; j < result.pieces.size(); ++j) {
            CYANE_CHECK(!result.pieces[i].box.intersects(result.pieces[j].box));
        }
    }
}

// 权重与放置上限：受 maxPlaceCount 约束的零件数量必须正好等于上限
CYANE_TEST(nether_fortress_piece_weights) {
    FakeWorld world;
    nf::Result result;
    CYANE_CHECK(run(world, kSeed, kOriginY, &result));

    std::map<int, int> counts;
    for (const auto& piece : result.pieces) {
        ++counts[static_cast<int>(piece.kind)];
    }
    const auto count_of = [&counts](nf::Kind kind) {
        const auto it = counts.find(static_cast<int>(kind));
        return it == counts.end() ? 0 : it->second;
    };

    CYANE_CHECK_EQ(count_of(nf::Kind::corridor), 10);    // 5,10
    CYANE_CHECK_EQ(count_of(nf::Kind::corridor2), 10);   // 5,10
    CYANE_CHECK_EQ(count_of(nf::Kind::corridor3), 3);    // 10,3
    CYANE_CHECK_EQ(count_of(nf::Kind::corridor4), 2);    // 7,2
    CYANE_CHECK_EQ(count_of(nf::Kind::crossing), 4);     // 10,4
    CYANE_CHECK_EQ(count_of(nf::Kind::crossing2), 5);    // 15,5
    CYANE_CHECK_EQ(count_of(nf::Kind::crossing3), 5);    // 10,4 加上 Start
    CYANE_CHECK_EQ(count_of(nf::Kind::stairs), 3);       // 10,3
    CYANE_CHECK_EQ(count_of(nf::Kind::throne), 2);       // 5,2
    CYANE_CHECK_EQ(count_of(nf::Kind::entrance), 1);     // 5,1
    CYANE_CHECK_EQ(count_of(nf::Kind::nether_stalk_room), 2);  // 5,2
    // 无上限的零件（maxPlaceCount == 0）会一直生长
    CYANE_CHECK(count_of(nf::Kind::corridor5) > 20);
    CYANE_CHECK(count_of(nf::Kind::straight) > 10);
}

// 同种子逐块一致；换种子整座结构与零件序列都不同
CYANE_TEST(nether_fortress_deterministic) {
    FakeWorld first;
    FakeWorld second;
    FakeWorld other;
    nf::Result first_result;
    nf::Result second_result;
    nf::Result other_result;
    CYANE_CHECK(run(first, kSeed, kOriginY, &first_result));
    CYANE_CHECK(run(second, kSeed, kOriginY, &second_result));
    CYANE_CHECK(run(other, kSeed + 1, kOriginY, &other_result));

    CYANE_CHECK(first.blocks == second.blocks);
    CYANE_CHECK(first_result.pieces.size() == second_result.pieces.size());
    CYANE_CHECK(first_result.box.min_x == second_result.box.min_x);
    CYANE_CHECK(first_result.box.max_z == second_result.box.max_z);

    CYANE_CHECK(first.blocks != other.blocks);
    CYANE_CHECK(first_result.pieces.size() != other_result.pieces.size());
    CYANE_CHECK(first_result.box.min_x != other_result.box.min_x ||
                first_result.box.max_x != other_result.box.max_x ||
                first_result.box.min_z != other_result.box.min_z ||
                first_result.box.max_z != other_result.box.max_z);
}

// setRandomHeight(48, 70)：结构最低点落在 [48, 70]；origin_y 整体平移 y
CYANE_TEST(nether_fortress_random_height) {
    FakeWorld low;
    nf::Result low_result;
    CYANE_CHECK(run(low, kSeed, 64, &low_result));
    CYANE_CHECK(low_result.box.min_y >= 48);
    CYANE_CHECK(low_result.box.min_y <= 70);
    CYANE_CHECK_EQ(low_result.box.min_y, 48);
    CYANE_CHECK_EQ(low_result.y_shift, -15);

    FakeWorld high;
    nf::Result high_result;
    CYANE_CHECK(run(high, kSeed, 80, &high_result));
    CYANE_CHECK_EQ(high_result.y_shift, low_result.y_shift + 16);
    CYANE_CHECK_EQ(high_result.box.min_y, low_result.box.min_y + 16);
    CYANE_CHECK_EQ(high_result.box.max_y, low_result.box.max_y + 16);
    CYANE_CHECK_EQ(high.blocks.size(), low.blocks.size());
    // 同一个方块整体上移 16 格：十字地面与地面之上的空腔
    CYANE_CHECK_EQ(low.at(109, 52, 209), kBrick);
    CYANE_CHECK_EQ(high.at(109, 68, 209), kBrick);
    CYANE_CHECK_EQ(high.at(109, 52, 209), kStateAir);
}

// 目标世界只有空气时 replaceAirAndLiquidDownwards 会一路填到 y=1（原版区块盒同样
// 允许 y 0..255），所以地基下方整片都是下界砖
CYANE_TEST(nether_fortress_foundation) {
    FakeWorld world;
    nf::Result result;
    CYANE_CHECK(run(world, kSeed, kOriginY, &result));

    std::int32_t min_y = 1 << 30;
    for (const auto& [pos, state] : world.blocks) {
        (void)state;
        min_y = pos[1] < min_y ? pos[1] : min_y;
    }
    // 原版从 y=-1 起向下填，循环在 j == 1 时停止，故最低写入 y=2（此处再叠加 y_shift）
    CYANE_CHECK_EQ(min_y, 2 + result.y_shift);
    // 十字地面下方（局部 7,-1,0）一直填到下界砖
    for (std::int32_t y = min_y; y <= 51; ++y) {
        CYANE_CHECK_EQ(world.at(107, y, 200), kBrick);
    }
    CYANE_CHECK_EQ(block_id(world.at(107, min_y, 200)), 112);
}

// MapGenNetherBridge.canSpawnStructureAtCoords：每 16×16 区块网格最多一个要塞，
// 位置必须是 (i<<4)+4+nextInt(8) / (j<<4)+4+nextInt(8)，且 nextInt(3) == 0
CYANE_TEST(nether_fortress_chunk_spawn) {
    cyane::world::gen::JavaRandom rand{0};
    std::vector<std::array<std::int32_t, 2>> hits;
    for (std::int32_t chunk_x = 0; chunk_x < 64; ++chunk_x) {
        for (std::int32_t chunk_z = 0; chunk_z < 64; ++chunk_z) {
            if (cyane::world::gen::can_spawn_at_coords(rand, 0, chunk_x, chunk_z)) {
                hits.push_back({chunk_x, chunk_z});
            }
        }
    }
    CYANE_CHECK_EQ(hits.size(), std::size_t{5});
    if (hits.size() == 5) {
        CYANE_CHECK_EQ(hits[0][0], 20);
        CYANE_CHECK_EQ(hits[0][1], 53);
        CYANE_CHECK_EQ(hits[1][0], 25);
        CYANE_CHECK_EQ(hits[1][1], 24);
        CYANE_CHECK_EQ(hits[4][0], 43);
        CYANE_CHECK_EQ(hits[4][1], 4);
    }
    // 落点必须落在网格的 4..11 列/行
    for (const auto& hit : hits) {
        const std::int32_t col = hit[0] % 16;
        const std::int32_t row = hit[1] % 16;
        CYANE_CHECK(col >= 4 && col <= 11);
        CYANE_CHECK(row >= 4 && row <= 11);
    }
    CYANE_CHECK_EQ(cyane::world::gen::nether_fortress_start_anchor(20), 322);
    CYANE_CHECK_EQ(cyane::world::gen::nether_fortress_start_anchor(-3), -46);

    // 命中后 rand 正好停在 Start 需要的状态：直接生成即可
    cyane::world::gen::JavaRandom spawn_rand{0};
    CYANE_CHECK(cyane::world::gen::can_spawn_at_coords(spawn_rand, 0, 20, 53));
    FakeWorld world;
    auto target = world.target();
    nf::Result result;
    CYANE_CHECK(cyane::world::gen::generate_nether_fortress(target, spawn_rand,
                                                           cyane::world::gen::nether_fortress_start_anchor(20), 64,
                                                           cyane::world::gen::nether_fortress_start_anchor(53), &result));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(result.pieces.front().box.min_x, 322);
    CYANE_CHECK_EQ(result.pieces.front().box.min_z, 850);
}
