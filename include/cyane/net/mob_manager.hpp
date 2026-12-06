#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "cyane/entity/player_entity.hpp"
#include "cyane/entity/player_manager.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/net/player_hub.hpp"
#include "cyane/world/dragon.hpp"
#include "cyane/world/end_crystal.hpp"
#include "cyane/world/mob_types.hpp"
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
    MobHurt damage(std::uint32_t id, float amount, double from_x, double from_z,
                   float knockback = 0.4f, bool from_player = false);

    // 推进 AI 与物理一个 tick；daytime = 世界是否白天（日光燃烧用）
    [[nodiscard]] MobTickResult tick(world::World& world,
                                     std::span<const PlayerSnapshot> players,
                                     bool daytime = false);

    [[nodiscard]] std::vector<Mob> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return mobs_;
    }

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
