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
#include "cyane/world/gen_target.hpp"
#include "cyane/world/gen_woodland_mansion.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/structure_template.hpp"

namespace {

namespace wm = cyane::world::gen::mansion;

using cyane::world::block_id;
using cyane::world::gen::BlockTarget;
using cyane::world::gen::JavaRandom;
using cyane::world::gen::TemplateStore;
using cyane::world::kStateAir;
using cyane::world::tpl::Rotation;

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kPlanksBirch = static_cast<std::uint16_t>((5 << 4) | 2);
constexpr std::uint16_t kStone = static_cast<std::uint16_t>(1 << 4);
constexpr std::uint16_t kCobblestone = static_cast<std::uint16_t>(4 << 4);
constexpr std::uint16_t kCarpetRed = static_cast<std::uint16_t>((171 << 4) | 14);
constexpr std::uint16_t kDarkOakLogZ = static_cast<std::uint16_t>((162 << 4) | 9);
constexpr std::uint16_t kCobblestoneWall = static_cast<std::uint16_t>(139 << 4);
// BlockChest.getMetaFromState = FACING.getIndex()：NORTH=2 SOUTH=3 WEST=4 EAST=5
constexpr std::uint16_t kChestEast = static_cast<std::uint16_t>((54 << 4) | 5);

constexpr std::string_view kStructures = "assets/minecraft/structures";

// 用 std::map 支撑 BlockTarget；未写过的坐标按空气返回
struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;
    std::size_t writes{0};

    [[nodiscard]] BlockTarget target() {
        return BlockTarget{
            .get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                const auto it = blocks.find({x, y, z});
                return it == blocks.end() ? kStateAir : it->second;
            },
            .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                blocks[{x, y, z}] = state;
                ++writes;
            }};
    }

    [[nodiscard]] std::uint16_t at(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto it = blocks.find({x, y, z});
        return it == blocks.end() ? kStateAir : it->second;
    }

    [[nodiscard]] bool has(std::int32_t x, std::int32_t y, std::int32_t z) const {
        return blocks.contains({x, y, z});
    }

    [[nodiscard]] std::size_t count_id(std::uint16_t id) const {
        std::size_t total = 0;
        for (const auto& [pos, state] : blocks) {
            (void)pos;
            if (block_id(state) == id) {
                ++total;
            }
        }
        return total;
    }

    // 顺序无关指纹（std::map 按坐标有序，遍历顺序稳定）
    [[nodiscard]] std::uint64_t digest() const {
        std::uint64_t hash = 1469598103934665603ULL;
        for (const auto& [pos, state] : blocks) {
            for (const auto value : pos) {
                hash = (hash ^ static_cast<std::uint64_t>(value)) * 1099511628211ULL;
            }
            hash = (hash ^ state) * 1099511628211ULL;
        }
        return hash;
    }
};

}  // namespace

// EnumFacing / Rotation 的取值表：后面所有锚点偏移都依赖它们
CYANE_TEST(mansion_facing_and_rotation) {
    CYANE_CHECK(wm::rotate_y(wm::Facing::north) == wm::Facing::east);
    CYANE_CHECK(wm::rotate_y(wm::Facing::west) == wm::Facing::north);
    CYANE_CHECK(wm::rotate_y(wm::Facing::up) == wm::Facing::up);
    CYANE_CHECK(wm::rotate_y_ccw(wm::Facing::east) == wm::Facing::north);
    CYANE_CHECK(wm::opposite(wm::Facing::south) == wm::Facing::north);
    CYANE_CHECK(wm::opposite(wm::Facing::up) == wm::Facing::down);

    CYANE_CHECK_EQ(wm::horizontal_index(wm::Facing::south), 0);
    CYANE_CHECK_EQ(wm::horizontal_index(wm::Facing::west), 1);
    CYANE_CHECK_EQ(wm::horizontal_index(wm::Facing::north), 2);
    CYANE_CHECK_EQ(wm::horizontal_index(wm::Facing::east), 3);
    CYANE_CHECK(wm::by_horizontal_index(0) == wm::Facing::south);
    CYANE_CHECK(wm::by_horizontal_index(3) == wm::Facing::east);

    // Rotation.add 是序数模 4
    CYANE_CHECK(wm::add_rotation(Rotation::none, Rotation::clockwise_180) == Rotation::clockwise_180);
    CYANE_CHECK(wm::add_rotation(Rotation::clockwise_180, Rotation::counterclockwise_90) ==
                Rotation::clockwise_90);
    CYANE_CHECK(wm::add_rotation(Rotation::counterclockwise_90,
                                 Rotation::counterclockwise_90) == Rotation::clockwise_180);

    // Rotation.rotate(EnumFacing)：CLOCKWISE_90 => rotateY，COUNTERCLOCKWISE_90 => rotateYCCW
    CYANE_CHECK(wm::rotate_facing(Rotation::clockwise_90, wm::Facing::north) == wm::Facing::east);
    CYANE_CHECK(wm::rotate_facing(Rotation::clockwise_180, wm::Facing::east) == wm::Facing::west);
    CYANE_CHECK(wm::rotate_facing(Rotation::counterclockwise_90, wm::Facing::north) ==
                wm::Facing::west);
    CYANE_CHECK(wm::rotate_facing(Rotation::clockwise_90, wm::Facing::up) == wm::Facing::up);

    // BlockPos.rotate：CLOCKWISE_90 = (-z, y, x)
    const wm::BlockPos unit_x = wm::BlockPos{1, 0, 0}.rotate(Rotation::clockwise_90);
    const wm::BlockPos unit_x_ccw = wm::BlockPos{1, 0, 0}.rotate(Rotation::counterclockwise_90);
    const wm::BlockPos turned = wm::BlockPos{2, 5, 3}.rotate(Rotation::clockwise_180);
    CYANE_CHECK_EQ(unit_x.x, 0);
    CYANE_CHECK_EQ(unit_x.z, 1);
    CYANE_CHECK_EQ(unit_x_ccw.z, -1);
    CYANE_CHECK_EQ(turned.x, -2);
    CYANE_CHECK_EQ(turned.y, 5);
    CYANE_CHECK_EQ(turned.z, -3);

    // BlockChest.getMetaFromState = FACING.getIndex()（EnumFacing 序数）
    CYANE_CHECK_EQ(wm::chest_state(wm::Facing::north), std::uint16_t{(54 << 4) | 2});
    CYANE_CHECK_EQ(wm::chest_state(wm::Facing::south), std::uint16_t{(54 << 4) | 3});
    CYANE_CHECK_EQ(wm::chest_state(wm::Facing::west), std::uint16_t{(54 << 4) | 4});
    CYANE_CHECK_EQ(wm::chest_state(wm::Facing::east), std::uint16_t{(54 << 4) | 5});
}

CYANE_TEST(mansion_simple_grid) {
    wm::SimpleGrid grid{11, 11, 5};
    CYANE_CHECK_EQ(grid.width(), 11);
    CYANE_CHECK_EQ(grid.height(), 11);
    CYANE_CHECK_EQ(grid.value_if_outside(), 5);

    grid.set(3, 4, 2);
    CYANE_CHECK_EQ(grid.get(3, 4), 2);
    CYANE_CHECK_EQ(grid.get(4, 4), 0);
    // 越界读 valueIfOutside
    CYANE_CHECK_EQ(grid.get(-1, 4), 5);
    CYANE_CHECK_EQ(grid.get(11, 4), 5);
    CYANE_CHECK_EQ(grid.get(3, 11), 5);

    // setIf 只在当前值等于期望值时写入
    grid.set_if(3, 4, 0, 9);
    CYANE_CHECK_EQ(grid.get(3, 4), 2);
    grid.set_if(3, 4, 2, 9);
    CYANE_CHECK_EQ(grid.get(3, 4), 9);

    // 5 参 set：矩形闭区间，越界格被静默跳过（x = 11 落在 width 之外）
    wm::SimpleGrid rect{11, 11, 5};
    rect.set(0, 0, 11, 1, 7);
    CYANE_CHECK_EQ(rect.get(0, 0), 7);
    CYANE_CHECK_EQ(rect.get(10, 1), 7);
    CYANE_CHECK_EQ(rect.get(0, 2), 0);
    CYANE_CHECK_EQ(rect.get(10, 2), 0);

    // edgesTo：四邻任一是该值
    wm::SimpleGrid edge{5, 5, 0};
    edge.set(2, 2, 1);
    CYANE_CHECK(edge.edges_to(1, 2, 1));
    CYANE_CHECK(edge.edges_to(3, 2, 1));
    CYANE_CHECK(edge.edges_to(2, 3, 1));
    CYANE_CHECK(!edge.edges_to(0, 0, 1));
}

// Grid 构造序列：入口格、外墙格、以及 floorRooms[0]/[1] 的 8388608 标记
CYANE_TEST(mansion_grid_layout) {
    JavaRandom rand{1};
    wm::Grid grid{rand};

    CYANE_CHECK_EQ(grid.entrance_x, 7);
    CYANE_CHECK_EQ(grid.entrance_y, 4);
    CYANE_CHECK_EQ(grid.base_grid.width(), 11);

    // 入口 3x2（entranceX..+1, entranceY..+1）
    CYANE_CHECK_EQ(grid.base_grid.get(7, 4), 3);
    CYANE_CHECK_EQ(grid.base_grid.get(8, 5), 3);
    // 西侧 2
    CYANE_CHECK_EQ(grid.base_grid.get(6, 4), 2);
    // 东侧堵死 5
    CYANE_CHECK_EQ(grid.base_grid.get(9, 4), 5);
    CYANE_CHECK_EQ(grid.base_grid.get(10, 5), 5);
    // 上下两条 5 的横带，以及西端走廊
    CYANE_CHECK_EQ(grid.base_grid.get(0, 0), 5);
    CYANE_CHECK_EQ(grid.base_grid.get(0, 1), 5);
    CYANE_CHECK_EQ(grid.base_grid.get(0, 2), 2);
    CYANE_CHECK(wm::Grid::is_house(grid.base_grid, 7, 4));
    CYANE_CHECK(!wm::Grid::is_house(grid.base_grid, 9, 4));
    CYANE_CHECK(!wm::Grid::is_house(grid.base_grid, 0, 0));

    // floorRooms[0] / [1] 的入口走廊标记
    CYANE_CHECK_EQ(grid.floor_rooms[0].get(8, 4), wm::kFlagCorridor);
    CYANE_CHECK_EQ(grid.floor_rooms[1].get(8, 5), wm::kFlagCorridor);

    // setupThirdFloor：选定房间与邻居都被置 3，floorRooms[2] 在邻居处打走廊标记
    CYANE_CHECK_EQ(grid.third_floor_grid.get(7, 8), 3);
    CYANE_CHECK_EQ(grid.third_floor_grid.get(8, 8), 3);
    CYANE_CHECK_EQ(grid.third_floor_grid.get(0, 0), 5);
    CYANE_CHECK_EQ(grid.floor_rooms[2].get(8, 8), wm::kFlagCorridor);
}

// RoomCollection：三套模板名前缀 + 随机数消耗位置（stairs 分支不消耗）
CYANE_TEST(mansion_room_templates) {
    JavaRandom rand{1};

    CYANE_CHECK(wm::room_template(0, wm::RoomKind::one_by_one, rand, false).starts_with("1x1_a"));
    CYANE_CHECK(
        wm::room_template(0, wm::RoomKind::one_by_one_secret, rand, false).starts_with("1x1_as"));
    CYANE_CHECK(
        wm::room_template(0, wm::RoomKind::one_by_two_side, rand, false).starts_with("1x2_a"));
    CYANE_CHECK(
        wm::room_template(0, wm::RoomKind::one_by_two_front, rand, false).starts_with("1x2_b"));
    CYANE_CHECK(
        wm::room_template(0, wm::RoomKind::one_by_two_secret, rand, false).starts_with("1x2_s"));
    CYANE_CHECK(wm::room_template(0, wm::RoomKind::two_by_two, rand, false).starts_with("2x2_a"));
    CYANE_CHECK_EQ(wm::room_template(0, wm::RoomKind::two_by_two_secret, rand, false),
                   std::string{"2x2_s1"});

    CYANE_CHECK(wm::room_template(1, wm::RoomKind::one_by_one, rand, false).starts_with("1x1_b"));
    CYANE_CHECK(wm::room_template(2, wm::RoomKind::one_by_one, rand, false).starts_with("1x1_b"));

    // SecondFloor / ThirdFloor：stairs 为真时直接给楼梯模板，不消耗随机数
    JavaRandom stairs_rand{7};
    const auto before = std::bit_cast<std::uint64_t>(stairs_rand);
    CYANE_CHECK_EQ(wm::room_template(1, wm::RoomKind::one_by_two_side, stairs_rand, true),
                   std::string{"1x2_c_stairs"});
    CYANE_CHECK_EQ(wm::room_template(2, wm::RoomKind::one_by_two_front, stairs_rand, true),
                   std::string{"1x2_d_stairs"});
    CYANE_CHECK_EQ(wm::room_template(2, wm::RoomKind::two_by_two_secret, stairs_rand, false),
                   std::string{"2x2_s1"});
    CYANE_CHECK(std::bit_cast<std::uint64_t>(stairs_rand) == before);

    // 非 stairs 分支（含头一层的 1x2_side，FirstFloor 忽略 boolean 但照样 nextInt(9)）消耗随机数
    JavaRandom consume_a{11};
    const auto before_plain = std::bit_cast<std::uint64_t>(consume_a);
    CYANE_CHECK(wm::room_template(1, wm::RoomKind::one_by_two_side, consume_a, false)
                    .starts_with("1x2_c"));
    CYANE_CHECK(std::bit_cast<std::uint64_t>(consume_a) != before_plain);

    JavaRandom consume_b{11};
    const auto before_first = std::bit_cast<std::uint64_t>(consume_b);
    CYANE_CHECK(wm::room_template(0, wm::RoomKind::one_by_two_side, consume_b, true)
                    .starts_with("1x2_a"));
    CYANE_CHECK(std::bit_cast<std::uint64_t>(consume_b) != before_first);

    // nextInt(1) 恒为 0，但仍然递推一次种子
    JavaRandom secret_rand{3};
    const auto before_secret = std::bit_cast<std::uint64_t>(secret_rand);
    CYANE_CHECK_EQ(wm::room_template(2, wm::RoomKind::one_by_two_secret, secret_rand, false),
                   std::string{"1x2_se1"});
    CYANE_CHECK(std::bit_cast<std::uint64_t>(secret_rand) != before_secret);
}

// Placer 的组件序列：入口在最前，各零件数量固定
CYANE_TEST(mansion_piece_sequence) {
    wm::MansionPack pack{kStructures};
    JavaRandom rand{1};
    wm::Grid grid{rand};
    wm::Placer placer{[&pack](std::string_view name) { return pack.get(name); }, rand};
    placer.create_mansion(wm::BlockPos{8, 64, 8}, wm::kRotationValues[0], grid);

    const auto& pieces = placer.pieces();
    CYANE_CHECK_EQ(pieces.size(), std::size_t{579});
    CYANE_CHECK(placer.complete());
    CYANE_CHECK(placer.missing().empty());
    CYANE_CHECK_EQ(pack.loaded(), std::size_t{47});

    CYANE_CHECK_EQ(pieces.front().name, std::string{"entrance"});
    // entrance(...) 把锚点挪到 rotation.rotate(WEST) * 9：原版 (8,64,8) - 9 在 X 上
    CYANE_CHECK_EQ(pieces.front().pos.x, -1);
    CYANE_CHECK_EQ(pieces.front().pos.y, 64);
    CYANE_CHECK_EQ(pieces.front().pos.z, 8);

    std::map<std::string, std::size_t> counts;
    for (const auto& piece : pieces) {
        ++counts[piece.name];
    }
    CYANE_CHECK_EQ(counts["wall_flat"], std::size_t{30});
    CYANE_CHECK_EQ(counts["wall_window"], std::size_t{56});
    CYANE_CHECK_EQ(counts["wall_corner"], std::size_t{16});
    CYANE_CHECK_EQ(counts["corridor_floor"], std::size_t{58});
    CYANE_CHECK_EQ(counts["roof"], std::size_t{63});
    CYANE_CHECK_EQ(counts["roof_front"], std::size_t{48});
    CYANE_CHECK_EQ(counts["roof_corner"], std::size_t{11});
    CYANE_CHECK_EQ(counts["roof_inner_corner"], std::size_t{4});
    CYANE_CHECK_EQ(counts["small_wall"], std::size_t{10});
    CYANE_CHECK_EQ(counts["small_wall_corner"], std::size_t{1});

    // updateBoundingBox：所有组件包围盒的并集
    const auto box = placer.bounds();
    CYANE_CHECK_EQ(box.min_x, -59);
    CYANE_CHECK_EQ(box.max_x, 19);
    CYANE_CHECK_EQ(box.min_y, 64);
    CYANE_CHECK_EQ(box.max_y, 94);
    CYANE_CHECK_EQ(box.min_z, -11);
    CYANE_CHECK_EQ(box.max_z, 49);
}

// 完整生成：种子 1、Rotation.NONE、锚点 (8,64,8)（等价于区块 (0,0) 的地面 +1）
CYANE_TEST(mansion_generate_full) {
    wm::MansionPack pack{kStructures};
    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{1};

    CYANE_CHECK(wm::generate_woodland_mansion(pack, target, rand, 8, 64, 8, wm::kRotationValues[0]));
    CYANE_CHECK_EQ(world.writes, std::size_t{121400});
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{110880});
    CYANE_CHECK_EQ(world.count_id(54), std::size_t{33});

    // 代表方块（坐标写死：改生成逻辑会直接炸掉这几个断言）
    CYANE_CHECK_EQ(world.at(8, 64, 8), kPlanksBirch);        // 入口平台：桦木板
    CYANE_CHECK_EQ(world.at(8, 72, 8), kPlanksBirch);        // 二层地板
    CYANE_CHECK_EQ(world.at(-30, 65, 20), kStone);           // 一层大房间的石地板
    CYANE_CHECK_EQ(world.at(5, 66, 24), kCobblestone);       // 圆石基座
    CYANE_CHECK_EQ(world.at(12, 65, 30), kCarpetRed);        // 红色地毯（color=red → meta 14）
    CYANE_CHECK_EQ(world.at(-58, 78, -7), kDarkOakLogZ);     // 深色橡木原木（axis=z → meta 8|1）
    CYANE_CHECK_EQ(world.at(-58, 65, -10), kCobblestoneWall);  // 圆石墙
    CYANE_CHECK_EQ(world.at(-56, 65, -5), kChestEast);       // 数据标记箱子（ChestWest 经旋转）
    // 模板里的空气照写（replacedBlock == null），所以内部空格也在表里
    CYANE_CHECK(world.has(8, 80, 8));
    CYANE_CHECK_EQ(world.at(8, 80, 8), kStateAir);
    // structure_block 永不落地（ignoreStructureBlock = true）
    CYANE_CHECK_EQ(world.count_id(255), std::size_t{0});
    CYANE_CHECK_EQ(world.count_id(217), std::size_t{0});
}

// 数据标记 Chest* → StructureComponent.generateChest：写箱子方块 + 登记
// minecraft:chests/woodland_mansion + 消耗一次 nextLong（不额外消耗随机数）
CYANE_TEST(mansion_loot_chests) {
    wm::MansionPack pack{kStructures};
    FakeWorld world;
    auto target = world.target();

    struct Marker {
        std::array<std::int32_t, 3> pos;
        std::string table;
        std::int64_t seed;
    };
    std::vector<Marker> markers;
    cyane::world::gen::LootChestFn sink =
        [&markers](std::int32_t x, std::int32_t y, std::int32_t z, std::string_view table,
                   std::int64_t seed) {
            markers.push_back(Marker{{x, y, z}, std::string{table}, seed});
        };

    JavaRandom rand{1};
    {
        cyane::world::gen::LootSinkScope scope{&sink};
        CYANE_CHECK(
            wm::generate_woodland_mansion(pack, target, rand, 8, 64, 8, wm::kRotationValues[0]));
    }

    // 种子 1 / Rotation.NONE 下共 6 个 Chest 数据标记（模板里另有 27 口带物品的箱子方块）
    CYANE_CHECK_EQ(markers.size(), std::size_t{6});
    CYANE_CHECK_EQ(markers.front().pos[0], std::int32_t{-56});
    CYANE_CHECK_EQ(markers.front().pos[1], std::int32_t{65});
    CYANE_CHECK_EQ(markers.front().pos[2], std::int32_t{-5});
    for (const auto& marker : markers) {
        CYANE_CHECK(marker.table == "minecraft:chests/woodland_mansion");
        CYANE_CHECK_EQ(block_id(world.at(marker.pos[0], marker.pos[1], marker.pos[2])),
                       std::uint16_t{54});
    }

    // 登记战利品不碰随机数：同一轮不装 sink 时方块与随机状态一致
    FakeWorld plain;
    auto plain_target = plain.target();
    JavaRandom plain_rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, plain_target, plain_rand, 8, 64, 8,
                                              wm::kRotationValues[0]));
    CYANE_CHECK(plain.blocks == world.blocks);
    CYANE_CHECK_EQ(plain_rand.next_int(1 << 20), rand.next_int(1 << 20));
}

CYANE_TEST(mansion_deterministic) {
    wm::MansionPack pack{kStructures};

    FakeWorld first;
    auto first_target = first.target();
    JavaRandom first_rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, first_target, first_rand, 8, 64, 8,
                                              wm::kRotationValues[0]));

    // 同种子同一 rotation：逐块一致
    FakeWorld again;
    auto again_target = again.target();
    JavaRandom again_rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, again_target, again_rand, 8, 64, 8,
                                              wm::kRotationValues[0]));
    CYANE_CHECK(again.blocks == first.blocks);
    CYANE_CHECK_EQ(again.digest(), first.digest());

    // 换种子：整座府邸不同
    FakeWorld other_seed;
    auto other_seed_target = other_seed.target();
    JavaRandom other_seed_rand{2};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, other_seed_target, other_seed_rand, 8, 64, 8,
                                              wm::kRotationValues[0]));
    CYANE_CHECK(other_seed.digest() != first.digest());
    CYANE_CHECK(other_seed.writes != first.writes);

    // 换 rotation：几何对称 → 方块数相同，内容不同
    FakeWorld rotated;
    auto rotated_target = rotated.target();
    JavaRandom rotated_rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, rotated_target, rotated_rand, 8, 64, 8,
                                              wm::kRotationValues[1]));
    CYANE_CHECK_EQ(rotated.writes, first.writes);
    CYANE_CHECK_EQ(rotated.blocks.size(), first.blocks.size());
    CYANE_CHECK(rotated.digest() != first.digest());
}

// 3 参入口先消耗一次 nextInt(4)（WoodlandMansion.Start.create），再转发给显式 rotation 的版本
CYANE_TEST(mansion_auto_rotation) {
    wm::MansionPack pack{kStructures};

    FakeWorld automatic;
    auto automatic_target = automatic.target();
    JavaRandom automatic_rand{5};
    CYANE_CHECK(wm::generate_woodland_mansion(pack, automatic_target, automatic_rand, 8, 64, 8));

    JavaRandom probe{5};
    const auto rotation_index = static_cast<std::size_t>(probe.next_int(4));
    FakeWorld explicit_rotation;
    auto explicit_target = explicit_rotation.target();
    JavaRandom explicit_rand{5};
    (void)explicit_rand.next_int(4);
    CYANE_CHECK(wm::generate_woodland_mansion(pack, explicit_target, explicit_rand, 8, 64, 8,
                                              wm::kRotationValues[rotation_index]));

    CYANE_CHECK(automatic.blocks == explicit_rotation.blocks);
}

// 模板全部缺失时：组件序列照旧（随机数不依赖模板），落盘 0 格、complete() 为假
CYANE_TEST(mansion_missing_templates) {
    JavaRandom rand{1};
    wm::Grid grid{rand};
    wm::Placer placer{
        [](std::string_view) { return wm::MansionModel{}; }, rand};
    placer.create_mansion(wm::BlockPos{8, 64, 8}, wm::kRotationValues[0], grid);

    CYANE_CHECK(!placer.complete());
    CYANE_CHECK(!placer.missing().empty());
    CYANE_CHECK_EQ(placer.pieces().size(), std::size_t{579});
    CYANE_CHECK_EQ(placer.pieces().front().name, std::string{"entrance"});

    FakeWorld world;
    auto target = world.target();
    JavaRandom place_rand{1};
    CYANE_CHECK_EQ(placer.place(target, place_rand), std::size_t{0});
    CYANE_CHECK(world.blocks.empty());
    CYANE_CHECK_EQ(world.writes, std::size_t{0});
}

// TemplateStore 容量已提到 128，府邸需要的 47 份模板能全部装下
CYANE_TEST(mansion_template_store_capacity) {
    TemplateStore store;
    store.set_root(kStructures);

    FakeWorld world;
    auto target = world.target();
    JavaRandom rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(store, target, rand, 8, 64, 8));
    CYANE_CHECK(store.loaded() > 0);
    CYANE_CHECK(store.loaded() <= TemplateStore::kMaxTemplates);
    CYANE_CHECK(world.writes > 0);

    // 同一 store 再来一次：模板已缓存，结果必须一致
    FakeWorld again;
    auto again_target = again.target();
    JavaRandom again_rand{1};
    CYANE_CHECK(wm::generate_woodland_mansion(store, again_target, again_rand, 8, 64, 8));
    CYANE_CHECK(again.blocks == world.blocks);
}
