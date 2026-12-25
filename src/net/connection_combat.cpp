#include "cyane/net/combat_rules.hpp"
#include "cyane/net/connection.hpp"

#include <algorithm>
#include <cmath>
#include <random>

#include "cyane/core/log.hpp"
#include "cyane/game/game_rule_effects.hpp"
#include "cyane/game/server.hpp"
#include "cyane/item/durability.hpp"
#include "cyane/item/enchant_combat.hpp"
#include "cyane/net/packet_writers.hpp"
#include "cyane/item/item_traits.hpp"
#include "cyane/item/item_tools.hpp"
#include "cyane/world/mob_types.hpp"
#include "cyane/net/mob_manager.hpp"
#include "cyane/proto/json.hpp"

namespace cyane::net {

namespace {

[[nodiscard]] std::string death_message_json(DeathCause cause, std::string_view player_name) {
    const char* key = "death.attack.generic";
    switch (cause) {
        case DeathCause::fall: key = "death.attack.fall"; break;
        case DeathCause::fire: key = "death.attack.onFire"; break;
        case DeathCause::explosion: key = "death.attack.explosion"; break;
        case DeathCause::magic: key = "death.attack.magic"; break;
        case DeathCause::out_of_world: key = "death.attack.outOfWorld"; break;
        case DeathCause::generic:
        case DeathCause::projectile:
            // 弹射物/生物击杀在原版带攻击者名，此处无攻击者信息时回落 generic，不臆造名字
            break;
    }
    std::string out{"{\"translate\":"};
    proto::append_json_string(out, key);
    out += ",\"with\":[{\"text\":";
    proto::append_json_string(out, player_name);
    out += "}]}";
    return out;
}

}  // namespace

bool Connection::handle_play_client_command(ByteSpan payload) {
    // ClientCommand (0x03)：varint actionId。0=请求重生，1=请求统计
    ByteReader reader{payload};
    auto action = reader.varint();
    if (!action) {
        return false;
    }
    if (*action == 0 && dead_) {
        respawn_player();
    }
    return true;
}

bool Connection::handle_play_use_entity(ByteSpan payload) {
    // UseEntity (0x0A)：varint target | varint type | [type=0 交互时：varint hand + f32 x/y/z]
    // type 1 = ATTACK
    ByteReader reader{payload};
    auto target = reader.varint();
    auto type = reader.varint();
    if (!target || !type) {
        return false;
    }
    if (context_.game_mode == proto::game_mode::kSpectator || dead_) {
        return true;
    }
    if (context_.mobs == nullptr) {
        return true;
    }
    // 末地水晶：EntityEnderCrystal.attackEntityFrom（非生物实体，走这里）
    if (context_.end_mobs != nullptr) {
        const auto crystals = context_.end_mobs->crystals();
        for (const auto& crystal : crystals) {
            if (crystal.entity_id != static_cast<std::uint32_t>(*target) || crystal.dead) {
                continue;
            }
            if (*type == 1) {
                // 挥臂动画
                ByteWriter anim;
                writers::write_animation(anim, player_id_, 0);
                send_packet(proto::play_cb::kAnimation, anim.data());
                if (context_.hub != nullptr) {
                    context_.hub->broadcast(player_id_, proto::play_cb::kAnimation, anim.data());
                }
                (void)context_.end_mobs->hit_crystal(crystal.entity_id, /*from_dragon=*/false,
                                                      /*from_explosion=*/false,
                                                      /*from_player=*/true);
            }
            return true;
        }
    }

    const auto mob = context_.mobs->by_id(static_cast<std::uint32_t>(*target));
    if (!mob) {
        return true;
    }
    const auto species = world::mob_type(mob->type);
    if (!species) {
        return true;
    }
    const auto trigger_kill = [&](std::string_view nbt_id, double kx, double ky, double kz) {
        game::advancement::detail::EventContext event;
        game::advancement::detail::EntityContext killed;
        killed.type = nbt_id;
        killed.location = {.x = kx, .y = ky, .z = kz, .has_position = true,
                           .dimension = dimension_, .has_dimension = true};
        event.entity = killed;
        game::advancement::detail::DamageSourceContext killing_blow;
        killing_blow.is_projectile = false;
        killing_blow.is_explosion = false;
        killing_blow.is_fire = false;
        killing_blow.is_magic = false;
        killing_blow.bypasses_armor = false;
        event.killing_blow = killing_blow;
        event.dimension = dimension_;
        event.x = kx;
        event.y = ky;
        event.z = kz;
        event.has_position = true;
        trigger_advancements("minecraft:player_killed_entity", event);
    };
    if (*type == 1) {
        // ATTACK：挥臂动画 + 伤害
        ByteWriter anim;
        writers::write_animation(anim, player_id_, 0);
        send_packet(proto::play_cb::kAnimation, anim.data());
        if (context_.hub != nullptr) {
            context_.hub->broadcast(player_id_, proto::play_cb::kAnimation, anim.data());
        }
        // EntityPlayer.attackTargetEntityWithCurrentItem：
        //   f2 = getCooledAttackStrength(0.5)；damage *= 0.2 + f2^2 * 0.8；随后 resetCooldown
        //   getCooldownPeriod = 20 / ATTACK_SPEED（空手 5 tick、剑 12.5 tick）
        const std::int16_t held_id = inventory_.hotbar_item(selected_slot_).id;
        const float cooldown_period = 20.0f / item::attack_speed(held_id);
        const float cooled = std::clamp(
            (static_cast<float>(ticks_since_last_swing_) + 0.5f) / cooldown_period, 0.0f, 1.0f);
        ticks_since_last_swing_ = 0;
        // 爆击 / 疾跑击退 / 横扫
        const bool in_water = [&] {
            if (context_.world == nullptr) {
                return false;
            }
            const auto feet = context_.world->block_at(
                static_cast<std::int32_t>(std::floor(player_pos_.x)),
                static_cast<std::int32_t>(std::floor(player_pos_.y)),
                static_cast<std::int32_t>(std::floor(player_pos_.z)));
            const auto id = world::block_id(feet);
            return id == 8 || id == 9;
        }();
        const auto outcome = resolve_attack(AttackConditions{
            .charged = cooled > 0.9f,
            .fall_distance = fall_distance_,
            .on_ground = player_on_ground_,
            .sprinting = sprinting_,
            .in_water = in_water,
            .holding_sword = item::tool_of(held_id).kind == item::ToolKind::sword,
            // 原版 d0 < getAIMoveSpeed()：玩家步行速度约 0.1
            .walked_toward = walk_delta_ < 0.1f,
        });
        const bool crit = outcome.crit;
        const bool sweeping = outcome.sweeping;
        const auto held = inventory_.hotbar_item(selected_slot_);
        // 生物类别决定亡灵杀手 / 节肢杀手是否生效
        const auto target_creature = [&]() -> item::enchant::Creature {
            if (const auto mob = context_.mobs->by_id(static_cast<std::uint32_t>(*target))) {
                if (const auto species = world::mob_type(mob->type)) {
                    return static_cast<item::enchant::Creature>(species->creature);
                }
            }
            return item::enchant::Creature::undefined;
        }();
        const auto creature = target_creature;
        const float base_damage = item::attack_damage(held_id) * (0.2f + cooled * cooled * 0.8f);
        // EnchantmentHelper.getModifierForCreature：锋利/亡灵杀手/节肢杀手的加伤
        const float enchant_damage = item::enchant::damage_bonus(held, creature);
        const float damage =
            (crit ? base_damage * 1.5f : base_damage) + enchant_damage;
        // 击退附魔（EnchantmentKnockback：knockbackModifier += level）
        const auto knockback_level = item::enchant::level_of(held, 19);
        const float knockback = outcome.knockback + static_cast<float>(knockback_level) * 0.5f;

        // Item.hitEntity：剑扣 1、工具扣 2（ItemSword/ItemTool 各自覆写）
        {
            const auto hotbar_index = item::PlayerInventory::hotbar_slot(selected_slot_);
            auto held_stack = inventory_.slot(hotbar_index);
            if (item::is_damageable(held_stack)) {
                const auto kind = item::tool_of(held_stack.id).kind;
                const int cost = kind == item::ToolKind::sword ? 1
                                 : (kind == item::ToolKind::pickaxe || kind == item::ToolKind::axe ||
                                    kind == item::ToolKind::shovel)
                                       ? 2
                                       : 0;
                if (cost > 0) {
                    static thread_local world::gen::JavaRandom dura_rand{std::random_device{}()};
                    (void)item::damage_item(held_stack, cost, dura_rand, false);
                    inventory_.set_slot(hotbar_index, held_stack);
                    send_slot(0, static_cast<std::int16_t>(hotbar_index), held_stack);
                }
            }
        }
        const auto hurt = context_.mobs->damage(static_cast<std::uint32_t>(*target), damage,
                                                player_pos_.x, player_pos_.z, knockback, true);
        if (!hurt.found) {
            return true;
        }
        constexpr auto kBlocks = proto::sound_category::kBlocks;
        constexpr auto kPlayers = proto::sound_category::kPlayers;

        // 横扫：攻击主目标周围（目标盒 grow(1.0, 0.25, 1.0) 内、与玩家距离² < 9）
        // 的其他生物各受 1.0 伤害并击退 0.4（无横扫附魔时 sweepingRatio = 0）
        if (sweeping) {
            const auto target_mob = context_.mobs->by_id(static_cast<std::uint32_t>(*target));
            if (target_mob) {
                const auto& ts = world::mob_type(target_mob->type);
                const double tw = ts ? static_cast<double>(ts->width) : 0.6;
                const double th = ts ? static_cast<double>(ts->height) : 1.8;
                const auto target_box = world::entity_box(target_mob->pos.x, target_mob->pos.y,
                                                          target_mob->pos.z,
                                                          static_cast<float>(tw),
                                                          static_cast<float>(th));
                const world::Aabb sweep_box{target_box.min_x - 1.0, target_box.min_y - 0.25,
                                            target_box.min_z - 1.0, target_box.max_x + 1.0,
                                            target_box.max_y + 0.25, target_box.max_z + 1.0};
                for (const auto& other : context_.mobs->snapshot()) {
                    if (other.entity_id == static_cast<std::uint32_t>(*target)) {
                        continue;
                    }
                    const auto& os = world::mob_type(other.type);
                    if (!os) {
                        continue;
                    }
                    const auto other_box =
                        world::entity_box(other.pos.x, other.pos.y, other.pos.z, os->width,
                                          os->height);
                    if (!world::aabb_intersects(sweep_box, other_box)) {
                        continue;
                    }
                    const double ddx = other.pos.x - player_pos_.x;
                    const double ddy = other.pos.y - player_pos_.y;
                    const double ddz = other.pos.z - player_pos_.z;
                    if (ddx * ddx + ddy * ddy + ddz * ddz >= 9.0) {
                        continue;
                    }
                    // EntityPlayer.attackTargetEntityWithCurrentItem：
                    // 横扫伤害 = 1.0 * sweepingRatio，等级 0 时 ratio=0 → 无伤害只击退
                    const auto sweep = item::enchant::sweeping_ratio(
                        item::enchant::level_of(held, 22));
                    const auto sweep_hurt = context_.mobs->damage(
                        other.entity_id, sweep, player_pos_.x, player_pos_.z, 0.4f, true);
                    if (sweep_hurt.found && sweep_hurt.died) {
                        trigger_kill(os->nbt_id, sweep_hurt.x, sweep_hurt.y, sweep_hurt.z);
                    }
                }
            }
            ByteWriter sweep_sound;
            writers::write_named_sound(sweep_sound, 361 /* entity.player.attack.sweep */, kPlayers,
                                       static_cast<std::int32_t>(player_pos_.x),
                                       static_cast<std::int32_t>(player_pos_.y),
                                       static_cast<std::int32_t>(player_pos_.z), 1.0f, 1.0f);
            send_packet(proto::play_cb::kSoundEffect, sweep_sound.data());
        }
        // EnchantmentFireAspect.onEntityDamaged：每个等级 +4 秒（80 tick）
        if (const auto fire_level = item::enchant::level_of(held, 20); fire_level > 0) {
            if (context_.mobs != nullptr) {
                context_.mobs->ignite(static_cast<std::uint32_t>(*target), 80 * fire_level);
            }
        }
        if (crit) {
            ByteWriter crit_sound;
            writers::write_named_sound(crit_sound, 357 /* entity.player.attack.crit */, kPlayers,
                                       static_cast<std::int32_t>(player_pos_.x),
                                       static_cast<std::int32_t>(player_pos_.y),
                                       static_cast<std::int32_t>(player_pos_.z), 1.0f, 1.0f);
            send_packet(proto::play_cb::kSoundEffect, crit_sound.data());
        }

        ByteWriter hurt_status;
        writers::write_entity_status(hurt_status, static_cast<std::uint32_t>(*target), 2);
        ByteWriter hurt_sound;
        writers::write_named_sound(hurt_sound, hurt.died ? species->death_sound : species->hurt_sound,
                                   kBlocks, static_cast<std::int32_t>(hurt.x),
                                   static_cast<std::int32_t>(hurt.y),
                                   static_cast<std::int32_t>(hurt.z), 1.0f, 1.0f);
        broadcast_entity_packet(hurt_status.data(), static_cast<std::int32_t>(hurt.x),
                                static_cast<std::int32_t>(hurt.z));
        send_packet(proto::play_cb::kSoundEffect, hurt_sound.data());
        if (context_.hub != nullptr) {
            const auto cpos = world::ChunkPos::from_world(static_cast<std::int32_t>(hurt.x),
                                                         static_cast<std::int32_t>(hurt.z));
            if (cpos) {
                const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
                context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                             proto::play_cb::kSoundEffect, hurt_sound.data());
            }
        }
        if (hurt.died) {
            // 死亡表现（EntityStatus 3 + 死亡音 + 掉落）由 Server 的死亡事件统一处理：
            // 实体保留 20 tick 播倒地动画后才真正删除，这里不再立即销毁/掉落，避免双份
            trigger_kill(species->nbt_id, hurt.x, hurt.y, hurt.z);
            log::info("{} killed mob {} (type {})", username_, *target, mob->type);
        }
        return true;
    }

    // INTERACT (type 0) / INTERACT_AT (type 2)：
    // 喂食繁殖 / 剪羊毛 / 挤奶桶
    const auto held = inventory_.hotbar_item(selected_slot_);
    std::vector<item::ItemStack> interact_drops;
    const bool interacted = context_.mobs->interact(static_cast<std::uint32_t>(*target), held.id,
                                                    held.damage, &interact_drops);
    if (!interacted) {
        return true;
    }
    // 挥臂动画
    ByteWriter anim;
    writers::write_animation(anim, player_id_, 0);
    send_packet(proto::play_cb::kAnimation, anim.data());
    if (context_.hub != nullptr) {
        context_.hub->broadcast(player_id_, proto::play_cb::kAnimation, anim.data());
    }
    // 实体状态（心形 / 剪羊毛）
    ByteWriter status;
    if (mob->type == 91 && held.id == 359) {
        // 剪羊毛
        writers::write_entity_status(status, static_cast<std::uint32_t>(*target), 10);
        broadcast_entity_packet(status.data(), static_cast<std::int32_t>(mob->pos.x),
                                static_cast<std::int32_t>(mob->pos.z));
        // 掉落羊毛（数量与颜色由 MobManager 按 EntitySheep.onSheared 决定）
        for (const auto& drop : interact_drops) {
            spawn_dropped_item_at(mob->pos.x, mob->pos.y, mob->pos.z, drop);
        }
    } else {
        // 繁殖 / 挤奶：心形粒子
        writers::write_entity_status(status, static_cast<std::uint32_t>(*target), 12);
        broadcast_entity_packet(status.data(), static_cast<std::int32_t>(mob->pos.x),
                                static_cast<std::int32_t>(mob->pos.z));
    }
    // 消耗手持物品
    if (held.count > 0) {
        item::ItemStack after = held;
        after.count = static_cast<std::uint8_t>(held.count - 1);
        inventory_.set_slot(item::PlayerInventory::hotbar_slot(selected_slot_), after);
        send_slot(0, static_cast<std::int16_t>(item::PlayerInventory::hotbar_slot(selected_slot_)),
                  after);
    }
    // 挤奶：给玩家一个牛奶桶（1.12.2 item id 335；325 空桶 / 326 水桶 / 336 岩浆桶）
    if (mob->type == 92 && held.id == 325) {
        inventory_.set_slot(item::PlayerInventory::hotbar_slot(selected_slot_), item::ItemStack{335, 1, 0});
        send_slot(0, static_cast<std::int16_t>(item::PlayerInventory::hotbar_slot(selected_slot_)),
                  item::ItemStack{335, 1, 0});
    }
    return true;
}

void Connection::apply_damage(float amount, double from_x, double from_z) {
    apply_damage(amount, from_x, from_z, {});  // 无来源特化
}

void Connection::apply_damage(float amount, double from_x, double from_z,
                              const item::enchant::DamageSource& source, bool knockback) {
    if (dead_ || context_.game_mode == proto::game_mode::kCreative ||
        context_.game_mode == proto::game_mode::kSpectator) {
        return;  // 创造/旁观模式无敌（vanilla capabilities.disableDamage）
    }
    if (!source.unblockable) {
    // 护甲减伤（ArmorUtil.getDamageAfterAbsorb，槽 5..8 = 头/胸/腿/脚）
    int armor = 0;
    for (std::size_t i = 5; i <= 8; ++i) {
        armor += item::armor_points(inventory_.slot(i).id);
    }
    amount = item::damage_after_armor(amount, armor, 0.0f);
    // EntityLivingBase.attackEntityFrom → damageArmor：每件护甲扣 damage/4（下限 1）
    {
        static thread_local world::gen::JavaRandom armor_rand{std::random_device{}()};
        std::array<item::ItemStack, 4> worn{};
        for (std::size_t i = 0; i < 4; ++i) {
            worn[i] = inventory_.slot(5 + i);
        }
        (void)item::damage_armor(worn, amount, armor_rand, false);
        for (std::size_t i = 0; i < 4; ++i) {
            if (worn[i].id != inventory_.slot(5 + i).id || worn[i].damage != inventory_.slot(5 + i).damage) {
                inventory_.set_slot(5 + i, worn[i]);
                send_slot(0, static_cast<std::int16_t>(5 + i), worn[i]);
            }
        }
    }
    // EnchantmentHelper.getEnchantmentModifierDamage：保护类附魔的额外减免
    // （CombatRules.getDamageAfterMagicAbsorb）
    {
        std::vector<item::ItemStack> worn;
        worn.reserve(4);
        for (std::size_t i = 5; i <= 8; ++i) {
            worn.push_back(inventory_.slot(i));
        }
        const auto modifier = item::enchant::protection_modifier(worn, source);
        if (modifier > 0) {
            amount = item::enchant::damage_after_magic_absorb(amount,
                                                              static_cast<float>(modifier));
        }
        // 荆棘（EnchantmentThorns.onUserHurt）：按等级概率反伤，失败也会磨 1 点护甲
        const auto thorns = item::enchant::max_level_of(worn, 7);
        if (thorns > 0) {
            static thread_local world::gen::JavaRandom thorns_rand{std::random_device{}()};
            if (item::enchant::thorns_should_hit(thorns, thorns_rand)) {
                // 反伤通过 Server 施加在攻击者身上（这里只知道坐标，由 handle 层负责）
                thorns_reflect_ = static_cast<float>(
                    item::enchant::thorns_damage(thorns, thorns_rand));
            }
        }
    }
    }
    // EntityLivingBase.attackEntityFrom 的受伤冷却：
    // hurtResistantTime > max/2（=10）时，伤害不高于上次则完全免疫，否则只补差值；
    // 否则重置冷却并按全额结算。
    if (hurt_resistant_ticks_ > kMaxHurtResistantTicks / 2) {
        if (amount <= last_damage_) {
            return;
        }
        const float extra = amount - last_damage_;
        last_damage_ = amount;
        amount = extra;
    } else {
        last_damage_ = amount;
        hurt_resistant_ticks_ = kMaxHurtResistantTicks;
    }
    if (source.fall) {
        last_damage_cause_ = DeathCause::fall;
    } else if (source.fire) {
        last_damage_cause_ = DeathCause::fire;
    } else if (source.explosion) {
        last_damage_cause_ = DeathCause::explosion;
    } else if (source.projectile) {
        last_damage_cause_ = DeathCause::projectile;
    } else if (source.magic) {
        last_damage_cause_ = DeathCause::magic;
    } else {
        last_damage_cause_ = DeathCause::generic;
    }
    health_ = std::max(0.0f, health_ - amount);
    ByteWriter health;
    health.f32(health_);
    health.varint(20);
    health.f32(5.0f);
    send_packet(proto::play_cb::kUpdateHealth, health.data());
    // 受伤反馈：EntityStatus(2) 给他人；自己靠 UpdateHealth 的红闪 + 受伤音
    if (context_.hub != nullptr) {
        ByteWriter status;
        writers::write_entity_status(status, player_id_, 2);
        context_.hub->broadcast(player_id_, proto::play_cb::kEntityStatus, status.data());
    }
    ByteWriter sound;
    writers::write_named_sound(sound, 367 /*entity.player.hurt*/, proto::sound_category::kBlocks,
                               static_cast<std::int32_t>(player_pos_.x),
                               static_cast<std::int32_t>(player_pos_.y),
                               static_cast<std::int32_t>(player_pos_.z), 1.0f, 1.0f);
    send_packet(proto::play_cb::kSoundEffect, sound.data());
    // EntityLivingBase.attackEntityFrom → knockBack(0.4)：服务端玩家的 motion 恒 0
    // （减半为恒等），水平 = 离攻击者方向 × 0.4；onGround 才有竖直踢（motionY/2 + 0.4，
    // 上限 0.4）；方向过近时随机抖动定向。合成后的速度经 SPacketEntityVelocity 下发。
    if (knockback) {
        double dx = player_pos_.x - from_x;
        double dz = player_pos_.z - from_z;
        static thread_local std::mt19937 kb_engine{std::random_device{}()};
        while (dx * dx + dz * dz < 1.0e-4) {
            dx = (std::uniform_real_distribution<double>(0.0, 1.0)(kb_engine) -
                  std::uniform_real_distribution<double>(0.0, 1.0)(kb_engine)) * 0.01;
            dz = (std::uniform_real_distribution<double>(0.0, 1.0)(kb_engine) -
                  std::uniform_real_distribution<double>(0.0, 1.0)(kb_engine)) * 0.01;
        }
        const double len = std::sqrt(dx * dx + dz * dz);
        const double velocity_x = dx / len * 0.4;
        const double velocity_z = dz / len * 0.4;
        const double velocity_y = player_on_ground_ ? 0.4 : 0.0;
        ByteWriter velocity;
        writers::write_entity_velocity(velocity, player_id_, velocity_x, velocity_y, velocity_z);
        send_packet(proto::play_cb::kEntityVelocity, velocity.data());
    }
    if (health_ <= 0.0f) {
        // entity_killed_player：原版由致命伤害来源触发；当前无法还原具体攻击者实体，
        // 以空实体 + 伤害来源标志触发（无条件/仅伤害来源条件可匹配，指定实体条件 fail closed）
        game::advancement::detail::EventContext event;
        event.entity = game::advancement::detail::EntityContext{};
        game::advancement::detail::DamageSourceContext killing_blow;
        killing_blow.is_projectile = source.projectile;
        killing_blow.is_explosion = source.explosion;
        killing_blow.is_fire = source.fire;
        killing_blow.is_magic = source.magic;
        killing_blow.bypasses_armor = source.unblockable;
        event.killing_blow = killing_blow;
        event.dimension = dimension_;
        event.x = player_pos_.x;
        event.y = player_pos_.y;
        event.z = player_pos_.z;
        event.has_position = true;
        trigger_advancements("minecraft:entity_killed_player", event);
        kill_player(last_damage_cause_);
    }
}

void Connection::broadcast_entity_packet(ByteSpan packet, std::int32_t x, std::int32_t z) {
    send_packet(proto::play_cb::kEntityStatus, packet);
    if (context_.hub == nullptr) {
        return;
    }
    const auto cpos = world::ChunkPos::from_world(x, z);
    if (!cpos) {
        return;
    }
    const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
    context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                 proto::play_cb::kEntityStatus, packet);
}

void Connection::spawn_dropped_item_at(double x, double y, double z, item::ItemStack stack) {
    const auto [vx, vy, vz] = net::throw_velocity();
    drop_stack(x, y - 0.3 + 1.62, z, std::move(stack), vx, vy, vz, 40);
}

void Connection::kill_player(DeathCause cause) {
    if (dead_) {
        return;
    }
    dead_ = true;
    health_ = 0.0f;
    // UpdateHealth (0x41)：float health=0 | varint food | float saturation
    // 血量为 0 时客户端显示死亡界面，等待玩家点“重生”回 ClientCommand(0)
    cyane::ByteWriter health;
    health.f32(0.0f);
    health.varint(20);
    health.f32(0.0f);
    send_packet(proto::play_cb::kUpdateHealth, health.data());
    // EntityStatus 3 = 死亡动画，向他人广播
    if (context_.hub != nullptr) {
        cyane::ByteWriter status;
        writers::write_entity_status(status, player_id_, 3);
        context_.hub->broadcast(player_id_, proto::play_cb::kEntityStatus, status.data());
    }

    // EntityPlayerMP.onDeath：CombatEvent(ENTITY_DIED) 与 showDeathMessages 门控死亡消息
    const bool show_death_messages =
        context_.game_rules == nullptr || context_.game_rules->get_bool("showDeathMessages");
    const std::string death_json = death_message_json(cause, username_);
    {
        ByteWriter combat;
        combat.varint(2);  // SPacketCombatEvent.Event.ENTITY_DIED
        combat.varint(static_cast<std::int32_t>(player_id_));
        combat.i32(-1);    // 无明确的 BestAttacker 实体
        combat.string(show_death_messages ? death_json : std::string{"{\"text\":\"\"}"});
        send_packet(proto::play_cb::kCombatEvent, combat.data());
    }
    if (show_death_messages) {
        ByteWriter chat;
        chat.string(death_json);
        chat.u8(0);  // position：0 = 聊天框
        if (context_.hub != nullptr) {
            context_.hub->broadcast_all(proto::play_cb::kChatMessage, chat.data());
        } else {
            send_packet(proto::play_cb::kChatMessage, chat.data());
        }
    }

    // EntityPlayerMP.onDeath：keepInventory 为 true（或旁观者）时保留全部物品
    const bool keep_inventory =
        context_.game_rules != nullptr && context_.game_rules->get_bool("keepInventory");
    const bool spectator = context_.game_mode == proto::game_mode::kSpectator;
    // 生存模式玩家死亡：手持/背包/装备物品全部掉落在地（vanilla dropAllItems）
    // 掉入虚空（y < -64）除外，虚空中物品直接销毁
    if (!keep_inventory && !spectator && context_.game_mode != proto::game_mode::kCreative &&
        player_pos_.y >= -64.0) {
        for (std::size_t i = 0; i < item::PlayerInventory::kSlotCount; ++i) {
            const auto stack = inventory_.slot(i);
            if (!stack.empty()) {
                const auto [vx, vy, vz] = net::throw_velocity();
                drop_stack(player_pos_.x, player_pos_.y - 0.3 + 1.62, player_pos_.z,
                           stack, vx, vy, vz, 40);
                inventory_.set_slot(i, item::ItemStack::air());
            }
        }
    } else if (!keep_inventory && !spectator &&
               context_.game_mode != proto::game_mode::kCreative && player_pos_.y < -64.0) {
        for (std::size_t i = 0; i < item::PlayerInventory::kSlotCount; ++i) {
            inventory_.set_slot(i, item::ItemStack::air());
        }
    }

    log::info("{} died", username_);
}

void Connection::apply_natural_regeneration() {
    if (dead_ || state_ != proto::State::play || health_ <= 0.0f) {
        return;
    }
    const bool enabled =
        context_.game_rules == nullptr || context_.game_rules->get_bool("naturalRegeneration");
    if (!enabled) {
        return;
    }
    const auto difficulty =
        context_.server != nullptr ? context_.server->difficulty() : context_.difficulty;
    const float before = health_;
    // EntityPlayer.onLivingUpdate：Peaceful 下每 20 tick 回 1 点
    const auto peaceful = game::game_rule_effects::peaceful_regeneration_step(
        true, difficulty, static_cast<std::int32_t>(ticks_existed_ % 20), health_, 20.0f, 20);
    if (peaceful.heal_one_health) {
        health_ = std::min(20.0f, health_ + 1.0f);
    }
    // FoodStats.onUpdate：当前服务器固定 food=20 / saturation=5（无饥饿系统），
    // 饱食度分支每 10 tick 回复 min(saturation, 6)/6 点
    const bool should_heal = health_ > 0.0f && health_ < 20.0f;
    const auto food = game::game_rule_effects::natural_regeneration_step(
        true, 20, 5.0f, should_heal, food_timer_, health_, difficulty);
    if (food.branch != game::game_rule_effects::RegenerationBranch::None) {
        food_timer_ = food.next_food_timer;
    }
    if (food.heal_amount > 0.0f) {
        health_ = std::min(20.0f, health_ + food.heal_amount);
    }
    if (health_ > before) {
        ByteWriter health;
        health.f32(health_);
        health.varint(20);
        health.f32(5.0f);
        send_packet(proto::play_cb::kUpdateHealth, health.data());
    }
}

void Connection::apply_entity_cramming() {
    if (dead_ || state_ != proto::State::play || context_.game_rules == nullptr) {
        return;
    }
    const auto maximum = context_.game_rules->get_int("maxEntityCramming");
    if (maximum <= 0) {
        return;
    }
    constexpr double kPlayerHalfWidth = 0.3;
    constexpr double kPlayerHeight = 1.8;
    const double min_x = player_pos_.x - kPlayerHalfWidth;
    const double max_x = player_pos_.x + kPlayerHalfWidth;
    const double min_y = player_pos_.y;
    const double max_y = player_pos_.y + kPlayerHeight;
    const double min_z = player_pos_.z - kPlayerHalfWidth;
    const double max_z = player_pos_.z + kPlayerHalfWidth;

    std::size_t neighbors = 0;
    if (context_.hub != nullptr) {
        for (const auto& other : context_.hub->others(player_id_)) {
            if (other.dimension != dimension_) {
                continue;
            }
            if (other.x + kPlayerHalfWidth > min_x && other.x - kPlayerHalfWidth < max_x &&
                other.y + kPlayerHeight > min_y && other.y < max_y &&
                other.z + kPlayerHalfWidth > min_z && other.z - kPlayerHalfWidth < max_z) {
                ++neighbors;
            }
        }
    }
    if (context_.mobs != nullptr) {
        neighbors += context_.mobs->count_living_in_aabb(min_x, min_y, min_z, max_x, max_y, max_z);
    }
    if (!game::game_rule_effects::entity_cramming_roll_is_needed(maximum, neighbors)) {
        return;
    }
    static thread_local std::mt19937 rng{std::random_device{}()};
    const std::uint32_t roll = rng() & 3U;
    if (!game::game_rule_effects::should_apply_entity_cramming(maximum, neighbors, neighbors, roll)) {
        return;
    }
    item::enchant::DamageSource source;
    source.unblockable = true;  // DamageSource.CRAMMING.setDamageBypassesArmor()
    apply_damage(game::game_rule_effects::kEntityCrammingDamage, player_pos_.x, player_pos_.z,
                 source, false);
}

void Connection::respawn_player() {
    dead_ = false;
    health_ = 20.0f;
    hurt_resistant_ticks_ = 0;
    last_damage_ = 0.0f;
    ticks_existed_ = 0;
    food_timer_ = 0;
    last_damage_cause_ = DeathCause::generic;
    player_pos_ = spawn_point();

    // Respawn (0x35)：int dimension | byte difficulty | byte gameMode | string levelType
    // 1.12.2 客户端同维度重生不重置世界；对齐 vanilla：不重发 JoinGame
    // （实测 Respawn 后再发 JoinGame 会强制客户端重建世界并卡在"加载地形"）
    cyane::ByteWriter respawn;
    respawn.i32(0);  // overworld
    respawn.u8(2);   // normal
    respawn.u8(context_.game_mode);
    respawn.string("default");
    send_packet(proto::play_cb::kRespawn, respawn.data());

    // vanilla 重生序列：Abilities → Health → SpawnPosition → TimeUpdate → HeldItem
    send_abilities_for(context_.game_mode);
    cyane::ByteWriter health;
    health.f32(20.0f);
    health.varint(20);
    health.f32(5.0f);
    send_packet(proto::play_cb::kUpdateHealth, health.data());
    cyane::ByteWriter spawn_pos;
    spawn_pos.position(context_.spawn_x, context_.spawn_y, context_.spawn_z);
    send_packet(proto::play_cb::kSpawnPosition, spawn_pos.data());
    cyane::ByteWriter time;
    time.i64(0);
    time.i64(0);
    send_packet(proto::play_cb::kTimeUpdate, time.data());
    cyane::ByteWriter held;
    writers::write_held_item_change(held, selected_slot_);
    send_packet(proto::play_cb::kHeldItemChange, held.data());

    // 出生点区块可能已被客户端按 UnloadChunk 丢弃：清表重发（重复 ChunkData 就地覆盖）
    loaded_chunks_.clear();
    pending_chunks_.clear();
    pending_chunk_keys_.clear();
    has_center_ = false;
    const auto spawn_chunk = world::ChunkPos::from_world(player_pos_.x, player_pos_.z);
    update_view(spawn_chunk.value_or(world::ChunkPos{0, 0}));
    send_pending_chunks(49);

    // 同维度重生客户端不清世界：不补发实体（避免双份）；
    // 他人端销毁旧实体后按新位置重发本玩家的 SpawnPlayer。
    // broadcast_despawn 会把玩家从 hub 注销——必须重新注册，
    // 否则重生后收不到任何广播（方块/实体/聊天），对他人也不可见。
    broadcast_despawn();
    register_in_hub();

    // 客户端 NetHandlerPlayClient.handleRespawn → setDimensionAndSpawnPlayer 里
    // world.removeAllEntities() 且重建全新背包：物品栏必须重发；实体不做全量补发——
    // 与区块绑定（update_view 重流区块时 send_chunk_entities 按块补发，避免与
    // 全量补发叠加造成客户端同 id 重复 remove/add 的分身/抽搐）。
    send_inventory();

    ++teleport_id_;
    cyane::ByteWriter tp;
    tp.f64(player_pos_.x);
    tp.f64(player_pos_.y);
    tp.f64(player_pos_.z);
    tp.f32(player_pos_.yaw);
    tp.f32(player_pos_.pitch);
    tp.u8(0);
    tp.varint(teleport_id_);
    send_packet(proto::play_cb::kPlayerPositionLook, tp.data());

    // 向他人广播复活后的位置
    if (context_.hub != nullptr) {
        context_.hub->update_position(player_id_, player_pos_.x, player_pos_.y, player_pos_.z,
                                      player_pos_.yaw, player_pos_.pitch);
    }
    log::info("{} respawned", username_);
}

}
