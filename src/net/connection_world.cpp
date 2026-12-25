#include "cyane/net/connection.hpp"
#include "cyane/world/gen_portal_shape.hpp"
#include "cyane/world/gen_portal_travel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "connection_detail.hpp"
#include "cyane/item/durability.hpp"
#include "cyane/item/enchant_combat.hpp"
#include "cyane/net/packet_writers.hpp"
#include "cyane/core/log.hpp"
#include "cyane/item/item_traits.hpp"
#include "cyane/world/block_drops.hpp"
#include "cyane/world/block_sounds.hpp"
#include "cyane/world/mob_types.hpp"
#include "cyane/world/chunk_codec.hpp"

namespace cyane::net {

namespace {

// 原版 BlockRedstoneDiode.getStateForPlacement：朝向 = 玩家水平朝反方向。
// legacy meta 低 2 位：0=south, 1=west, 2=north, 3=east。
[[nodiscard]] std::uint8_t diode_meta_from_yaw(float yaw) noexcept {
    float normalized = std::fmod(yaw, 360.0f);
    if (normalized < 0.0f) {
        normalized += 360.0f;
    }
    const auto quadrant = static_cast<unsigned>(std::floor((normalized + 45.0f) / 90.0f)) & 3U;
    static constexpr std::array<std::uint8_t, 4> kOppositeMeta{2, 3, 0, 1};
    return kOppositeMeta[quadrant];
}

// 原版 BlockTorch legacy meta：1=east, 2=west, 3=south, 4=north, 5=up。
[[nodiscard]] std::uint8_t torch_meta_from_face(std::uint8_t face) noexcept {
    static constexpr std::uint8_t kTorchMeta[] = {5, 5, 4, 3, 2, 1};
    return kTorchMeta[face & 0x07U];
}

}  // namespace

void Connection::set_block_and_broadcast(std::int32_t wx, std::int32_t wy, std::int32_t wz,
                                         std::uint16_t state) {
    if (context_.world != nullptr) {
        context_.world->set_block(wx, wy, wz, state);
    }
    // BlockChange (0x0B)：position(i64) | varint blockStateId
    ByteWriter change;
    change.position(wx, wy, wz);
    change.varint(static_cast<std::int32_t>(state));
    send_packet(proto::play_cb::kBlockChange, change.data());
    if (context_.hub != nullptr) {
        const auto cpos = world::ChunkPos::from_world(wx, wz);
        if (cpos) {
            const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
            context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                         proto::play_cb::kBlockChange, change.data());
        }
    }
}

bool Connection::handle_play_digging(ByteSpan payload) {
    // PlayerDigging (0x14)：varint status | position(i64) | byte face
    ByteReader reader{payload};
    auto status = reader.varint();
    auto packed = reader.i64();
    auto face = reader.u8();
    if (!status || !packed || !face) {
        return false;
    }
    // 创造模式左键即刻破坏(status 0)；生存模式挖掘完成(status 2)才破坏；旁观不可破坏
    const bool creative = context_.game_mode == proto::game_mode::kCreative;
    const bool spectator = context_.game_mode == proto::game_mode::kSpectator;

    if (*status == 3 || *status == 4) {
        if (spectator) {
            return true;
        }
        item::ItemStack held = inventory_.hotbar_item(selected_slot_);
        if (held.empty()) {
            return true;
        }
        const std::uint8_t count = (*status == 3) ? held.count : 1;
        item::ItemStack drop_item = held;
        drop_item.count = count;
        held.count = static_cast<std::uint8_t>(held.count - count);
        if (held.count == 0) {
            held = item::ItemStack::air();
        }
        inventory_.set_slot(item::PlayerInventory::hotbar_slot(selected_slot_), held);
        send_slot(0, static_cast<std::int16_t>(item::PlayerInventory::hotbar_slot(selected_slot_)), held);

        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const double eye_y = player_pos_.y - 0.3 + 1.62;
        const double yaw_rad = static_cast<double>(player_pos_.yaw) * kDegToRad;
        const double pitch_rad = static_cast<double>(player_pos_.pitch) * kDegToRad;
        constexpr double f2 = 0.3;
        double vx = -std::sin(yaw_rad) * std::cos(pitch_rad) * f2;
        double vy = -std::sin(pitch_rad) * f2 + 0.1;
        double vz = std::cos(yaw_rad) * std::cos(pitch_rad) * f2;

        thread_local std::mt19937 drop_rng{std::random_device{}()};
        std::uniform_real_distribution<double> angle_dist(0.0, 6.283185307179586);
        std::uniform_real_distribution<double> rand_dist(0.0, 1.0);
        const double f3 = angle_dist(drop_rng);
        const double f2_rand = 0.02 * rand_dist(drop_rng);
        vx += std::cos(f3) * f2_rand;
        vy += (rand_dist(drop_rng) - rand_dist(drop_rng)) * 0.1;
        vz += std::sin(f3) * f2_rand;

        drop_stack(player_pos_.x, eye_y, player_pos_.z, drop_item, vx, vy, vz, 40);
        return true;
    }

    const bool destroy = !spectator && (creative ? (*status == 0) : (*status == 2));
    const std::int32_t bx = position_x(*packed);
    const std::int32_t by = position_y(*packed);
    const std::int32_t bz = position_z(*packed);
    // 生存模式：START(0) 启动挖掘计时并下发裂纹阶段 0，ABORT(1) 放弃并清除裂纹
    if (!creative && !spectator && *status == 0) {
        is_digging_ = true;
        dig_bx_ = bx;
        dig_by_ = by;
        dig_bz_ = bz;
        dig_start_ms_ = now_ms_;
        last_break_stage_ = 0;
        const auto prev_state = context_.world != nullptr ? context_.world->block_at(bx, by, bz) : world::kStateAir;
        const auto held = inventory_.hotbar_item(selected_slot_);
        const auto held_id = held.id;
        const auto rule = world::harvest_rule(world::block_id(prev_state));
        const auto tool = item::tool_of(held_id);
        const bool can_harvest = !rule.needs_pickaxe || (tool.kind == item::ToolKind::pickaxe && static_cast<std::uint8_t>(tool.tier) >= rule.min_tier);
        dig_duration_ms_ = item::dig_duration_ms(
            world::block_id(prev_state), held_id, can_harvest,
            item::enchant::level_of(held, 32));  // 效率

        if (context_.hub != nullptr) {
            const auto cpos = world::ChunkPos::from_world(bx, bz);
            if (cpos) {
                ByteWriter out;
                writers::write_block_break_animation(out, player_id_, bx, by, bz, 0);
                const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
                context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                             proto::play_cb::kBlockBreakAnimation, out.data());
            }
        }
    } else if (*status == 1) {
        stop_digging(true);
    }
    if (!destroy) {
        return true;
    }
    stop_digging(false);
    // Item.onBlockDestroyed：破坏方块后主手物品掉耐久（ItemStack.damageItem）
    {
        const auto hotbar_index = item::PlayerInventory::hotbar_slot(selected_slot_);
        auto held = inventory_.slot(hotbar_index);
        if (item::is_damageable(held)) {
            const auto break_state = context_.world != nullptr
                                          ? context_.world->block_at(bx, by, bz)
                                          : world::kStateAir;
            const float hardness = world::block_hardness(world::block_id(break_state));
            const int amount = item::block_break_damage(held.id, hardness);
            if (amount > 0) {
                static thread_local world::gen::JavaRandom dura_rand{std::random_device{}()};
                bool broken = false;
                if (!creative && item::attempt_damage(held, amount, dura_rand)) {
                    // ItemStack.attemptDamageItem 在 setItemDamage 前触发 ITEM_DURABILITY_CHANGED；
                    // 条件里的 durability/delta 以变化前后 damage 计算
                    const item::ItemStack before = held;
                    game::advancement::detail::EventContext event;
                    event.item = &before;
                    event.new_item_damage = static_cast<std::int32_t>(held.damage);
                    trigger_advancements("minecraft:item_durability_changed", event);
                    if (item::is_broken(held)) {
                        broken = true;
                        if (held.count <= 1) {
                            held = item::ItemStack::air();
                        } else {
                            --held.count;
                            held.damage = 0;
                        }
                    }
                }
                if (broken) {
                    // 损坏：播 item.break 音效
                    ByteWriter sound;
                    writers::write_named_sound(
                        sound, 133 /*entity.item.break*/,
                        proto::sound_category::kPlayers,
                        static_cast<std::int32_t>(player_pos_.x),
                        static_cast<std::int32_t>(player_pos_.y),
                        static_cast<std::int32_t>(player_pos_.z), 0.8f,
                        0.8f + static_cast<float>(std::rand() % 100) / 500.0f);
                    send_packet(proto::play_cb::kSoundEffect, sound.data());
                }
                inventory_.set_slot(hotbar_index, held);
                send_slot(0, static_cast<std::int16_t>(hotbar_index), held);
            }
        }
    }
    // 破坏前记录原方块，用于生成掉落物（生存模式且非空气）
    const std::uint16_t prev = context_.world != nullptr ? context_.world->block_at(bx, by, bz)
                                                         : world::kStateAir;
    const std::int64_t bkey = detail::block_key(bx, by, bz);
    // 容器方块（箱子/熔炉）：破坏时内容必须掉落并从存储移除，
    // 否则旧条目会随同位置新方块"复活"（幽灵物品/幽灵熔炉）
    if (context_.item_drops != nullptr && prev != world::kStateAir) {
        const auto prev_id = world::block_id(prev);
        if (context_.containers != nullptr && prev_id == world::block_id(world::kStateChest)) {
            const auto chest = context_.containers->snapshot(bkey);
            context_.containers->remove(bkey);
            for (const auto& stack : chest) {
                if (!stack.empty()) {
                    const auto [sx, sy, sz] = in_block_spawn_pos(bx, by, bz);
                    drop_stack(sx, sy, sz, stack);
                }
            }
        }
        if (context_.furnaces != nullptr && prev_id == world::block_id(world::kStateFurnace)) {
            const auto state = context_.furnaces->snapshot(bkey);
            context_.furnaces->remove(bkey);
            for (const auto& stack : {state.input, state.fuel, state.output}) {
                if (!stack.empty()) {
                    const auto [sx, sy, sz] = in_block_spawn_pos(bx, by, bz);
                    drop_stack(sx, sy, sz, stack);
                }
            }
            if (furnace_open_ && open_furnace_key_ == bkey) {
                furnace_open_ = false;
                open_furnace_key_ = 0;
                close_client_window(kFurnaceWindowId);
            }
        }
        if (prev_id == world::block_id(world::kStateEnchantingTable) && enchant_open_) {
            close_enchanting_table();
        }
        if (prev_id == 145 && anvil_open_) {
            close_anvil();
        }
        if (context_.crafting_tables != nullptr &&
            prev_id == world::block_id(world::kStateCraftingTable)) {
            const auto grid = context_.crafting_tables->cells(bkey);
            context_.crafting_tables->remove(bkey);
            for (const auto& stack : grid) {
                if (!stack.empty()) {
                    const auto [sx, sy, sz] = in_block_spawn_pos(bx, by, bz);
                    drop_stack(sx, sy, sz, stack);
                }
            }
            if (table_open_ && open_table_key_ == bkey) {
                table_open_ = false;
                open_table_key_ = 0;
                close_client_window(kCraftingTableWindowId);
            }
        }
        if (chest_open_ && open_chest_key_ == bkey) {
            chest_open_ = false;
            open_chest_key_ = 0;
            close_client_window(kChestWindowId);
        }
        // 小容器：破坏时内容掉落、从存储移除、打开中则关窗
        if (context_.containers != nullptr && context_.containers->small_exists(bkey)) {
            const auto small = context_.containers->snapshot_small(bkey);
            const std::size_t limit = small.kind == ContainerStore::SmallKind::hopper
                                          ? ContainerStore::kHopperSlots
                                          : ContainerStore::kSmallSlots;
            for (std::size_t slot = 0; slot < limit; ++slot) {
                if (!small.slots[slot].empty()) {
                    const auto [sx, sy, sz] = in_block_spawn_pos(bx, by, bz);
                    drop_stack(sx, sy, sz, small.slots[slot]);
                }
            }
            if (small_open_ && open_small_key_ == bkey) {
                small_open_ = false;
                open_small_key_ = 0;
                small_slots_ = 0;
                close_client_window(kSmallWindowId);
            }
            context_.containers->remove_small(bkey);
        }
    }
    set_block_and_broadcast(bx, by, bz, world::kStateAir);
    // 破坏方块音效与粒子（WorldEvent 2001）广播给附近所有玩家（含自身与旁观者）
    if (prev != world::kStateAir && context_.hub != nullptr) {
        const auto cpos = world::ChunkPos::from_world(bx, bz);
        if (cpos) {
            ByteWriter event_pkt;
            writers::write_world_event(event_pkt, 2001, bx, by, bz, static_cast<std::int32_t>(prev), false);
            const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
            context_.hub->broadcast_near(cpos->x, cpos->z, radius, 0,
                                         proto::play_cb::kWorldEvent, event_pkt.data());

            ByteWriter clear_crack;
            writers::write_block_break_animation(clear_crack, player_id_, bx, by, bz, 0xFF);
            context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                         proto::play_cb::kBlockBreakAnimation, clear_crack.data());
        }
    }
    // 门双半块：破坏任一半同步清除另一半
    {
        const auto prev_id = world::block_id(prev);
        if (world::is_door(prev_id)) {
            const auto prev_meta = world::state_meta(prev);
            const std::int32_t other_y = (prev_meta & 0x08) != 0 ? by - 1 : by + 1;
            const auto other = context_.world != nullptr ? context_.world->block_at(bx, other_y, bz)
                                                         : world::kStateAir;
            if (world::block_id(other) == prev_id) {
                set_block_and_broadcast(bx, other_y, bz, world::kStateAir);
            }
        }
    }
    // 附着型方块（按钮/拉杆）：支撑方块没了就一起破坏并掉落
    break_unsupported_neighbors(bx, by, bz);
    // doTileDrops=false 时不产生方块掉落（Block.spawnAsEntity 的 gamerule 门控）
    const bool tile_drops = context_.game_rules == nullptr ||
                            context_.game_rules->get_bool("doTileDrops");
    if (!creative && tile_drops && context_.item_drops != nullptr && prev != world::kStateAir) {
        // 方块特性掉落表 + 采集资格：无正确工具时方块破坏但不掉落（vanilla 行为）
        const auto tool = item::tool_of(inventory_.hotbar_item(selected_slot_).id);
        for (const auto& drop : world::block_drops(prev, tool)) {
            const auto [sx, sy, sz] = in_block_spawn_pos(bx, by, bz);
            drop_stack(sx, sy, sz, item::ItemStack{drop.item_id, drop.count, drop.damage});
        }
    }
    return true;
}

void Connection::drop_stack(double x, double y, double z, item::ItemStack stack,
                            double velocity_x, double velocity_y,
                            double velocity_z, std::int32_t pickup_delay) {
    if (context_.item_drops == nullptr || stack.empty()) {
        return;
    }
    const std::uint32_t eid = context_.item_drops->spawn(x, y, z, stack, velocity_x, velocity_y,
                                                         velocity_z, pickup_delay);
    if (eid == 0) {
        return;
    }
    const DroppedItem drop{eid, x, y, z, velocity_x, velocity_y, velocity_z,
                           stack, 0, pickup_delay};
    spawn_dropped_item(drop);
    if (context_.hub == nullptr) {
        return;
    }
    const auto cpos = world::ChunkPos::from_world(x, z);
    if (!cpos) {
        return;
    }
    const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
    ByteWriter spawn;
    ByteWriter meta;
    encode_dropped_item(drop, spawn, meta);
    context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                 proto::play_cb::kSpawnObject, spawn.data());
    context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                 proto::play_cb::kEntityMetadata, meta.data());
}

bool Connection::handle_play_block_place(ByteSpan payload) {
    // PlayerBlockPlacement (0x1F)：position(i64) | byte face(-1..5) | 其后字段本阶段忽略
    ByteReader reader{payload};
    auto packed = reader.i64();
    auto face = reader.u8();
    if (!packed || !face) {
        return false;
    }
    const std::int32_t cx = position_x(*packed);
    const std::int32_t cy = position_y(*packed);
    const std::int32_t cz = position_z(*packed);
    // 旁观模式无法与方块交互
    if (context_.game_mode == proto::game_mode::kSpectator) {
        return true;
    }
    // 右键点到已有箱子/熔炉/工作台：打开对应窗口而非放置
    if (context_.world != nullptr) {
        const auto clicked = world::block_id(context_.world->block_at(cx, cy, cz));
        log::debug("place at ({},{},{}) face={} clicked_id={} held={}", cx, cy, cz, *face, clicked,
                   inventory_.hotbar_item(selected_slot_).id);
        if (context_.containers != nullptr && clicked == world::block_id(world::kStateChest)) {
            open_chest(detail::block_key(cx, cy, cz));
            return true;
        }
        if (context_.furnaces != nullptr && clicked == world::block_id(world::kStateFurnace)) {
            open_furnace(detail::block_key(cx, cy, cz));
            return true;
        }
        if (context_.crafting_tables != nullptr &&
            clicked == world::block_id(world::kStateCraftingTable)) {
            open_crafting_table(detail::block_key(cx, cy, cz));
            return true;
        }
        if (clicked == world::block_id(world::kStateEnchantingTable)) {
            open_enchanting_table(detail::block_key(cx, cy, cz));
            return true;
        }
        // 铁砧（Anvil / ChippedAnvil / DamagedAnvil 共用 145，meta 0..2 决定损伤程度）
        if (clicked == 145) {
            open_anvil(detail::block_key(cx, cy, cz));
            return true;
        }
        // 打火石点黑曜石：在相邻空气处点火，再由 BlockPortal 识别门框
        // （ItemFlintAndSteel.onItemUse 的顺序：先 offset(face) 判定空气并点火，再尝试点亮门）
        if (inventory_.hotbar_item(selected_slot_).id == 259 &&  // flint_and_steel
            clicked == world::block_id(world::kStateObsidian)) {
            static constexpr std::int32_t kFaceDx[6] = {0, 0, 0, 0, -1, 1};
            static constexpr std::int32_t kFaceDy[6] = {-1, 1, 0, 0, 0, 0};
            static constexpr std::int32_t kFaceDz[6] = {0, 0, -1, 1, 0, 0};
            const int f = *face;
            if (f >= 0 && f < 6) {
                const auto px = cx + kFaceDx[f];
                const auto py = cy + kFaceDy[f];
                const auto pz = cz + kFaceDz[f];
                if (context_.world->block_at(px, py, pz) == world::kStateAir) {
                    world::gen::BlockTarget portal_target{
                        .get = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz) {
                            return context_.world->block_at(wx, wy, wz);
                        },
                        .set = [this](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                                      std::uint16_t state) {
                            set_block_and_broadcast(wx, wy, wz, state);
                        }};
                    set_block_and_broadcast(px, py, pz, world::kStateFire);
                    if (world::gen::portal::try_spawn_portal(portal_target, px, py, pz)) {
                        return true;
                    }
                }
            }
        }

        // 可切换方块：拉杆/活板门/栅栏门/木门——翻转 meta 开关位
        if (context_.world != nullptr && !sneaking_) {
            const auto clicked_state = context_.world->block_at(cx, cy, cz);
            const auto cid = world::block_id(clicked_state);
            std::uint16_t toggle_bit = 0;
            // 拉杆 69：0x8 = 拉下；按钮 77/143：0x8 = 按下（延迟回弹）；
            // 活板门 96：0x4 = 开；栅栏门 107：0x4 = 开；木门：0x4 = 开（上下半同翻）
            if (cid == 69) {
                toggle_bit = 0x8;
            } else if (world::is_button(cid)) {
                // 已按下的按钮：vanilla 直接忽略（不自作回弹）
                if ((clicked_state & 0x08) != 0) {
                    return true;
                }
                toggle_bit = 0x8;
                // 回弹交给世界级调度：按下的玩家中途断线也要弹起来
                const auto delay = cid == 77 ? 20u : 30u;  // 石 1s / 木 1.5s（vanilla tickRate）
                if (context_.block_ticks != nullptr) {
                    context_.block_ticks->schedule_button_release(cx, cy, cz, now_ms_ + delay * 50,
                                                                  dimension_);
                }
            } else if (cid == 96 || cid == 107) {
                toggle_bit = 0x4;
            } else if (world::is_wooden_door(cid)) {
                // 门由上下两个半块组成，meta 0x8 标上半——找另一半一起翻
                const auto this_meta = world::state_meta(clicked_state);
                const std::int32_t other_y = (this_meta & 0x8) != 0 ? cy - 1 : cy + 1;
                const auto other_state = context_.world->block_at(cx, other_y, cz);
                if (world::block_id(other_state) == cid) {
                    const auto other_open = world::state_meta(other_state) ^ 0x4;
                    set_block_and_broadcast(cx, other_y, cz,
                                            static_cast<std::uint16_t>((cid << 4) | other_open));
                }
                toggle_bit = 0x4;
            } else if (cid == 93 || cid == 94) {
                const auto meta = world::state_meta(clicked_state);
                const auto delay = 1U + ((meta >> 2U) & 3U);
                const auto next_delay = (delay & 3U) + 1U;
                const auto new_meta = static_cast<std::uint16_t>((meta & 0x03U) |
                                                                 ((next_delay - 1U) << 2U));
                set_block_and_broadcast(cx, cy, cz,
                                        static_cast<std::uint16_t>((cid << 4) | new_meta));
                return true;
            } else if (cid == 149 || cid == 150) {
                const auto new_meta = world::state_meta(clicked_state) ^ 0x4U;
                set_block_and_broadcast(cx, cy, cz,
                                        static_cast<std::uint16_t>(
                                            (cid << 4) | static_cast<std::int32_t>(new_meta)));
                send_block_sound(cx, cy, cz, cid, (new_meta & 0x4U) != 0);
                return true;
            }
            if (toggle_bit != 0) {
                const auto new_meta = world::state_meta(clicked_state) ^ toggle_bit;
                const bool turning_on = (new_meta & toggle_bit) != 0;
                set_block_and_broadcast(cx, cy, cz,
                                        static_cast<std::uint16_t>((cid << 4) | new_meta));
                send_block_sound(cx, cy, cz, cid, turning_on);
                return true;
            }
        }
        // 小容器：发射器/投掷器/漏斗
        if (context_.containers != nullptr) {
            if (clicked == world::block_id(world::kStateDispenser)) {
                open_small_container(detail::block_key(cx, cy, cz),
                                     ContainerStore::SmallKind::dispenser);
                return true;
            }
            if (clicked == world::block_id(world::kStateDropper)) {
                open_small_container(detail::block_key(cx, cy, cz),
                                     ContainerStore::SmallKind::dropper);
                return true;
            }
            if (clicked == world::block_id(world::kStateHopper)) {
                open_small_container(detail::block_key(cx, cy, cz),
                                     ContainerStore::SmallKind::hopper);
                return true;
            }
        }
    }
    const item::ItemStack& held = inventory_.hotbar_item(selected_slot_);
    // 刷怪蛋：点击面外侧的格子生成生物（damage 即实体类型 id）
    if (const auto egg = world::spawn_egg_type(held.id, held.damage)) {
        const auto delta = world::face_delta(*face);
        if (spawn_mob_at(*egg, static_cast<double>(cx + delta.dx) + 0.5,
                         static_cast<double>(cy + delta.dy),
                         static_cast<double>(cz + delta.dz) + 0.5, player_pos_.yaw + 180.0f)) {
            consume_held_item();
        }
        return true;
    }
    // 手持食物且未满血：进食优先于放置（1.12 右键食物即食用）
    if (item::food_heal(held.id) && health_ < 20.0f) {
        (void)eat_held_food();
        return true;
    }
    std::uint16_t state = world::block_state_from_item(held.id, held.damage);
    if (state == world::kStateAir) {
        return true;  // 空手或非方块物品：忽略
    }
    // 贴面方块（按钮/拉杆等）meta 编码贴合面——否则客户端渲染在错误朝向
    {
        const auto sid = world::block_id(state);
        if (sid == 77 || sid == 143 || sid == 69) {
            // 1.12.2 按钮/拉杆 meta：0=贴天花板 1=贴地板 2-5=墙面（南北西东）。
            // 点击面决定按钮贴在哪个面：顶/底直接映射；墙面取对面
            // （点北面→按钮贴在北侧→朝南→meta 4；点南→朝北→meta 3，
            //  点西→朝东→meta 5；点东→朝西→meta 2）
            // Cuberite BlockMetaDataToBlockFace 权威映射：
            // meta 0=贴底 1=贴东面 2=贴西面 3=贴南面 4=贴北面 5/6=贴地板
            // 点击面→meta：底→0 顶→5 北→4 南→3 西→2 东→1
            static constexpr std::uint8_t face_meta[] = {0, 5, 4, 3, 2, 1};
            state = static_cast<std::uint16_t>((sid << 4) | face_meta[*face & 0x07]);
        } else if (sid == 96 || sid == 107) {
            // 活板门/栅栏门：低 2 位朝向 = 点击面（0-3：南北西东）
            state = static_cast<std::uint16_t>((sid << 4) | (*face & 0x03));
        } else if (sid == 75 || sid == 76) {
            state = static_cast<std::uint16_t>((sid << 4) | torch_meta_from_face(*face));
        } else if (sid == 93 || sid == 149) {
            state = static_cast<std::uint16_t>((sid << 4) |
                                               diode_meta_from_yaw(player_pos_.yaw));
        }
    }
    const auto delta = world::face_delta(*face);
    const std::int32_t tx = cx + delta.dx;
    const std::int32_t ty = cy + delta.dy;
    const std::int32_t tz = cz + delta.dz;
    // 原版语义：目标格必须为空（本阶段不支持替换型方块），拒绝时回滚且不消耗物品。
    // face=-1（点击点在方块内部）时目标格即被点方块本身，天然被此检查拦住。
    const std::uint16_t target = context_.world != nullptr ? context_.world->block_at(tx, ty, tz)
                                                            : world::kStateAir;
    if (target != world::kStateAir) {
        ByteWriter rollback;
        rollback.position(tx, ty, tz);
        rollback.varint(static_cast<std::int32_t>(target));
        send_packet(proto::play_cb::kBlockChange, rollback.data());
        return true;
    }
    // 原版会取消放置到会挤压任意玩家（含自己）的格子：把方块放进玩家碰撞体 → 直接踢出
    if (context_.hub != nullptr && context_.hub->block_intersects_any_player(tx, ty, tz)) {
        ByteWriter rollback;
        rollback.position(tx, ty, tz);
        rollback.varint(static_cast<std::int32_t>(target));
        send_packet(proto::play_cb::kBlockChange, rollback.data());
        return true;
    }
    // 门（木门 64/193-197、铁门 71）是双半方块：下半 + 上半（meta 0x8 标上半）
    if (world::is_door(world::block_id(state))) {
        const auto did = world::block_id(state);
        const auto facing = world::state_meta(state) & 0x03;
        set_block_and_broadcast(tx, ty, tz, static_cast<std::uint16_t>((did << 4) | facing));
        // 上半：meta 0x8 标上半 + 同朝向
        set_block_and_broadcast(tx, ty + 1, tz, static_cast<std::uint16_t>((did << 4) | 0x08 | facing));
        // 上半放置后跳过后续通用放置（已处理）
        consume_held_item();
        return true;
    }
    set_block_and_broadcast(tx, ty, tz, state);
    game::advancement::detail::EventContext placed_event;
    placed_event.dimension = dimension_;
    placed_event.block = world::block_id(state);
    placed_event.x = static_cast<double>(tx);
    placed_event.y = static_cast<double>(ty);
    placed_event.z = static_cast<double>(tz);
    placed_event.placed_item = &held;
    trigger_advancements("minecraft:placed_block", placed_event);
    // 放下的是箱子/熔炉/小容器：登记对应容器状态
    if (context_.containers != nullptr) {
        const auto placed_id = world::block_id(state);
        if (placed_id == world::block_id(world::kStateChest)) {
            context_.containers->ensure(detail::block_key(tx, ty, tz));
        } else if (placed_id == world::block_id(world::kStateDispenser)) {
            context_.containers->ensure_small(detail::block_key(tx, ty, tz),
                                              ContainerStore::SmallKind::dispenser);
        } else if (placed_id == world::block_id(world::kStateDropper)) {
            context_.containers->ensure_small(detail::block_key(tx, ty, tz),
                                              ContainerStore::SmallKind::dropper);
        } else if (placed_id == world::block_id(world::kStateHopper)) {
            context_.containers->ensure_small(detail::block_key(tx, ty, tz),
                                              ContainerStore::SmallKind::hopper);
        }
    }
    if (context_.furnaces != nullptr &&
        world::block_id(state) == world::block_id(world::kStateFurnace)) {
        context_.furnaces->ensure(detail::block_key(tx, ty, tz));
    }
    // 生存模式消耗一个手持方块并回发该槽（创造模式无限）
    consume_held_item();
    return true;
}

bool Connection::eat_held_food() {
    const item::ItemStack held = inventory_.hotbar_item(selected_slot_);
    const auto heal = item::food_heal(held.id);
    if (!heal || health_ >= 20.0f || held.empty()) {
        return false;
    }
    // ItemFood.onItemUseFinish：先触发 CONSUME_ITEM，再 shrink(1)
    {
        game::advancement::detail::EventContext event;
        event.item = &held;
        trigger_advancements("minecraft:consume_item", event);
    }
    // 消耗 1 个（创造模式不消耗）
    consume_held_item();
    health_ = std::min(20.0f, health_ + static_cast<float>(*heal));
    cyane::ByteWriter out;
    out.f32(health_);
    out.varint(20);
    out.f32(5.0f);
    send_packet(proto::play_cb::kUpdateHealth, out.data());
    return true;
}

	bool Connection::handle_play_use_item(ByteSpan payload) {
	    (void)payload;  // 1.12.2: varint hand，只关心手持物品
	    // 刷怪蛋只在点击方块时生效（handle_play_block_place），对空使用不生效——匹配原版
	    (void)eat_held_food();  // 吃不下（满血/非食物）不算协议错误——返回 false 会断连
	    return true;
	}

void Connection::send_block_sound(std::int32_t x, std::int32_t y, std::int32_t z,
                                  std::uint16_t block_id, bool on) {
    const auto sound = world::toggle_sound(block_id);
    if (!sound) {
        return;
    }
    ByteWriter out;
    writers::write_named_sound(out, on ? sound->on_id : sound->off_id, proto::sound_category::kBlocks,
                               x, y, z, sound->volume, on ? sound->on_pitch : sound->off_pitch);
    // 客户端已本地预测的音效不再回发给操作者（否则双响）
    if (!(on ? sound->on_predicted : sound->off_predicted)) {
        send_packet(proto::play_cb::kSoundEffect, out.data());
    }
    // 附近玩家始终要听到（自己上面可能已单发，这里的 exclude 是自己）
    if (context_.hub != nullptr) {
        if (const auto cpos = world::ChunkPos::from_world(x, z)) {
            const std::int32_t radius = std::max(1, sound->radius / 16);
            context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                         proto::play_cb::kSoundEffect, out.data());
        }
    }
}

void Connection::break_unsupported_neighbors(std::int32_t x, std::int32_t y, std::int32_t z) {
    if (context_.world == nullptr) {
        return;
    }
    // 六个方向：只有支撑指向 (x,y,z) 的按钮/拉杆/红石火把会掉（vanilla 邻接更新里同判）
    static constexpr std::array<world::BlockFaceDelta, 6> kNeighbors{{{-1, 0, 0}, {1, 0, 0},
                                                                      {0, -1, 0}, {0, 1, 0},
                                                                      {0, 0, -1}, {0, 0, 1}}};
    for (const auto& offset : kNeighbors) {
        const std::int32_t nx = x + offset.dx;
        const std::int32_t ny = y + offset.dy;
        const std::int32_t nz = z + offset.dz;
        const auto state = context_.world->block_at(nx, ny, nz);
        const auto id = world::block_id(state);
        if (!world::is_button(id) && !world::is_lever(id) &&
            !world::is_redstone_torch(id)) {
            continue;
        }
        // 只处理支撑正好是破坏点 (x,y,z) 的那些方块
        if (!world::supported_by(state, x - nx, y - ny, z - nz)) {
            continue;
        }
        set_block_and_broadcast(nx, ny, nz, world::kStateAir);
        // vanilla 走方块自身的 dropBlock：与环境破坏同理，不受创造模式影响
        if (context_.item_drops != nullptr) {
            for (const auto& drop : world::block_drops(state, item::ToolInfo{})) {
                const auto [sx, sy, sz] = in_block_spawn_pos(nx, ny, nz);
                drop_stack(sx, sy, sz, item::ItemStack{drop.item_id, drop.count, drop.damage});
            }
        }
    }
}

void Connection::send_chunk(world::ChunkPos pos) {
    const world::Chunk chunk = context_.world != nullptr ? context_.world->chunk_at_lit(pos)
                                                         : world::make_flat_chunk(pos);
    cyane::ByteWriter fields;
    world::write_full_chunk(fields, chunk, dimension_ == 0);
    send_packet(proto::play_cb::kChunkData, fields.data());
    loaded_chunks_.insert(detail::chunk_key(pos));
}

void Connection::send_pending_chunks(std::size_t limit) {
    while (limit != 0 && !pending_chunks_.empty()) {
        const auto pos = pending_chunks_.front();
        pending_chunks_.pop_front();
        pending_chunk_keys_.erase(detail::chunk_key(pos));
        send_chunk(pos);
        send_chunk_entities(pos.x, pos.z);
        --limit;
    }
}

void Connection::unload_chunk(world::ChunkPos pos) {
    const std::int64_t key = detail::chunk_key(pos);
    // 尚未发出的待发现块：直接从待发表移除，不发 UnloadChunk（客户端没见过它）
    if (!loaded_chunks_.contains(key)) {
        pending_chunk_keys_.erase(key);
        std::erase_if(pending_chunks_, [&](const world::ChunkPos& p) {
            return detail::chunk_key(p) == key;
        });
        return;
    }
    // UnloadChunk (0x1D)：int chunkX | int chunkZ
    cyane::ByteWriter fields;
    fields.i32(pos.x);
    fields.i32(pos.z);
    send_packet(proto::play_cb::kUnloadChunk, fields.data());
    loaded_chunks_.erase(key);
    // 干净区块从内存释放（脏区块留待落盘），约束常驻内存
    if (context_.world != nullptr) {
        context_.world->release_chunk(pos);
    }
}

void Connection::update_view(world::ChunkPos center) {
    const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
    // 先入队视距内缺失的区块（由近及远），由 tick 限流发出
    for (std::int32_t r = 0; r <= radius; ++r) {
        for (std::int32_t cx = center.x - r; cx <= center.x + r; ++cx) {
            for (std::int32_t cz = center.z - r; cz <= center.z + r; ++cz) {
                // 只处理当前环（切比雪夫距离 == r），避免重复
                const std::int32_t cheb = std::max(std::abs(cx - center.x), std::abs(cz - center.z));
                if (cheb != r) {
                    continue;
                }
                const world::ChunkPos pos{cx, cz};
                const std::int64_t key = detail::chunk_key(pos);
                if (!loaded_chunks_.contains(key) && pending_chunk_keys_.insert(key).second) {
                    pending_chunks_.push_back(pos);
                }
            }
        }
    }
    // 再卸载超出视距的区块（含尚未发出的待发现块）
    std::vector<world::ChunkPos> stale;
    for (const std::int64_t key : loaded_chunks_) {
        const world::ChunkPos pos{static_cast<std::int32_t>(key >> 32),
                                  static_cast<std::int32_t>(static_cast<std::uint32_t>(key))};
        if (std::max(std::abs(pos.x - center.x), std::abs(pos.z - center.z)) > radius) {
            stale.push_back(pos);
        }
    }
    for (const world::ChunkPos pos : pending_chunks_) {
        if (std::max(std::abs(pos.x - center.x), std::abs(pos.z - center.z)) > radius) {
            stale.push_back(pos);
        }
    }
    for (const world::ChunkPos pos : stale) {
        unload_chunk(pos);
    }
    last_center_ = center;
    has_center_ = true;
}

void Connection::stop_digging(bool broadcast_cancel) {
    if (!is_digging_) {
        return;
    }
    const auto bx = dig_bx_;
    const auto by = dig_by_;
    const auto bz = dig_bz_;
    is_digging_ = false;
    last_break_stage_ = -1;
    if (broadcast_cancel && context_.hub != nullptr) {
        const auto cpos = world::ChunkPos::from_world(bx, bz);
        if (cpos) {
            ByteWriter out;
            writers::write_block_break_animation(out, player_id_, bx, by, bz, 0xFF);
            const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
            context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                         proto::play_cb::kBlockBreakAnimation, out.data());
        }
    }
}

void Connection::update_digging(std::uint64_t now_ms) {
    if (!is_digging_ || context_.hub == nullptr) {
        return;
    }
    const double ddx = player_pos_.x - (static_cast<double>(dig_bx_) + 0.5);
    const double ddy = player_pos_.y - (static_cast<double>(dig_by_) + 0.5);
    const double ddz = player_pos_.z - (static_cast<double>(dig_bz_) + 0.5);
    if (ddx * ddx + ddy * ddy + ddz * ddz > 49.0) {
        stop_digging(true);
        return;
    }
    if (dig_duration_ms_ > 0.0f) {
        const float elapsed = static_cast<float>(now_ms - dig_start_ms_);
        const int stage = std::clamp(static_cast<int>(elapsed / dig_duration_ms_ * 10.0f), 0, 9);
        if (stage != last_break_stage_) {
            last_break_stage_ = stage;
            const auto cpos = world::ChunkPos::from_world(dig_bx_, dig_bz_);
            if (cpos) {
                ByteWriter out;
                writers::write_block_break_animation(out, player_id_, dig_bx_, dig_by_, dig_bz_,
                                                     static_cast<std::uint8_t>(stage));
                const std::int32_t radius = std::clamp(context_.view_distance, 2, 8);
                context_.hub->broadcast_near(cpos->x, cpos->z, radius, player_id_,
                                             proto::play_cb::kBlockBreakAnimation, out.data());
            }
        }
    }
}

}

namespace {

// 维度 -> dimensions[] 索引
constexpr std::size_t dimension_index(std::int32_t dim) noexcept {
    return dim == -1 ? 1 : (dim == 1 ? 2 : 0);
}

constexpr std::int16_t kEndPortalId = 119;

}  // namespace

bool cyane::net::Connection::switch_dimension(std::int32_t dim) {
    const auto& slot = context_.dimensions[dimension_index(dim)];
    if (slot.world == nullptr) {
        return false;
    }
    // 客户端会随 Respawn 丢弃整个世界的区块缓存
    loaded_chunks_.clear();
    pending_chunks_.clear();
    pending_chunk_keys_.clear();
    has_center_ = false;

    dimension_ = dim;
    if (context_.hub != nullptr) {
        context_.hub->update_dimension(player_id_, dim);
    }
    context_.world = slot.world;
    context_.containers = slot.containers;
    context_.furnaces = slot.furnaces;
    context_.item_drops = slot.item_drops;
    context_.mobs = slot.mobs;
    context_.crafting_tables = slot.crafting_tables;

    cyane::ByteWriter respawn;
    respawn.i32(dim);
    respawn.u8(2);  // normal
    respawn.u8(context_.game_mode);
    respawn.string("default");
    send_packet(proto::play_cb::kRespawn, respawn.data());
    return true;
}

bool cyane::net::Connection::travel_through_portal(std::int16_t portal_id) {
    if (context_.world == nullptr) {
        return false;
    }
    // Entity.onInsideBlock：站在传送门方块内触发 ENTER_BLOCK（原版对碰撞方块逐 tick 触发）
    {
        game::advancement::detail::EventContext event;
        event.dimension = dimension_;
        event.block = portal_id;
        event.x = std::floor(player_pos_.x);
        event.y = std::floor(player_pos_.y);
        event.z = std::floor(player_pos_.z);
        trigger_advancements("minecraft:enter_block", event);
    }
    const bool to_end = portal_id == kEndPortalId;
    const std::int32_t target_dim = to_end ? 1 : (dimension_ == 0 ? -1 : 0);
    const auto& dst_slot = context_.dimensions[dimension_index(target_dim)];
    if (dst_slot.world == nullptr) {
        return false;
    }
    auto* dst = dst_slot.world;

    world::gen::BlockTarget target{
        .get = [dst](std::int32_t wx, std::int32_t wy, std::int32_t wz) -> std::uint16_t {
            return dst->block_at(wx, wy, wz);
        },
        .set = [dst](std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint16_t state) {
            dst->set_block(wx, wy, wz, state);
        }};

    world::gen::portal::PortalTarget entry{};
    if (portal_id == kEndPortalId && dimension_ == 1) {
        // 末地返回主世界：落点是世界出生点（原版回 respawn point）
        entry = {static_cast<std::int32_t>(context_.spawn_x),
                 static_cast<std::int32_t>(context_.spawn_y),
                 static_cast<std::int32_t>(context_.spawn_z)};
    } else if (to_end) {
        // 原版 Teleporter.placeInPortal 的末地分支：固定落点 + 5×5 黑曜石平台
        const auto i = static_cast<std::int32_t>(std::floor(player_pos_.x));
        const auto j = static_cast<std::int32_t>(std::floor(player_pos_.y)) - 1;
        const auto k = static_cast<std::int32_t>(std::floor(player_pos_.z));
        for (std::int32_t j1 = -2; j1 <= 2; ++j1) {
            for (std::int32_t k1 = -2; k1 <= 2; ++k1) {
                for (std::int32_t l1 = -1; l1 < 3; ++l1) {
                    target.set(i + k1, j + l1, k - j1,
                               l1 < 0 ? world::kStateObsidian : world::kStateAir);
                }
            }
        }
        entry = {i, j, k};
    } else {
        const double scale = dimension_ == 0 ? 0.125 : 8.0;
        const double tx = player_pos_.x * scale;
        const double tz = player_pos_.z * scale;
        world::gen::JavaRandom rand{static_cast<std::uint64_t>(
            static_cast<std::int64_t>(tx) * 341873128712LL +
            static_cast<std::int64_t>(tz) * 132897987541LL)};
        entry = world::gen::portal::place_in_portal(target, rand, tx, player_pos_.y, tz);
    }

    const auto from_dimension = dimension_;
    if (!switch_dimension(target_dim)) {
        return false;
    }
    game::advancement::detail::EventContext dimension_event;
    dimension_event.from_dimension = from_dimension;
    dimension_event.to_dimension = target_dim;
    trigger_advancements("minecraft:changed_dimension", dimension_event);
    player_pos_.x = static_cast<double>(entry.x) + 0.5;
    player_pos_.y = static_cast<double>(entry.y);
    player_pos_.z = static_cast<double>(entry.z) + 0.5;
    portal_cooldown_ = 100;  // 5 秒，避免落在门里立刻被传回去

    cyane::ByteWriter pos_out;
    pos_out.f64(player_pos_.x);
    pos_out.f64(player_pos_.y);
    pos_out.f64(player_pos_.z);
    pos_out.f32(0.0f);
    pos_out.f32(0.0f);
    pos_out.u8(0);
    send_packet(proto::play_cb::kPlayerPositionLook, pos_out.data());

    if (context_.player_manager != nullptr) {
        context_.player_manager->update_position(player_id_, player_pos_);
    }
    const auto chunk = world::ChunkPos::from_world(static_cast<std::int32_t>(player_pos_.x),
                                                   static_cast<std::int32_t>(player_pos_.z));
    if (chunk) {
        update_view(*chunk);
    }
    return true;
}
