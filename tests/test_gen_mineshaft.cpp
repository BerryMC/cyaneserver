#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_mineshaft.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::block_id;
using cyane::world::gen::BlockTarget;
using cyane::world::gen::JavaRandom;
using cyane::world::kStateAir;
using cyane::world::kStateDirt;
using cyane::world::kStateStone;

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kOakPlanks = 5 << 4;
constexpr std::uint16_t kDarkOakPlanks = (5 << 4) | 5;
constexpr std::uint16_t kOakFence = 85 << 4;
constexpr std::uint16_t kDarkOakFence = 191 << 4;
constexpr std::uint16_t kWeb = 30 << 4;
constexpr std::uint16_t kRail = 66 << 4;
constexpr std::uint16_t kTorchNorth = (50 << 4) | 4;
constexpr std::uint16_t kMobSpawner = 52 << 4;

// 用 std::map 支撑 BlockTarget；未写过的坐标按 terrain（石头/空气）返回
struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;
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
};

// 结构写入范围的包围盒
struct Range {
    std::int32_t min_x{0};
    std::int32_t min_y{0};
    std::int32_t min_z{0};
    std::int32_t max_x{0};
    std::int32_t max_y{0};
    std::int32_t max_z{0};
};

[[nodiscard]] Range written_range(const FakeWorld& world) {
    Range range{std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max(),
                std::numeric_limits<std::int32_t>::max(),
                std::numeric_limits<std::int32_t>::min(),
                std::numeric_limits<std::int32_t>::min(),
                std::numeric_limits<std::int32_t>::min()};
    for (const auto& [pos, value] : world.blocks) {
        (void)value;
        range.min_x = std::min(range.min_x, pos[0]);
        range.max_x = std::max(range.max_x, pos[0]);
        range.min_y = std::min(range.min_y, pos[1]);
        range.max_y = std::max(range.max_y, pos[1]);
        range.min_z = std::min(range.min_z, pos[2]);
        range.max_z = std::max(range.max_z, pos[2]);
    }
    return range;
}

constexpr std::int32_t kOriginX = 0;
constexpr std::int32_t kOriginY = 30;
constexpr std::int32_t kOriginZ = 0;
constexpr std::uint64_t kSeed = 1024;

}  // namespace

// 埋在地下的矿井（四周全是石头）：Room 铺泥土底、Corridor 掏空 + 立柱 + 火把 + 铁轨。
// 断言的都是种子 1024、原点 (0,30,0) 下的确定坐标。
CYANE_TEST(mineshaft_layout_from_origin) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_mineshaft(target, rand, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{19287});

    // Room（零件 0）包围盒 (0,30,0)-(12,37,10)：底层 existingOnly 换成泥土
    CYANE_CHECK_EQ(world.at(0, 30, 0), kStateDirt);
    CYANE_CHECK_EQ(world.at(12, 30, 10), kStateDirt);
    CYANE_CHECK_EQ(world.count_state(kStateDirt), std::size_t{143});  // 13 * 11
    // Room 内部挖空
    CYANE_CHECK_EQ(world.at(6, 31, 6), kStateAir);

    // 走廊（零件 2，包围盒 (5,33,-20)-(7,35,-6)，sectionCount=3）：
    // 局部 z=10 对应世界 z=-16，局部 (0..2,0..1) 全挖空
    CYANE_CHECK_EQ(world.at(6, 33, -10), kStateAir);
    CYANE_CHECK_EQ(world.at(6, 34, -10), kStateAir);
    // 地板保留原地形（只有空气才铺木板）
    CYANE_CHECK_EQ(world.at(6, 32, -10), kStateStone);

    // 支撑柱：k1 = 2 + section*5，local (0,0..1,k1) / (2,0..1,k1) 是橡木栅栏，顶上铺木板
    CYANE_CHECK_EQ(world.at(5, 33, -8), kOakFence);
    CYANE_CHECK_EQ(world.at(7, 34, -8), kOakFence);
    CYANE_CHECK_EQ(world.at(6, 35, -8), kOakPlanks);

    // 火把：朝北的走廊不翻转朝向 → meta 4（局部 (1,2,k1-1)）
    CYANE_CHECK_EQ(world.at(6, 35, -7), kTorchNorth);

    // 铁轨只铺在满方块地板上（石头算满方块），世界 -47,32,22 这一格确定是铁轨
    CYANE_CHECK_EQ(world.at(-47, 32, 22), kRail);

    // 蛛网与刷怪笼都出现了（hasSpiders 的走廊）
    CYANE_CHECK(world.count_state(kWeb) > 0);
    CYANE_CHECK_EQ(world.at(-5, 38, 3), kMobSpawner);

    // 写入范围与整座结构的包围盒一致（没有零件被裁掉）
    const Range range = written_range(world);
    CYANE_CHECK_EQ(range.min_x, -52);
    CYANE_CHECK_EQ(range.min_y, 25);
    CYANE_CHECK_EQ(range.min_z, -86);
    CYANE_CHECK_EQ(range.max_x, 67);
    CYANE_CHECK_EQ(range.max_y, 48);
    CYANE_CHECK_EQ(range.max_z, 66);
}

// 零件图：Room + 递归长出的 Corridor / Cross / Stairs，坐标框架与裁剪盒
CYANE_TEST(mineshaft_piece_layout) {
    JavaRandom rand{kSeed};
    auto layout = cyane::world::gen::mineshaft::build_layout(
        rand, kOriginX, kOriginY, kOriginZ, cyane::world::gen::mineshaft::Type::normal);

    CYANE_CHECK_EQ(layout.pieces.size(), std::size_t{172});

    const auto& room = layout.pieces.front();
    CYANE_CHECK(room.kind == cyane::world::gen::mineshaft::Kind::room);
    CYANE_CHECK_EQ(room.box.min_x, kOriginX);
    CYANE_CHECK_EQ(room.box.min_y, kOriginY);
    CYANE_CHECK_EQ(room.box.min_z, kOriginZ);
    CYANE_CHECK_EQ(room.box.max_x, kOriginX + 12);
    CYANE_CHECK_EQ(room.box.max_y, kOriginY + 7);
    CYANE_CHECK_EQ(room.box.max_z, kOriginZ + 10);
    CYANE_CHECK_EQ(room.connected_rooms.size(), std::size_t{3});

    // 四种零件都出现，且 componentType 不超过 generateAndAddPiece 的深度上限 8+1
    std::size_t corridors = 0;
    std::size_t crossings = 0;
    std::size_t staircases = 0;
    for (const auto& piece : layout.pieces) {
        using cyane::world::gen::mineshaft::Kind;
        switch (piece.kind) {
            case Kind::corridor: ++corridors; break;
            case Kind::cross: ++crossings; break;
            case Kind::stairs: ++staircases; break;
            case Kind::room: break;
        }
        CYANE_CHECK(piece.component_type >= 0 && piece.component_type <= 9);
        CYANE_CHECK(piece.box.get_x_size() > 0 && piece.box.get_y_size() > 1);
    }
    CYANE_CHECK_EQ(corridors + crossings + staircases + 1, layout.pieces.size());
    CYANE_CHECK(corridors > 0 && crossings > 0 && staircases > 0);

    // 走廊的裁剪盒必须包含 y=-1 的地板/铁轨和 y=3 的 isSupportingBox 探测点，
    // 否则支撑柱永远消失、随机数消耗也随之改变
    std::size_t checked = 0;
    for (const auto& piece : layout.pieces) {
        if (piece.kind != cyane::world::gen::mineshaft::Kind::corridor) {
            continue;
        }
        const auto clip = cyane::world::gen::mineshaft::compute_clip(piece);
        CYANE_CHECK_EQ(clip.min_y, piece.box.min_y - 1);
        CYANE_CHECK_EQ(clip.max_y, piece.box.min_y + 3);
        const std::int32_t last = piece.section_count * 5 - 1;
        if (piece.coord_base == cyane::world::gen::mineshaft::Facing::north) {
            CYANE_CHECK_EQ(clip.max_z, piece.box.max_z);
            CYANE_CHECK_EQ(clip.min_z, piece.box.max_z - last);
        } else if (piece.coord_base == cyane::world::gen::mineshaft::Facing::west) {
            CYANE_CHECK_EQ(clip.max_x, piece.box.max_x);
            CYANE_CHECK_EQ(clip.min_x, piece.box.max_x - last);
        }
        ++checked;
    }
    CYANE_CHECK(checked > 0);

    // 整座结构的包围盒 = 所有零件包围盒的并集
    std::int32_t max_y = 0;
    std::int32_t min_x = 1 << 30;
    for (const auto& piece : layout.pieces) {
        max_y = std::max(max_y, piece.box.max_y);
        min_x = std::min(min_x, piece.box.min_x);
    }
    CYANE_CHECK_EQ(layout.box.max_y, max_y);
    CYANE_CHECK_EQ(layout.box.min_x, min_x);
}

// 随机数顺序确定：同种子逐块一致，换种子布局不同
CYANE_TEST(mineshaft_random_sequence) {
    FakeWorld first;
    FakeWorld second;
    FakeWorld other;
    auto first_target = first.target();
    auto second_target = second.target();
    auto other_target = other.target();
    JavaRandom rand_a{kSeed};
    JavaRandom rand_b{kSeed};
    JavaRandom rand_c{kSeed + 1};
    CYANE_CHECK(
        cyane::world::gen::generate_mineshaft(first_target, rand_a, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(
        cyane::world::gen::generate_mineshaft(second_target, rand_b, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(
        cyane::world::gen::generate_mineshaft(other_target, rand_c, kOriginX, kOriginY, kOriginZ));

    CYANE_CHECK(first.blocks == second.blocks);
    CYANE_CHECK(first.blocks != other.blocks);
    CYANE_CHECK(first.blocks.size() > 10000);
    // 种子只差 1，零件数就完全不同（前三个 nextInt(6) 决定 Room 尺寸，之后一路发散）
    CYANE_CHECK(other.blocks.size() > 500);
    CYANE_CHECK(first.blocks.size() != other.blocks.size());
    // 换种子后 Room 的挖掘范围仍然固定在原点（Room 的形状只取前三个 nextInt(6)）
    CYANE_CHECK_EQ(other.at(0, 30, 0), kStateDirt);
    CYANE_CHECK_EQ(other.at(6, 31, 6), kStateAir);
}

// MESA 变体：木板/栅栏换成深色橡木
CYANE_TEST(mineshaft_mesa_variant) {
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{7};
    CYANE_CHECK(cyane::world::gen::generate_mineshaft(target, rand, kOriginX, kOriginY, kOriginZ,
                                                      cyane::world::gen::mineshaft::Type::mesa));
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{16172});
    CYANE_CHECK_EQ(world.count_state(kOakPlanks), std::size_t{0});
    CYANE_CHECK_EQ(world.count_state(kOakFence), std::size_t{0});
    CYANE_CHECK(world.count_state(kDarkOakPlanks) > 0);
    CYANE_CHECK(world.count_state(kDarkOakFence) > 0);
    CYANE_CHECK_EQ(world.count_state(kStateDirt), std::size_t{132});
}

// MapGenMineshaft.canSpawnStructureAtCoords：0.004 概率 + nextInt(80) < max(|chunkX|, |chunkZ|)
CYANE_TEST(mineshaft_can_spawn) {
    std::int32_t far_hits = 0;
    std::int32_t near_hits = 0;
    std::int32_t origin_hits = 0;
    constexpr std::int32_t kSamples = 20000;
    for (std::int32_t i = 0; i < kSamples; ++i) {
        const auto seed = static_cast<std::uint64_t>(i) * 7919U + 13U;
        JavaRandom far_random{seed};
        JavaRandom near_random{seed};
        JavaRandom origin_random{seed};
        if (cyane::world::gen::can_spawn_structure_at_coords(far_random, 200, 200)) {
            ++far_hits;
        }
        if (cyane::world::gen::can_spawn_structure_at_coords(near_random, 5, 5)) {
            ++near_hits;
        }
        // |chunkX| = |chunkZ| = 0 → nextInt(80) < 0 恒假
        if (cyane::world::gen::can_spawn_structure_at_coords(origin_random, 0, 0)) {
            ++origin_hits;
        }
    }
    CYANE_CHECK_EQ(origin_hits, 0);
    // 期望 0.004 * 20000 = 80
    CYANE_CHECK(far_hits > 40 && far_hits < 160);
    // 5/80 的二次筛选后只剩约 5 个
    CYANE_CHECK(near_hits > 0 && near_hits < 40);
}

// 区块入口：Room 落在 (chunkX<<4)+2, 50, (chunkZ<<4)+2，markAvailableHeight 把整座矿井压到海平面以下
CYANE_TEST(mineshaft_chunk_start) {
    // 未搬移的版本：零件图必须与搬移后逐件一致（只差一个统一垂直偏移）
    JavaRandom plain_rand{99};
    auto plain = cyane::world::gen::mineshaft::build_layout(plain_rand, 2, 50, 82);

    JavaRandom rand{99};
    auto layout = cyane::world::gen::mineshaft::build_layout_at_chunk(rand, 0, 5);
    CYANE_CHECK_EQ(layout.pieces.size(), std::size_t{82});
    CYANE_CHECK_EQ(layout.pieces.size(), plain.pieces.size());
    CYANE_CHECK_EQ(layout.pieces.front().box.min_x, 2);
    CYANE_CHECK_EQ(plain.pieces.front().box.min_y, 50);

    // height = ySize+1+nextInt(53-(ySize+1))，故顶面 ≤ 52 且高于地面
    CYANE_CHECK_EQ(layout.box.max_y, 33);
    CYANE_CHECK(layout.box.max_y <= 52);
    CYANE_CHECK(layout.box.min_y >= 1);

    // 所有零件被同一个 dy 搬移（Room.offset 还要带上 connectedRooms）
    const std::int32_t dy = layout.box.max_y - plain.box.max_y;
    CYANE_CHECK(dy != 0);
    CYANE_CHECK_EQ(layout.box.get_y_size(), plain.box.get_y_size());
    CYANE_CHECK_EQ(layout.pieces.front().box.min_y - plain.pieces.front().box.min_y, dy);
    CYANE_CHECK_EQ(layout.pieces.front().connected_rooms.size(),
                   plain.pieces.front().connected_rooms.size());
    CYANE_CHECK_EQ(layout.pieces.front().connected_rooms.front().min_y -
                       plain.pieces.front().connected_rooms.front().min_y,
                   dy);

    // 找一个能触发 0.004 概率的区块种子，走完整入口
    std::uint64_t seed = 0;
    for (std::uint64_t candidate = 1; candidate < 20000 && seed == 0; ++candidate) {
        JavaRandom probe{candidate};
        if (cyane::world::gen::can_spawn_structure_at_coords(probe, 200, 200)) {
            seed = candidate;
        }
    }
    CYANE_CHECK(seed != 0);
    FakeWorld world;
    auto target = world.target();
    JavaRandom gen_rand{seed};
    CYANE_CHECK(cyane::world::gen::generate_mineshaft_at_chunk(target, gen_rand, 200, 200));
    CYANE_CHECK(world.blocks.size() > 1000);
    // Room 的 minX 仍是 (200<<4)+2
    bool found_room_edge = false;
    for (const auto& [pos, value] : world.blocks) {
        (void)value;
        if (pos[0] == 3202) {
            found_room_edge = true;
            break;
        }
    }
    CYANE_CHECK(found_room_edge);

    // 同一区块换个种子大概率不生成
    JavaRandom skip_rand{1};
    FakeWorld skipped;
    auto skipped_target = skipped.target();
    CYANE_CHECK(!cyane::world::gen::generate_mineshaft_at_chunk(skipped_target, skip_rand, 200, 200));
    CYANE_CHECK(skipped.blocks.empty());
}

// 空腔环境（四周是空气）：走廊地板全部换成木板，铁轨铺在木板上
CYANE_TEST(mineshaft_open_air) {
    FakeWorld world;
    world.terrain = kStateAir;
    auto target = world.target();
    JavaRandom rand{kSeed};
    CYANE_CHECK(cyane::world::gen::generate_mineshaft(target, rand, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{24649});
    // 空气地板 → 铺木板
    CYANE_CHECK_EQ(world.at(6, 32, -10), kOakPlanks);
    CYANE_CHECK_EQ(world.at(6, 32, -7), kOakPlanks);
    // 木板是满方块 → 铁轨照样铺
    CYANE_CHECK_EQ(world.count_id(66), std::size_t{329});
    // Room 底层 existingOnly=true：原本是空气的格点不写泥土
    CYANE_CHECK_EQ(world.at(0, 30, 0), kStateAir);
    CYANE_CHECK_EQ(world.count_state(kStateDirt), std::size_t{0});
}

// BlockTorch 的 mirror/rotation 表：setCoordBaseMode 先镜像（LEFT_RIGHT）再顺时针 90°
CYANE_TEST(mineshaft_torch_facing) {
    using cyane::world::gen::mineshaft::Facing;
    using cyane::world::gen::mineshaft::torch_state;
    const std::optional<Facing> none{};
    CYANE_CHECK_EQ(torch_state(none, Facing::north), kTorchNorth);
    CYANE_CHECK_EQ(torch_state(none, Facing::south), (50 << 4) | 3);
    // NORTH：mirror NONE + rotation NONE
    CYANE_CHECK_EQ(torch_state(Facing::north, Facing::north), kTorchNorth);
    // SOUTH：mirror LEFT_RIGHT（180°）
    CYANE_CHECK_EQ(torch_state(Facing::south, Facing::north), (50 << 4) | 3);
    // WEST：mirror LEFT_RIGHT + rotation CLOCKWISE_90（北 → 南 → 西）
    CYANE_CHECK_EQ(torch_state(Facing::west, Facing::north), (50 << 4) | 2);
    // EAST：rotation CLOCKWISE_90（北 → 东）
    CYANE_CHECK_EQ(torch_state(Facing::east, Facing::north), (50 << 4) | 1);
    CYANE_CHECK_EQ(torch_state(Facing::east, Facing::south), (50 << 4) | 2);
}
