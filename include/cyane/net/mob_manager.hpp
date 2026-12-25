#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "cyane/entity/player_entity.hpp"
#include "cyane/entity/player_manager.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/net/player_hub.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/end_crystal.hpp"
#include "cyane/world/mob_types.hpp"
#include "cyane/world/noise.hpp"
#include "cyane/world/pathfinding.hpp"
#include "cyane/world/physics.hpp"
#include "cyane/world/world.hpp"

namespace cyane::net {

// 角度 float(度) → 1/256 圈的字节角（协议线格式）
[[nodiscard]] inline std::uint8_t angle_byte(float degrees) noexcept {
    return static_cast<std::uint8_t>(static_cast<int>(degrees * 256.0f / 360.0f) & 0xFF);
}

// AI 状态（被动：待机/漫游/受击逃窜；敌对：追击）
enum class MobAi : std::uint8_t {
    idle,
    wander,
    chase,
    retreat,
};

// 女巫用到的 PotionType（EntityWitch.attackEntityWithRangedAttack / onLivingUpdate）
enum class WitchPotion : std::uint8_t {
    harming,           // 投掷：默认
    slowness,         // 投掷：水平距离 >= 8 且目标未减速
    poison,           // 投掷：目标血量 >= 8 且未中毒
    weakness,         // 投掷：水平距离 <= 3 且未虚弱，25% 概率
    water_breathing,  // 喝：水中且无水肺
    fire_resistance,  // 喝：着火/刚被火伤且无抗火
    healing,          // 喝：血量未满
    swiftness,        // 喝：有目标且目标距离 > 11 格且无速度
};

// PotionType 的注册名（1.12.2 写在 ItemStack NBT 的 Potion 字段里）
[[nodiscard]] constexpr std::string_view potion_type_name(WitchPotion potion) noexcept {
    switch (potion) {
        case WitchPotion::harming:          return "minecraft:harming";
        case WitchPotion::slowness:         return "minecraft:slowness";
        case WitchPotion::poison:           return "minecraft:poison";
        case WitchPotion::weakness:         return "minecraft:weakness";
        case WitchPotion::water_breathing:  return "minecraft:water_breathing";
        case WitchPotion::fire_resistance:  return "minecraft:fire_resistance";
        case WitchPotion::healing:          return "minecraft:healing";
        case WitchPotion::swiftness:        return "minecraft:swiftness";
    }
    return "minecraft:water";
}

// PotionType.registerPotionTypes 里该药水携带的 PotionEffect（id 为 MobEffects 注册号）
struct PotionEffectSpec {
    std::int32_t effect_id{0};
    std::int32_t duration{0};   // tick；瞬时药水为 1
    std::int32_t amplifier{0};
};

[[nodiscard]] constexpr PotionEffectSpec potion_effect(WitchPotion potion) noexcept {
    switch (potion) {
        case WitchPotion::harming:          return {7, 1, 0};      // instant_damage
        case WitchPotion::slowness:         return {2, 1800, 0};   // slowness
        case WitchPotion::poison:           return {19, 900, 0};   // poison
        case WitchPotion::weakness:         return {18, 1800, 0};  // weakness
        case WitchPotion::water_breathing:  return {13, 3600, 0};  // water_breathing
        case WitchPotion::fire_resistance:  return {12, 3600, 0};  // fire_resistance
        case WitchPotion::healing:          return {6, 1, 0};      // instant_health
        case WitchPotion::swiftness:        return {1, 3600, 0};   // speed
    }
    return {};
}

// 女巫选药水需要目标的状态（EntityLivingBase.getHealth / isPotionActive），
// MobManager 不持有玩家实体，由 Server 注入；未注入时按满血、无效果处理
struct PlayerPotionState {
    float health{20.0f};
    bool slowness{false};
    bool poison{false};
    bool weakness{false};
};

using PlayerStateProvider = std::function<PlayerPotionState(std::uint32_t entity_id)>;

// DamageSource 的种类：女巫/潜影贝的减免规则按来源分派
enum class MobDamageSource : std::uint8_t {
    generic,
    arrow,      // EntityArrow（潜影贝关闭时无效）
    magic,      // 药水（女巫 ×0.15；来源是自己则 0）
    fire,
    explosion,
};

// MerchantRecipe（vanilla：buy / buyB / sell / uses / maxUses / rewardExp）
struct MerchantRecipe {
    item::ItemStack buy{};
    item::ItemStack buy_b{};
    item::ItemStack sell{};
    std::int32_t tool_uses{0};
    std::int32_t max_trade_uses{7};
    bool rewards_exp{true};

    [[nodiscard]] bool has_second_item() const noexcept { return !buy_b.empty(); }
    [[nodiscard]] bool disabled() const noexcept { return tool_uses >= max_trade_uses; }
    void increment_tool_uses() noexcept { ++tool_uses; }
    void increase_max_trade_uses(std::int32_t increment) noexcept {
        max_trade_uses += increment;
    }

    [[nodiscard]] world::nbt::Value write_to_tags() const;
    [[nodiscard]] static MerchantRecipe read_from_tags(const world::nbt::Value& tag);
};

// EntityVillager.ITradeList 的种类
enum class TradeKind : std::uint8_t {
    emerald_for_items,           // EmeraldForItems
    list_item_for_emeralds,      // ListItemForEmeralds
    item_and_emerald_to_item,    // ItemAndEmeraldToItem
    enchanted_item_for_emeralds, // ListEnchantedItemForEmeralds
    enchanted_book_for_emeralds, // ListEnchantedBookForEmeralds
    treasure_map_for_emeralds,   // TreasureMapForEmeralds
};

// EntityVillager.PriceInfo：getPrice = first >= second ? first : first + nextInt(second-first+1)
struct PriceInfo {
    std::int32_t first{1};
    std::int32_t second{1};

    [[nodiscard]] std::int32_t get_price(world::gen::JavaRandom& rand) const;
};

// DEFAULT_TRADE_LIST_MAP 的一项（静态描述，价格在生成时按 PriceInfo 掷骰）
struct TradeOffer {
    TradeKind kind{TradeKind::emerald_for_items};
    std::int16_t item_id{-1};         // 买方物品 / 卖出的物品
    std::int16_t item_damage{0};      // ListItemForEmeralds 的 ItemStack metadata
    std::int16_t second_item_id{-1};  // ItemAndEmeraldToItem 的卖出物品
    PriceInfo price{};
    PriceInfo selling_price{};
    std::string_view destination{};   // TreasureMapForEmeralds 的结构名
};

// EntityVillager 的交易状态（careerId / careerLevel 从 1 起，0 = 尚未 populate）
struct VillagerTradeState {
    std::int32_t profession{0};
    std::int32_t career_id{0};
    std::int32_t career_level{0};
    std::int32_t wealth{0};
    std::int32_t time_until_reset{0};
    bool needs_initialization{false};
    bool willing_to_mate{false};
    bool trading{false};
    bool populated{false};
    std::vector<MerchantRecipe> buying_list{};
};

// VillagerRegistry：职业 0..5 的 career 数量（0 farmer×4 / 1 librarian×2 / 2 priest×1 /
// 3 smith×3 / 4 butcher×2 / 5 nitwit×1）
[[nodiscard]] std::int32_t villager_career_count(std::int32_t profession) noexcept;
// careerId（1 起）→ 名字（"farmer" / "fisherman" / ... / "nitwit"）
[[nodiscard]] std::string_view villager_career_name(std::int32_t profession,
                                                    std::int32_t career_id) noexcept;
// DEFAULT_TRADE_LIST_MAP[profession][careerId-1][careerLevel-1]；越界返回空（vanilla getTrades → null）
[[nodiscard]] std::span<const TradeOffer> villager_trades(std::int32_t profession,
                                                         std::int32_t career_id,
                                                         std::int32_t career_level) noexcept;
// TreasureMapForEmeralds 需要 world.findNearestStructure（制图师 4 级），由 Server 注入；
// 返回 false 等价 vanilla 的 blockpos == null（不追加配方）
using VillagerStructureFinder =
    std::function<bool(std::string_view destination, std::int32_t& x, std::int32_t& z)>;
// EntityVillager.populateBuyingList：首次随机 career + level 1，之后每次 level+1
void villager_populate_buying_list(VillagerTradeState& state, world::gen::JavaRandom& rand,
                                   const VillagerStructureFinder& structure_finder = {});
// MerchantRecipeList.canRecipeBeUsed：index ∈ (0, size) 时按索引精确比对，否则线性查找
[[nodiscard]] MerchantRecipe* villager_can_use_recipe(std::vector<MerchantRecipe>& list,
                                                       const item::ItemStack& stack0,
                                                       const item::ItemStack& stack1,
                                                       std::int32_t index);
// EntityVillager.useRecipe 的结算结果（经验球 + 是否进入补货计时）
struct VillagerTradeResult {
    std::int32_t experience{0};
    bool restock{false};
};
[[nodiscard]] VillagerTradeResult villager_use_recipe(VillagerTradeState& state,
                                                      MerchantRecipe& recipe,
                                                      world::gen::JavaRandom& rand);
// EntityVillager.updateAITasks 的补货分支结果（末尾还会给村民上 200 tick 再生）
struct VillagerRestockResult {
    bool restocked{false};
    bool regeneration{false};
};
[[nodiscard]] VillagerRestockResult villager_tick_restock(
    VillagerTradeState& state, world::gen::JavaRandom& rand,
    const VillagerStructureFinder& structure_finder = {});

// 生物：状态 + 物理 + AI。物种属性按 type 从 world::mob_type() 取，不在此重复存储。
struct Mob {
    std::uint32_t entity_id{0};
    std::int32_t type{90};
    entity::Position pos{};
    float health{20.0f};
    // 物理：竖直速度 + 击退动量（每 tick 衰减）
    double velocity_y{0.0};
    double velocity_x{0.0};
    double velocity_z{0.0};
    bool on_ground{false};
    // AI
    MobAi ai{MobAi::idle};
    std::int32_t state_ticks{0};   // 当前状态剩余 tick
    std::int32_t scan_ticks{0};    // 目标扫描节流
    std::vector<world::Path::Node> path;  // PathNavigate：当前路径（空 = 无）
    std::size_t path_index{0};
    bool has_path{false};
    std::int32_t repath_ticks{0};  // PathfinderGoalMeleeAttack 的重寻路间隔（4 + rand(7)）
    double stuck_x{0.0};           // checkForStuck：100 tick 位移 <1.5 视为卡住清路径
    double stuck_z{0.0};
    std::int32_t stuck_ticks{0};
    std::int32_t unseen_ticks{0};  // EntityAITarget.unseenMemoryTicks：丢视线后目标记忆 60 tick
    std::uint32_t target_player{0};  // 敌对目标玩家实体 id（0 = 无）
    std::int32_t attack_cooldown{0};
    std::int32_t fuse_state{-1};   // 苦力怕 swell 状态（datawatcher 索引 12：-1 熄灭 / 1 引信中）
    std::int32_t fuse_ticks{0};    // 苦力怕引信计数（EntityCreeper.fuseTicks，0..30）
    bool bow_drawing{false};       // 骷髅举弓（SWINGING_ARMS，索引 12 Boolean）
    std::int32_t draw_ticks{0};    // 举弓时长（EntityAIAttackRangedBow：蓄力 20 tick 才放箭）
    std::int32_t see_ticks{0};     // 目标持续可见时长（seeTime ≥ 20 才停下走位）
    std::int8_t strafe_fwd{1};     // 走位前后轴（远处前进 / 贴脸后退）
    std::int8_t strafe_side{1};    // 走位左右轴
    std::int32_t strafe_ticks{0};  // 走位翻转计时（每 20 tick 各 0.3 概率翻转）
    // 环境音计时器（<=0 时播放并重置为 -talkInterval）
    std::int32_t living_sound_timer{0};
    // 死亡倒计时（-1 表示存活，否则剩余 tick，到 0 时真正删除）
    std::int32_t death_timer{-1};
    // 方块落差伤害：离开地面时记录起始 Y，落地时计算差值
    double fall_start_y{0.0};
    bool was_on_ground_last_tick{false};
    // 生物消失计时器（despawn）
    std::int32_t idle_ticks{0};
    // 无敌窗（hurtResistantTime=max 20，>10 时仅更高伤害可破防，只结算差值）
    std::int32_t hurt_resistant_ticks{0};
    float last_damage{0.0f};
    // Entity.fire：剩余燃烧 tick（setFire(seconds) = seconds*20；% 20 == 0 的 tick 扣 1 血）
    std::int32_t fire_ticks{0};
    // 日光燃烧检查节流（vanilla 每 10 tick 一次）
    std::int32_t burn_check_ticks{0};
    // 交互状态
    bool sheared{false};     // 羊：被剪毛后不再掉落羊毛
    bool in_love{false};     // 动物：爱心模式（繁殖冷却）
    std::int32_t love_timer{0};  // 爱心模式倒计时
    // EntityLivingBase.recentlyHit：被玩家伤害时置 100，每 tick 递减；
    // 只有 > 0 时才掉落经验（原版 onDeath 的门控）
    std::int32_t recently_hit{0};
    // 羊的羊毛颜色（EnumDyeColor 的 metadata 0..15），生成时按原版概率表随机
    std::int8_t wool_color{0};
    // ---- 女巫（EntityWitch）----
    bool drinking_potion{false};     // IS_DRINKING datawatcher
    std::int32_t potion_use_timer{0};  // 喝药剩余 tick（ItemPotion.getMaxItemUseDuration = 32）
    WitchPotion held_potion{WitchPotion::harming};  // 主手药水的 PotionType
    std::int32_t water_breathing_ticks{0};  // MobEffects.WATER_BREATHING 剩余 tick
    std::int32_t fire_resistance_ticks{0};  // MobEffects.FIRE_RESISTANCE 剩余 tick
    std::int32_t speed_ticks{0};            // MobEffects.SPEED 剩余 tick（移速 ×1.2）
    bool last_damage_fire{false};           // getLastDamageSource().isFireDamage()
    std::int32_t ranged_attack_time{-1};    // EntityAIAttackRanged.rangedAttackTime（初值 -1）
    std::int32_t ranged_see_time{0};        // EntityAIAttackRanged.seeTime
    // ---- 潜影贝（EntityShulker）----
    bool attached{false};              // ATTACHED_BLOCK_POS 是否已定
    std::int32_t attach_x{0};
    std::int32_t attach_y{0};
    std::int32_t attach_z{0};
    std::int8_t attach_face{0};        // ATTACHED_FACE：EnumFacing 索引 0=下 1=上 2=北 3=南 4=西 5=东
    std::int8_t peek_tick{0};          // PEEK_TICK datawatcher（0=关闭，100=全开）
    float peek_amount{0.0f};           // 朝 peek_tick*0.01 以每 tick ±0.05 逼近
    float prev_peek_amount{0.0f};
    std::int32_t shulker_attack_time{0};  // AIAttack.attackTime
    std::int32_t shulker_peek_time{0};    // AIPeek.peekTime
    bool shulker_attacking{false};        // AIAttack 是否在执行（resetTask 时合壳）
    bool shulker_peeking{false};          // AIPeek 是否在执行
    bool shulker_teleport_check{false};   // 受伤后待做的低血量瞬移判定
    bool shulker_covered{true};           // updateArmorModifier 的当前状态（合壳 +20 护甲）
    // ---- 村民（EntityVillager）----
    VillagerTradeState villager{};
    bool is_child{false};             // EntityAgeable.BABY
    std::int32_t growing_age{0};      // EntityAgeable.growingAge（<0 幼年）
};

// 苦力怕 swell 状态变化：Server 据此播引信音效并广播 metadata（-1 熄灭 / 1 引信中）
struct MobIgnition {
    std::uint32_t mob_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    std::int32_t fuse_state{-1};
};

// 骷髅射出的箭：起点与目标（Server 负责生成投射物实体）
struct MobShot {
    std::uint32_t mob_id{0};
    std::uint32_t target_player{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    double tx{0.0};
    double ty{0.0};
    double tz{0.0};
};

// 骷髅举弓/收弓：Server 据此广播 SWINGING_ARMS metadata（客户端据此播放蓄力动画）
struct MobDraw {
    std::uint32_t mob_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    bool drawing{false};
};

struct MobExplosion {
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float power{3.0f};  // vanilla 苦力怕 explosionRadius=3
};

// EntityPotion：女巫投出的喷溅药水（Server 负责生成投射物）
struct MobPotionThrow {
    std::uint32_t mob_id{0};
    std::uint32_t target_player{0};
    double x{0.0};  // 起点：投掷者 posY + getEyeHeight() - 0.1
    double y{0.0};
    double z{0.0};
    double velocity_x{0.0};  // EntityThrowable.shoot 的结果动量
    double velocity_y{0.0};
    double velocity_z{0.0};
    WitchPotion potion{WitchPotion::harming};
    float distance_factor{1.0f};  // EntityAIAttackRanged 传入的 clamp(dist/10, 0.1, 1)
    std::int32_t sound_id{0};     // 460 entity.witch.throw
};

// EntityWitch 喝药：开始（IS_DRINKING=true + 喝药音）或结束（效果生效 + IS_DRINKING=false）
struct MobDrink {
    std::uint32_t mob_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    WitchPotion potion{WitchPotion::healing};
    bool started{false};
    std::int32_t sound_id{0};  // 458 entity.witch.drink（仅开始时）
    PotionEffectSpec effect{};  // 喝完时施加的效果（瞬时药水 duration=1）
};

// EntityShulker.updateArmorModifier：PEEK_TICK 变化（Server 广播 metadata）
struct MobPeek {
    std::uint32_t mob_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    std::int8_t peek_tick{0};
    bool closed{false};
    std::int32_t sound_id{0};  // 391 entity.shulker.close / 395 entity.shulker.open
};

// EntityShulkerBullet：潜影贝射出的追踪弹（Server 负责生成投射物）
struct MobShulkerShot {
    std::uint32_t mob_id{0};
    std::uint32_t target_player{0};
    double x{0.0};  // 潜影贝所在方块的中心（BlockPos + 0.5）
    double y{0.0};
    double z{0.0};
    std::int8_t axis{1};       // getAttachmentFacing().getAxis()：0=X 1=Y 2=Z
    std::int32_t sound_id{0};  // 396 entity.shulker.shoot
};

// World.setEntityState(entity, byte)：客户端粒子/动画（女巫 15 = 魔法粒子）
struct MobStatus {
    std::uint32_t mob_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    std::int8_t status{0};
};

// 持久化形状：类型 + 位置 + 朝向 + 血量（存档 Entities 列表）
struct MobState {
    std::uint8_t type{90};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float yaw{0.0f};
    float pitch{0.0f};
    float health{20.0f};
};

// 末影龙事件：Server 据此生成龙息弹/龙息云、播咆哮、更新血条
struct DragonEvent {
    std::uint32_t entity_id{0};
    bool fireball{false};
    double fireball_x{0.0};
    double fireball_y{0.0};
    double fireball_z{0.0};
    double fireball_dx{0.0};
    double fireball_dy{0.0};
    double fireball_dz{0.0};
    bool flame_cloud{false};
    double cloud_x{0.0};
    double cloud_y{0.0};
    double cloud_z{0.0};
};

// 龙息弹命中事件：Server 据此生成龙息云并播 playEvent(2006)
struct FireballImpact {
    std::uint32_t entity_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
};

// 本 tick 的事件：由 Server 落地成广播/伤害/掉落（MobManager 不依赖连接与邮箱）
struct MobMove {
    std::uint32_t entity_id{0};
    std::int32_t type{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    double old_x{0.0};
    double old_z{0.0};
    float yaw{0.0f};
};

struct MobAttack {
    std::uint32_t mob_id{0};
    std::uint32_t target_player{0};
    float damage{0.0f};
    double x{0.0};
    double z{0.0};
};

struct MobDeath {
    std::uint32_t mob_id{0};
    std::int32_t type{90};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    bool despawn{false};  // true = 消失（despawn/死亡动画结束），只发 DestroyEntities
    int experience{0};    // 死亡时掉落的经验点数
    // EntityLivingBase.recentlyHit > 0：被玩家打过 → 掉落表里的 killed_by_player 生效
    bool by_player{false};
};

struct MobSound {
    std::uint32_t entity_id{0};
    std::int32_t sound_id{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
};

// 自然刷怪生成事件
struct MobSpawn {
    std::uint32_t entity_id{0};
    std::int32_t type{0};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    float yaw{0.0f};
};

struct MobTickResult {
    std::vector<MobMove> moved;
    std::vector<MobAttack> attacks;
    std::vector<MobDeath> deaths;
    std::vector<MobShot> shots;        // 骷髎射箭
    std::vector<MobExplosion> explosions;  // 苦力怕引爆（自爆即死亡）
    std::vector<MobIgnition> ignitions;    // 苦力怕点燃（引信开始）
    std::vector<MobDraw> draws;            // 骷髎举弓/收弓
    std::vector<MobSound> sounds;          // 环境音、伤害音等
    std::vector<MobSpawn> spawns;          // 自然刷怪
    std::vector<DragonEvent> dragon;       // 末影龙事件
    std::vector<FireballImpact> fireball_impacts;  // 龙息弹命中
    std::vector<MobPotionThrow> potion_throws;      // 女巫投掷药水
    std::vector<MobDrink> drinks;                  // 女巫喝药（开始/结束）
    std::vector<MobPeek> peeks;                    // 潜影贝开合
    std::vector<MobShulkerShot> shulker_shots;     // 潜影贝子弹
    std::vector<MobStatus> statuses;               // setEntityState
    bool dragon_died{false};               // 本 tick 末影龙死亡序列结束（需激活返回门）
    int dragon_experience{0};              // 本 tick 应掉落的经验
    float dragon_health{0.0f};             // 当前血量（Server 据此更新血条）
    bool dragon_present{false};
};

// 受伤结果：是否命中、是否致死、剩余血量
struct MobHurt {
    bool found{false};
    bool died{false};
    float health{0.0f};
    double x{0.0};
    double y{0.0};
    double z{0.0};
    // 0 = 用物种表的 hurt_sound；潜影贝关闭时为 394（entity.shulker.hurt_closed）
    std::int32_t hurt_sound{0};
};

// 生物登记表：Server::tick 驱动 AI 与物理（20Hz），连接线程读快照补发。
// 生物 AI 的随机源。原版所有 AI 随机都取自 world.rand（世界种子派生），
// 服务器在拿到世界种子后调用本函数，使行为可复现。
void set_ai_rng_seed(std::uint64_t seed);

class MobManager {
public:
    // 在中心点附近随机生成 count 只被动生物，落在地表（world 提供 surface_y）
    void spawn_passive(std::size_t count, world::World& world, double center_x, double center_z);

    // 按类型在指定位置生成一只生物，返回实体 id（未知类型返回 0）
    std::uint32_t spawn(std::int32_t type, double x, double y, double z, float yaw);

    // 内部调用：在已持锁时生成生物（tick→spawn_cycle→spawn 路径）
    std::uint32_t spawn_locked(std::int32_t type, double x, double y, double z, float yaw);

    // 造成伤害（含击退方向）：死亡时从表里移除并回报坐标。
    // 击退强度：近战 0.4（EntityLiving.a(entity, 0.4F, ...)），爆炸传 impact。
    // source：女巫对魔法伤害 ×0.15（来源是自己则 0）；潜影贝关闭时箭矢无效。
    MobHurt damage(std::uint32_t id, float amount, double from_x, double from_z,
                   float knockback = 0.4f, bool from_player = false,
                   MobDamageSource source = MobDamageSource::generic,
                   std::uint32_t source_entity = 0);

    // 推进 AI 与物理一个 tick；daytime = 世界是否白天（日光燃烧用）
    [[nodiscard]] MobTickResult tick(world::World& world,
                                     std::span<const PlayerSnapshot> players,
                                     bool daytime = false,
                                     std::int32_t max_entity_cramming = 0);
    void set_dimension(std::int32_t dimension) noexcept { dimension_ = dimension; }

    [[nodiscard]] std::vector<Mob> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return mobs_;
    }

    // 统计与给定 AABB 相交的存活生物数量（maxEntityCramming 用，避免复制全部生物）
    [[nodiscard]] std::size_t count_living_in_aabb(double min_x, double min_y, double min_z,
                                                   double max_x, double max_y,
                                                   double max_z) const;

    // 生成末影龙：实体 id 之后紧跟 8 个部件 id（客户端按 getParts() 顺序平移）
    std::uint32_t spawn_dragon(double x, double y, double z, float yaw);

    [[nodiscard]] bool has_dragon() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_.has_value();
    }

    [[nodiscard]] std::optional<world::dragon::Dragon> dragon_snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_;
    }

    [[nodiscard]] std::uint32_t dragon_id() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_id_;
    }

    // 末影龙受到攻击（part：0=头 1=颈 2=身体 3..5=尾 6..7=翼）
    world::dragon::DragonHurt damage_dragon(bool head_part, bool from_arrow, bool from_player,
                                            float damage);

    // 击杀末影龙（/kill）：直接进入死亡序列
    void kill_dragon();

    // Entity.setFire(ticks)：设置着火时间（EnchantmentFireAspect 用）
    void ignite(std::uint32_t id, std::int32_t ticks) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& mob : mobs_) {
            if (mob.entity_id == id) {
                mob.fire_ticks = std::max(mob.fire_ticks, ticks);
                return;
            }
        }
    }

    // 末地水晶：在龙战初始化时按 WorldGenSpikes 的位置登记
    void spawn_crystal(std::uint32_t entity_id, double x, double y, double z);
    [[nodiscard]] std::vector<world::dragon::EnderCrystal> crystals() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return crystals_;
    }
    [[nodiscard]] std::size_t alive_crystals() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t n = 0;
        for (const auto& c : crystals_) {
            if (!c.dead) {
                ++n;
            }
        }
        return n;
    }
    // 攻击水晶：返回是否被摧毁、是否需要引爆、是否打到龙
    world::dragon::CrystalHit hit_crystal(std::uint32_t crystal_id, bool from_dragon,
                                          bool from_explosion, bool from_player);
    [[nodiscard]] std::vector<std::uint32_t> dead_crystal_ids() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::uint32_t> out;
        for (const auto& c : crystals_) {
            if (c.dead) {
                out.push_back(c.entity_id);
            }
        }
        return out;
    }
    void purge_dead_crystals();

    // 龙息云：登记一个伤害区
    void spawn_area_cloud(const world::dragon::AreaEffectCloud& cloud);
    [[nodiscard]] std::vector<world::dragon::AreaEffectCloud> area_clouds() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return clouds_;
    }

    // 龙息弹：飞行实体（EntityFireball 的物理）
    void spawn_fireball(const world::dragon::DragonFireball& fireball);
    [[nodiscard]] std::vector<world::dragon::DragonFireball> fireballs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return fireballs_;
    }

    // 水晶光束目标（EntityEnderCrystal.BEAM_TARGET）
    void set_crystal_beam(std::uint32_t crystal_id, std::int32_t x, std::int32_t y,
                          std::int32_t z);
    void clear_crystal_beams();

    // 龙的重生序列（DragonFightManager.respawnDragon + DragonSpawnManager）
    [[nodiscard]] bool can_respawn() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_killed_ && !dragon_.has_value() && respawn_state_ ==
                                                              world::dragon::RespawnState::none;
    }
    // 尝试启动重生：返回门四周各有水晶才成功
    bool try_start_respawn(std::int32_t portal_x, std::int32_t portal_y, std::int32_t portal_z);
    [[nodiscard]] world::dragon::RespawnState respawn_state() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return respawn_state_;
    }
    // 推进重生序列一个 tick，返回本 tick 的事件
    [[nodiscard]] world::dragon::RespawnEvents tick_respawn(std::int32_t spike_count);
    // 标记龙已被击杀（重生序列的入口条件）
    void set_dragon_killed(bool killed) {
        std::lock_guard<std::mutex> lock(mutex_);
        dragon_killed_ = killed;
    }
    [[nodiscard]] bool dragon_killed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_killed_;
    }
    [[nodiscard]] bool dragon_previously_killed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return dragon_previously_killed_;
    }

    [[nodiscard]] std::optional<Mob> by_id(std::uint32_t id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& m : mobs_) {
            if (m.entity_id == id) {
                return m;
            }
        }
        return std::nullopt;
    }

    // 从存档恢复生物（分配新实体 id，AI 重置为待机）
    void restore(std::span<const MobState> restored) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& s : restored) {
            const auto species = world::mob_type(s.type);
            if (!species) {
                continue;  // 不认识的物种不复活（下次保存时磁盘副本会被清掉）
            }
            Mob m;
            m.entity_id = entity::allocate_entity_id();
            m.type = s.type;
            m.pos.x = s.x;
            m.pos.y = s.y;
            m.pos.z = s.z;
            m.pos.yaw = s.yaw;
            m.pos.pitch = s.pitch;
            m.health = s.health > 0.0f ? s.health : species->health;
            m.state_ticks = 20;
            mobs_.push_back(std::move(m));
        }
    }

    // 全量快照（保存存档用）
    [[nodiscard]] std::vector<MobState> all_mobs() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<MobState> out;
        out.reserve(mobs_.size());
        for (const auto& m : mobs_) {
            out.push_back(MobState{static_cast<std::uint8_t>(m.type), m.pos.x, m.pos.y, m.pos.z,
                                   m.pos.yaw, m.pos.pitch, m.health});
        }
        return out;
    }

    // 移除生物（返回 true 表示存在且已移除）
    bool remove(std::uint32_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        return remove_locked(id);
    }

    // 交互（右键生物）：喂食繁殖 / 剪羊毛 / 挤奶桶。返回是否处理过。
    // 由 Connection::handle_play_use_entity(type=0) 调用。
    // drops：交互产生的掉落物（剪羊毛等），由调用方生成实体
    [[nodiscard]] bool interact(std::uint32_t id, std::int16_t held_item_id,
                                 std::int16_t held_item_damage,
                                 std::vector<item::ItemStack>* drops = nullptr);

    [[nodiscard]] std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return mobs_.size();
    }

    // doMobSpawning=false 时跳过自然刷怪（WorldEntitySpawner 整体不执行）
    void set_mob_spawning(bool enabled) noexcept { mob_spawning_enabled_ = enabled; }

    // 女巫选药水需要目标的血量与药水状态（EntityLivingBase.getHealth / isPotionActive）
    void set_player_state_provider(PlayerStateProvider provider) {
        std::lock_guard<std::mutex> lock(mutex_);
        player_state_provider_ = std::move(provider);
    }

    // 村民：打开交易界面时取交易表（buyingList 为 null 时先 populateBuyingList）
    [[nodiscard]] std::optional<std::vector<MerchantRecipe>> villager_recipes(std::uint32_t id);
    // 村民：玩家点击某个交易（MerchantRecipeList.canRecipeBeUsed + EntityVillager.useRecipe）
    [[nodiscard]] VillagerTradeResult villager_trade(std::uint32_t id, const item::ItemStack& buy,
                                                     const item::ItemStack& buy_b,
                                                     std::int32_t index);
    // 村民：setCustomer(player != null) / 关闭界面
    void set_villager_trading(std::uint32_t id, bool trading);
    // 村民：EntityVillager.setProfession（0..5），下次 populate 时生效
    void set_villager_profession(std::uint32_t id, std::int32_t profession);
    // 村民：EntityAgeable.setGrowingAge（<0 幼年）
    void set_villager_age(std::uint32_t id, std::int32_t growing_age);
    // 制图师 4 级的地图交易需要世界结构搜索
    void set_villager_structure_finder(VillagerStructureFinder finder) {
        std::lock_guard<std::mutex> lock(mutex_);
        villager_structure_finder_ = std::move(finder);
    }
    // 潜影贝：setAttachmentPos / setAttachmentFacing（spawner、/summon 落点用）
    void set_shulker_attachment(std::uint32_t id, std::int32_t x, std::int32_t y, std::int32_t z,
                                std::int8_t face);

    // EntityMob.onUpdate：难度切到和平后敌对生物立即消失。返回移除的实体 id。
    std::vector<std::uint32_t> despawn_hostile() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::uint32_t> removed;
        for (auto it = mobs_.begin(); it != mobs_.end();) {
            const auto species = world::mob_type(it->type);
            if (species && species->hostile) {
                removed.push_back(it->entity_id);
                it = mobs_.erase(it);
            } else {
                ++it;
            }
        }
        return removed;
    }


private:
    [[nodiscard]] bool remove_locked(std::uint32_t id);

    bool mob_spawning_enabled_{true};
    PlayerStateProvider player_state_provider_{};
    VillagerStructureFinder villager_structure_finder_{};

    // 女巫（EntityWitch.onLivingUpdate）：喝药判定 / 喝完生效
    void tick_witch_locked(Mob& mob, const world::MobType& species, world::World& world,
                           std::span<const PlayerSnapshot> players, MobTickResult& result);
    // 潜影贝（EntityShulker.onUpdate + AIAttack / AIPeek / AIAttackNearest）
    void tick_shulker_locked(Mob& mob, const world::MobType& species, world::World& world,
                             std::span<const PlayerSnapshot> players, MobTickResult& result);
    // EntityShulker.tryTeleportToNewPosition：5 次随机落点，找得到附着面才算成功
    [[nodiscard]] bool shulker_try_teleport_locked(Mob& mob, world::World& world,
                                                   MobTickResult& result);
    // EntityShulker.updateArmorModifier：PEEK_TICK 变化 + 开/合音效 + 关闭时的 +20 护甲
    void shulker_update_armor_locked(Mob& mob, std::int32_t peek_tick, MobTickResult& result);
    // 潜影贝的逐 tick 逻辑：peek 插值 + 附着面校正 + 合壳护甲
    void tick_shulker_locked(Mob& mob, world::World& world, MobTickResult& result);

    // 自然刷怪：每隔 kSpawnIntervalTick 检查玩家周围 24~128 格环，
    // 依据光照/地形/生物上限生成敌对/被动生物。
    void spawn_cycle(world::World& world, std::span<const PlayerSnapshot> players,
                     bool daytime, MobTickResult& result);

    // 末影龙 tick（doLocalUpdate + 移动 + 死亡序列）
    void tick_dragon_locked(world::World& world, std::span<const PlayerSnapshot> players,
                            MobTickResult& result);
    // 龙息弹飞行 + 命中检测（EntityFireball.onUpdate / EntityDragonFireball.onImpact）
    void tick_fireballs_locked(world::World& world, MobTickResult& result);

    mutable std::mutex mutex_;
    std::int32_t dimension_{0};
    std::vector<Mob> mobs_;
    // 末影龙（本世界至多一只；龙不走地面 AI/寻路，单独存状态）
    std::optional<world::dragon::Dragon> dragon_;
    std::vector<world::dragon::EnderCrystal> crystals_;
    std::vector<world::dragon::AreaEffectCloud> clouds_;
    std::vector<world::dragon::DragonFireball> fireballs_;
    world::dragon::RespawnState respawn_state_{world::dragon::RespawnState::none};
    std::int32_t respawn_ticks_{0};
    std::vector<std::uint32_t> respawn_crystal_ids_;
    std::uint32_t dragon_id_{0};
    std::array<std::uint32_t, 8> dragon_part_ids_{};
    bool dragon_killed_{false};       // DragonFightManager.dragonKilled
    bool dragon_previously_killed_{false};
};

}  // namespace cyane::net
