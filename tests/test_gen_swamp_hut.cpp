#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_swamp_hut.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::kStateAir;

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
constexpr std::uint16_t kSprucePlanks = (5 << 4) | 1;
constexpr std::uint16_t kOakLog = 17 << 4;
constexpr std::uint16_t kOakFence = 85 << 4;
constexpr std::uint16_t kCraftingTable = 58 << 4;
constexpr std::uint16_t kCauldron = 118 << 4;
constexpr std::uint16_t kFlowerPotRedMushroom = 140 << 4;
constexpr std::uint16_t kSpruceStairsNorth = (134 << 4) | 3;
constexpr std::uint16_t kSpruceStairsEast = (134 << 4) | 0;
constexpr std::uint16_t kSpruceStairsWest = (134 << 4) | 1;
constexpr std::uint16_t kSpruceStairsSouth = (134 << 4) | 2;

}  // namespace

// 四角原木柱、云杉地板、四面屋檐楼梯、窗洞、花盆与炼药锅都落在 origin + 局部坐标上
CYANE_TEST(swamp_hut_layout) {
    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{1024};
    CYANE_CHECK(
        cyane::world::gen::generate_swamp_hut(target, rand, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(!world.blocks.empty());
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{384});

    // 四角柱子：(1,0,2)、(5,0,2)、(1,3,7)、(5,3,7)
    CYANE_CHECK_EQ(world.at(101, 64, 202), kOakLog);
    CYANE_CHECK_EQ(world.at(105, 64, 202), kOakLog);
    CYANE_CHECK_EQ(world.at(101, 67, 207), kOakLog);
    CYANE_CHECK_EQ(world.at(105, 67, 207), kOakLog);

    // 云杉地板（局部 3,1,4）与门洞（局部 1,3,4 被挖成空气）
    CYANE_CHECK_EQ(world.at(103, 65, 204), kSprucePlanks);
    CYANE_CHECK_EQ(world.at(101, 67, 204), kStateAir);

    // 屋檐四面楼梯朝向：北(0,4,1)、东(0,4,5)、西(6,4,5)、南(3,4,8)
    CYANE_CHECK_EQ(world.at(100, 68, 201), kSpruceStairsNorth);
    CYANE_CHECK_EQ(world.at(100, 68, 205), kSpruceStairsEast);
    CYANE_CHECK_EQ(world.at(106, 68, 205), kSpruceStairsWest);
    CYANE_CHECK_EQ(world.at(103, 68, 208), kSpruceStairsSouth);

    // 屋内陈设：花盆（局部 1,3,5）、炼药锅（局部 4,2,6）
    CYANE_CHECK_EQ(world.at(101, 67, 205), kFlowerPotRedMushroom);
    CYANE_CHECK_EQ(world.at(104, 66, 206), kCauldron);

    // 写入范围：x 0..6、y -1..4、z 0..8（局部坐标）。
    // y=-1 起的柱脚向下铺到 y=2（FakeWorld 全空气，replaceAirAndLiquidDownwards 直到 y<=1）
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
    CYANE_CHECK_EQ(max_x, kOriginX + 6);
    CYANE_CHECK_EQ(min_y, 2);
    CYANE_CHECK_EQ(max_y, kOriginY + 4);
    CYANE_CHECK_EQ(min_z, kOriginZ);
    CYANE_CHECK_EQ(max_z, kOriginZ + 8);
}

// 柱脚地基（replaceAirAndLiquidDownwards）、门楣栅栏与工作台
CYANE_TEST(swamp_hut_foundation_and_furniture) {
    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{2024};
    CYANE_CHECK(
        cyane::world::gen::generate_swamp_hut(target, rand, kOriginX, kOriginY, kOriginZ));

    // 四根柱子各自的整条柱脚都换成原木：局部 (j,-1,i) 四组 (1,2)/(5,2)/(1,7)/(5,7)
    CYANE_CHECK_EQ(world.at(101, 63, 202), kOakLog);
    CYANE_CHECK_EQ(world.at(105, 63, 202), kOakLog);
    CYANE_CHECK_EQ(world.at(101, 63, 207), kOakLog);
    CYANE_CHECK_EQ(world.at(105, 63, 207), kOakLog);
    // 一直铺到 y=2（循环条件 j > 1）
    CYANE_CHECK_EQ(world.at(101, 2, 202), kOakLog);
    CYANE_CHECK_EQ(world.at(105, 3, 207), kOakLog);
    CYANE_CHECK_EQ(world.at(101, 1, 202), kStateAir);

    // 门楣栅栏（局部 2,3,2 / 3,3,7）与门口立柱栅栏（局部 1,2,1 / 5,2,1）
    CYANE_CHECK_EQ(world.at(102, 67, 202), kOakFence);
    CYANE_CHECK_EQ(world.at(103, 67, 207), kOakFence);
    CYANE_CHECK_EQ(world.at(101, 66, 201), kOakFence);
    CYANE_CHECK_EQ(world.at(105, 66, 201), kOakFence);

    // 工作台（局部 3,2,6）
    CYANE_CHECK_EQ(world.at(103, 66, 206), kCraftingTable);
}

// addComponentParts 不掷随机数：同种子逐块一致，换种子也不变，且 Random 未被推进
CYANE_TEST(swamp_hut_deterministic) {
    FakeWorld first;
    FakeWorld second;
    FakeWorld other;
    auto first_target = first.target();
    auto second_target = second.target();
    auto other_target = other.target();
    cyane::world::gen::JavaRandom rand_a{424242};
    cyane::world::gen::JavaRandom rand_b{424242};
    cyane::world::gen::JavaRandom rand_c{424243};
    CYANE_CHECK(cyane::world::gen::generate_swamp_hut(first_target, rand_a, 0, 70, 0));
    CYANE_CHECK(cyane::world::gen::generate_swamp_hut(second_target, rand_b, 0, 70, 0));
    CYANE_CHECK(cyane::world::gen::generate_swamp_hut(other_target, rand_c, 0, 70, 0));

    CYANE_CHECK(first.blocks == second.blocks);
    CYANE_CHECK(first.blocks == other.blocks);

    // 女巫与 loot 都不经过 generator 的 Random：生成后序列仍停在种子起点
    cyane::world::gen::JavaRandom reference{777};
    cyane::world::gen::JavaRandom untouched{777};
    FakeWorld world;
    auto target = world.target();
    CYANE_CHECK(cyane::world::gen::generate_swamp_hut(target, untouched, kOriginX, kOriginY,
                                                      kOriginZ));
    CYANE_CHECK_EQ(untouched.next_int(1000), reference.next_int(1000));
}
