#include <array>
#include <cstdint>
#include <map>

#include "cyane/world/gen_desert_pyramid.hpp"
#include "cyane/world/noise.hpp"
#include "test_framework.hpp"

namespace {

namespace w = cyane::world;
namespace gen = cyane::world::gen;

using BlockMap = std::map<std::array<std::int32_t, 3>, std::uint16_t>;

struct Fixture {
    BlockMap blocks;
    gen::BlockTarget target{
        .get =
            [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
            const auto it = blocks.find({x, y, z});
            return it == blocks.end() ? w::kStateAir : it->second;
        },
        .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
            blocks[{x, y, z}] = state;
        }};
};

constexpr std::int32_t kOriginX = 100;
constexpr std::int32_t kOriginY = 64;
constexpr std::int32_t kOriginZ = 200;

// 组件局部坐标 -> 世界坐标（origin 是包围盒最小角）
[[nodiscard]] std::uint16_t at(const Fixture& fixture, std::int32_t x, std::int32_t y,
                               std::int32_t z) {
    const auto it = fixture.blocks.find({kOriginX + x, kOriginY + y, kOriginZ + z});
    return it == fixture.blocks.end() ? w::kStateAir : it->second;
}

// 方块状态常量（id << 4 | meta）
constexpr std::uint16_t kChiseled = static_cast<std::uint16_t>((24 << 4) | 1);
constexpr std::uint16_t kSmooth = static_cast<std::uint16_t>((24 << 4) | 2);
constexpr std::uint16_t kSandSlab = static_cast<std::uint16_t>((44 << 4) | 1);
constexpr std::uint16_t kClayOrange = static_cast<std::uint16_t>((159 << 4) | 1);
constexpr std::uint16_t kClayBlue = static_cast<std::uint16_t>((159 << 4) | 11);
constexpr std::uint16_t kStonePressurePlate = static_cast<std::uint16_t>(70 << 4);
constexpr std::uint16_t kTnt = static_cast<std::uint16_t>(46 << 4);
constexpr std::uint16_t kStairs = static_cast<std::uint16_t>(128 << 4);

}  // namespace

// 主体布局：地基、九层台阶、四个错层楼梯、地面纹样、半砖、上层平台与竖井开口
CYANE_TEST(desert_pyramid_layout) {
    Fixture fixture;
    gen::JavaRandom rand(1234);

    CYANE_CHECK(gen::generate_desert_pyramid(fixture.target, rand, kOriginX, kOriginY, kOriginZ));
    CYANE_CHECK(!fixture.blocks.empty());
    CYANE_CHECK(fixture.blocks.size() > 20000);

    // 地基 y = -4..0 的砂岩
    CYANE_CHECK_EQ(at(fixture, 0, -4, 0), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 20, 0, 20), w::kStateSandstone);

    // 台阶：第 i 层外圈实心（x=1/19）、内圈掏空；顶层 y=9 收成一个 1 格洞
    CYANE_CHECK_EQ(at(fixture, 1, 1, 10), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 19, 1, 10), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 10, 1, 10), w::kStateAir);
    CYANE_CHECK_EQ(at(fixture, 9, 9, 9), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 10, 9, 10), w::kStateAir);
    // 入口处二级台阶上的砂岩楼梯：facing=WEST（meta 5-4=1）
    CYANE_CHECK_EQ(at(fixture, 2, 1, 2), static_cast<std::uint16_t>(kStairs | 1));

    // 四个方向的砂岩楼梯（BlockStairs meta = 5 - facing 索引）
    CYANE_CHECK_EQ(at(fixture, 2, 10, 0), static_cast<std::uint16_t>(kStairs | 3));
    CYANE_CHECK_EQ(at(fixture, 2, 10, 4), static_cast<std::uint16_t>(kStairs | 2));
    CYANE_CHECK_EQ(at(fixture, 0, 10, 2), static_cast<std::uint16_t>(kStairs | 0));
    CYANE_CHECK_EQ(at(fixture, 4, 10, 2), static_cast<std::uint16_t>(kStairs | 1));

    // 入口地面纹样：中心 BLUE、四周 ORANGE
    CYANE_CHECK_EQ(at(fixture, 10, 0, 10), kClayBlue);
    CYANE_CHECK_EQ(at(fixture, 9, 0, 9), kClayOrange);
    CYANE_CHECK_EQ(at(fixture, 10, 0, 13), kClayOrange);

    // 楼梯角上的砂岩半砖
    CYANE_CHECK_EQ(at(fixture, 1, 2, 2), kSandSlab);
    CYANE_CHECK_EQ(at(fixture, 19, 2, 2), kSandSlab);

    // 侧廊壁柱：y=1 平滑砂岩、y=2 錾制砂岩
    CYANE_CHECK_EQ(at(fixture, 4, 1, 5), kSmooth);
    CYANE_CHECK_EQ(at(fixture, 4, 2, 5), kChiseled);

    // 二层平台与中央竖井开口
    CYANE_CHECK_EQ(at(fixture, 5, 4, 5), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 10, 4, 10), w::kStateAir);
}

// 地下藏宝室、箱子、向下的砂岩"树根"与随机数不消耗
CYANE_TEST(desert_pyramid_treasure_room) {
    Fixture fixture;
    gen::JavaRandom rand(42);
    gen::JavaRandom control(42);

    CYANE_CHECK(gen::generate_desert_pyramid(fixture.target, rand, kOriginX, kOriginY, kOriginZ));

    // 藏宝室：y=-11..-1 掏空、地板 y=-13 铺 TNT、中心石头压力板
    CYANE_CHECK_EQ(at(fixture, 10, -1, 10), w::kStateAir);
    CYANE_CHECK_EQ(at(fixture, 10, -11, 10), kStonePressurePlate);
    CYANE_CHECK_EQ(at(fixture, 9, -13, 9), kTnt);
    CYANE_CHECK_EQ(at(fixture, 11, -13, 11), kTnt);

    // 四面侧廊的开口（外侧一格錾制砂岩收边）
    CYANE_CHECK_EQ(at(fixture, 10, -10, 8), w::kStateAir);
    CYANE_CHECK_EQ(at(fixture, 10, -10, 7), kChiseled);

    // 四个箱子：NORTH、EAST、SOUTH、WEST 各一个
    CYANE_CHECK_EQ(w::block_id(at(fixture, 10, -11, 8)), w::block_id(w::kStateChest));
    CYANE_CHECK_EQ(w::block_id(at(fixture, 12, -11, 10)), w::block_id(w::kStateChest));
    CYANE_CHECK_EQ(w::block_id(at(fixture, 10, -11, 12)), w::block_id(w::kStateChest));
    CYANE_CHECK_EQ(w::block_id(at(fixture, 8, -11, 10)), w::block_id(w::kStateChest));

    std::int32_t chests = 0;
    for (const auto& entry : fixture.blocks) {
        if (w::block_id(entry.second) == w::block_id(w::kStateChest)) {
            ++chests;
        }
    }
    CYANE_CHECK_EQ(chests, 4);

    // replaceAirAndLiquidDownwards：从 y=-5 一路灌到世界 y=2 为止
    CYANE_CHECK_EQ(at(fixture, 0, -5, 0), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 0, -62, 0), w::kStateSandstone);
    CYANE_CHECK_EQ(at(fixture, 0, -63, 0), w::kStateAir);

    // addComponentParts 只在放置四个箱子时各消耗一次 nextLong（setLootTableSeed）
    for (int i = 0; i < 4; ++i) {
        (void)control.next_long();
    }
    CYANE_CHECK_EQ(rand.next_int(1000), control.next_int(1000));
}

// 所有写入都落在 21×21 的平面范围内；纵向从 y=-14 的藏宝室到 y=+10 的塔顶，
// 加上 replaceAirAndLiquidDownwards 一直灌到世界 y=2。
CYANE_TEST(desert_pyramid_extent) {
    Fixture fixture;
    gen::JavaRandom rand(7);

    CYANE_CHECK(gen::generate_desert_pyramid(fixture.target, rand, kOriginX, kOriginY, kOriginZ));

    for (const auto& entry : fixture.blocks) {
        const auto& pos = entry.first;
        CYANE_CHECK(pos[0] >= kOriginX && pos[0] <= kOriginX + 20);
        CYANE_CHECK(pos[1] >= 2 && pos[1] <= kOriginY + 10);
        CYANE_CHECK(pos[2] >= kOriginZ && pos[2] <= kOriginZ + 20);
    }
}
