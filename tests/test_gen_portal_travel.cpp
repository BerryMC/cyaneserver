#include "test_framework.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_portal_travel.hpp"
#include "cyane/world/noise.hpp"

namespace {

using cyane::world::gen::BlockTarget;
using cyane::world::gen::JavaRandom;
using cyane::world::gen::portal::PortalTarget;
using cyane::world::kStateAir;
using cyane::world::kStateFire;
using cyane::world::kStateOakLeaves;
using cyane::world::kStateObsidian;
using cyane::world::kStateStone;

constexpr std::uint16_t kStandingSign = 63 << 4;
constexpr std::uint16_t kStonePressurePlate = 70 << 4;
constexpr std::uint16_t kWheat = 59 << 4;
constexpr std::uint16_t kSnowLayer = 78 << 4;
constexpr std::uint16_t kWater = 8 << 4;
constexpr std::uint16_t kTorch = 50 << 4;
constexpr std::uint16_t kStructureVoid = 217 << 4;
constexpr std::uint16_t kDoublePlant = 175 << 4;

struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;
    std::uint16_t terrain{kStateAir};
    int writes{0};

    [[nodiscard]] BlockTarget target() {
        return BlockTarget{
            .get = [this](std::int32_t x, std::int32_t y, std::int32_t z) -> std::uint16_t {
                const auto it = blocks.find({x, y, z});
                return it == blocks.end() ? terrain : it->second;
            },
            .set = [this](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t state) {
                ++writes;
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

    void fill(std::int32_t x0, std::int32_t x1, std::int32_t y0, std::int32_t y1,
              std::int32_t z0, std::int32_t z1, std::uint16_t state) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            for (std::int32_t y = y0; y <= y1; ++y) {
                for (std::int32_t z = z0; z <= z1; ++z) {
                    blocks[{x, y, z}] = state;
                }
            }
        }
    }
};

// 石头里凿出一小块空气平台（地板顶面 y = floor_y），够放一个 4×5 门框；
// 其余列全是实心，搜索会快速跳过，测试不必铺满 ±128。
[[nodiscard]] FakeWorld platform_world(std::int32_t floor_y, std::int32_t radius) {
    FakeWorld world;
    world.terrain = kStateStone;
    world.fill(-radius, radius, floor_y + 1, floor_y + 7, -radius, radius, kStateAir);
    return world;
}

// 只有一层地板、其余是空气：地图很小，搜索列离开地板后立刻判失败
[[nodiscard]] FakeWorld thin_floor_world(std::int32_t floor_y, std::int32_t radius) {
    FakeWorld world;
    world.fill(-radius, radius, floor_y, floor_y, -radius, radius, kStateStone);
    return world;
}

// 4×5 门框几何：base 是内部左下角，沿 dir 方向 4 宽、竖直 5 高，内部 2×3。
// along 是相对 base 的轴向格数（dir 已含符号）。
void check_portal_frame(const FakeWorld& world, PortalTarget base, bool along_x, std::int32_t dir,
                        std::uint16_t portal_state) {
    const auto at = [&](std::int32_t along, std::int32_t up) {
        const std::int32_t x = along_x ? base.x + along * dir : base.x;
        const std::int32_t z = along_x ? base.z : base.z + along * dir;
        return world.at(x, base.y + up, z);
    };

    std::size_t frames = 0;
    std::size_t portals = 0;
    for (std::int32_t along = -1; along <= 2; ++along) {
        for (std::int32_t up = -1; up <= 3; ++up) {
            const bool frame = along == -1 || along == 2 || up == -1 || up == 3;
            if (frame) {
                CYANE_CHECK_EQ(at(along, up), kStateObsidian);
                ++frames;
            } else {
                CYANE_CHECK_EQ(at(along, up), portal_state);
                ++portals;
            }
        }
    }
    CYANE_CHECK_EQ(frames, std::size_t{14});
    CYANE_CHECK_EQ(portals, std::size_t{6});
}

}  // namespace

// 方块谓词：World.isAirBlock 只认 Material.AIR；净空判定用 Material.isSolid()
// （告示牌/压力板/树叶的 material 仍是 solid，碰撞盒为空不影响）。
CYANE_TEST(portal_block_predicates) {
    using cyane::world::gen::portal::is_air_state;
    using cyane::world::gen::portal::is_portal_state;
    using cyane::world::gen::portal::is_solid_material;
    using cyane::world::gen::portal::kStatePortalX;
    using cyane::world::gen::portal::kStatePortalZ;

    CYANE_CHECK(is_air_state(kStateAir));
    CYANE_CHECK(!is_air_state(kStateStone));
    CYANE_CHECK(!is_air_state(kStateFire));
    CYANE_CHECK(!is_air_state(kStatePortalX));

    CYANE_CHECK(is_portal_state(kStatePortalX));
    CYANE_CHECK(is_portal_state(kStatePortalZ));
    CYANE_CHECK(!is_portal_state(kStateObsidian));
    CYANE_CHECK(!is_portal_state(kStateAir));

    CYANE_CHECK(is_solid_material(kStateStone));
    CYANE_CHECK(is_solid_material(kStateObsidian));
    CYANE_CHECK(is_solid_material(kStandingSign));
    CYANE_CHECK(is_solid_material(kStonePressurePlate));
    CYANE_CHECK(is_solid_material(kStateOakLeaves));

    CYANE_CHECK(!is_solid_material(kStateAir));
    CYANE_CHECK(!is_solid_material(kWater));
    CYANE_CHECK(!is_solid_material(kTorch));
    CYANE_CHECK(!is_solid_material(kWheat));
    CYANE_CHECK(!is_solid_material(kSnowLayer));
    CYANE_CHECK(!is_solid_material(kDoublePlant));
    CYANE_CHECK(!is_solid_material(kStructureVoid));
    CYANE_CHECK(!is_solid_material(kStateFire));
    CYANE_CHECK(!is_solid_material(kStatePortalX));
    CYANE_CHECK(!is_solid_material(kStatePortalZ));
}

// 平坦地形：最近列 (0,0)、空气柱底 y=9，门框沿 X 轴，消耗一次 nextInt(4)。
CYANE_TEST(portal_make_portal_flat_land) {
    FakeWorld world = platform_world(8, 4);
    auto target = world.target();
    JavaRandom random{6144};
    JavaRandom reference{6144};
    CYANE_CHECK_EQ(reference.next_int(4), 1);

    const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 9.0, 0.5, 16);
    CYANE_CHECK(made.has_value());
    CYANE_CHECK_EQ(*made, (PortalTarget{0, 9, 0}));
    CYANE_CHECK_EQ(world.writes, 20);
    CYANE_CHECK_EQ(world.count_state(cyane::world::gen::portal::kStatePortalX), std::size_t{6});
    CYANE_CHECK_EQ(world.count_state(cyane::world::gen::portal::kStatePortalZ), std::size_t{0});
    CYANE_CHECK_EQ(world.count_state(kStateObsidian), std::size_t{14});
    check_portal_frame(world, *made, true, 1, cyane::world::gen::portal::kStatePortalX);

    // 门框外的地面保持原样
    CYANE_CHECK_EQ(world.at(3, 8, 0), kStateStone);
    CYANE_CHECK_EQ(world.at(0, 7, 0), kStateStone);

    // 随机数只消耗了那一次 nextInt(4)
    CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));
}

// nextInt(4) 的四种结果对应四种朝向（l1 = k3 % 4；i2 为偶数→Z 轴，奇数→X 轴）
CYANE_TEST(portal_make_portal_frame_orientations) {
    struct Case {
        std::uint64_t seed;
        std::int32_t rotation;
        bool along_x;
        std::int32_t dir;
        std::uint16_t portal_state;
    };
    constexpr Case cases[] = {
        {4096, 0, false, 1, cyane::world::gen::portal::kStatePortalZ},
        {6144, 1, true, 1, cyane::world::gen::portal::kStatePortalX},
        {0, 2, false, -1, cyane::world::gen::portal::kStatePortalZ},
        {256, 3, true, -1, cyane::world::gen::portal::kStatePortalX},
    };

    for (const auto& test_case : cases) {
        FakeWorld world = platform_world(8, 4);
        auto target = world.target();
        JavaRandom random{test_case.seed};
        JavaRandom reference{test_case.seed};
        CYANE_CHECK_EQ(reference.next_int(4), test_case.rotation);

        const auto made =
            cyane::world::gen::portal::make_portal(target, random, 0.5, 9.0, 0.5, 16);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(made->x, 0);
        CYANE_CHECK_EQ(made->y, 9);
        CYANE_CHECK_EQ(made->z, 0);
        CYANE_CHECK_EQ(world.writes, 20);
        CYANE_CHECK_EQ(world.count_state(kStateObsidian), std::size_t{14});
        CYANE_CHECK_EQ(world.count_state(test_case.portal_state), std::size_t{6});
        check_portal_frame(world, *made, test_case.along_x, test_case.dir, test_case.portal_state);
        CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));
    }
}

// 落点比较用实体真实坐标（+0.5 - pos）：整数坐标时 x=-1 与 x=0 并列，先扫到的 -1 获胜
CYANE_TEST(portal_make_portal_column_ties) {
    {
        FakeWorld world = platform_world(8, 4);
        auto target = world.target();
        JavaRandom random{6144};
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.0, 9.0, 0.0, 16);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{-1, 9, -1}));
        check_portal_frame(world, *made, true, 1, cyane::world::gen::portal::kStatePortalX);
    }
    {
        FakeWorld world = platform_world(8, 4);
        auto target = world.target();
        JavaRandom random{6144};
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.9, 9.0, 0.5, 16);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{0, 9, 0}));
    }
}

// 第一轮要求 3 层厚净空，只凿出 1 层厚的空腔必须落到第二轮的 4×5×1 判定；
// 搜索半径 16：base=16 命中，base=17 超出范围 → 走 clamp 兜底
CYANE_TEST(portal_make_portal_search_extent) {
    {
        FakeWorld world;
        world.terrain = kStateStone;
        world.fill(15, 18, 21, 24, 0, 0, kStateAir);
        auto target = world.target();
        JavaRandom random{12345};  // nextInt(4) = 1 → 第二轮先试 X 轴
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 21.0, 0.5, 32);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{16, 21, 0}));
        CYANE_CHECK_EQ(world.writes, 20);
        check_portal_frame(world, *made, true, 1, cyane::world::gen::portal::kStatePortalX);
    }
    {
        FakeWorld world;
        world.terrain = kStateStone;
        world.fill(16, 19, 21, 24, 0, 0, kStateAir);
        auto target = world.target();
        JavaRandom random{12345};
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 21.0, 0.5, 32);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{0, 70, 0}));
        CYANE_CHECK_EQ(world.writes, 44);
    }
}

// 全实心：两轮都找不到落点 → clamp(y=0, 70, height-10)，实际落在 y=70。
// actual_height < 80 时 clamp 的 lo > hi，MathHelper.clamp 仍返回 lo。
CYANE_TEST(portal_make_portal_fallback_y70) {
    FakeWorld world;
    world.terrain = kStateStone;
    auto target = world.target();
    JavaRandom random{7};
    JavaRandom reference{7};
    CYANE_CHECK_EQ(reference.next_int(4), 2);

    const auto made = cyane::world::gen::portal::make_portal(target, random, 0.0, 0.0, 0.0, 4);
    CYANE_CHECK(made.has_value());
    CYANE_CHECK_EQ(*made, (PortalTarget{0, 70, 0}));
    CYANE_CHECK_EQ(world.writes, 44);
    CYANE_CHECK_EQ(world.count_state(cyane::world::gen::portal::kStatePortalZ), std::size_t{6});
    CYANE_CHECK_EQ(world.count_state(cyane::world::gen::portal::kStatePortalX), std::size_t{0});
    CYANE_CHECK_EQ(world.count_state(kStateObsidian), std::size_t{18});
    CYANE_CHECK_EQ(world.count_state(kStateAir), std::size_t{12});
    CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));

    // 门框（内部 y=70..72、z=0..1）
    check_portal_frame(world, *made, false, 1, cyane::world::gen::portal::kStatePortalZ);
    // 兜底开凿的气腔：x=±1、y=70..72、z=0..1，以及 y=69 的 6 块黑曜石
    CYANE_CHECK_EQ(world.at(-1, 70, 0), kStateAir);
    CYANE_CHECK_EQ(world.at(1, 72, 1), kStateAir);
    CYANE_CHECK_EQ(world.at(-1, 69, 0), kStateObsidian);
    CYANE_CHECK_EQ(world.at(1, 69, 1), kStateObsidian);
    CYANE_CHECK_EQ(world.at(1, 73, 0), kStateStone);
    CYANE_CHECK_EQ(world.at(0, 68, 0), kStateStone);

    // 兜底门在 y=70，高于 actual_height=4 的扫描上限，搜索看不到它
    CYANE_CHECK(!cyane::world::gen::portal::find_existing_portal(target, 0.0, 0.0, 0.0, 4)
                     .has_value());

    // placeInPortal：第一次找失败 → makePortal → 第二次找仍失败 → 用造出来的坐标
    FakeWorld place_world;
    place_world.terrain = kStateStone;
    auto place_target = place_world.target();
    JavaRandom place_random{7};
    const auto placed = cyane::world::gen::portal::place_in_portal(place_target, place_random,
                                                                  0.0, 0.0, 0.0, 4);
    CYANE_CHECK_EQ(placed, (PortalTarget{0, 70, 0}));
    CYANE_CHECK_EQ(place_world.writes, 44);
}

// 实体 y 很高时 clamp 的上界生效：y=120、height=128 → 落在 118
CYANE_TEST(portal_make_portal_fallback_clamp_upper) {
    FakeWorld world;
    world.terrain = kStateStone;
    auto target = world.target();
    JavaRandom random{3};

    const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 120.0, 0.5, 128);
    CYANE_CHECK(made.has_value());
    CYANE_CHECK_EQ(*made, (PortalTarget{0, 118, 0}));
    CYANE_CHECK_EQ(world.writes, 44);
    CYANE_CHECK_EQ(world.count_state(cyane::world::gen::portal::kStatePortalZ), std::size_t{6});
    CYANE_CHECK_EQ(world.count_state(kStateObsidian), std::size_t{18});
    CYANE_CHECK_EQ(world.count_state(kStateAir), std::size_t{12});
    check_portal_frame(world, *made, false, 1, cyane::world::gen::portal::kStatePortalZ);
    CYANE_CHECK_EQ(world.at(0, 121, 0), kStateObsidian);
    CYANE_CHECK_EQ(world.at(1, 121, 0), kStateStone);
    CYANE_CHECK_EQ(world.at(0, 122, 0), kStateStone);
}

// 竖直净空的边界：空气只有 3 层 → 不够 → 兜底；4 层 → 正好落在最底层
CYANE_TEST(portal_make_portal_min_headroom) {
    {
        FakeWorld world;
        world.terrain = kStateStone;
        world.fill(-8, 8, 9, 11, -8, 8, kStateAir);
        auto target = world.target();
        JavaRandom random{6144};
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 9.0, 0.5, 16);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{0, 70, 0}));
        CYANE_CHECK_EQ(world.writes, 44);
    }
    {
        FakeWorld world;
        world.terrain = kStateStone;
        world.fill(-8, 8, 9, 12, -8, 8, kStateAir);
        auto target = world.target();
        JavaRandom random{6144};
        const auto made = cyane::world::gen::portal::make_portal(target, random, 0.5, 9.0, 0.5, 16);
        CYANE_CHECK(made.has_value());
        CYANE_CHECK_EQ(*made, (PortalTarget{0, 9, 0}));
        CYANE_CHECK_EQ(world.writes, 20);
        check_portal_frame(world, *made, true, 1, cyane::world::gen::portal::kStatePortalX);
    }
}

// 搜索边界：±128 内命中，129 外不命中；只认传送门方块（黑曜石门框不算）；
// y 扫描区间是 [0, actual_height)
CYANE_TEST(portal_find_existing_portal_bounds) {
    using cyane::world::gen::portal::find_existing_portal;
    constexpr std::int32_t kHeight = 4;

    {
        FakeWorld world;
        auto target = world.target();
        CYANE_CHECK(!find_existing_portal(target, 0.5, 2.0, 0.5, kHeight).has_value());
    }
    {
        FakeWorld world;
        world.fill(-1, 2, 0, 2, 0, 0, kStateObsidian);
        auto target = world.target();
        CYANE_CHECK(!find_existing_portal(target, 0.5, 2.0, 0.5, kHeight).has_value());
    }
    {
        FakeWorld world;
        world.blocks[{128, 1, 0}] = cyane::world::gen::portal::kStatePortalX;
        auto target = world.target();
        const auto found = find_existing_portal(target, 0.5, 2.0, 0.5, kHeight);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{128, 1, 0}));
    }
    {
        FakeWorld world;
        world.blocks[{129, 1, 0}] = cyane::world::gen::portal::kStatePortalX;
        auto target = world.target();
        CYANE_CHECK(!find_existing_portal(target, 0.5, 2.0, 0.5, kHeight).has_value());
    }
    {
        FakeWorld world;
        world.blocks[{-128, 0, -128}] = cyane::world::gen::portal::kStatePortalZ;
        auto target = world.target();
        const auto found = find_existing_portal(target, 0.5, 2.0, 0.5, kHeight);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{-128, 0, -128}));
    }
    {
        FakeWorld world;
        world.blocks[{0, kHeight, 0}] = cyane::world::gen::portal::kStatePortalX;
        auto target = world.target();
        CYANE_CHECK(!find_existing_portal(target, 0.5, 2.0, 0.5, kHeight).has_value());
        const auto found = find_existing_portal(target, 0.5, 2.0, 0.5, kHeight + 1);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{0, 4, 0}));
    }
}

// 最近优先：每个传送门列只比较列底那一格；距离并列时先扫到的列获胜（dx 外层、dz 内层）
CYANE_TEST(portal_find_existing_portal_nearest) {
    using cyane::world::gen::portal::find_existing_portal;
    constexpr std::int32_t kHeight = 4;

    {
        FakeWorld world;
        world.fill(0, 0, 1, 3, 0, 0, cyane::world::gen::portal::kStatePortalX);
        auto target = world.target();
        const auto found = find_existing_portal(target, 0.5, 3.0, 0.5, kHeight);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{0, 1, 0}));

        world.blocks[{1, 3, 0}] = cyane::world::gen::portal::kStatePortalX;
        const auto nearer = find_existing_portal(target, 0.5, 3.0, 0.5, kHeight);
        CYANE_CHECK(nearer.has_value());
        CYANE_CHECK_EQ(*nearer, (PortalTarget{1, 3, 0}));
    }
    {
        FakeWorld world;
        world.blocks[{-3, 3, 0}] = cyane::world::gen::portal::kStatePortalX;
        world.blocks[{3, 3, 0}] = cyane::world::gen::portal::kStatePortalX;
        auto target = world.target();
        const auto found = find_existing_portal(target, 0.5, 3.0, 0.5, kHeight);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{-3, 3, 0}));
    }
    {
        FakeWorld world;
        world.blocks[{0, 3, 2}] = cyane::world::gen::portal::kStatePortalZ;
        world.blocks[{2, 3, 0}] = cyane::world::gen::portal::kStatePortalZ;
        auto target = world.target();
        const auto found = find_existing_portal(target, 0.5, 3.0, 0.5, kHeight);
        CYANE_CHECK(found.has_value());
        CYANE_CHECK_EQ(*found, (PortalTarget{0, 3, 2}));
    }
}

// 已有传送门：placeInPortal 直接返回，不造门、不消耗随机数、不写方块
CYANE_TEST(portal_place_in_portal_existing) {
    FakeWorld world;
    world.blocks[{2, 2, 0}] = cyane::world::gen::portal::kStatePortalX;
    world.blocks[{2, 1, 0}] = kStateObsidian;
    auto target = world.target();
    JavaRandom random{555};
    JavaRandom reference{555};

    const auto placed = cyane::world::gen::portal::place_in_portal(target, random, 0.5, 2.0, 0.5, 4);
    CYANE_CHECK_EQ(placed, (PortalTarget{2, 2, 0}));
    CYANE_CHECK_EQ(world.writes, 0);
    CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));
}

// 没有传送门：先造后找，返回找到的列底坐标；第二次调用直接命中，不再写方块
CYANE_TEST(portal_place_in_portal_creates) {
    using cyane::world::gen::portal::place_in_portal;
    FakeWorld world = thin_floor_world(0, 4);
    auto target = world.target();
    JavaRandom random{6144};
    JavaRandom reference{6144};
    CYANE_CHECK_EQ(reference.next_int(4), 1);

    const auto placed = place_in_portal(target, random, 0.5, 1.0, 0.5, 4);
    CYANE_CHECK_EQ(placed, (PortalTarget{0, 1, 0}));
    CYANE_CHECK_EQ(world.writes, 20);
    CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));

    const auto again = place_in_portal(target, random, 0.5, 1.0, 0.5, 4);
    CYANE_CHECK_EQ(again, (PortalTarget{0, 1, 0}));
    CYANE_CHECK_EQ(world.writes, 20);
    CYANE_CHECK_EQ(random.next_int(1000), reference.next_int(1000));
}
