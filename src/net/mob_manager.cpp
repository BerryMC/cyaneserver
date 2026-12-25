#include "cyane/net/mob_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

#include "cyane/item/item_tools.hpp"
#include "cyane/game/game_rule_effects.hpp"
#include "cyane/proto/packet_ids.hpp"
#include "cyane/item/enchant_random.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/mob_types.hpp"
#include "cyane/world/pathfinding.hpp"

namespace cyane::net {
namespace {

constexpr double kPi = 3.14159265358979323846;

// 1.12.2 被动生物类型 id（EntityList：90 猪 / 91 羊 / 92 牛 / 93 鸡）
constexpr std::array<std::int32_t, 4> kPassiveTypes = {90, 91, 92, 93};
// 敌对生物类型 id（EntityList：50 苦力怕 / 51 骷髅 / 54 僵尸）
constexpr std::array<std::int32_t, 3> kHostileTypes = {54, 51, 50};     // 僵尸 骷髅 苦力怕
constexpr std::int32_t kHostileScanInterval = 10;  // 目标扫描节流：每 0.5s
constexpr std::int32_t kSpawnMinDistance = 24;       // 刷怪最小距离（格）
constexpr std::int32_t kSpawnMaxDistance = 128;      // 刷怪最大距离（格）
constexpr std::int32_t kSpawnAttemptsPerCycle = 3;   // 每次刷怪尝试次数
constexpr int kSpawnCapPerCategory = 5;             // 各类生物上限（敌对/被动各 5 个）
constexpr std::int32_t kAttackIntervalTicks = 20;  // 近战挥击冷却（vanilla 20 tick）
constexpr std::int32_t kFuseTicks = 30;            // 苦力怕引信（EntityCreeper.maxFuseTicks）
// AbstractSkeleton：new EntityAIAttackRangedBow(this, 1.0D, 20, 15.0F)
// 冷却 20 tick，与难度无关
constexpr std::int32_t kShootIntervalTicks = 20;

std::mt19937& rng() {
    thread_local std::mt19937 engine{std::random_device{}()};
    return engine;
}

[[nodiscard]] double rand01() {
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng());
}

[[nodiscard]] std::int32_t rand_ticks(std::int32_t lo, std::int32_t hi) {
    return std::uniform_int_distribution<std::int32_t>(lo, hi)(rng());
}

// 朝 (dir_x, dir_z) 的水平朝向（vanilla：0° 朝 +Z，90° 朝 -X）
[[nodiscard]] float yaw_for(double dir_x, double dir_z) noexcept {
    return static_cast<float>(std::atan2(-dir_x, dir_z) * 180.0 / kPi);
}

// EntityLivingBase.hasLineOfSight：眼到眼射线被实心方块遮挡即不可见（0.5 步进采样）
[[nodiscard]] bool line_clear(world::World& world, double x0, double y0, double z0, double x1,
                              double y1, double z1) {
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    const double dz = z1 - z0;
    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist < 1e-6) {
        return true;
    }
    const int steps = std::max(1, static_cast<int>(std::ceil(dist / 0.5)));
    for (int s = 1; s < steps; ++s) {
        const double t = static_cast<double>(s) / steps;
        const auto bx = static_cast<std::int32_t>(std::floor(x0 + dx * t));
        const auto by = static_cast<std::int32_t>(std::floor(y0 + dy * t));
        const auto bz = static_cast<std::int32_t>(std::floor(z0 + dz * t));
        if (world::is_solid(world.block_at(bx, by, bz))) {
            return false;
        }
    }
    return true;
}

// EntityLiving.faceEntity(30,30)：转向目标每 tick 不超过 30°
[[nodiscard]] float yaw_towards(float current, double dir_x, double dir_z) {
    const float target = yaw_for(dir_x, dir_z);
    float diff = std::fmod(target - current + 540.0f, 360.0f) - 180.0f;
    if (diff > 30.0f) {
        diff = 30.0f;
    }
    if (diff < -30.0f) {
        diff = -30.0f;
    }
    return current + diff;
}

[[nodiscard]] std::uint32_t nearest_hostile_target(std::span<const PlayerSnapshot> players,
                                                   const Mob& mob, double range) {
    std::uint32_t best = 0;
    double best_sq = range * range;
    for (const auto& player : players) {
        const double dy = std::abs(player.y - mob.pos.y);
        if (dy > 4.0) {
            continue;
        }
        const double dx = player.x - mob.pos.x;
        const double dz = player.z - mob.pos.z;
        const double dist_sq = dx * dx + dz * dz;
        if (dist_sq < best_sq) {
            best_sq = dist_sq;
            best = player.entity_id;
        }
    }
    return best;
}

// Block.isNormalCube：material.isOpaque() && isFullCube() && !canProvidePower()
// （潜影贝的附着面判定）。项目只有 is_solid（碰撞盒），这里按 1.12.2 方块表剔除
// "有碰撞盒但不是普通立方体"的方块。
[[nodiscard]] constexpr bool is_normal_cube(std::uint16_t state) noexcept {
    if (!world::is_solid(state)) {
        return false;
    }
    switch (world::block_id(state)) {
        // 非完整立方体：床/活塞/台阶/楼梯/箱子/栅栏/栅栏门/墙/栏杆/玻璃板/漏斗/炼药锅/
        // 铁砧/附魔台/酿造台/活板门/末地烛/紫颂/潜影盒/末影箱/龙蛋/蛋糕/仙人掌/蜘蛛网/
        // 末地传送门框架/结构空位
        case 26: case 29: case 30: case 33: case 34: case 36:
        case 44: case 53: case 54: case 67: case 81: case 85: case 92: case 96:
        case 101: case 102: case 107: case 108: case 109: case 113: case 114:
        case 116: case 117: case 118: case 120: case 122: case 126: case 128:
        case 130: case 134: case 135: case 136: case 139: case 145: case 146:
        case 154: case 156: case 160: case 163: case 164: case 167: case 180:
        case 182: case 183: case 184: case 185: case 186: case 187: case 188:
        case 189: case 190: case 191: case 192: case 198: case 199: case 200:
        case 203: case 204: case 205: case 217:
        case 219: case 220: case 221: case 222: case 223: case 224: case 225:
        case 226: case 227: case 228: case 229: case 230: case 231: case 232:
        case 233: case 234:
        // 完整但材质半透明：玻璃/染色玻璃/树叶/冰/霜冰/萤石/信标/海晶灯/TNT
        case 18: case 20: case 46: case 79: case 89: case 95: case 138: case 161:
        case 169: case 212:
        // canProvidePower：发射器/音符盒/红石矿/红石块/阳光传感器
        case 23: case 25: case 73: case 74: case 151: case 152: case 178:
            return false;
        default:
            return true;
    }
}

// EnumFacing.values() 顺序：0=下 1=上 2=北 3=南 4=西 5=东
constexpr std::array<std::array<std::int32_t, 3>, 6> kFacingOffsets{{
    {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0},
}};
constexpr std::array<std::int8_t, 6> kFacingOpposite{{1, 0, 3, 2, 5, 4}};

// MerchantRecipeList.areItemStacksExactlyEqual：ItemStack.areItemsEqual（非空且 id/damage 相同）
// && (!stack2.hasTagCompound() || stack1.hasTagCompound() && NBTUtil.areNBTEquals(stack2 的标签,
// stack1 的标签, false))——注意 vanilla 以配方（stack2）的键为准遍历。
[[nodiscard]] bool stacks_exactly_equal(const item::ItemStack& a, const item::ItemStack& b) {
    if (a.empty() || b.empty() || a.id != b.id || a.damage != b.damage) {
        return false;
    }
    const auto* extra_b = b.extra.get();
    if (extra_b == nullptr) {
        return true;
    }
    const auto* extra_a = a.extra.get();
    return extra_a != nullptr &&
           item::nbt_deep_equal(item::effective_tag(*extra_b), item::effective_tag(*extra_a));
}

[[nodiscard]] std::uint8_t to_count(std::int32_t value) noexcept {
    return static_cast<std::uint8_t>(std::clamp(value, 1, 255));
}

// ---- 村民交易表（EntityVillager.DEFAULT_TRADE_LIST_MAP）----
struct TradeRow {
    std::int32_t profession{0};
    std::int32_t career_id{0};  // 1 起
    std::int32_t level{0};      // 1 起
    std::vector<TradeOffer> offers{};
};

[[nodiscard]] TradeOffer emerald_for(std::int16_t item_id, std::int32_t lo, std::int32_t hi) {
    return TradeOffer{TradeKind::emerald_for_items, item_id, 0, -1, PriceInfo{lo, hi}, PriceInfo{},
                      {}};
}

[[nodiscard]] TradeOffer item_for(std::int16_t item_id, std::int32_t lo, std::int32_t hi,
                                  std::int16_t damage = 0) {
    return TradeOffer{TradeKind::list_item_for_emeralds, item_id, damage, -1, PriceInfo{lo, hi},
                      PriceInfo{}, {}};
}

[[nodiscard]] TradeOffer item_and_emerald(std::int16_t buy_id, std::int32_t buy_lo,
                                          std::int32_t buy_hi, std::int16_t sell_id,
                                          std::int32_t sell_lo, std::int32_t sell_hi) {
    return TradeOffer{TradeKind::item_and_emerald_to_item, buy_id, 0, sell_id, PriceInfo{buy_lo, buy_hi},
                      PriceInfo{sell_lo, sell_hi}, {}};
}

[[nodiscard]] TradeOffer enchanted_item(std::int16_t item_id, std::int32_t lo, std::int32_t hi) {
    return TradeOffer{TradeKind::enchanted_item_for_emeralds, item_id, 0, -1, PriceInfo{lo, hi},
                      PriceInfo{}, {}};
}

[[nodiscard]] TradeOffer enchanted_book() {
    return TradeOffer{TradeKind::enchanted_book_for_emeralds, 403, 0, -1, PriceInfo{}, PriceInfo{},
                      {}};
}

[[nodiscard]] TradeOffer treasure_map(std::int32_t lo, std::int32_t hi, std::string_view dest) {
    return TradeOffer{TradeKind::treasure_map_for_emeralds, 395, 0, -1, PriceInfo{lo, hi},
                      PriceInfo{}, dest};
}

[[nodiscard]] const std::vector<TradeRow>& trade_rows() {
    static const std::vector<TradeRow> rows = [] {
        std::vector<TradeRow> out;
        const auto add = [&out](std::int32_t profession, std::int32_t career, std::int32_t level,
                                std::vector<TradeOffer> offers) {
            out.push_back(TradeRow{profession, career, level, std::move(offers)});
        };
        // 0 = farmer：farmer / fisherman / shepherd / fletcher
        add(0, 1, 1, {emerald_for(296, 18, 22), emerald_for(392, 15, 19), emerald_for(391, 15, 19),
                      item_for(297, -4, -2)});
        add(0, 1, 2, {emerald_for(86, 8, 13), item_for(400, -3, -2)});
        add(0, 1, 3, {emerald_for(103, 7, 12), item_for(260, -7, -5)});
        add(0, 1, 4, {item_for(357, -10, -6), item_for(354, 1, 1)});
        add(0, 2, 1, {emerald_for(287, 15, 20), emerald_for(263, 16, 24),
                      item_and_emerald(349, 6, 6, 350, 6, 6)});
        add(0, 2, 2, {enchanted_item(346, 7, 8)});
        add(0, 3, 1, {emerald_for(35, 16, 22), item_for(359, 3, 4)});
        {
            std::vector<TradeOffer> wool;
            wool.reserve(16);
            for (std::int16_t meta = 0; meta < 16; ++meta) {
                wool.push_back(item_for(35, 1, 2, meta));
            }
            add(0, 3, 2, std::move(wool));
        }
        add(0, 4, 1, {emerald_for(287, 15, 20), item_for(262, -12, -8)});
        add(0, 4, 2, {item_for(261, 2, 3), item_and_emerald(13, 10, 10, 318, 6, 10)});
        // 1 = librarian：librarian / cartographer
        add(1, 1, 1, {emerald_for(339, 24, 36), enchanted_book()});
        add(1, 1, 2, {emerald_for(340, 8, 10), item_for(345, 10, 12), item_for(47, 3, 4)});
        add(1, 1, 3, {emerald_for(387, 2, 2), item_for(347, 10, 12), item_for(20, -5, -3)});
        add(1, 1, 4, {enchanted_book()});
        add(1, 1, 5, {enchanted_book()});
        add(1, 1, 6, {item_for(421, 20, 22)});
        add(1, 2, 1, {emerald_for(339, 24, 36)});
        add(1, 2, 2, {emerald_for(345, 1, 1)});
        add(1, 2, 3, {item_for(395, 7, 11)});
        add(1, 2, 4, {treasure_map(12, 20, "Monument"), treasure_map(16, 28, "Mansion")});
        // 2 = priest：cleric
        add(2, 1, 1, {emerald_for(367, 36, 40), emerald_for(266, 8, 10)});
        // EnumDyeColor.BLUE.getDyeDamage() = 4（metadata 是 11）
        add(2, 1, 2, {item_for(331, -4, -1), item_for(351, -2, -1, 4)});
        add(2, 1, 3, {item_for(368, 4, 7), item_for(89, -3, -1)});
        add(2, 1, 4, {item_for(384, 3, 11)});
        // 3 = smith：armor / weapon / tool
        add(3, 1, 1, {emerald_for(263, 16, 24), item_for(306, 4, 6)});
        add(3, 1, 2, {emerald_for(265, 7, 9), item_for(307, 10, 14)});
        add(3, 1, 3, {emerald_for(264, 3, 4), enchanted_item(311, 16, 19)});
        add(3, 1, 4, {item_for(305, 5, 7), item_for(304, 9, 11), item_for(303, 5, 7),
                      item_for(302, 11, 15)});
        add(3, 2, 1, {emerald_for(263, 16, 24), item_for(258, 6, 8)});
        add(3, 2, 2, {emerald_for(265, 7, 9), enchanted_item(267, 9, 10)});
        add(3, 2, 3, {emerald_for(264, 3, 4), enchanted_item(276, 12, 15),
                      enchanted_item(279, 9, 12)});
        add(3, 3, 1, {emerald_for(263, 16, 24), enchanted_item(256, 5, 7)});
        add(3, 3, 2, {emerald_for(265, 7, 9), enchanted_item(257, 9, 11)});
        add(3, 3, 3, {emerald_for(264, 3, 4), enchanted_item(278, 12, 15)});
        // 4 = butcher：butcher / leather
        add(4, 1, 1, {emerald_for(319, 14, 18), emerald_for(365, 14, 18)});
        add(4, 1, 2, {emerald_for(263, 16, 24), item_for(320, -7, -5), item_for(366, -8, -6)});
        add(4, 2, 1, {emerald_for(334, 9, 12), item_for(300, 2, 4)});
        add(4, 2, 2, {enchanted_item(299, 7, 12)});
        add(4, 2, 3, {item_for(329, 8, 10)});
        return out;
    }();
    return rows;
}

// ITradeList.addMerchantRecipe：按种类把一条配方写进 buyingList
void add_merchant_recipe(const TradeOffer& offer, std::vector<MerchantRecipe>& list,
                         world::gen::JavaRandom& rand,
                         const VillagerStructureFinder& structure_finder) {
    constexpr std::int16_t kEmerald = 388;
    constexpr std::int16_t kEnchantedBook = 403;
    switch (offer.kind) {
        case TradeKind::emerald_for_items: {
            const std::int32_t count = offer.price.get_price(rand);
            list.push_back(MerchantRecipe{item::ItemStack{offer.item_id, to_count(count), 0}, {},
                                          item::ItemStack{kEmerald, 1, 0}});
            break;
        }
        case TradeKind::list_item_for_emeralds: {
            const std::int32_t price = offer.price.get_price(rand);
            if (price < 0) {
                list.push_back(MerchantRecipe{item::ItemStack{kEmerald, 1, 0}, {},
                                              item::ItemStack{offer.item_id, to_count(-price),
                                                              offer.item_damage}});
            } else {
                list.push_back(MerchantRecipe{item::ItemStack{kEmerald, to_count(price), 0}, {},
                                              item::ItemStack{offer.item_id, 1, offer.item_damage}});
            }
            break;
        }
        case TradeKind::item_and_emerald_to_item: {
            const std::int32_t buy_count = offer.price.get_price(rand);
            const std::int32_t sell_count = offer.selling_price.get_price(rand);
            list.push_back(MerchantRecipe{item::ItemStack{offer.item_id, to_count(buy_count), 0},
                                          item::ItemStack{kEmerald, 1, 0},
                                          item::ItemStack{offer.second_item_id,
                                                          to_count(sell_count), 0}});
            break;
        }
        case TradeKind::enchanted_item_for_emeralds: {
            const std::int32_t price = offer.price.get_price(rand);
            auto stack = item::ItemStack{offer.item_id, 1, 0};
            // EnchantmentHelper.addRandomEnchantment(random, stack, 5 + random.nextInt(15), false)
            const auto enchants = item::enchant::build_enchantment_list(
                rand, offer.item_id, 5 + rand.next_int(15), false);
            if (!enchants.empty()) {
                auto extra = std::make_shared<item::ItemExtra>();
                extra->enchants.reserve(enchants.size());
                for (const auto& entry : enchants) {
                    extra->enchants.push_back(item::EnchantedEntry{entry.id, entry.level});
                }
                stack.extra = std::move(extra);
            }
            list.push_back(
                MerchantRecipe{item::ItemStack{kEmerald, to_count(price), 0}, {}, std::move(stack)});
            break;
        }
        case TradeKind::enchanted_book_for_emeralds: {
            // Enchantment.REGISTRY.getRandomObject(random)：按注册表顺序均匀取一个
            const auto& def = item::enchant::kEnchantments[static_cast<std::size_t>(
                rand.next_int(static_cast<int>(item::enchant::kEnchantments.size())))];
            // MathHelper.getInt(random, 1, enchantment.getMaxLevel())
            const std::int32_t level = rand.next_int(static_cast<int>(def.max_level)) + 1;
            std::int32_t price = 2 + rand.next_int(5 + level * 10) + 3 * level;
            if (def.treasure) {
                price *= 2;
            }
            if (price > 64) {
                price = 64;
            }
            auto book = item::ItemStack{kEnchantedBook, 1, 0};
            auto extra = std::make_shared<item::ItemExtra>();
            extra->enchants.push_back(
                item::EnchantedEntry{def.id, static_cast<std::int8_t>(level)});
            book.extra = std::move(extra);
            list.push_back(MerchantRecipe{item::ItemStack{340, 1, 0},
                                          item::ItemStack{kEmerald, to_count(price), 0},
                                          std::move(book)});
            break;
        }
        case TradeKind::treasure_map_for_emeralds: {
            // vanilla 先掷价格再 findNearestStructure；找不到结构就不追加配方
            const std::int32_t price = offer.price.get_price(rand);
            std::int32_t x = 0;
            std::int32_t z = 0;
            if (!structure_finder || !structure_finder(offer.destination, x, z)) {
                break;
            }
            // ItemMap.setupNewMap(world, x, z, (byte)2, true, true)
            list.push_back(MerchantRecipe{item::ItemStack{kEmerald, to_count(price), 0},
                                          item::ItemStack{345, 1, 0},
                                          item::ItemStack{395, 1, 2}});
            break;
        }
    }
}

}  // namespace

// VillagerRegistry.getCareerCount / getCareerName
std::int32_t villager_career_count(std::int32_t profession) noexcept {
    constexpr std::array<std::int32_t, 6> kCareers{4, 2, 1, 3, 2, 1};
    if (profession < 0 || profession >= static_cast<std::int32_t>(kCareers.size())) {
        return 0;
    }
    return kCareers[static_cast<std::size_t>(profession)];
}

std::string_view villager_career_name(std::int32_t profession, std::int32_t career_id) noexcept {
    // 键为 profession * 16 + careerId（原版 VillagerRegistry 的 careerToName 映射）
    static constexpr std::array<std::pair<std::int32_t, std::string_view>, 13> kNames{{
        {1, "farmer"},      {2, "fisherman"},  {3, "shepherd"},   {4, "fletcher"},
        {17, "librarian"},  {18, "cartographer"}, {33, "cleric"},
        {49, "armorer"},    {50, "weapon_smith"}, {51, "tool_smith"},
        {65, "butcher"},    {66, "leatherworker"}, {81, "nitwit"},
    }};
    const std::int32_t key = profession * 16 + career_id;
    for (const auto& [candidate, name] : kNames) {
        if (candidate == key) {
            return name;
        }
    }
    return {};
}

std::span<const TradeOffer> villager_trades(std::int32_t profession, std::int32_t career_id,
                                             std::int32_t career_level) noexcept {
    for (const auto& row : trade_rows()) {
        if (row.profession == profession && row.career_id == career_id && row.level == career_level) {
            return std::span<const TradeOffer>{row.offers};
        }
    }
    return {};
}

// EntityVillager.populateBuyingList
void villager_populate_buying_list(VillagerTradeState& state, world::gen::JavaRandom& rand,
                                   const VillagerStructureFinder& structure_finder) {
    if (!state.populated) {
        // 首次：随机 career（1..careerCount）
        state.career_id = rand.next_int(villager_career_count(state.profession)) + 1;
        state.career_level = 1;
    } else if (state.career_level < 4) {
        ++state.career_level;
    } else {
        return;
    }
    // 每次只把"当前等级"那一行的配方加进列表（原版按 level 递增追加）
    state.buying_list.clear();
    for (std::int32_t level = 1; level <= state.career_level; ++level) {
        for (const auto& offer : villager_trades(state.profession, state.career_id, level)) {
            add_merchant_recipe(offer, state.buying_list, rand, structure_finder);
        }
    }
    state.populated = true;
}

// MerchantRecipeList.canRecipeBeUsed
MerchantRecipe* villager_can_use_recipe(std::vector<MerchantRecipe>& list,
                                        const item::ItemStack& stack0,
                                        const item::ItemStack& stack1, std::int32_t index) {
    if (index >= 0 && index < static_cast<std::int32_t>(list.size())) {
        auto& recipe = list[static_cast<std::size_t>(index)];
        return stacks_exactly_equal(recipe.buy, stack0) &&
                       (recipe.buy_b.empty() || stacks_exactly_equal(recipe.buy_b, stack1))
                   ? &recipe
                   : nullptr;
    }
    for (auto& recipe : list) {
        if (stacks_exactly_equal(recipe.buy, stack0) &&
            (recipe.buy_b.empty() || stacks_exactly_equal(recipe.buy_b, stack1))) {
            return &recipe;
        }
    }
    return nullptr;
}

// EntityVillager.useRecipe
VillagerTradeResult villager_use_recipe(VillagerTradeState& state, MerchantRecipe& recipe,
                                        world::gen::JavaRandom& rand) {
    VillagerTradeResult result;
    state.wealth += recipe.sell.count;
    ++recipe.tool_uses;
    result.experience = 3 + rand.next_int(4);
    if (recipe.tool_uses >= recipe.max_trade_uses) {
        result.restock = true;
    }
    return result;
}

// EntityVillager.PriceInfo.getPrice：first >= second 时取 first，
// 否则 first + nextInt(second - first + 1)
std::int32_t PriceInfo::get_price(world::gen::JavaRandom& rand) const {
    if (first >= second) {
        return first;
    }
    return first + rand.next_int(second - first + 1);
}

void MobManager::spawn_passive(std::size_t count, world::World& world, double center_x,
                               double center_z) {
    for (std::size_t i = 0; i < count; ++i) {
        const double angle = rand01() * 2.0 * kPi;
        const double radius = 4.0 + rand01() * 6.0;
        const double x = center_x + std::cos(angle) * radius;
        const double z = center_z + std::sin(angle) * radius;
        const auto ground = world.surface_y(static_cast<std::int32_t>(std::floor(x)),
                                            static_cast<std::int32_t>(std::floor(z)));
        const auto type = kPassiveTypes[static_cast<std::size_t>(rand01() * 3.999)];
        (void)spawn(type, x, static_cast<double>(ground), z, static_cast<float>(rand01() * 360.0));
    }
}

std::uint32_t MobManager::spawn(std::int32_t type, double x, double y, double z, float yaw) {
    std::lock_guard<std::mutex> lock{mutex_};
    return spawn_locked(type, x, y, z, yaw);
}

std::uint32_t MobManager::spawn_dragon(double x, double y, double z, float yaw) {
    std::lock_guard<std::mutex> lock{mutex_};
    // 移除旧龙（重刷/世界重建）
    if (dragon_id_ != 0) {
        (void)remove_locked(dragon_id_);
    }
    world::dragon::Dragon d;
    d.x = x;
    d.y = y;
    d.z = z;
    d.yaw = yaw;
    d.phase = world::dragon::Phase::holding_pattern;
    d.state.current_path = world::dragon::DragonPath{};
    d.state.has_target_location = false;
    dragon_ = d;
    dragon_id_ = entity::allocate_entity_id();
    // 客户端按 getParts() 顺序把部件 id 平移到 packetId 之后，必须连续
    for (auto& part : dragon_part_ids_) {
        part = entity::allocate_entity_id();
    }
    Mob mob;
    mob.entity_id = dragon_id_;
    mob.type = 63;
    mob.pos = entity::Position{x, y, z, yaw, 0.0f};
    mob.health = world::dragon::kMaxHealth;
    mobs_.push_back(std::move(mob));
    return dragon_id_;
}

void MobManager::spawn_crystal(std::uint32_t entity_id, double x, double y, double z) {
    std::lock_guard<std::mutex> lock{mutex_};
    world::dragon::EnderCrystal c;
    c.entity_id = entity_id;
    c.x = x;
    c.y = y;
    c.z = z;
    crystals_.push_back(c);
}

world::dragon::CrystalHit MobManager::hit_crystal(std::uint32_t crystal_id, bool from_dragon,
                                                  bool from_explosion, bool from_player) {
    std::lock_guard<std::mutex> lock{mutex_};
    for (auto& c : crystals_) {
        if (c.entity_id != crystal_id || c.dead) {
            continue;
        }
        const auto hit = world::dragon::hit_crystal(c, from_dragon, from_explosion);
        if (hit.destroyed && dragon_) {
            // EntityDragon.onCrystalDestroyed：治疗水晶被毁 → 头部吃 10 点爆炸伤害
            (void)world::dragon::on_crystal_destroyed(*dragon_, crystal_id, from_player);
        }
        return hit;
    }
    return {};
}

void MobManager::purge_dead_crystals() {
    std::lock_guard<std::mutex> lock{mutex_};
    std::erase_if(crystals_, [](const world::dragon::EnderCrystal& c) { return c.dead; });
}

void MobManager::spawn_area_cloud(const world::dragon::AreaEffectCloud& cloud) {
    std::lock_guard<std::mutex> lock{mutex_};
    clouds_.push_back(cloud);
}

void MobManager::spawn_fireball(const world::dragon::DragonFireball& fireball) {
    std::lock_guard<std::mutex> lock{mutex_};
    fireballs_.push_back(fireball);
}

void MobManager::set_crystal_beam(std::uint32_t crystal_id, std::int32_t x, std::int32_t y,
                                  std::int32_t z) {
    std::lock_guard<std::mutex> lock{mutex_};
    for (auto& c : crystals_) {
        if (c.entity_id == crystal_id) {
            c.has_beam_target = true;
            c.beam_x = x;
            c.beam_y = y;
            c.beam_z = z;
            return;
        }
    }
}

void MobManager::clear_crystal_beams() {
    std::lock_guard<std::mutex> lock{mutex_};
    for (auto& c : crystals_) {
        c.has_beam_target = false;
    }
}

bool MobManager::try_start_respawn(std::int32_t portal_x, std::int32_t portal_y,
                                   std::int32_t portal_z) {
    std::lock_guard<std::mutex> lock{mutex_};
    if (!dragon_killed_ || dragon_.has_value() ||
        respawn_state_ != world::dragon::RespawnState::none) {
        return false;
    }
    // DragonFightManager.respawnDragon：返回门四周各要有一个水晶
    const auto picked =
        world::dragon::respawn_crystals(crystals_, portal_x, portal_y, portal_z);
    if (picked.empty()) {
        return false;
    }
    respawn_crystal_ids_ = picked;
    respawn_state_ = world::dragon::RespawnState::start;
    respawn_ticks_ = 0;
    return true;
}

world::dragon::RespawnEvents MobManager::tick_respawn(std::int32_t spike_count) {
    std::lock_guard<std::mutex> lock{mutex_};
    world::dragon::RespawnEvents events;
    if (respawn_state_ == world::dragon::RespawnState::none ||
        respawn_state_ == world::dragon::RespawnState::end) {
        return events;
    }
    const auto next = world::dragon::process_respawn(respawn_state_, respawn_ticks_, spike_count,
                                                     events);
    if (next != respawn_state_) {
        // setRespawnState：切换状态时计时器归零
        respawn_state_ = next;
        respawn_ticks_ = 0;
    } else {
        ++respawn_ticks_;
    }
    if (next == world::dragon::RespawnState::end) {
        respawn_state_ = world::dragon::RespawnState::none;
    }
    return events;
}

// EntityFireball.onUpdate + EntityDragonFireball.onImpact
void MobManager::tick_fireballs_locked(world::World& world, MobTickResult& result) {
    for (std::size_t i = 0; i < fireballs_.size();) {
        auto& fb = fireballs_[i];
        const double from_x = fb.x;
        const double from_y = fb.y;
        const double from_z = fb.z;
        world::dragon::advance_fireball(fb);
        // 方块命中：线段终点截断
        const auto t_block =
            world::block_ray_hit(world, from_x, from_y, from_z, fb.x, fb.y, fb.z);
        bool impacted = t_block.has_value();
        if (impacted) {
            fb.x = from_x + (fb.x - from_x) * *t_block;
            fb.y = from_y + (fb.y - from_y) * *t_block;
            fb.z = from_z + (fb.z - from_z) * *t_block;
        }
        // 超出世界或飞行过久（>200 tick）也结束
        if (!impacted && (fb.ticks_in_air > 200 || fb.y < -64.0)) {
            impacted = true;
        }
        if (impacted) {
            result.fireball_impacts.push_back(FireballImpact{fb.entity_id, fb.x, fb.y, fb.z});
            fb.dead = true;
            fireballs_[i] = fireballs_.back();
            fireballs_.pop_back();
            continue;
        }
        ++i;
    }
}

world::dragon::DragonHurt MobManager::damage_dragon(bool head_part, bool from_arrow,
                                                    bool from_player, float damage) {
    std::lock_guard<std::mutex> lock{mutex_};
    if (!dragon_) {
        return {};
    }
    return world::dragon::apply_part_damage(*dragon_, head_part, from_arrow, from_player, damage);
}

void MobManager::kill_dragon() {
    std::lock_guard<std::mutex> lock{mutex_};
    if (!dragon_ || dragon_->phase == world::dragon::Phase::dying) {
        return;
    }
    dragon_->health = 0.0f;
    world::dragon::set_phase(*dragon_, world::dragon::Phase::dying);
}

std::uint32_t MobManager::spawn_locked(std::int32_t type, double x, double y, double z, float yaw) {
    const auto species = world::mob_type(type);
    if (!species) {
        return 0;
    }
    Mob mob;
    mob.entity_id = entity::allocate_entity_id();
    mob.type = type;
    mob.pos = entity::Position{x, y, z, yaw, 0.0f};
    mob.health = species->health;
    mob.state_ticks = rand_ticks(20, 100);
    if (type == 91) {
        // EntitySheep.getRandomSheepColor：5% 黑 / 5% 灰 / 5% 淡灰 / 3% 棕 /
        // 其余白，其中 1/500 为粉
        const int roll = rand_ticks(0, 99);
        if (roll < 5) {
            mob.wool_color = 15;  // black
        } else if (roll < 10) {
            mob.wool_color = 7;   // gray
        } else if (roll < 15) {
            mob.wool_color = 8;   // silver
        } else if (roll < 18) {
            mob.wool_color = 12;  // brown
        } else {
            mob.wool_color = rand_ticks(0, 499) == 0 ? 6 : 0;  // pink / white
        }
    }
    mobs_.push_back(std::move(mob));
    return mobs_.back().entity_id;
}

// EntityLivingBase.knockBack(0.4)：现有水平动量减半后反向叠加；落地时竖直动量
// 减半 +0.4（上限 0.4）。方向 = 攻击者 − 自己，距离过近（<1e-4）时随机抖动定向。
void apply_knockback(Mob& mob, double from_x, double from_z, float knockback) {
    double dx = from_x - mob.pos.x;
    double dz = from_z - mob.pos.z;
    while (dx * dx + dz * dz < 1.0e-4) {
        dx = (rand01() - rand01()) * 0.01;
        dz = (rand01() - rand01()) * 0.01;
    }
    const double len = std::sqrt(dx * dx + dz * dz);
    mob.velocity_x = mob.velocity_x / 2.0 - dx / len * static_cast<double>(knockback);
    mob.velocity_z = mob.velocity_z / 2.0 - dz / len * static_cast<double>(knockback);
    if (mob.on_ground) {
        mob.velocity_y = mob.velocity_y / 2.0 + static_cast<double>(knockback);
        mob.velocity_y = std::min(mob.velocity_y, 0.4);
    }
}

// EntityShulker.updateArmorModifier：peekTick == 0（合壳）时挂 +20 护甲修正，
// 开壳时移除。返回本次是否改变了护甲值。
void MobManager::shulker_update_armor_locked(Mob& mob, std::int32_t peek_tick,
                                             MobTickResult& result) {
    const bool covered = peek_tick == 0;
    if (mob.shulker_covered == covered) {
        return;
    }
    mob.shulker_covered = covered;
    result.sounds.push_back(MobSound{mob.entity_id, covered ? 391 /* shulker.close */
                                                            : 392 /* shulker.open */,
                                     mob.pos.x, mob.pos.y, mob.pos.z});
}

// EntityShulker 的附着面查找：当前附着面朝外一格若不是普通立方体，
// 就往六个方向找第一个普通立方体；找不到或背后被挡都要瞬移重找。
[[nodiscard]] std::optional<std::int8_t> find_attach_face(world::World& world,
                                                          std::int32_t bx, std::int32_t by,
                                                          std::int32_t bz,
                                                          std::int8_t current_face) {
    const auto is_cube = [&world](std::int32_t x, std::int32_t y, std::int32_t z) {
        return is_normal_cube(world.block_at(x, y, z));
    };
    const auto& off = kFacingOffsets[static_cast<std::size_t>(current_face)];
    if (is_cube(bx + off[0], by + off[1], bz + off[2])) {
        return current_face;
    }
    for (std::int8_t face = 0; face < 6; ++face) {
        const auto& candidate = kFacingOffsets[static_cast<std::size_t>(face)];
        if (is_cube(bx + candidate[0], by + candidate[1], bz + candidate[2])) {
            return face;
        }
    }
    return std::nullopt;
}

// EntityShulker.onLivingUpdate + tick 尾部的附着/peek 处理（服务端部分）
void MobManager::tick_shulker_locked(Mob& mob, world::World& world, MobTickResult& result) {
    // BlockPos blockpos = getAttachmentPos()（本项目把附着点存成方块坐标）
    const std::int32_t bx = mob.attach_x;
    const std::int32_t by = mob.attach_y;
    const std::int32_t bz = mob.attach_z;

    // 当前附着面朝外不是普通立方体 → 重新找一个；找不到就瞬移
    if (auto face = find_attach_face(world, bx, by, bz, mob.attach_face)) {
        mob.attach_face = *face;
        // 背面被挡（方块贴着另一侧）同样要瞬移
        const auto& opposite = kFacingOffsets[static_cast<std::size_t>(
            kFacingOpposite[static_cast<std::size_t>(mob.attach_face)])];
        if (is_normal_cube(world.block_at(bx + opposite[0], by + opposite[1], bz + opposite[2]))) {
            mob.shulker_teleport_check = true;
        }
    } else {
        mob.shulker_teleport_check = true;
    }

    // peekAmount 朝 peekTick * 0.01 每 tick ±0.05 逼近
    const float target = static_cast<float>(mob.peek_tick) * 0.01f;
    mob.prev_peek_amount = mob.peek_amount;
    if (mob.peek_amount > target) {
        mob.peek_amount = std::clamp(mob.peek_amount - 0.05f, target, 1.0f);
    } else if (mob.peek_amount < target) {
        mob.peek_amount = std::clamp(mob.peek_amount + 0.05f, 0.0f, target);
    }
    shulker_update_armor_locked(mob, mob.peek_tick, result);
}

MobHurt MobManager::damage(std::uint32_t id, float amount, double from_x, double from_z,
                           float knockback, bool from_player, MobDamageSource source,
                           std::uint32_t source_entity) {
    std::lock_guard<std::mutex> lock{mutex_};
    for (std::size_t i = 0; i < mobs_.size(); ++i) {
        Mob& mob = mobs_[i];
        if (mob.entity_id != id) {
            continue;
        }
        // EntityShulker.attackEntityFrom：关闭状态下免疫箭矢
        if (mob.type == 69 && source == MobDamageSource::arrow && mob.peek_amount <= 0.0f) {
            return MobHurt{};
        }
        // EntityWitch.applyPotionDamageCalculations：魔法伤害 ×0.15，来源是自己则归零
        if (mob.type == 66) {
            if (source == MobDamageSource::magic) {
                if (source_entity != 0 && source_entity == mob.entity_id) {
                    return MobHurt{};
                }
                amount = static_cast<float>(static_cast<double>(amount) * 0.15);
            } else if (source_entity != 0 && source_entity == mob.entity_id) {
                return MobHurt{};
            }
        }
        MobHurt out;
        out.found = true;
        out.x = mob.pos.x;
        out.y = mob.pos.y;
        out.z = mob.pos.z;
        // attackEntityFrom 的无敌窗分支：hurtResistantTime > 10 时仅更高伤害可破防
        // 且只结算差值；否则全额结算并重置窗口（maxHurtResistantTime = 20）
        if (mob.hurt_resistant_ticks > 10) {
            if (amount <= mob.last_damage) {
                return MobHurt{};  // 吸收：无音效无伤害（vanilla return false）
            }
            const float net = amount - mob.last_damage;
            mob.last_damage = amount;
            const auto species2 = world::mob_type(mob.type);
            const float armored = species2
                ? item::damage_after_armor(net, species2->armor_points, 0.0f)
                : net;
            mob.health -= armored;
            if (mob.health <= 0.0f) {
                out.died = true;
                out.health = 0.0f;
                mob.death_timer = 20;
                return out;
            }
            out.health = mob.health;
            // 破防伤害也走击退（vanilla damageEntity 路径同样触发 knockBack）
            apply_knockback(mob, from_x, from_z, knockback);
            const auto species = world::mob_type(mob.type);
            if (species && !species->hostile) {
                mob.ai = MobAi::retreat;
                mob.state_ticks = 100;
            }
            return out;
        }
        mob.last_damage = amount;
        mob.hurt_resistant_ticks = 20;
        // EntityLivingBase.damageEntity：被玩家伤害时 recentlyHit = 100
        if (from_player) {
            mob.recently_hit = 100;
        }
        {
            const auto species2 = world::mob_type(mob.type);
            amount = species2
                ? item::damage_after_armor(amount, species2->armor_points, 0.0f)
                : amount;
        }
        mob.health -= amount;
        if (mob.health > 0.0f) {
            out.health = mob.health;
            apply_knockback(mob, from_x, from_z, knockback);
            const auto species = world::mob_type(mob.type);
            if (species && !species->hostile) {
                // EntityAIPanic：hurtTimestamp 后 100 tick；落点与寻路在下一 tick 的
                // retreat 分支做（damage 不持 World 引用）
                mob.ai = MobAi::retreat;
                mob.state_ticks = 100;
            }
            return out;
        }
        out.died = true;
        out.health = 0.0f;
        // 原版 onDeath：立即掉落 + EntityStatus 3 + deathTime 20 tick 后才 setDead
        mob.death_timer = 20;
        return out;
    }
    return {};
}

bool MobManager::remove_locked(std::uint32_t id) {
    for (std::size_t i = 0; i < mobs_.size(); ++i) {
        if (mobs_[i].entity_id == id) {
            mobs_[i] = mobs_.back();
            mobs_.pop_back();
            return true;
        }
    }
    return false;
}

bool MobManager::interact(std::uint32_t id, std::int16_t held_item_id,
                           std::int16_t held_item_damage,
                           std::vector<item::ItemStack>* drops) {
    (void)held_item_damage;
    std::lock_guard<std::mutex> lock{mutex_};
    for (auto& mob : mobs_) {
        if (mob.entity_id != id) {
            continue;
        }
        const auto species = world::mob_type(mob.type);
        if (!species) {
            return false;
        }
        // 剪羊毛：EntitySheep.onSheared —— 1 + rand(3) 个、颜色跟随羊毛色
        if (mob.type == 91 && !mob.sheared && held_item_id == 359) {
            mob.sheared = true;
            if (drops != nullptr) {
                const int count = 1 + rand_ticks(0, 2);
                for (int k = 0; k < count; ++k) {
                    drops->push_back(item::ItemStack{35, 1, mob.wool_color});
                }
            }
            return true;
        }
        // 挤奶：手持 bucket (325) 右键 cow (92)
        if (mob.type == 92 && held_item_id == 325) {
            return true;
        }
        // 喂食繁殖
        // 牛/羊：wheat (296)；猪：carrot (391) / potato (392)；鸡：seeds (291)
        bool is_breeding_food = false;
        if (mob.type == 92 || mob.type == 91) {  // cow / sheep
            is_breeding_food = (held_item_id == 296);  // wheat
        } else if (mob.type == 90) {  // pig
            is_breeding_food = (held_item_id == 391 || held_item_id == 392);  // carrot / potato
        } else if (mob.type == 93) {  // chicken
            is_breeding_food = (held_item_id == 291);  // seeds
        }
        if (is_breeding_food) {
            mob.in_love = true;
            mob.love_timer = 600;  // EntityAnimal.setInLove: inLove = 600（30 秒）
            return true;
        }
        return false;
    }
    return false;
}

// EntityDragon.onLivingUpdate（服务端）+ DragonFightManager 的死亡处理
void MobManager::tick_dragon_locked(world::World& world,
                                    std::span<const PlayerSnapshot> players,
                                    MobTickResult& result) {
    if (!dragon_) {
        return;
    }
    auto& d = *dragon_;
    result.dragon_present = true;
    result.dragon_health = d.health;

    // 死亡序列：onDeathUpdate（200 tick），期间逐段掉经验，结束时通知 Server
    if (d.phase == world::dragon::Phase::dying) {
        const int xp = world::dragon::update_death(d, true, dragon_previously_killed_);
        if (xp > 0) {
            result.dragon_experience += xp;
        }
        // 死亡过程中持续缓慢上升并自转（move(0, 0.1, 0) + yaw += 20）
        d.y += 0.10000000149011612;
        d.yaw += 20.0f;
        if (d.death_ticks >= world::dragon::kDeathTicks) {
            result.dragon_died = true;
            dragon_previously_killed_ = true;
            dragon_killed_ = true;
            const std::uint32_t id = dragon_id_;
            result.deaths.push_back(MobDeath{id, 63, d.x, d.y, d.z, true});
            dragon_.reset();
            dragon_id_ = 0;
            // 龙死后水晶与龙息云一并清理（重刷时按新位置重建）
            crystals_.clear();
            clouds_.clear();
        }
        return;
    }

    // 咆哮计时（EntityDragon.growlTime）：非静止阶段每 200+rand(200) tick 一次
    if (!world::dragon::is_stationary(d.phase)) {
        if (--d.growl_time < 0) {
            result.sounds.push_back(MobSound{dragon_id_, 191 /* entity.enderdragon.growl */, d.x,
                                             d.y, d.z});
            d.growl_time = 200 + rand_ticks(0, 199);
        }
    }

    // 环形缓冲（尾/颈的拖尾动画用）
    if (d.ring_buffer_index < 0) {
        for (auto& slot : d.ring_buffer) {
            slot[0] = static_cast<double>(d.yaw);
            slot[1] = d.y;
            slot[2] = 0.0;
        }
    }
    if (++d.ring_buffer_index == 64) {
        d.ring_buffer_index = 0;
    }
    d.ring_buffer[static_cast<std::size_t>(d.ring_buffer_index)][0] = static_cast<double>(d.yaw);
    d.ring_buffer[static_cast<std::size_t>(d.ring_buffer_index)][1] = d.y;

    std::vector<world::dragon::PlayerRef> refs;
    refs.reserve(players.size());
    for (const auto& p : players) {
        refs.push_back(world::dragon::PlayerRef{p.entity_id, p.x, p.y, p.z, p.game_mode == 3});
    }

    const auto ground = [&world](std::int32_t bx, std::int32_t bz) {
        return world.surface_y(bx, bz) - 1;
    };
    world::dragon::DragonEvents events;
    static thread_local world::gen::JavaRandom dragon_rand{std::random_device{}()};
    // updateDragonEnderCrystal：水晶治疗 + 重选治疗目标
    ++d.ticks_existed;
    world::dragon::update_dragon_crystal(d, crystals_, dragon_rand, d.ticks_existed);
    std::int32_t alive = 0;
    for (const auto& c : crystals_) {
        if (!c.dead) {
            ++alive;
        }
    }
    world::dragon::update_phase(d, dragon_rand, alive, 64, ground, refs, events);
    world::dragon::apply_movement(d, events);

    if (events.fireball) {
        result.dragon.push_back(DragonEvent{dragon_id_, true, events.fireball_x, events.fireball_y,
                                            events.fireball_z, events.fireball_dx, events.fireball_dy,
                                            events.fireball_dz, false, 0.0, 0.0, 0.0});
    }
    if (events.flame_cloud) {
        result.dragon.push_back(DragonEvent{dragon_id_, false, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, true,
                                            events.cloud_x, events.cloud_y, events.cloud_z});
    }

    // 同步 Mob 记录（位置/血量），供快照与渲染使用
    for (auto& mob : mobs_) {
        if (mob.entity_id == dragon_id_) {
            mob.pos.x = d.x;
            mob.pos.y = d.y;
            mob.pos.z = d.z;
            mob.pos.yaw = d.yaw;
            mob.health = d.health;
            break;
        }
    }
}

std::size_t MobManager::count_living_in_aabb(double min_x, double min_y, double min_z,
                                             double max_x, double max_y,
                                             double max_z) const {
    std::lock_guard<std::mutex> lock{mutex_};
    std::size_t count = 0;
    for (const auto& mob : mobs_) {
        if (mob.death_timer >= 0) {
            continue;
        }
        const auto species = world::mob_type(mob.type);
        if (!species) {
            continue;
        }
        const double half_width = static_cast<double>(species->width) * 0.5;
        if (mob.pos.x + half_width > min_x && mob.pos.x - half_width < max_x &&
            mob.pos.y + static_cast<double>(species->height) > min_y && mob.pos.y < max_y &&
            mob.pos.z + half_width > min_z && mob.pos.z - half_width < max_z) {
            ++count;
        }
    }
    return count;
}

MobTickResult MobManager::tick(world::World& world, std::span<const PlayerSnapshot> players,
                               bool daytime, std::int32_t max_entity_cramming) {
    MobTickResult result;
    std::lock_guard<std::mutex> lock{mutex_};
    std::vector<std::uint32_t> to_remove;
    for (auto& mob : mobs_) {
        // 末影龙走 tick_dragon_locked（飞行 AI + 阶段机），不参与地面生物循环
        if (mob.type == 63) {
            continue;
        }
        // 掉入虚空致死（vanilla Entity.onUpdate：posY < -64.0 → outOfWorld 伤害/kill）
        if (mob.pos.y < -64.0) {
            result.deaths.push_back(
                MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y, mob.pos.z, true});
            to_remove.push_back(mob.entity_id);
            continue;
        }
        const auto species = world::mob_type(mob.type);
        if (!species) {
            continue;
        }
        // 潜影贝：peek 插值 + 附着面校正（不走路，位置钉在附着方块上）
        if (mob.type == 69) {
            tick_shulker_locked(mob, world, result);
            continue;
        }
        // 液体检测（travel 的 water/lava 分支开关；判脚下格）
        const auto feet_block_id = world::block_id(world.block_at(
            static_cast<std::int32_t>(std::floor(mob.pos.x)),
            static_cast<std::int32_t>(std::floor(mob.pos.y)),
            static_cast<std::int32_t>(std::floor(mob.pos.z))));
        const bool in_water = feet_block_id == 8 || feet_block_id == 9;
        const bool in_lava = feet_block_id == 10 || feet_block_id == 11;

        // ---- 死亡倒计时（onDeath → deathTime 20 tick → setDead） ----
        if (mob.death_timer >= 0) {
            if (mob.death_timer == 20) {
                // 死亡瞬间：EntityStatus 3 + 死亡音 + 掉落 + 经验球（server 端处理，不销毁实体）
                // onDeath 门控：recentlyHit > 0 才掉经验（防止岩浆/摔落刷经验）
                int experience = 0;
                if (mob.recently_hit > 0) {
                    if (species->hostile) {
                        experience = species->xp_value;
                    } else {
                        static thread_local std::mt19937 passive_rand{std::random_device{}()};
                        experience = 1 + std::uniform_int_distribution<int>(0, 2)(passive_rand);
                    }
                }
                result.deaths.push_back(MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y,
                                                 mob.pos.z, false, experience,
                                                 mob.recently_hit > 0});
            }
            --mob.death_timer;
            if (mob.death_timer < 0) {
                // 动画结束：真正销毁
                result.deaths.push_back(
                    MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y, mob.pos.z, true});
                to_remove.push_back(mob.entity_id);
            }
            continue;  // 死亡中的生物不跑 AI/物理
        }

        // ---- 环境音（onEntityUpdate 的 livingSoundTime） ----
        --mob.living_sound_timer;
        if (mob.living_sound_timer <= 0) {
            if (species->ambient_sound != 0) {
                result.sounds.push_back(MobSound{mob.entity_id, species->ambient_sound,
                                                 mob.pos.x, mob.pos.y, mob.pos.z});
            }
            mob.living_sound_timer = species->talk_interval;
        }

        // ---- 落差伤害（fall(distance)：ceil(落差-3)，落地瞬间结算） ----
        if (in_water || in_lava) {
            mob.fall_start_y = mob.pos.y;  // vanilla：进液体清 fallDistance
        } else if (mob.was_on_ground_last_tick && !mob.on_ground) {
            mob.fall_start_y = mob.pos.y;  // 刚离地
        } else if (!mob.was_on_ground_last_tick && mob.on_ground) {
            const double fall = mob.fall_start_y - mob.pos.y;
            if (fall > 3.0) {
                mob.health -= static_cast<float>(std::ceil(fall - 3.0));
                result.sounds.push_back(MobSound{mob.entity_id, species->hurt_sound, mob.pos.x,
                                                 mob.pos.y, mob.pos.z});
                if (mob.health <= 0.0f) {
                    mob.death_timer = 20;
                    continue;
                }
            }
            mob.fall_start_y = 0.0;
        }
        mob.was_on_ground_last_tick = mob.on_ground;

        // ---- 火焰/岩浆伤害（setOnFireFromLava 4/t、火 1/t） ----
        const auto feet_block = world.block_at(
            static_cast<std::int32_t>(std::floor(mob.pos.x)),
            static_cast<std::int32_t>(std::floor(mob.pos.y)),
            static_cast<std::int32_t>(std::floor(mob.pos.z)));
        const auto feet_id = world::block_id(feet_block);
        float env_damage = 0.0f;
        if (feet_id == 51) {
            env_damage = 1.0f;  // 火
        } else if (feet_id == 10 || feet_id == 11) {
            env_damage = 4.0f;  // 岩浆
        }
        if (env_damage > 0.0f) {
            mob.health -= env_damage;
            result.sounds.push_back(MobSound{mob.entity_id, species->hurt_sound, mob.pos.x,
                                             mob.pos.y, mob.pos.z});
            if (mob.health <= 0.0f) {
                mob.death_timer = 20;
                // 设置经验值
                int experience = 0;
                if (species) {
                    if (species->hostile) {
                        experience = species->xp_value; // 敌对生物固定 5 点经验
                    } else {
                        // 被动生物：1 + rand(3) 点经验
                        static thread_local std::mt19937 passive_rand{std::random_device{}()};
                        experience = 1 + std::uniform_int_distribution<int>(0, 2)(passive_rand);
                    }
                }
                result.deaths.push_back(MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y,
                                                 mob.pos.z, false, experience});
                continue;
            }
        }

        // ---- 日光燃烧（僵尸/骷髅）：vanilla 每 10 tick 检查，露天 + 光 > 0.5 →
        // setFire(8) 起 8 秒（fire_ticks 160）。fire > 0 期间每 20 tick 扣 1 血（Entity.onEntityUpdate）。
        // 雨水熄灭（isWet）。
        if (species->burns_in_daylight && mob.burn_check_ticks > 0) {
            --mob.burn_check_ticks;
        }
        if (species->burns_in_daylight && mob.burn_check_ticks <= 0) {
            mob.burn_check_ticks = 10;  // 原版每 10 tick 检查一次
            const int32_t fy = static_cast<int32_t>(std::floor(mob.pos.y));
            bool sky_clear = true;
            for (int32_t sy = fy + 2; sy < 256 && sy >= 0; ++sy) {
                if (world::is_solid(world.block_at(
                        static_cast<std::int32_t>(std::floor(mob.pos.x)), sy,
                        static_cast<std::int32_t>(std::floor(mob.pos.z))))) {
                    sky_clear = false;
                    break;
                }
            }
            const bool wet = in_water;
            if (daytime && sky_clear && !wet) {
                // vanilla EntityZombie.onLivingUpdate：b = 光的 0..1 值（light/15），
                // b > 0.5 && rand*30 < (b - 0.4)*2 → setFire(8)（160 tick）
                const float brightness =
                    static_cast<float>(world.light_at(
                        static_cast<std::int32_t>(std::floor(mob.pos.x)), fy,
                        static_cast<std::int32_t>(std::floor(mob.pos.z)))) /
                    15.0f;
                if (brightness > 0.5f && rand01() * 30.0 < static_cast<double>(brightness - 0.4f) * 2.0) {
                    if (mob.fire_ticks < 160) {
                        mob.fire_ticks = 160;
                    }
                }
            }
            if (in_lava) {
                // setOnFireFromLava：岩浆里 250 tick 起
                if (mob.fire_ticks < 250) {
                    mob.fire_ticks = 250;
                }
            } else if (in_water) {
                mob.fire_ticks = 0;  // 雨水/水熄灭
            }
        }
        if (mob.fire_ticks > 0) {
            if (mob.fire_ticks % 20 == 0) {
                mob.health -= 1.0f;
                result.sounds.push_back(MobSound{mob.entity_id, species->hurt_sound, mob.pos.x,
                                                 mob.pos.y, mob.pos.z});
                if (mob.health <= 0.0f) {
                    mob.death_timer = 20;
                    continue;
                }
            }
            --mob.fire_ticks;
        }

        // ---- Despawn（despawnEntity：>128 格立即消失；>32 格且 idle>600 时 1/800）。
        // 被动生物（动物）在原版 EntityAnimal.canDespawn() 返回 false，永不消失。
        // vanilla getClosestPlayerToEntity 无有效存活玩家时返回 null → 整个 despawn 逻辑跳过 ----
        if (species->hostile && !players.empty()) {
            double nearest_sq = 1e18;
            bool has_valid_player = false;
            for (const auto& p : players) {
                if (p.y < -64.0) {
                    continue;
                }
                const double dx = p.x - mob.pos.x;
                const double dy = p.y - mob.pos.y;
                const double dz = p.z - mob.pos.z;
                const double d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < nearest_sq) {
                    nearest_sq = d2;
                }
                has_valid_player = true;
            }
            if (has_valid_player) {
                if (nearest_sq > 128.0 * 128.0) {
                    result.deaths.push_back(
                        MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y, mob.pos.z, true});
                    to_remove.push_back(mob.entity_id);
                    continue;
                }
                if (nearest_sq > 32.0 * 32.0) {
                    ++mob.idle_ticks;
                    if (mob.idle_ticks > 600 && rand01() < 1.0 / 800.0) {
                        result.deaths.push_back(
                            MobDeath{mob.entity_id, mob.type, mob.pos.x, mob.pos.y, mob.pos.z, true});
                        to_remove.push_back(mob.entity_id);
                        continue;
                    }
                } else {
                    mob.idle_ticks = 0;
                }
            }
        }

        if (mob.state_ticks > 0) {
            --mob.state_ticks;
        }
        if (mob.attack_cooldown > 0) {
            --mob.attack_cooldown;
        }
        if (mob.recently_hit > 0) {
            --mob.recently_hit;
        }
        if (mob.hurt_resistant_ticks > 0) {
            --mob.hurt_resistant_ticks;
        }

        // 敌对：周期性重选目标（打不到就放弃）；被动：受击才逃窜
        if (species->hostile) {
            if (mob.scan_ticks > 0) {
                --mob.scan_ticks;
            } else {
                mob.scan_ticks = kHostileScanInterval;
                const double range = static_cast<double>(species->follow_range);
                const auto target = nearest_hostile_target(players, mob, range);
                const auto find_player = [&players](std::uint32_t id) -> const PlayerSnapshot* {
                    for (const auto& p : players) {
                        if (p.entity_id == id) {
                            return &p;
                        }
                    }
                    return nullptr;
                };
                const auto visible_to = [&world, &mob, species](const PlayerSnapshot& p) {
                    return line_clear(world, mob.pos.x,
                                      mob.pos.y + static_cast<double>(species->height) * 0.85,
                                      mob.pos.z, p.x, p.y + 1.62, p.z);
                };
                const auto drop_target = [&] {
                    mob.target_player = 0;
                    mob.see_ticks = 0;
                    mob.unseen_ticks = 0;
                    if (mob.bow_drawing) {
                        mob.bow_drawing = false;
                        mob.draw_ticks = 0;
                        result.draws.push_back(MobDraw{mob.entity_id, mob.pos.x, mob.pos.y,
                                                       mob.pos.z, false});
                    }
                    mob.ai = MobAi::idle;
                    mob.state_ticks = rand_ticks(20, 60);
                };
                const auto acquire = [&](std::uint32_t id) {
                    if (id != mob.target_player) {
                        mob.see_ticks = 0;
                        mob.unseen_ticks = 0;
                        if (mob.bow_drawing) {
                            mob.bow_drawing = false;
                            mob.draw_ticks = 0;
                            result.draws.push_back(MobDraw{mob.entity_id, mob.pos.x, mob.pos.y,
                                                           mob.pos.z, false});
                        }
                    }
                    mob.target_player = id;
                    mob.ai = MobAi::chase;
                };

                // EntityAITarget.shouldContinueExecuting：超距立即放弃；
                // 在范围内看不见则累计 unseenTicks（>60 放弃）；看得见则清零
                if (mob.target_player != 0) {
                    const auto* seen = find_player(mob.target_player);
                    bool drop = seen == nullptr;
                    if (!drop) {
                        const double dx = seen->x - mob.pos.x;
                        const double dy = seen->y - mob.pos.y;
                        const double dz = seen->z - mob.pos.z;
                        if (dx * dx + dy * dy + dz * dz > range * range) {
                            drop = true;
                        } else if (visible_to(*seen)) {
                            mob.unseen_ticks = 0;
                        } else if (++mob.unseen_ticks > 60) {
                            drop = true;
                        }
                    }
                    if (drop) {
                        drop_target();
                    }
                }

                // EntityAITarget.isSuitableTarget：选择新目标要求视线可见
                if (target != 0) {
                    const auto* candidate = find_player(target);
                    if (candidate != nullptr && visible_to(*candidate)) {
                        if (mob.target_player == 0 || target != mob.target_player) {
                            acquire(target);
                        }
                    }
                }
            }
        }

        double step_x = 0.0;
        double step_z = 0.0;
        // EntityLivingBase.travel 的地面/空中分流（击退时"不再走位"的机制所在）：
        //   f6 摩擦 = onGround ? 脚下方块 slipperiness×0.91 : 0.91（用 move 前的落地状态）
        //   f7 = 0.16277136/f6³（地面 ≈1.0）
        //   f8 = onGround ? getAIMoveSpeed()×f7 : jumpMovementFactor(0.02)
        //   moveRelative 加速度 = moveForward × f8 → 空中 AI 控制力几乎为零（骷髅 0.005），
        //   被击飞的生物只沿击退动量飞行，落地后才恢复走位
        const bool was_on_ground = mob.on_ground;
        const bool ground_accel = was_on_ground && !in_water && !in_lava;
        const double friction =
            was_on_ground && !in_water && !in_lava
                ? world::block_slipperiness(world.block_at(
                      static_cast<std::int32_t>(std::floor(mob.pos.x)),
                      static_cast<std::int32_t>(std::floor(mob.pos.y)) - 1,
                      static_cast<std::int32_t>(std::floor(mob.pos.z)))) *
                      0.91
                : 0.91;
        const double ground_accel_factor = 0.16277136 / (friction * friction * friction);
        const auto walk = [&](double dir_x, double dir_z, double speed_scale) {
            const double len = std::sqrt(dir_x * dir_x + dir_z * dir_z);
            if (len < 1e-6) {
                return;
            }
            const double aim = static_cast<double>(species->speed) * speed_scale;
            const double f8 = ground_accel ? aim * ground_accel_factor : 0.02;
            const double accel = aim * f8;  // moveRelative：input(moveForward) × f8
            step_x = dir_x / len * accel;
            step_z = dir_z / len * accel;
        };

        // PathNavigateGround.onUpdateNavigation：pathFollow（节点推进 + 直线捷径 +
        // 卡住检测）→ 对当前节点 setMoveTo（加速度朝节点中心）
        const auto follow_path = [&](double speed_scale) {
            if (!mob.has_path && mob.path.empty()) {
                return;
            }
            const double max_dist = static_cast<double>(species->width) > 0.75
                                        ? static_cast<double>(species->width) / 2.0
                                        : 0.75 - static_cast<double>(species->width) / 2.0;
            const double pathable_y = std::floor(mob.pos.y + 0.5);
            // pathFollow：先按 Y 层截断可直视的最大下标
            std::size_t direct_limit = mob.path.size();
            for (std::size_t j = mob.path_index; j < mob.path.size(); ++j) {
                if (static_cast<double>(mob.path[j].y) != pathable_y) {
                    direct_limit = j;
                    break;
                }
            }
            if (mob.path_index < mob.path.size()) {
                const auto& current = mob.path[mob.path_index];
                if (std::abs(mob.pos.x - (static_cast<double>(current.x) + 0.5)) < max_dist &&
                    std::abs(mob.pos.z - (static_cast<double>(current.z) + 0.5)) < max_dist &&
                    std::abs(mob.pos.y - static_cast<double>(current.y)) < 1.0) {
                    ++mob.path_index;
                }
            }
            // 直线捷径：从最远可直视节点倒着找（isDirectPathBetweenPoints）
            const auto shape = world::mob_shape(species->width, species->height);
            const world::Path::Vec from{mob.pos.x, pathable_y, mob.pos.z};
            for (std::size_t j = direct_limit; j > mob.path_index;) {
                --j;
                const auto& node = mob.path[j];
                const double offset =
                    static_cast<double>(static_cast<std::int32_t>(species->width + 1.0f)) * 0.5;
                const world::Path::Vec to{static_cast<double>(node.x) + offset,
                                          static_cast<double>(node.y),
                                          static_cast<double>(node.z) + offset};
                if (world::is_direct_path_between_points(world, shape, from, to)) {
                    if (j > mob.path_index) {
                        mob.path_index = j;
                    }
                    break;
                }
            }
            // checkForStuck：每 100 tick 检查位移 <1.5 → 清路径
            ++mob.stuck_ticks;
            if (mob.stuck_ticks >= 100) {
                const double moved = (mob.pos.x - mob.stuck_x) * (mob.pos.x - mob.stuck_x) +
                                     (mob.pos.z - mob.stuck_z) * (mob.pos.z - mob.stuck_z);
                if (moved < 2.25) {
                    mob.has_path = false;
                    mob.path.clear();
                }
                mob.stuck_ticks = 0;
                mob.stuck_x = mob.pos.x;
                mob.stuck_z = mob.pos.z;
            }
            if (mob.path_index >= mob.path.size()) {
                mob.has_path = false;
                mob.path.clear();
                return;
            }
            const auto& node = mob.path[mob.path_index];
            // getVectorFromIndex：节点中心偏移 (int)(width+1)*0.5
            const double offset = static_cast<double>(static_cast<std::int32_t>(species->width + 1.0f)) * 0.5;
            const double tx = static_cast<double>(node.x) + offset;
            const double tz = static_cast<double>(node.z) + offset;
            const double dxn = tx - mob.pos.x;
            const double dzn = tz - mob.pos.z;
            if (dxn * dxn + dzn * dzn > 1e-6) {
                walk(dxn, dzn, speed_scale);
                mob.pos.yaw = yaw_towards(mob.pos.yaw, dxn, dzn);
                // EntityMoveHelper：目标比 stepHeight 高且水平距离 < max(1, width) 时起跳，
                // 起跳初速为 EntityLiving.getJumpUpwardsMotion() = 0.42
                const double dy_node = static_cast<double>(node.y) - mob.pos.y;
                const double horizontal = std::max(1.0, static_cast<double>(species->width));
                if (dy_node > 0.6 && dxn * dxn + dzn * dzn < horizontal && mob.on_ground) {
                    mob.velocity_y = 0.42;
                }
            }
        };

        switch (mob.ai) {
            case MobAi::idle:
                // PathfinderGoalLookAtPlayer(8.0F) / RandomLookaround：闲置时看向 8 格内
                // 最近玩家（faceEntity 限速），否则每 tick 1/50 概率随机转头
                {
                    const PlayerSnapshot* look_target = nullptr;
                    double look_sq = 8.0 * 8.0;
                    for (const auto& p : players) {
                        const double dx2 = p.x - mob.pos.x;
                        const double dz2 = p.z - mob.pos.z;
                        const double dy2 = p.y - mob.pos.y;
                        const double d2 = dx2 * dx2 + dy2 * dy2 + dz2 * dz2;
                        if (d2 < look_sq) {
                            look_sq = d2;
                            look_target = &p;
                        }
                    }
                    if (look_target != nullptr) {
                        mob.pos.yaw = yaw_towards(mob.pos.yaw, look_target->x - mob.pos.x,
                                                  look_target->z - mob.pos.z);
                    } else if (rand01() < 1.0 / 50.0) {
                        mob.pos.yaw = static_cast<float>(rand01() * 360.0);
                    }
                }
                // PathfinderGoalRandomStroll：每 tick 1/120 概率经 RandomPositionGenerator
                // 找 10×7 内随机落点（canEntityStandOnPos 过滤），寻路前往
                if (rand01() < 1.0 / 120.0) {
                    if (const auto goal = world::random_position(
                            world, mob.pos.x, mob.pos.y, mob.pos.z, 10, 7, 0.0, 0.0)) {
                        // tryMoveToXYZ → getPathToPos：落点先归一到能站的方块
                        const auto spot = world::path_target_block(world, goal->x, goal->y, goal->z);
                        auto path = world::find_path(
                            world, mob.pos.x, mob.pos.y, mob.pos.z, mob.on_ground,
                            species->width, species->height,
                            static_cast<double>(spot.x) + 0.5, static_cast<double>(spot.y) + 0.5,
                            static_cast<double>(spot.z) + 0.5,
                            static_cast<float>(species->follow_range));
                        if (path) {
                            mob.path = std::move(path->points);
                            mob.path_index = 0;
                            mob.has_path = !mob.path.empty();
                            mob.ai = MobAi::wander;
                        }
                    }
                }
                break;
            case MobAi::wander:
                follow_path(static_cast<double>(species->stroll_scale));
                if (!mob.has_path) {
                    mob.ai = MobAi::idle;
                }
                break;
            case MobAi::retreat:
                // EntityAIPanic：逃向随机落点（寻路）。找不到落点或无路径时原版每 tick
                // 重新 shouldExecute（findRandomPosition + tryMoveToXYZ），因此这里同样重试，
                // 直到受击记忆（vengeanceTime = 100 tick）结束
                if (!mob.has_path && mob.state_ticks > 0) {
                    if (const auto goal = world::random_position(
                            world, mob.pos.x, mob.pos.y, mob.pos.z, 5, 4, 0.0, 0.0)) {
                        const auto spot = world::path_target_block(world, goal->x, goal->y, goal->z);
                        auto path = world::find_path(
                            world, mob.pos.x, mob.pos.y, mob.pos.z, mob.on_ground,
                            species->width, species->height,
                            static_cast<double>(spot.x) + 0.5, static_cast<double>(spot.y) + 0.5,
                            static_cast<double>(spot.z) + 0.5,
                            static_cast<float>(species->follow_range));
                        if (path) {
                            mob.path = std::move(path->points);
                            mob.path_index = 0;
                            mob.has_path = !mob.path.empty();
                        }
                    }
                }
                follow_path(static_cast<double>(species->panic_scale));
                if (mob.state_ticks <= 0) {
                    mob.ai = MobAi::idle;
                    mob.state_ticks = rand_ticks(20, 100);
                }
                break;
            case MobAi::chase: {
                const PlayerSnapshot* target = nullptr;
                for (const auto& player : players) {
                    if (player.entity_id == mob.target_player) {
                        target = &player;
                        break;
                    }
                }
                if (target == nullptr) {
                    mob.ai = MobAi::idle;
                    mob.target_player = 0;
                    mob.state_ticks = rand_ticks(20, 60);
                    break;
                }
                const double dx = target->x - mob.pos.x;
                const double dy = target->y - mob.pos.y;
                const double dz = target->z - mob.pos.z;
                const double dist_sq = dx * dx + dy * dy + dz * dz;
                const bool can_see = line_clear(
                    world, mob.pos.x, mob.pos.y + static_cast<double>(species->height) * 0.85,
                    mob.pos.z, target->x, target->y + 1.62, target->z);
                if (species->explodes) {
                    // PathfinderGoalSwell.e() + EntityCreeper.B_()：目标在 7 格内且可见 →
                    // state=1（引信 +1/tick），丢失/超 7 格/不可见 → state=-1（引信回退）；
                    // 引信到 30 tick 即引爆（radius 3，无火）。
                    // EntityAICreeperSwell：未引信时 distSq < 9 才起爆（3 格），
                    // 已引信时 distSq < 49 维持（7 格）。原版该 goal 不检查视线。
                    const bool swelling = mob.fuse_state > 0;
                    const bool in_range = swelling ? dist_sq < 49.0 : dist_sq < 9.0;
                    const std::int32_t next = in_range ? 1 : -1;
                    if (next != mob.fuse_state) {
                        mob.fuse_state = next;
                        result.ignitions.push_back(
                            MobIgnition{mob.entity_id, mob.pos.x, mob.pos.y, mob.pos.z, next});
                    }
                    mob.fuse_ticks = std::max(0, mob.fuse_ticks + next);
                    if (mob.fuse_ticks >= kFuseTicks) {
                        result.explosions.push_back(
                            MobExplosion{mob.pos.x, mob.pos.y, mob.pos.z, 3.0f});
                        // 引爆即消失：不播死亡动画/不掉自身战利品，只销毁实体。
                        // 不能在迭代中 swap-pop（pop_back 析构元素后循环会继续踩死槽位
                        // —— 已释放的 path 缓冲被再次 free 即 tcache double free），
                        // 统一交给循环结束后的 to_remove 批量擦除
                        result.deaths.push_back(MobDeath{mob.entity_id, mob.type, mob.pos.x,
                                                         mob.pos.y, mob.pos.z, true});
                        to_remove.push_back(mob.entity_id);
                        break;
                    }
                    if (next == 1) {
                        // 引信中站定面向目标（swell goal 清空导航）
                        mob.pos.yaw = yaw_towards(mob.pos.yaw, dx, dz);
                        mob.has_path = false;
                        mob.path.clear();
                    } else {
                        // 追向目标：导航到实体（MeleeAttack 节奏重寻路）
                        if (mob.repath_ticks > 0) {
                            --mob.repath_ticks;
                        } else {
                            mob.repath_ticks = 4 + rand_ticks(0, 7);
                            auto path = world::find_path(
                                world, mob.pos.x, mob.pos.y, mob.pos.z, mob.on_ground,
                                species->width, species->height, target->x, target->y, target->z,
                                static_cast<float>(species->follow_range));
                            if (path) {
                                mob.path = std::move(path->points);
                                mob.path_index = 0;
                                mob.has_path = !mob.path.empty();
                            }
                        }
                        follow_path(1.0);
                    }
                    break;
                }
                if (species->ranged) {
                    // EntityAIAttackRangedBow(skeleton, 1.0, 20, 15)：
                    //   蓄力 20 tick 才放箭（首箭也是），释放后 attackTime = 40；
                    //   seeTime ≥ 20 才停步走位（两轴 ±0.5：远 0.75 射程前进、近 0.25 后退，
                    //   每 20 tick 各 0.3 概率翻转）；射箭本身不设距离门（原版 release 只看可见性）。
                    const double horizontal_sq = dx * dx + dz * dz;
                    // EntityAIAttackRangedBow：可见性状态翻转时 seeTime 归零
                    if (can_see != (mob.see_ticks > 0)) {
                        mob.see_ticks = 0;
                    }
                    mob.see_ticks = can_see ? mob.see_ticks + 1 : mob.see_ticks - 1;
                    const bool hold_ground = horizontal_sq <= 15.0 * 15.0 && mob.see_ticks >= 20;
                    if (!hold_ground) {
                        // BowShoot：超出射程或未确认可见 → 导航接近（每 10 tick 重寻路）
                        if (mob.repath_ticks > 0) {
                            --mob.repath_ticks;
                        } else {
                            mob.repath_ticks = 10;
                            auto path = world::find_path(
                                world, mob.pos.x, mob.pos.y, mob.pos.z, mob.on_ground,
                                species->width, species->height, target->x, target->y, target->z,
                                static_cast<float>(species->follow_range));
                            if (path) {
                                mob.path = std::move(path->points);
                                mob.path_index = 0;
                                mob.has_path = !mob.path.empty();
                            }
                        }
                        follow_path(1.0);
                    } else {
                        // 停步走位（导航清空）
                        mob.has_path = false;
                        mob.path.clear();
                        mob.pos.yaw = yaw_towards(mob.pos.yaw, dx, dz);
                        if (mob.strafe_ticks > 0) {
                            --mob.strafe_ticks;
                        } else {
                            if (rand01() < 0.3) {
                                mob.strafe_fwd = static_cast<std::int8_t>(-mob.strafe_fwd);
                            }
                            if (rand01() < 0.3) {
                                mob.strafe_side = static_cast<std::int8_t>(-mob.strafe_side);
                            }
                            mob.strafe_ticks = 20;
                        }
                        if (horizontal_sq > (15.0 * 0.75) * (15.0 * 0.75)) {
                            mob.strafe_fwd = 1;
                        } else if (horizontal_sq < (15.0 * 0.25) * (15.0 * 0.25)) {
                            mob.strafe_fwd = -1;
                        }
                        const double flat = std::sqrt(dx * dx + dz * dz);
                        if (flat >= 1e-6) {
                            // EntityMoveHelper.onUpdateMoveHelper STRAFE 分支（逐行转写）：
                            // speed=0.25×属性；moveForward/moveStrafing 输入各 ±0.5 →
                            // 每轴加速度 = 0.5 × 0.25×属性 = 0.125×属性（终速每轴 ≈ 0.069 格/t）
                            const double attr = static_cast<double>(species->speed);
                            const double aim = 0.25 * attr;  // landMovementFactor
                            const double fwd = static_cast<double>(mob.strafe_fwd);
                            const double side = static_cast<double>(mob.strafe_side);
                            // 迈步探查：按朝向旋转后的位移方向（f7/f8）落在的格子
                            // 必须是 WALKABLE，否则改为沿朝向全速前进（moveForward=1.0、
                            // landMovementFactor=属性）——vanilla 的走位崖边保护
                            const double probe_x =
                                (dx / flat * fwd - dz / flat * side) * 0.5 * aim;
                            const double probe_z =
                                (dz / flat * fwd + dx / flat * side) * 0.5 * aim;
                            const auto probe_type = world::path_node_type_single(
                                world, static_cast<std::int32_t>(std::floor(mob.pos.x + probe_x)),
                                static_cast<std::int32_t>(std::floor(mob.pos.y)),
                                static_cast<std::int32_t>(std::floor(mob.pos.z + probe_z)));
                            // 空中加速度 = moveForward × jumpMovementFactor（0.02）
                            if (probe_type != world::PathNodeType::walkable) {
                                const double rad = static_cast<double>(mob.pos.yaw) * kPi / 180.0;
                                const double f8 = ground_accel ? attr * ground_accel_factor : 0.02;
                                step_x = -std::sin(rad) * f8;
                                step_z = std::cos(rad) * f8;
                            } else {
                                const double f8 = ground_accel ? aim * ground_accel_factor : 0.02;
                                const double scale = 0.5 * f8;
                                step_x = (dx / flat * fwd - dz / flat * side) * scale;
                                step_z = (dz / flat * fwd + dx / flat * side) * scale;
                            }
                        }
                    }
                    if (!mob.bow_drawing && mob.attack_cooldown <= 0) {
                        mob.bow_drawing = true;
                        mob.draw_ticks = 0;
                        result.draws.push_back(
                            MobDraw{mob.entity_id, mob.pos.x, mob.pos.y, mob.pos.z, true});
                    }
                    if (mob.bow_drawing && !can_see && mob.see_ticks < -60) {
                        // EntityAIAttackRangedBow：视线丢失 60 tick 以上收弓重瞄
                        mob.bow_drawing = false;
                        mob.draw_ticks = 0;
                        result.draws.push_back(
                            MobDraw{mob.entity_id, mob.pos.x, mob.pos.y, mob.pos.z, false});
                    }
                    if (mob.bow_drawing) {
                        ++mob.draw_ticks;
                        if (mob.draw_ticks >= 20 && can_see) {
                            mob.bow_drawing = false;
                            mob.attack_cooldown = kShootIntervalTicks;
                            result.draws.push_back(
                                MobDraw{mob.entity_id, mob.pos.x, mob.pos.y, mob.pos.z, false});
                            result.shots.push_back(
                                MobShot{mob.entity_id, target->entity_id, mob.pos.x,
                                        mob.pos.y + 1.64 /*EntitySkeleton.getEyeHeight - 0.1*/,
                                        mob.pos.z, target->x, target->y + 1.8 / 3.0, target->z});
                        }
                    }
                    break;
                }
                // PathfinderGoalMeleeAttack.a()：distSq ≤ (2×width)² + 目标宽度 即可挥击，
                // 冷却 20 tick
                const double reach_sq = 4.0 * static_cast<double>(species->width) *
                                            static_cast<double>(species->width) +
                                        0.6;
                if (dist_sq > reach_sq) {
                    // PathfinderGoalMeleeAttack：4 + rand(7) tick 重寻路
                    if (mob.repath_ticks > 0) {
                        --mob.repath_ticks;
                    } else {
                        mob.repath_ticks = 4 + rand_ticks(0, 7);
                        auto path = world::find_path(
                            world, mob.pos.x, mob.pos.y, mob.pos.z, mob.on_ground,
                            species->width, species->height, target->x, target->y, target->z,
                            static_cast<float>(species->follow_range));
                        if (path) {
                            mob.path = std::move(path->points);
                            mob.path_index = 0;
                            mob.has_path = !mob.path.empty();
                        }
                    }
                    follow_path(1.0);
                } else {
                    mob.pos.yaw = yaw_towards(mob.pos.yaw, dx, dz);
                    // EntityAIAttackMelee：只要在攻击距离内就挥击，不要求视线
                    if (mob.attack_cooldown <= 0) {
                        mob.attack_cooldown = kAttackIntervalTicks;
                        result.attacks.push_back(MobAttack{mob.entity_id, target->entity_id,
                                                           species->attack_damage, mob.pos.x,
                                                           mob.pos.z});
                    }
                }
                break;
            }
        }

        // 物理：vanilla travel——moveRelative 加速度 → move → 摩擦；撞墙只清被挡轴。
        // 水分支（travel water）：加速度摩擦 0.02 → move → 三轴 ×0.8 阻尼 → −0.02 下沉
        // → 碰壁上浮 0.3；岩浆同构但阻尼 0.5。液体中不套用地面/空气摩擦与 −0.08 重力。
        mob.velocity_x += step_x;
        mob.velocity_z += step_z;
        if (in_water || in_lava) {
            mob.velocity_y = std::max(world::kEntityTerminalY, mob.velocity_y);
        } else {
            mob.velocity_y = std::max(world::kEntityTerminalY, mob.velocity_y + world::kEntityGravity);
        }
        double dx = mob.velocity_x;
        double dy = mob.velocity_y;
        double dz = mob.velocity_z;
        auto box = world::entity_box(mob.pos.x, mob.pos.y, mob.pos.z, species->width, species->height);
        const auto before = mob.pos;
        // EntityLivingBase.stepHeight = 0.6F（马为 1.0，本阶段无马）
        const auto outcome = world::move_with_collision(world, box, dx, dy, dz, 0.6);
        mob.pos.x = (box.min_x + box.max_x) * 0.5;
        mob.pos.y = box.min_y;
        mob.pos.z = (box.min_z + box.max_z) * 0.5;
        mob.on_ground = outcome.on_ground;
        if (in_water || in_lava) {
            const double damping = in_water ? 0.800000011920929 : 0.5;
            mob.velocity_x = outcome.blocked_x ? 0.0 : mob.velocity_x * damping;
            mob.velocity_z = outcome.blocked_z ? 0.0 : mob.velocity_z * damping;
            mob.velocity_y *= damping;
            mob.velocity_y -= 0.02;
            if ((outcome.blocked_x || outcome.blocked_z) && mob.velocity_y < 0.3) {
                mob.velocity_y = 0.3;  // 碰壁上浮（vanilla isOffsetPositionInLiquid 检查的简化）
            }
        } else {
            if (outcome.on_ground) {
                mob.velocity_y = 0.0;
            }
            mob.velocity_x = outcome.blocked_x ? 0.0 : mob.velocity_x * friction;
            mob.velocity_z = outcome.blocked_z ? 0.0 : mob.velocity_z * friction;
        }
        if (std::abs(mob.velocity_x) < 0.001) {
            mob.velocity_x = 0.0;
        }
        if (std::abs(mob.velocity_z) < 0.001) {
            mob.velocity_z = 0.0;
        }

        const double moved_sq = (mob.pos.x - before.x) * (mob.pos.x - before.x) +
                                (mob.pos.y - before.y) * (mob.pos.y - before.y) +
                                (mob.pos.z - before.z) * (mob.pos.z - before.z);
        if (moved_sq > 1e-8) {
            result.moved.push_back(MobMove{mob.entity_id, mob.type, mob.pos.x, mob.pos.y,
                                           mob.pos.z, before.x, before.z, mob.pos.yaw});
        }
    }

    // 移除本拍标记的生物（死亡动画结束 / despawn）
    if (!to_remove.empty()) {
        mobs_.erase(std::remove_if(mobs_.begin(), mobs_.end(),
                                   [&](const Mob& m) {
                                       return std::find(to_remove.begin(), to_remove.end(),
                                                        m.entity_id) != to_remove.end();
                                   }),
                    mobs_.end());
    }

    // EntityLivingBase.collideWithNearbyEntities → Entity.applyEntityCollision：
    // 包围盒相交即互推。d0/d1 = 对方−自己，按 absMax 归一（vanilla 对 max 分量开方），
    // 强度 0.05×(1/d2 ≤1)，双方各反向叠加——vanilla 里每个实体各自跑一遍，
    // 故这里全对全双循环（等效双倍强度）。
    for (std::size_t i = 0; i < mobs_.size(); ++i) {
        Mob& self = mobs_[i];
        const auto self_species = world::mob_type(self.type);
        if (!self_species) {
            continue;
        }
        const auto self_box = world::entity_box(self.pos.x, self.pos.y, self.pos.z,
                                                self_species->width, self_species->height);
        for (std::size_t j = 0; j < mobs_.size(); ++j) {
            if (j == i) {
                continue;
            }
            Mob& other = mobs_[j];
            const auto other_species = world::mob_type(other.type);
            if (!other_species) {
                continue;
            }
            const auto other_box = world::entity_box(other.pos.x, other.pos.y, other.pos.z,
                                                     other_species->width, other_species->height);
            if (self_box.max_x <= other_box.min_x || self_box.min_x >= other_box.max_x ||
                self_box.max_y <= other_box.min_y || self_box.min_y >= other_box.max_y ||
                self_box.max_z <= other_box.min_z || self_box.min_z >= other_box.max_z) {
                continue;
            }
            double d0 = other.pos.x - self.pos.x;
            double d1 = other.pos.z - self.pos.z;
            double d2 = std::max(std::abs(d0), std::abs(d1));
            if (d2 < 0.009999999776482582) {
                continue;
            }
            d2 = std::sqrt(d2);
            d0 /= d2;
            d1 /= d2;
            double d3 = std::min(1.0 / d2, 1.0);
            d0 *= d3 * 0.05000000074505806;
            d1 *= d3 * 0.05000000074505806;
            self.velocity_x -= d0;
            self.velocity_z -= d1;
            other.velocity_x += d0;
            other.velocity_z += d1;
        }
    }

    // EntityLivingBase.collideWithNearbyEntities：每 tick 对每个存活生物判定 1/4 随机挤压伤害
    if (max_entity_cramming > 0) {
        std::vector<world::Aabb> boxes;
        boxes.reserve(mobs_.size());
        for (const auto& mob : mobs_) {
            const auto species = world::mob_type(mob.type);
            if (!species || mob.death_timer >= 0) {
                boxes.push_back({});
                continue;
            }
            boxes.push_back(world::entity_box(mob.pos.x, mob.pos.y, mob.pos.z, species->width,
                                              species->height));
        }
        const auto intersects = [](const world::Aabb& a, const world::Aabb& b) {
            return !(a.max_x <= b.min_x || a.min_x >= b.max_x || a.max_y <= b.min_y ||
                     a.min_y >= b.max_y || a.max_z <= b.min_z || a.min_z >= b.max_z);
        };
        for (std::size_t i = 0; i < mobs_.size(); ++i) {
            Mob& mob = mobs_[i];
            if (mob.type == 63 || mob.death_timer >= 0) {
                continue;
            }
            const auto species = world::mob_type(mob.type);
            if (!species) {
                continue;
            }
            const auto& box = boxes[i];
            std::size_t neighbors = 0;
            for (std::size_t j = 0; j < mobs_.size(); ++j) {
                if (j == i || mobs_[j].death_timer >= 0 || mobs_[j].type == 63) {
                    continue;
                }
                if (intersects(box, boxes[j])) {
                    ++neighbors;
                }
            }
            for (const auto& player : players) {
                if (player.dimension != dimension_) {
                    continue;
                }
                const auto player_box = world::entity_box(player.x, player.y, player.z, 0.6f, 1.8f);
                if (intersects(box, player_box)) {
                    ++neighbors;
                }
            }
            const std::uint32_t roll = static_cast<std::uint32_t>(rng()() & 3U);
            if (!game::game_rule_effects::should_apply_entity_cramming(
                    max_entity_cramming, neighbors, neighbors, roll)) {
                continue;
            }
            mob.health -= game::game_rule_effects::kEntityCrammingDamage;
            result.sounds.push_back(
                MobSound{mob.entity_id, species->hurt_sound, mob.pos.x, mob.pos.y, mob.pos.z});
            if (mob.health <= 0.0f) {
                mob.death_timer = 20;
            }
        }
    }

    // 自然刷怪（doMobSpawning=false 时整体跳过）
    if (mob_spawning_enabled_) {
        spawn_cycle(world, players, daytime, result);
    }

    tick_dragon_locked(world, players, result);
    tick_fireballs_locked(world, result);

    return result;
}

void MobManager::spawn_cycle(world::World& world, std::span<const PlayerSnapshot> players,
                              bool daytime, MobTickResult& result) {
    // 简化刷怪算法：每 tick 1/100 概率触发一次刷怪周期（2 秒一次）
    // 实际 vanilla 每 tick 都尝试，但概率极低；这里用固定周期简化
    static thread_local std::int32_t spawn_tick_counter = 0;
    if (++spawn_tick_counter < 200) {
        return;  // 每 200 tick（10 秒）刷一次
    }
    spawn_tick_counter = 0;

    if (players.empty()) {
        return;
    }
    // 跳过无区块世界（测试/未生成领地）
    if (world.loaded_chunks() == 0) {
        return;
    }

    // 统计当前生物数量（按类别）
    int hostile_count = 0;
    int passive_count = 0;
    for (const auto& m : mobs_) {
        const auto species = world::mob_type(m.type);
        if (!species) continue;
        if (species->hostile) {
            ++hostile_count;
        } else {
            ++passive_count;
        }
    }

    // 选择一个随机玩家作为刷怪中心
    const auto& player =
        players[static_cast<std::size_t>(rand01() * static_cast<double>(players.size()))];

    for (std::int32_t attempt = 0; attempt < kSpawnAttemptsPerCycle; ++attempt) {
        // 在刷怪环（24~128 格）内随机选点
        const double angle = rand01() * 2.0 * kPi;
        const double radius = kSpawnMinDistance + rand01() * (kSpawnMaxDistance - kSpawnMinDistance);
        const double sx = player.x + std::cos(angle) * radius;
        const double sz = player.z + std::sin(angle) * radius;

        // 获取地表高度
        const auto surface = world.surface_y(static_cast<std::int32_t>(std::floor(sx)),
                                              static_cast<std::int32_t>(std::floor(sz)));
        if (surface < 1) {
            continue;
        }

        // 确定刷怪类型
        std::int32_t spawn_type = 0;
        if (daytime) {
            // 白天：刷被动生物
            if (passive_count >= kSpawnCapPerCategory) {
                continue;
            }
            spawn_type = kPassiveTypes[static_cast<std::size_t>(rand01() * 3.999)];
        } else {
            // 夜晚：刷敌对生物
            if (hostile_count >= kSpawnCapPerCategory) {
                continue;
            }
            spawn_type = kHostileTypes[static_cast<std::size_t>(rand01() * 2.999)];
        }

        const auto species = world::mob_type(spawn_type);
        if (!species) {
            continue;
        }

        // 检查生成位置：地表上方一格，不能被固体方块占据
        const double spawn_y = static_cast<double>(surface);
        const auto ground_block = world.block_at(
            static_cast<std::int32_t>(std::floor(sx)),
            static_cast<std::int32_t>(std::floor(spawn_y - 1)),
            static_cast<std::int32_t>(std::floor(sz)));
        const auto ground_id = world::block_id(ground_block);
        if (!world::is_solid(ground_block) && ground_id != 2 && ground_id != 3) {
            // 地表不是固体方块或泥土/石头 → 跳过
            continue;
        }

        // 检查光照等级（用于判定是否适合生成）
        const auto light = world.light_at(
            static_cast<std::int32_t>(std::floor(sx)),
            static_cast<std::int32_t>(std::floor(spawn_y)),
            static_cast<std::int32_t>(std::floor(sz)));
        if (daytime) {
            // 白天被动生物：需要光照 >= 8
            if (light < 8) {
                continue;
            }
        } else {
            // 夜晚敌对生物：需要光照 <= 7
            if (light > 7) {
                continue;
            }
        }

        // 检查生成位置上方是否有空间（生物站立空间）
        const double height = static_cast<double>(species->height);
        bool can_spawn = true;
        for (double dy = 0.0; dy < height; dy += 0.5) {
            const auto bx = static_cast<std::int32_t>(std::floor(sx));
            const auto by = static_cast<std::int32_t>(std::floor(spawn_y + dy));
            const auto bz = static_cast<std::int32_t>(std::floor(sz));
            if (world::is_solid(world.block_at(bx, by, bz))) {
                can_spawn = false;
                break;
            }
        }
        if (!can_spawn) {
            continue;
        }

        // 生成生物
        const auto entity_id = spawn_locked(spawn_type, sx, spawn_y, sz,
                                            static_cast<float>(rand01() * 360.0));
        if (entity_id != 0) {
            result.spawns.push_back(MobSpawn{entity_id, spawn_type, sx, spawn_y, sz,
                                              static_cast<float>(rand01() * 360.0)});
            if (species->hostile) {
                ++hostile_count;
            } else {
                ++passive_count;
            }
        }
    }
}

void set_ai_rng_seed(std::uint64_t seed) {
    rng().seed(static_cast<std::uint32_t>(seed ^ (seed >> 32)));
}

}  // namespace cyane::net
