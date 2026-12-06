#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/world/blocks.hpp"
#include "cyane/world/gen_end_city.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/template_place.hpp"

namespace {

namespace ec = cyane::world::gen::end_city;

using cyane::world::block_id;
using cyane::world::kStateAir;
using cyane::world::kStateStone;
using cyane::world::tpl::Rotation;

// 原版状态编码 id << 4 | meta
constexpr std::uint16_t kPurpurBlock = static_cast<std::uint16_t>(201 << 4);
constexpr std::uint16_t kPurpurPillar = static_cast<std::uint16_t>(202 << 4);
constexpr std::uint16_t kPurpurPillarZ = static_cast<std::uint16_t>((202 << 4) | 8);
constexpr std::uint16_t kEndRod = static_cast<std::uint16_t>(198 << 4);
constexpr std::uint16_t kChest = static_cast<std::uint16_t>(54 << 4);
constexpr std::uint16_t kEnderChest = static_cast<std::uint16_t>(130 << 4);
constexpr std::uint16_t kBrewingStand = static_cast<std::uint16_t>(117 << 4);
constexpr std::uint16_t kSkull = static_cast<std::uint16_t>(144 << 4);

// 用 std::map 支撑 BlockTarget 的读写；未写过的坐标按空气处理
struct FakeWorld {
    std::map<std::array<std::int32_t, 3>, std::uint16_t> blocks;
    std::size_t writes{0};

    [[nodiscard]] cyane::world::gen::BlockTarget target() {
        return cyane::world::gen::BlockTarget{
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
};

// 区块 (0,0) 的锚点：chunk*16+8
constexpr std::int32_t kOriginX = 8;
constexpr std::int32_t kOriginY = 64;
constexpr std::int32_t kOriginZ = 8;
constexpr std::uint64_t kSeed = 12345;

[[nodiscard]] bool same_pieces(const ec::Builder& lhs, const ec::Builder& rhs) {
    if (lhs.pieces().size() != rhs.pieces().size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.pieces().size(); ++i) {
        const auto& a = lhs.pieces()[i];
        const auto& b = rhs.pieces()[i];
        const auto& lhs_box = a.box;
        const auto& rhs_box = b.box;
        if (a.kind != b.kind || a.pos != b.pos || a.rotation != b.rotation ||
            a.overwrite != b.overwrite || a.component_type != b.component_type ||
            lhs_box.min_x != rhs_box.min_x || lhs_box.min_y != rhs_box.min_y ||
            lhs_box.min_z != rhs_box.min_z || lhs_box.max_x != rhs_box.max_x ||
            lhs_box.max_y != rhs_box.max_y || lhs_box.max_z != rhs_box.max_z) {
            return false;
        }
    }
    return true;
}

}  // namespace

// 区块 (0,0)、种子 12345：四层塔身固定在锚点上，末地烛/箱子/船等关键方块落点正确
CYANE_TEST(end_city_layout_and_key_blocks) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures");

    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{kSeed};
    ec::Builder builder{store, rand};

    CYANE_CHECK(builder.ready());
    CYANE_CHECK(builder.start(kOriginX, kOriginY, kOriginZ, ec::rotation_for_chunk(0, 0)));
    CYANE_CHECK_EQ(builder.pieces().size(), std::size_t{62});

    // startHouseTower 的四层链：base_floor -> second_floor -> third_floor -> third_roof
    CYANE_CHECK(builder.pieces()[0].kind == ec::Kind::base_floor);
    CYANE_CHECK(builder.pieces()[1].kind == ec::Kind::second_floor);
    CYANE_CHECK(builder.pieces()[2].kind == ec::Kind::third_floor);
    CYANE_CHECK(builder.pieces()[3].kind == ec::Kind::third_roof);
    const std::array<std::int32_t, 3> base_pos{8, 64, 8};
    const std::array<std::int32_t, 3> second_pos{9, 64, 9};
    const std::array<std::int32_t, 3> third_pos{10, 68, 10};
    const std::array<std::int32_t, 3> roof_pos{11, 76, 11};
    CYANE_CHECK(builder.pieces()[0].pos == base_pos);
    CYANE_CHECK(builder.pieces()[1].pos == second_pos);
    CYANE_CHECK(builder.pieces()[2].pos == third_pos);
    CYANE_CHECK(builder.pieces()[3].pos == roof_pos);
    CYANE_CHECK(builder.pieces()[3].rotation == Rotation::clockwise_180);
    CYANE_CHECK(builder.pieces()[3].overwrite);

    const auto written = builder.place(target);
    CYANE_CHECK_EQ(written, std::size_t{27772});
    CYANE_CHECK_EQ(world.blocks.size(), std::size_t{26960});

    // base_floor：地板紫珀块、四角紫珀柱（局部 (1,1,1) 经 180° 旋转到 (7,65,7)）
    CYANE_CHECK_EQ(world.at(7, 64, 7), kPurpurBlock);
    CYANE_CHECK_EQ(world.at(7, 65, 7), kPurpurPillar);
    // second_floor 的柱脚（局部 (1,5,1)）
    CYANE_CHECK_EQ(world.at(8, 69, 8), kPurpurPillar);
    // third_floor 的柱脚（局部 (1,5,1)）
    CYANE_CHECK_EQ(world.at(9, 73, 9), kPurpurPillar);
    // third_roof 两角的末地烛（局部 (1,1,1) 与 (14,1,14)）
    CYANE_CHECK_EQ(world.at(10, 77, 10), kEndRod);
    CYANE_CHECK_EQ(world.at(-3, 77, -3), kEndRod);
    // tower_base 的横向紫珀柱（axis=Z 的 meta 8 经 180° 旋转仍是 Z 轴）
    CYANE_CHECK_EQ(world.at(5, 78, 6), kPurpurPillarZ);
    // 塔顶战利品：末影箱 + 箱子（third_floor_c 内）
    CYANE_CHECK_EQ(world.at(11, 145, 2), kEnderChest);
    CYANE_CHECK_EQ(world.at(11, 145, 3), kChest);
    // 船：船头的龙头（骷髅）与船舱里的酿造台
    CYANE_CHECK_EQ(world.at(39, 139, -94), kSkull);
    CYANE_CHECK_EQ(world.at(39, 138, -69), kBrewingStand);

    // OVERWRITE 模式连空气一起写：(8,64,8) 是 base_floor 模板里的空气格，必须被清空
    CYANE_CHECK(world.has(8, 64, 8));
    CYANE_CHECK_EQ(world.at(8, 64, 8), kStateAir);

    // 组件 kind 统计：整座城只有 1 条船（shipCreated 全局只置一次）
    std::size_t ships = 0;
    std::size_t bases = 0;
    for (const auto& piece : builder.pieces()) {
        if (piece.kind == ec::Kind::ship) {
            ++ships;
        }
        if (piece.kind == ec::Kind::base_floor) {
            ++bases;
        }
    }
    CYANE_CHECK_EQ(ships, std::size_t{1});
    CYANE_CHECK_EQ(bases, std::size_t{6});

    // StructureStart.updateBoundingBox
    const auto box = builder.bounds();
    CYANE_CHECK_EQ(box.min_x, -5);
    CYANE_CHECK_EQ(box.max_x, 62);
    CYANE_CHECK_EQ(box.min_y, 64);
    CYANE_CHECK_EQ(box.max_y, 154);
    CYANE_CHECK_EQ(box.min_z, -94);
    CYANE_CHECK_EQ(box.max_z, 33);
}

// 同种子两次生成逐块一致；换种子整体不同
CYANE_TEST(end_city_deterministic) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures");

    FakeWorld first;
    FakeWorld second;
    FakeWorld other;
    auto first_target = first.target();
    auto second_target = second.target();
    auto other_target = other.target();

    cyane::world::gen::JavaRandom rand_a{kSeed};
    cyane::world::gen::JavaRandom rand_b{kSeed};
    cyane::world::gen::JavaRandom rand_c{kSeed + 1};
    ec::Builder builder_a{store, rand_a};
    ec::Builder builder_b{store, rand_b};
    ec::Builder builder_c{store, rand_c};

    CYANE_CHECK(builder_a.start(0, 70, 0, Rotation::none));
    CYANE_CHECK(builder_b.start(0, 70, 0, Rotation::none));
    CYANE_CHECK(builder_c.start(0, 70, 0, Rotation::none));
    CYANE_CHECK(same_pieces(builder_a, builder_b));
    CYANE_CHECK(!same_pieces(builder_a, builder_c));

    (void)builder_a.place(first_target);
    (void)builder_b.place(second_target);
    (void)builder_c.place(other_target);
    CYANE_CHECK(first.blocks == second.blocks);
    CYANE_CHECK(first.blocks != other.blocks);
    CYANE_CHECK_EQ(first.writes, second.writes);
    CYANE_CHECK(first.writes > 0);
}

// generate_end_city：锚点反推区块坐标取朝向，结果与显式 Builder 完全一致
CYANE_TEST(end_city_entry_point) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures");

    constexpr std::int32_t origin_x = 24;
    constexpr std::int32_t origin_y = 70;
    constexpr std::int32_t origin_z = -8;
    const auto rotation = ec::rotation_for_chunk(1, -1);

    FakeWorld via_entry;
    FakeWorld via_builder;
    auto entry_target = via_entry.target();
    auto builder_target = via_builder.target();

    cyane::world::gen::JavaRandom rand_a{777};
    cyane::world::gen::JavaRandom rand_b{777};
    CYANE_CHECK(cyane::world::gen::generate_end_city(store, entry_target, rand_a, origin_x,
                                                     origin_y, origin_z));

    ec::Builder builder{store, rand_b};
    CYANE_CHECK(builder.start(origin_x, origin_y, origin_z, rotation));
    CYANE_CHECK_EQ(builder.place(builder_target), via_entry.writes);
    CYANE_CHECK(via_entry.blocks == via_builder.blocks);

    // 朝向来自 new Random(chunkX + chunkZ * 10387313)（区块 (0,0) 落在 CLOCKWISE_180）
    CYANE_CHECK(ec::rotation_for_chunk(0, 0) == Rotation::clockwise_180);
    CYANE_CHECK(ec::rotation_for_chunk(-2, 0) == Rotation::clockwise_90);
    CYANE_CHECK(ec::rotation_for_chunk(1, -1) == rotation);
}

// canSpawnStructureAtCoords 的网格：每个 20×20 区块恰好一个起始区块
CYANE_TEST(end_city_start_grid) {
    for (std::int32_t cell_x = -2; cell_x <= 1; ++cell_x) {
        for (std::int32_t cell_z = -2; cell_z <= 1; ++cell_z) {
            std::int32_t starts = 0;
            for (std::int32_t dx = 0; dx < ec::kCitySpacing; ++dx) {
                for (std::int32_t dz = 0; dz < ec::kCitySpacing; ++dz) {
                    if (ec::is_start(20240601,
                                     cell_x * ec::kCitySpacing + dx,
                                     cell_z * ec::kCitySpacing + dz)) {
                        ++starts;
                    }
                }
            }
            CYANE_CHECK_EQ(starts, 1);
        }
    }
    CYANE_CHECK(ec::is_start(20240601, 3, 7));
    CYANE_CHECK(!ec::is_start(20240601, 3, 8));
}

// 模板缺失时安全失败：不写方块、不消耗随机数
CYANE_TEST(end_city_missing_templates) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures/does_not_exist");

    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{1};
    ec::Builder builder{store, rand};
    CYANE_CHECK(!builder.ready());
    CYANE_CHECK(!builder.start(0, 64, 0, Rotation::none));
    CYANE_CHECK_EQ(builder.place(target), std::size_t{0});
    CYANE_CHECK(world.blocks.empty());

    cyane::world::gen::JavaRandom entry_rand{1};
    CYANE_CHECK(!cyane::world::gen::generate_end_city(store, target, entry_rand, 8, 64, 8));
    CYANE_CHECK(world.blocks.empty());
}

// place_piece：OVERWRITE 连空气一起写，INSERT（replacedBlock = AIR）跳过空气
CYANE_TEST(end_city_place_modes) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures");
    const auto* model = store.get("endcity/base_floor");
    CYANE_CHECK(model != nullptr);
    if (model == nullptr) {
        return;
    }

    const std::array<std::int32_t, 3> origin{0, 0, 0};
    const auto box = ec::template_box(*model, origin, Rotation::none);
    ec::Piece insert{ec::Kind::base_floor, model, origin, Rotation::none, false, box, 0};
    ec::Piece overwrite{ec::Kind::base_floor, model, origin, Rotation::none, true, box, 0};

    FakeWorld inserted;
    inserted.blocks[{0, 0, 0}] = kStateStone;
    inserted.blocks[{1, 1, 1}] = kStateStone;
    auto inserted_target = inserted.target();
    cyane::world::gen::JavaRandom insert_rand{1};
    // 250 格空气 + 2 个 structure_block 被跳过
    CYANE_CHECK_EQ(ec::place_piece(inserted_target, insert, insert_rand), std::size_t{148});
    CYANE_CHECK_EQ(inserted.at(0, 0, 0), kStateStone);
    CYANE_CHECK_EQ(inserted.at(1, 1, 1), kPurpurPillar);

    FakeWorld overwritten;
    overwritten.blocks[{0, 0, 0}] = kStateStone;
    auto overwritten_target = overwritten.target();
    cyane::world::gen::JavaRandom overwrite_rand{1};
    CYANE_CHECK_EQ(ec::place_piece(overwritten_target, overwrite, overwrite_rand),
                   std::size_t{398});
    CYANE_CHECK_EQ(overwritten.at(0, 0, 0), kStateAir);
    CYANE_CHECK_EQ(overwritten.at(1, 1, 1), kPurpurPillar);
    CYANE_CHECK_EQ(block_id(overwritten.at(1, 1, 1)), 202);
}

// endcity 的战利品箱：每个 "Chest" 数据标记下方一格的箱子挂
// minecraft:chests/end_city_treasure，且每口箱子恰好消耗一次 nextLong
CYANE_TEST(end_city_treasure_chests) {
    cyane::world::gen::TemplateStore store;
    store.set_root("assets/minecraft/structures");

    FakeWorld world;
    auto target = world.target();
    cyane::world::gen::JavaRandom rand{kSeed};
    ec::Builder builder{store, rand};
    CYANE_CHECK(builder.ready());
    CYANE_CHECK(builder.start(kOriginX, kOriginY, kOriginZ, ec::rotation_for_chunk(0, 0)));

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

    cyane::world::gen::JavaRandom expected = rand;  // 落盘前的随机流副本
    {
        cyane::world::gen::LootSinkScope scope{&sink};
        (void)builder.place(target);
    }

    // endcity 里带箱子的模板：third_floor_c（宝库 1 口）、fat_tower_top（2 口）、ship（2 口）；
    // 该种子下还有 1 口 fat_tower_top 的箱子被后置组件整片覆盖成空气（原版同样先挂表再被覆盖）
    CYANE_CHECK_EQ(chests.size(), std::size_t{6});
    for (const auto& chest : chests) {
        CYANE_CHECK_EQ(chest.table, std::string("minecraft:chests/end_city_treasure"));
        const auto id = block_id(world.at(chest.x, chest.y, chest.z));
        CYANE_CHECK(id == 54 || id == 0);
        // 种子 = rand.nextLong()，与备份流逐次对齐
        CYANE_CHECK_EQ(static_cast<std::uint64_t>(chest.seed), expected.next_long());
    }

    // 消耗的随机数个数恰好等于箱子数（不多也不少）
    CYANE_CHECK(std::bit_cast<std::uint64_t>(expected) == std::bit_cast<std::uint64_t>(rand));

    // 城里最终剩下的箱子方块全部登记过（没漏）
    std::size_t chest_blocks = 0;
    for (const auto& [pos, state] : world.blocks) {
        if (block_id(state) != 54) {
            continue;
        }
        ++chest_blocks;
        const bool registered =
            std::ranges::any_of(chests, [&pos](const Chest& chest) {
                return chest.x == pos[0] && chest.y == pos[1] && chest.z == pos[2];
            });
        CYANE_CHECK(registered);
    }
    CYANE_CHECK_EQ(chest_blocks, std::size_t{5});
}
