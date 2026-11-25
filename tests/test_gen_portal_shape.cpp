#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_portal_shape.hpp"
#include "test_framework.hpp"

namespace {

namespace w = cyane::world;
namespace gen = cyane::world::gen;
namespace portal = cyane::world::gen::portal;

using BlockMap = std::map<std::array<std::int32_t, 3>, std::uint16_t>;

constexpr std::uint16_t kObsidian = static_cast<std::uint16_t>(49 << 4);
constexpr std::uint16_t kStone = static_cast<std::uint16_t>(1 << 4);
constexpr std::uint16_t kFire = static_cast<std::uint16_t>(51 << 4);
constexpr std::uint16_t kPortalX = static_cast<std::uint16_t>((90 << 4) | 1);
constexpr std::uint16_t kPortalZ = static_cast<std::uint16_t>((90 << 4) | 2);

constexpr std::int32_t kX = 100;  // 内腔西南角（X 轴门面在 XY 平面）
constexpr std::int32_t kY = 64;
constexpr std::int32_t kZ = 200;

struct Fixture {
    BlockMap blocks;

    [[nodiscard]] gen::BlockTarget target() {
        return gen::BlockTarget{
            .get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                const auto it = blocks.find({x, y, z});
                return it == blocks.end() ? w::kStateAir : it->second;
            },
            .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                blocks[{x, y, z}] = state;
            }};
    }

    void set(std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
        blocks[{x, y, z}] = state;
    }

    [[nodiscard]] std::uint16_t at(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto it = blocks.find({x, y, z});
        return it == blocks.end() ? w::kStateAir : it->second;
    }

    [[nodiscard]] std::size_t portal_blocks() const {
        std::size_t count = 0;
        for (const auto& [pos, state] : blocks) {
            if (w::block_id(state) == portal::kPortalId) {
                ++count;
            }
        }
        return count;
    }
};

// X 轴门面（XY 平面，z = kZ）：内腔 x = kX..kX+width-1，y = kY..kY+height-1
void build_x_frame(Fixture& fixture, int width, int height) {
    for (int i = -1; i <= width; ++i) {
        fixture.set(kX + i, kY - 1, kZ, kObsidian);
        fixture.set(kX + i, kY + height, kZ, kObsidian);
    }
    for (int j = -1; j <= height; ++j) {
        fixture.set(kX - 1, kY + j, kZ, kObsidian);
        fixture.set(kX + width, kY + j, kZ, kObsidian);
    }
}

// Z 轴门面（ZY 平面，x = kX）：内腔 z = kZ..kZ+width-1
void build_z_frame(Fixture& fixture, int width, int height) {
    for (int i = -1; i <= width; ++i) {
        fixture.set(kX, kY - 1, kZ + i, kObsidian);
        fixture.set(kX, kY + height, kZ + i, kObsidian);
    }
    for (int j = -1; j <= height; ++j) {
        fixture.set(kX, kY + j, kZ - 1, kObsidian);
        fixture.set(kX, kY + j, kZ + width, kObsidian);
    }
}

}  // namespace

// 3x4 内腔：宽高、东端 bottomLeft、点火位置无关性
CYANE_TEST(portal_measure_x_shape) {
    Fixture fixture;
    build_x_frame(fixture, 3, 4);
    fixture.set(kX, kY, kZ, kFire);
    gen::BlockTarget target = fixture.target();

    const auto west = portal::measure(target, kX, kY, kZ, portal::Axis::x);
    CYANE_CHECK(west.has_value());
    if (west) {
        CYANE_CHECK_EQ(west->width, 3);
        CYANE_CHECK_EQ(west->height, 4);
        CYANE_CHECK_EQ(west->portal_block_count, 0);
        CYANE_CHECK(west->axis == portal::Axis::x);
        // leftDir = EAST，故 bottomLeft 是内腔东端
        CYANE_CHECK_EQ(west->origin[0], kX + 2);
        CYANE_CHECK_EQ(west->origin[1], kY);
        CYANE_CHECK_EQ(west->origin[2], kZ);
    }

    // 从内腔东端/中间量到的形状必须一致
    const auto east = portal::measure(target, kX + 2, kY, kZ, portal::Axis::x);
    CYANE_CHECK(east.has_value());
    if (east) {
        CYANE_CHECK_EQ(east->width, 3);
        CYANE_CHECK_EQ(east->height, 4);
        CYANE_CHECK_EQ(east->origin[0], kX + 2);
    }
    fixture.set(kX + 1, kY, kZ, kFire);
    const auto middle = portal::measure(target, kX + 1, kY, kZ, portal::Axis::x);
    CYANE_CHECK(middle.has_value());
    if (middle) {
        CYANE_CHECK_EQ(middle->origin[0], kX + 2);
    }
}

// Z 轴门面：leftDir = NORTH，bottomLeft 是内腔北端
CYANE_TEST(portal_measure_z_shape) {
    Fixture fixture;
    build_z_frame(fixture, 3, 4);
    fixture.set(kX, kY, kZ, kFire);
    gen::BlockTarget target = fixture.target();

    const auto north = portal::measure(target, kX, kY, kZ, portal::Axis::z);
    CYANE_CHECK(north.has_value());
    if (north) {
        CYANE_CHECK_EQ(north->width, 3);
        CYANE_CHECK_EQ(north->height, 4);
        CYANE_CHECK(north->axis == portal::Axis::z);
        CYANE_CHECK_EQ(north->origin[0], kX);
        CYANE_CHECK_EQ(north->origin[1], kY);
        CYANE_CHECK_EQ(north->origin[2], kZ);
    }

    const auto south = portal::measure(target, kX, kY, kZ + 2, portal::Axis::z);
    CYANE_CHECK(south.has_value());
    if (south) {
        CYANE_CHECK_EQ(south->width, 3);
        CYANE_CHECK_EQ(south->origin[2], kZ);
    }
}

// 最小尺寸 2x3：两轴都能量出并点亮
CYANE_TEST(portal_measure_min_frame) {
    Fixture x_fixture;
    build_x_frame(x_fixture, 2, 3);
    gen::BlockTarget x_target = x_fixture.target();
    const auto x_size = portal::measure(x_target, kX, kY, kZ, portal::Axis::x);
    CYANE_CHECK(x_size.has_value());
    if (x_size) {
        CYANE_CHECK_EQ(x_size->width, 2);
        CYANE_CHECK_EQ(x_size->height, 3);
        CYANE_CHECK_EQ(x_size->origin[0], kX + 1);
    }
    CYANE_CHECK(portal::try_spawn_portal(x_target, kX, kY, kZ));
    CYANE_CHECK_EQ(x_fixture.portal_blocks(), static_cast<std::size_t>(6));
    CYANE_CHECK_EQ(x_fixture.at(kX, kY, kZ), kPortalX);
    CYANE_CHECK_EQ(x_fixture.at(kX + 1, kY + 2, kZ), kPortalX);

    Fixture z_fixture;
    build_z_frame(z_fixture, 2, 3);
    gen::BlockTarget z_target = z_fixture.target();
    const auto z_size = portal::measure(z_target, kX, kY, kZ, portal::Axis::z);
    CYANE_CHECK(z_size.has_value());
    if (z_size) {
        CYANE_CHECK_EQ(z_size->width, 2);
        CYANE_CHECK_EQ(z_size->height, 3);
        CYANE_CHECK_EQ(z_size->origin[2], kZ);
    }
    CYANE_CHECK(portal::try_spawn_portal(z_target, kX, kY, kZ));
    CYANE_CHECK_EQ(z_fixture.portal_blocks(), static_cast<std::size_t>(6));
    CYANE_CHECK_EQ(z_fixture.at(kX, kY, kZ), kPortalZ);
}

// 最大尺寸 21x21：宽 21 走满数格上限，高 21 走满高度上限
CYANE_TEST(portal_measure_max_frame) {
    Fixture fixture;
    build_x_frame(fixture, 21, 21);
    fixture.set(kX + 10, kY, kZ, kFire);
    gen::BlockTarget target = fixture.target();

    const auto size = portal::measure(target, kX + 10, kY, kZ, portal::Axis::x);
    CYANE_CHECK(size.has_value());
    if (size) {
        CYANE_CHECK_EQ(size->width, 21);
        CYANE_CHECK_EQ(size->height, 21);
        CYANE_CHECK_EQ(size->origin[0], kX + 20);
    }

    CYANE_CHECK(portal::try_spawn_portal(target, kX + 10, kY, kZ));
    CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(441));
    CYANE_CHECK_EQ(fixture.at(kX, kY, kZ), kPortalX);
    CYANE_CHECK_EQ(fixture.at(kX + 20, kY + 20, kZ), kPortalX);
    CYANE_CHECK_EQ(fixture.at(kX + 9, kY, kZ), kPortalX);
    // 边框与门外的方块不受影响
    CYANE_CHECK_EQ(fixture.at(kX - 1, kY - 1, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX + 21, kY + 21, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX + 10, kY + 22, kZ), w::kStateAir);
}

// 点火位置在半空：先向下 3 格落到门内底面再量
CYANE_TEST(portal_measure_descent_to_floor) {
    Fixture fixture;
    build_x_frame(fixture, 3, 5);
    fixture.set(kX + 1, kY + 3, kZ, kFire);
    gen::BlockTarget target = fixture.target();

    const auto size = portal::measure(target, kX + 1, kY + 3, kZ, portal::Axis::x);
    CYANE_CHECK(size.has_value());
    if (size) {
        CYANE_CHECK_EQ(size->width, 3);
        CYANE_CHECK_EQ(size->height, 5);
        CYANE_CHECK_EQ(size->origin[1], kY);
    }
}

// 尺寸越界：宽 1、高 2、宽 22、高 22 都不成立
CYANE_TEST(portal_measure_rejects_size_limits) {
    // 宽 1：内腔只有 1 列，width < 2
    {
        Fixture fixture;
        build_x_frame(fixture, 1, 3);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 高 2：height < 3
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 2);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 宽 22：getDistanceUntilEdge 数到 22 才碰到边框，> 21 被拒
    {
        Fixture fixture;
        build_x_frame(fixture, 22, 3);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX + 11, kY, kZ, portal::Axis::x).has_value());
    }
    // 高 22：高度扫到 21 封顶后顶梁不在 up(21)，被拒
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 22);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
}

// 边框不完整、内腔被堵、点火位置不在地面：全部不成立
CYANE_TEST(portal_measure_rejects_broken_frame) {
    // 材质不对（石头冒充黑曜石）
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX - 1, kY + 1, kZ, kStone);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 底面在某一列缺失
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 1, kY - 1, kZ, w::kStateAir);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 侧壁中间破洞
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 3, kY + 1, kZ, w::kStateAir);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 顶梁缺失
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 1, kY + 4, kZ, w::kStateAir);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 内腔有实心方块
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 1, kY + 1, kZ, kStone);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX, kY, kZ, portal::Axis::x).has_value());
    }
    // 点火位置下方不是黑曜石（贴地是石头）
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 1, kY - 1, kZ, kStone);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX + 1, kY, kZ, portal::Axis::x).has_value());
    }
    // 顶梁之上一格：下方虽是黑曜石，但横向扩张碰到空气，不成立
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX + 1, kY + 5, kZ, portal::Axis::x).has_value());
    }
    // 起点就在左边框上：i=0 即黑曜石，距离为 -1
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::measure(target, kX - 1, kY, kZ, portal::Axis::x).has_value());
    }
}

// 门面朝向与测量轴不符时不成立
CYANE_TEST(portal_measure_rejects_wrong_axis) {
    Fixture x_fixture;
    build_x_frame(x_fixture, 3, 4);
    gen::BlockTarget x_target = x_fixture.target();
    CYANE_CHECK(not portal::measure(x_target, kX, kY, kZ, portal::Axis::z).has_value());
    // 轴向量错不影响点亮：trySpawnPortal 先试 X 再试 Z
    CYANE_CHECK(portal::try_spawn_portal(x_target, kX, kY, kZ));
    CYANE_CHECK_EQ(x_fixture.portal_blocks(), static_cast<std::size_t>(12));
    CYANE_CHECK_EQ(x_fixture.at(kX, kY, kZ), kPortalX);

    Fixture z_fixture;
    build_z_frame(z_fixture, 3, 4);
    gen::BlockTarget z_target = z_fixture.target();
    CYANE_CHECK(not portal::measure(z_target, kX, kY, kZ, portal::Axis::x).has_value());

    // 正确轴向才点亮
    CYANE_CHECK_EQ(z_fixture.portal_blocks(), static_cast<std::size_t>(0));
    CYANE_CHECK(portal::try_spawn_portal(z_target, kX, kY, kZ));
    CYANE_CHECK_EQ(z_fixture.portal_blocks(), static_cast<std::size_t>(12));
    CYANE_CHECK_EQ(z_fixture.at(kX, kY, kZ), kPortalZ);
}

// X 轴点亮：内腔铺满 meta 1，边框与门外不变；重复点亮被拒
CYANE_TEST(portal_spawn_x_fills_interior) {
    Fixture fixture;
    build_x_frame(fixture, 3, 4);
    gen::BlockTarget target = fixture.target();

    CYANE_CHECK(portal::try_spawn_portal(target, kX, kY, kZ));
    CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(12));
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j) {
            CYANE_CHECK_EQ(fixture.at(kX + i, kY + j, kZ), kPortalX);
        }
    }
    CYANE_CHECK_EQ(fixture.at(kX - 1, kY, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX + 3, kY + 3, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX, kY - 1, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX, kY + 4, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX, kY, kZ + 1), w::kStateAir);

    // 内部已有点亮的传送门方块 -> portalBlockCount != 0，不再重复点亮
    const auto lit = portal::measure(target, kX, kY, kZ, portal::Axis::x);
    CYANE_CHECK(lit.has_value());
    if (lit) {
        CYANE_CHECK_EQ(lit->portal_block_count, 12);
    }
    CYANE_CHECK(not portal::try_spawn_portal(target, kX + 1, kY + 1, kZ));
    CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(12));
}

// Z 轴点亮：meta 2
CYANE_TEST(portal_spawn_z_fills_interior) {
    Fixture fixture;
    build_z_frame(fixture, 4, 3);
    gen::BlockTarget target = fixture.target();

    CYANE_CHECK(portal::try_spawn_portal(target, kX, kY, kZ + 1));
    CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(12));
    CYANE_CHECK_EQ(fixture.at(kX, kY, kZ), kPortalZ);
    CYANE_CHECK_EQ(fixture.at(kX, kY + 2, kZ + 3), kPortalZ);
    CYANE_CHECK_EQ(fixture.at(kX, kY - 1, kZ), kObsidian);
    CYANE_CHECK_EQ(fixture.at(kX + 1, kY, kZ), w::kStateAir);
}

// 只点亮了一部分的门：portalBlockCount 非零，拒绝再次点亮
CYANE_TEST(portal_spawn_rejects_partially_lit) {
    Fixture fixture;
    build_x_frame(fixture, 3, 4);
    fixture.set(kX, kY, kZ, kPortalX);
    fixture.set(kX + 1, kY, kZ, kPortalX);
    fixture.set(kX + 2, kY, kZ, kPortalX);
    gen::BlockTarget target = fixture.target();

    const auto size = portal::measure(target, kX, kY, kZ, portal::Axis::x);
    CYANE_CHECK(size.has_value());
    if (size) {
        CYANE_CHECK_EQ(size->width, 3);
        CYANE_CHECK_EQ(size->height, 4);
        CYANE_CHECK_EQ(size->portal_block_count, 3);
    }
    CYANE_CHECK(not portal::try_spawn_portal(target, kX, kY, kZ));
    CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(3));
    CYANE_CHECK_EQ(fixture.at(kX + 1, kY + 2, kZ), w::kStateAir);
}

// 形状不成立时 trySpawnPortal 必须完全不写方块
CYANE_TEST(portal_spawn_rejects_invalid_shape) {
    // 石头伪框
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        for (int i = -1; i <= 3; ++i) {
            fixture.set(kX + i, kY - 1, kZ, kStone);
            fixture.set(kX + i, kY + 4, kZ, kStone);
        }
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::try_spawn_portal(target, kX, kY, kZ));
        CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(0));
    }
    // 顶梁缺失
    {
        Fixture fixture;
        build_x_frame(fixture, 3, 4);
        fixture.set(kX + 1, kY + 4, kZ, w::kStateAir);
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::try_spawn_portal(target, kX, kY, kZ));
        CYANE_CHECK_EQ(fixture.portal_blocks(), static_cast<std::size_t>(0));
    }
    // 空世界
    {
        Fixture fixture;
        gen::BlockTarget target = fixture.target();
        CYANE_CHECK(not portal::try_spawn_portal(target, kX, kY, kZ));
        CYANE_CHECK(fixture.blocks.empty());
    }
}
