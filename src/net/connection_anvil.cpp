#include "cyane/net/connection.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <utility>

#include "connection_detail.hpp"
#include "cyane/item/anvil.hpp"
#include "cyane/net/packet_writers.hpp"
#include "cyane/proto/json.hpp"

namespace cyane::net {

namespace {
constexpr std::string_view kAnvilWindowType = "minecraft:anvil";
// ContainerRepair 布局：0 = 待修复物品、1 = 材料、2 = 结果，
// 3..29 = 主背包（玩家 9..35）、30..38 = 热区栏（玩家 36..44）
constexpr std::int16_t kAnvilOwnSlots = 3;
constexpr std::int16_t kAnvilPlayerSlots = 36;
constexpr std::int16_t kAnvilTotalSlots = kAnvilOwnSlots + kAnvilPlayerSlots;
constexpr std::int16_t kAnvilResultSlot = 2;
constexpr std::int16_t kAnvilCostProperty = 0;  // ContainerRepair.addListener：属性 0 = maximumCost
constexpr std::uint16_t kAnvilBlock = 145;
constexpr std::int32_t kAnvilUseSound = 8;      // block.anvil.use
constexpr std::int32_t kAnvilDestroySound = 2;  // block.anvil.destroy
// 结果槽对通用点击（拖拽/双击收集）不可写：给一个永远不会与游标匹配的哨兵堆叠
inline const item::ItemStack kInertSlot{32767, 255, 32767, nullptr};

world::gen::JavaRandom& rand() {
    static thread_local world::gen::JavaRandom engine{std::random_device{}()};
    return engine;
}

// block_key 的反解（与 net::block_key 对称；各字段按位宽做符号扩展）
[[nodiscard]] std::array<std::int32_t, 3> key_position(std::int64_t key) {
    const auto sign_extend = [](std::int64_t value, int bits) -> std::int32_t {
        const auto shift = 64 - bits;
        return static_cast<std::int32_t>((value << shift) >> shift);
    };
    return {sign_extend(key >> 38, 26), sign_extend(key >> 26, 12), sign_extend(key, 26)};
}

// ChatAllowedCharacters.filterAllowedCharacters 的近似：丢掉 C0/C1 控制字符与 DEL
[[nodiscard]] std::string filter_name(std::string_view raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size();) {
        const auto lead = static_cast<unsigned char>(raw[i]);
        std::size_t len = 1;
        char32_t code_point = lead;
        if (lead >= 0xF0) {
            len = 4;
            code_point = lead & 0x07;
        } else if (lead >= 0xE0) {
            len = 3;
            code_point = lead & 0x0F;
        } else if (lead >= 0xC0) {
            len = 2;
            code_point = lead & 0x1F;
        }
        if (i + len > raw.size()) {
            break;
        }
        for (std::size_t k = 1; k < len; ++k) {
            code_point = (code_point << 6) | (static_cast<unsigned char>(raw[i + k]) & 0x3F);
        }
        const bool control = code_point < 0x20 || code_point == 0x7F ||
                             (code_point >= 0x80 && code_point <= 0x9F);
        if (!control) {
            out.append(raw.substr(i, len));
        }
        i += len;
    }
    return out;
}

// Java String.length()：UTF-16 码元数（BMP 字符按 1 计，代理对按 2 计）
[[nodiscard]] std::size_t utf16_length(std::string_view text) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        units += len == 4 ? 2 : 1;
        i += len;
    }
    return units;
}

}  // namespace

// 1.12.2 铁砧窗口：windowId=6、类型 "minecraft:anvil"、标题 container.repair。
// OpenWindow 槽数=0（客户端按容器类型自行渲染 GuiRepair）
void Connection::open_anvil(std::int64_t anvil_key) {
    anvil_key_ = anvil_key;
    anvil_open_ = true;
    anvil_state_ = item::anvil::State{};

    ByteWriter open;
    open.u8(kAnvilWindowId);
    open.string(kAnvilWindowType);
    open.string(proto::chat_text("Repair"));
    open.u8(0);
    send_packet(proto::play_cb::kOpenWindow, open.data());

    send_anvil_window();
    send_anvil_property();
}

// ContainerRepair.onContainerClosed：两个输入槽的物品退回背包，放不下的落在铁砧处
void Connection::close_anvil() {
    if (!anvil_open_) {
        return;
    }
    anvil_open_ = false;
    for (auto* slot : {&anvil_state_.input, &anvil_state_.material}) {
        if (slot->empty()) {
            continue;
        }
        const auto leftover = give_item(slot->item);
        if (!leftover.empty() && context_.world != nullptr) {
            const auto at = key_position(anvil_key_);
            drop_stack(static_cast<double>(at[0]) + 0.5, static_cast<double>(at[1]) + 0.5,
                       static_cast<double>(at[2]) + 0.5, leftover, 0.0, 0.2, 0.0);
        }
        *slot = item::anvil::Stack{};
    }
    anvil_state_.output = item::anvil::Stack{};
    anvil_state_.maximum_cost = 0;
    anvil_state_.material_cost = 0;
}

void Connection::send_anvil_window() {
    ByteWriter items;
    items.u8(kAnvilWindowId);
    items.i16(kAnvilTotalSlots);
    item::write_slot(items, anvil_state_.input.item);
    item::write_slot(items, anvil_state_.material.item);
    item::write_slot(items, anvil_state_.output.item);
    for (std::size_t idx = 9; idx < 9 + static_cast<std::size_t>(kAnvilPlayerSlots); ++idx) {
        item::write_slot(items, inventory_.slot(idx));
    }
    send_packet(proto::play_cb::kWindowItems, items.data());
}

void Connection::send_anvil_property() {
    ByteWriter prop;
    prop.u8(kAnvilWindowId);
    prop.i16(kAnvilCostProperty);
    prop.i16(static_cast<std::int16_t>(std::clamp(anvil_state_.maximum_cost, -32768, 32767)));
    send_packet(proto::play_cb::kWindowProperty, prop.data());
}

// onCraftMatrixChanged → updateRepairOutput + detectAndSendChanges
void Connection::refresh_anvil() {
    item::anvil::update_repair_output(anvil_state_,
                                      context_.game_mode == proto::game_mode::kCreative);
    send_anvil_window();
    send_anvil_property();
}

void Connection::apply_anvil_click(std::int16_t slot, std::uint8_t button, std::int32_t mode,
                                   const item::ItemStack& clicked) {
    (void)clicked;  // 游标比对由调用方 finish_click 统一处理
    if (!anvil_open_) {
        return;
    }
    const bool creative = context_.game_mode == proto::game_mode::kCreative;

    // 结果槽 Slot.onTake：扣等级、清两个输入槽、掷铁砧磨损（0.12）
    const auto take_output = [this, creative]() {
        const auto wear = item::anvil::take_result(anvil_state_, experience_level_, creative, rand());
        if (!creative) {
            // EntityPlayer.addExperienceLevel(-maximumCost)
            if (experience_level_ < 0) {
                experience_level_ = 0;
                experience_ = 0.0f;
                experience_total_ = 0;
            }
            ByteWriter exp;
            writers::write_set_experience(exp, experience_, experience_level_, experience_total_);
            send_packet(proto::play_cb::kSetExperience, exp.data());
        }
        if (context_.world == nullptr) {
            return;
        }
        const auto at = key_position(anvil_key_);
        const auto state = context_.world->block_at(at[0], at[1], at[2]);
        if (world::block_id(state) != kAnvilBlock) {
            return;
        }
        // BlockAnvil.DAMAGE + 1（meta = facing | damage << 2）；> 2 时方块消失
        std::int32_t sound = kAnvilUseSound;
        if (wear == item::anvil::Wear::degrade) {
            const auto damage = static_cast<std::uint16_t>(((state & 0xF) >> 2) + 1);
            if (damage > 2) {
                set_block_and_broadcast(at[0], at[1], at[2], world::kStateAir);
                sound = kAnvilDestroySound;
            } else {
                set_block_and_broadcast(
                    at[0], at[1], at[2],
                    static_cast<std::uint16_t>((kAnvilBlock << 4) | (damage << 2) | (state & 0x3)));
            }
        }
        // world.playEvent(1030/1029)：客户端按 0.9 + rand*0.1 的音高播放
        ByteWriter snd;
        writers::write_named_sound(snd, sound, proto::sound_category::kBlocks, at[0], at[1], at[2],
                                   1.0f, 0.9f + rand().next_float() * 0.1f);
        send_packet(proto::play_cb::kSoundEffect, snd.data());
        if (context_.hub != nullptr) {
            if (const auto cpos = world::ChunkPos::from_world(at[0], at[2])) {
                context_.hub->broadcast_near(cpos->x, cpos->z, 4, player_id_,
                                             proto::play_cb::kSoundEffect, snd.data());
            }
        }
    };

    if (slot == kAnvilResultSlot) {
        // 结果槽：isItemValid=false（放不进去），canTakeStack 决定能否取走
        const bool takeable = item::anvil::can_take(anvil_state_, experience_level_, creative);
        if (mode == click_type::kPickup && (button == 0 || button == 1)) {
            if (takeable && cursor_item_.empty()) {
                cursor_item_ = anvil_state_.output.item;
                take_output();
            }
        } else if (mode == click_type::kQuickMove) {
            if (takeable) {
                // transferStackInSlot(2)：mergeItemStack(3, 39, reverse=true)；一件都没搬走则不扣成本
                auto moving = anvil_state_.output.item;
                (void)merge_into_range(moving, 9, 44);
                if (moving.count != anvil_state_.output.item.count) {
                    take_output();
                }
            }
        } else if (mode == click_type::kThrow && cursor_item_.empty()) {
            if (takeable) {
                const auto thrown = anvil_state_.output.item;
                const auto [vx, vy, vz] = net::throw_velocity();
                drop_stack(player_pos_.x, player_pos_.y - 0.3 + 1.62, player_pos_.z, thrown, vx, vy,
                           vz, 40);
                take_output();
            }
        } else if (mode == click_type::kSwap && button < 9) {
            // 数字键：热区栏为空时把结果换过去（Slot.onSwapCraft + onTake）
            const auto hot = static_cast<std::size_t>(36 + button);
            if (takeable && inventory_.slot(hot).empty()) {
                inventory_.set_slot(hot, anvil_state_.output.item);
                take_output();
            }
        } else if (mode == click_type::kClone && creative && cursor_item_.empty()) {
            cursor_item_ = anvil_state_.output.item;  // 创造中键：复制结果，不扣成本
        }
        send_slot(-1, -1, cursor_item_);
        refresh_anvil();
        return;
    }

    // 数字键换位：玩家槽复用玩家窗口的 slot_click（热区栏映射正确）；铁砧槽 0/1 就地互换
    if (mode == click_type::kSwap && button < 9) {
        if (slot == 0 || slot == 1) {
            auto& target = slot == 0 ? anvil_state_.input : anvil_state_.material;
            const auto hot = static_cast<std::size_t>(36 + button);
            auto hot_stack = inventory_.slot(hot);
            if (hot_stack.empty()) {
                inventory_.set_slot(hot, target.item);
                target = item::anvil::Stack{};
            } else if (target.item.empty()) {
                target.item = hot_stack;
                inventory_.set_slot(hot, item::ItemStack::air());
            } else {
                std::swap(target.item, hot_stack);
                inventory_.set_slot(hot, hot_stack);
            }
            send_slot(-1, -1, cursor_item_);
            refresh_anvil();
            return;
        }
        if (slot >= kAnvilOwnSlots && slot < kAnvilTotalSlots) {
            (void)apply_click(static_cast<std::int16_t>(slot + 6), button, click_type::kSwap);
            send_slot(-1, -1, cursor_item_);
            refresh_anvil();
        }
        return;
    }

    struct Ops {
        Connection& self;
        [[nodiscard]] std::int16_t slot_count() const noexcept { return kAnvilTotalSlots; }
        [[nodiscard]] item::ItemStack get(std::int16_t s) const {
            if (s == 0) {
                return self.anvil_state_.input.item;
            }
            if (s == 1) {
                return self.anvil_state_.material.item;
            }
            if (s == kAnvilResultSlot) {
                return kInertSlot;
            }
            return self.inventory_.slot(static_cast<std::size_t>(s + 6));
        }
        void set(std::int16_t s, item::ItemStack stack) {
            if (s == 0) {
                self.anvil_state_.input.item = std::move(stack);
                return;
            }
            if (s == 1) {
                self.anvil_state_.material.item = std::move(stack);
                return;
            }
            if (s == kAnvilResultSlot) {
                return;  // 结果槽 isItemValid=false
            }
            self.inventory_.set_slot(static_cast<std::size_t>(s + 6), std::move(stack));
        }
        [[nodiscard]] std::uint8_t stack_limit(std::int16_t, const item::ItemStack&) const noexcept {
            return item::kMaxStack;
        }
        // Container.mergeItemStack：先叠到已有同类，再填第一个空槽
        void merge(item::ItemStack& moving, std::int16_t begin, std::int16_t end) {
            for (auto i = begin; i < end && !moving.empty(); ++i) {
                auto dst = get(i);
                if (dst.empty() || !dst.stacks_with(moving) || dst.count >= item::kMaxStack) {
                    continue;
                }
                const int total = static_cast<int>(dst.count) + static_cast<int>(moving.count);
                dst.count =
                    static_cast<std::uint8_t>(std::min(total, static_cast<int>(item::kMaxStack)));
                moving.count = static_cast<std::uint8_t>(total - dst.count);
                if (moving.count == 0) {
                    moving = item::ItemStack::air();
                }
                set(i, dst);
            }
            for (auto i = begin; i < end && !moving.empty(); ++i) {
                if (!get(i).empty()) {
                    continue;
                }
                set(i, moving);
                moving = item::ItemStack::air();
                return;
            }
        }
        // ContainerRepair.transferStackInSlot：铁砧槽 → 玩家背包，玩家槽 → 铁砧槽 0..1
        [[nodiscard]] item::ItemStack transfer(std::int16_t s) {
            auto moving = get(s);
            if (moving.empty()) {
                return moving;
            }
            if (s == 0 || s == 1) {
                merge(moving, kAnvilOwnSlots, kAnvilTotalSlots);
            } else if (s >= kAnvilOwnSlots && s < kAnvilTotalSlots) {
                merge(moving, 0, kAnvilOwnSlots);
            }
            set(s, moving);
            return moving;
        }
        void drop(item::ItemStack stack, bool) {
            if (stack.empty()) {
                return;
            }
            const auto [vx, vy, vz] = net::throw_velocity();
            self.drop_stack(self.player_pos_.x, self.player_pos_.y - 0.3 + 1.62,
                            self.player_pos_.z, stack, vx, vy, vz, 40);
        }
        [[nodiscard]] bool add_to_inventory(item::ItemStack stack) {
            return self.give_item(stack).empty();
        }
    };
    Ops ops{*this};

    // 创造模式：游标为空且点了窗口外时采信客户端声明（与箱子一致）
    if (creative && cursor_item_.empty() && !clicked.empty() && mode == click_type::kPickup &&
        slot == -999) {
        cursor_item_ = clicked;
    }
    (void)slot_click(ops, cursor_item_, drag_state_, mode, slot,
                     static_cast<std::int8_t>(button), creative);
    send_slot(-1, -1, cursor_item_);
    refresh_anvil();
}

// Plugin Message (0x09)：string channel | 剩余字节为通道数据。
// MC|ItemName = 铁砧改名（NetHandlerPlayServer.processCustomPayload）
bool Connection::handle_play_plugin_message(ByteSpan payload) {
    ByteReader reader{payload};
    const auto channel = reader.string(20);
    if (!channel) {
        return false;
    }
    if (*channel != "MC|ItemName") {
        return true;  // MC|Brand 等插件通道：忽略
    }
    if (!anvil_open_ || reader.remaining() < 1) {
        return true;
    }
    const auto raw = reader.string(32767);
    if (!raw) {
        return false;
    }
    const auto name = filter_name(*raw);
    if (utf16_length(name) > 35) {
        return true;  // 超长名字直接忽略（原版不调 updateItemName）
    }
    item::anvil::update_item_name(anvil_state_, name,
                                  context_.game_mode == proto::game_mode::kCreative);
    refresh_anvil();
    return true;
}

}  // namespace cyane::net
