#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_jungle_temple.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::block_id;
using cyane::world::kStateAir;
using cyane::world::kStateCobblestone;
using cyane::world::kStateMossyCobblestone;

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

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kStoneStairsEast = (67 << 4) | 0;
constexpr std::uint16_t kStoneStairsNorth = (67 << 4) | 3;
constexpr std::uint16_t kChiseledStoneBrick = (98 << 4) | 3;
constexpr std::uint16_t kLeverNorth = (69 << 4) | 4;
constexpr std::uint16_t kChestNorth = (54 << 4) | 2;
constexpr std::uint16_t kDispenserNorth = (23 << 4) | 2;
constexpr std::uint16_t kDispenserWest = (23 << 4) | 4;
constexpr std::uint16_t kStickyPistonUp = (29 << 4) | 1;
constexpr std::uint16_t kStickyPistonWest = (29 << 4) | 4;
constexpr std::uint16_t kRepeaterNorth = (93 << 4) | 2;
constexpr std::uint16_t kVineSouth = (106 << 4) | 1;
constexpr std::uint16_t kTripwireHookEast = (131 << 4) | 7;

}  // namespace

// 正门、塔顶、地宫暗室的关键方块都落在 origin + 局部坐标上
CYANE_TEST(jungle_temple_layout) {
    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{1024};
    CYANE_CHECK(cyane::world::gen::generate_jungle_temple(target, rand, kOriginX, kOriginY,
                                                         kOriginZ));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{1746});

    // 台基角落（局部 0,-4,0）：圆石或苔石
    const auto corner = world.at(100, 60, 200);
    CYANE_CHECK(block_id(corner) == 4 || block_id(corner) == 48);

    // 正门台阶（局部 4,0,0）朝北；门洞（局部 1,5,5）被挖空
    CYANE_CHECK_EQ(world.at(104, 64, 200), kStoneStairsNorth);
    CYANE_CHECK_EQ(world.at(101, 69, 205), kStateAir);

    // 内厅栏杆（局部 4,4,5）朝东
    CYANE_CHECK_EQ(world.at(104, 68, 205), kStoneStairsEast);

    // 塔顶（局部 5,9,6）朝北的石阶
    CYANE_CHECK_EQ(world.at(105, 73, 206), kStoneStairsNorth);

    // 地宫主厅：主箱子（局部 8,-3,3）、发射器（局部 3,-2,1）
    CYANE_CHECK_EQ(world.at(108, 61, 203), kChestNorth);
    CYANE_CHECK_EQ(world.at(103, 62, 201), kDispenserNorth);

    // 暗室：凿制石砖（局部 8,-2,11）、拉杆（局部 8,-2,12）、隐藏箱子（局部 9,-3,10）
    CYANE_CHECK_EQ(world.at(108, 62, 211), kChiseledStoneBrick);
    CYANE_CHECK_EQ(world.at(108, 62, 212), kLeverNorth);
    CYANE_CHECK_EQ(world.at(109, 61, 210), kChestNorth);

    // 活塞/中继器机关（局部 9,-2,8 / 10,-2,8 / 10,-2,10）与第二个发射器（局部 9,-2,3）
    CYANE_CHECK_EQ(world.at(109, 62, 208), kStickyPistonUp);
    CYANE_CHECK_EQ(world.at(110, 62, 208), kStickyPistonWest);
    CYANE_CHECK_EQ(world.at(110, 62, 210), kRepeaterNorth);
    CYANE_CHECK_EQ(world.at(109, 62, 203), kDispenserWest);

    // 藤与绊线钩（局部 3,-2,2 / 1,-3,8）
    CYANE_CHECK_EQ(world.at(103, 62, 202), kVineSouth);
    CYANE_CHECK_EQ(world.at(101, 61, 208), kTripwireHookEast);

    // 写入范围：x 0..11、y -4..9、z 0..14（地宫在包围盒下方，不能被裁掉）
    std::int32_t min_x = 1 << 30;
    std::int32_t max_x = -(1 << 30);
    std::int32_t min_y = 1 << 30;
    std::int32_t max_y = -(1 << 30);
    std::int32_t min_z = 1 << 30;
    std::int32_t max_z = -(1 << 30);
    for (const auto& [pos, state] : world.blocks) {
        (void)state;
        min_x = pos[0] < min_x ? pos[0] : min_x;
        max_x = pos[0] > max_x ? pos[0] : max_x;
        min_y = pos[1] < min_y ? pos[1] : min_y;
        max_y = pos[1] > max_y ? pos[1] : max_y;
        min_z = pos[2] < min_z ? pos[2] : min_z;
        max_z = pos[2] > max_z ? pos[2] : max_z;
    }
    CYANE_CHECK_EQ(min_x, kOriginX);
    CYANE_CHECK_EQ(max_x, kOriginX + 11);
    CYANE_CHECK_EQ(min_y, kOriginY - 4);
    CYANE_CHECK_EQ(max_y, kOriginY + 9);
    CYANE_CHECK_EQ(min_z, kOriginZ);
    CYANE_CHECK_EQ(max_z, kOriginZ + 14);
}

// fillWithRandomizedBlocks 的格点选择器：nextFloat() < 0.4F 出圆石，否则苔石。
// 地基底层 y=-4 只会被第一次填充写过，正好用来统计比例。
CYANE_TEST(jungle_temple_stone_selector) {
    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{2024};
    CYANE_CHECK(cyane::world::gen::generate_jungle_temple(target, rand, kOriginX, kOriginY,
                                                         kOriginZ));

    std::int32_t cobble = 0;
    std::int32_t mossy = 0;
    for (std::int32_t x = 0; x < 12; ++x) {
        for (std::int32_t z = 0; z < 15; ++z) {
            const auto state = world.at(kOriginX + x, kOriginY - 4, kOriginZ + z);
            if (state == kStateCobblestone) {
                ++cobble;
            } else if (state == kStateMossyCobblestone) {
                ++mossy;
            }
        }
    }
    CYANE_CHECK_EQ(cobble + mossy, 180);
    // 期望约 0.4 * 180 = 72，取一段宽松但足以发现"没掷随机数"的区间
    CYANE_CHECK(cobble > 40 && cobble < 105);
}

// 随机数顺序确定：同种子逐块一致，换种子只有石头纹样变化、受力方块位置不变
CYANE_TEST(jungle_temple_random_sequence) {
    FakeWorld first;
    FakeWorld second;
    FakeWorld other;
    auto first_target = first.target();
    auto second_target = second.target();
    auto other_target = other.target();
    cyane::world::gen::JavaRandom rand_a{424242};
    cyane::world::gen::JavaRandom rand_b{424242};
    cyane::world::gen::JavaRandom rand_c{424243};
    CYANE_CHECK(
        cyane::world::gen::generate_jungle_temple(first_target, rand_a, 0, 70, 0));
    CYANE_CHECK(
        cyane::world::gen::generate_jungle_temple(second_target, rand_b, 0, 70, 0));
    CYANE_CHECK(
        cyane::world::gen::generate_jungle_temple(other_target, rand_c, 0, 70, 0));

    CYANE_CHECK(first.blocks == second.blocks);
    CYANE_CHECK(first.blocks != other.blocks);
    CYANE_CHECK_EQ(first.blocks.size(), other.blocks.size());

    // 机关方块不随种子变化
    CYANE_CHECK_EQ(other.at(9, 68, 8), kStickyPistonUp);
    CYANE_CHECK_EQ(other.at(9, 67, 10), kChestNorth);
}
