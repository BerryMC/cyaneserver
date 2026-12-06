#include "cyane/net/connection.hpp"

#include <algorithm>
#include <array>
#include <random>

#include "connection_detail.hpp"
#include "cyane/core/log.hpp"
#include "cyane/proto/json.hpp"

namespace cyane::net {

namespace {
// 附魔台自身的随机源（xpSeed 重掷用）；与原版 EntityPlayer.rand 同职责
world::gen::JavaRandom& rand() {
    static thread_local world::gen::JavaRandom engine{std::random_device{}()};
    return engine;
}

constexpr std::string_view kEnchantWindowType = "minecraft:enchanting_table";
// ContainerEnchantment 布局：0 = 待附魔，1 = 青金石，2..28 主背包，29..37 热区栏
constexpr std::int16_t kEnchantOwnSlots = 2;
constexpr std::int16_t kEnchantPlayerSlots = 36;
constexpr std::int16_t kEnchantTotalSlots = kEnchantOwnSlots + kEnchantPlayerSlots;

// 窗口属性 id（ContainerEnchantment.broadcastData）：
//   0..2 = 三档等级，3 = xpSeed & -16，4..6 = 附魔 id 提示，7..9 = 提示等级
constexpr std::int16_t kPropSeed = 3;
constexpr std::int16_t kPropClueId0 = 4;
constexpr std::int16_t kPropWorldClue0 = 7;

// 附魔台的方块查询：书架加成采样用
int block_id_near(world::World& world, std::int32_t x, std::int32_t y, std::int32_t z) {
    return world::block_id(world.block_at(x, y, z));
}

// block_key 的反解（与 net::block_key 对称；各字段按位宽做符号扩展）
[[nodiscard]] std::array<std::int32_t, 3> key_position(std::int64_t key) {
    const auto sign_extend = [](std::int64_t value, int bits) -> std::int32_t {
        const auto shift = 64 - bits;
        return static_cast<std::int32_t>((value << shift) >> shift);
    };
    return {sign_extend(key >> 38, 26), sign_extend(key >> 26, 12), sign_extend(key, 26)};
}
}  // namespace

void Connection::open_enchanting_table(std::int64_t table_key) {
    enchant_key_ = table_key;
    enchant_open_ = true;
    enchant_state_ = item::enchant::EnchantTableState{};
    // xpSeed 来自玩家存档；新建玩家时随机（EntityPlayer.readEntityFromNBT 的兜底分支）
    if (enchant_state_.xp_seed == 0) {
        enchant_state_.xp_seed = rand().next_int(0x7FFFFFFF);
    }
    refresh_enchanting_table();

    ByteWriter open;
    open.u8(kEnchantWindowId);
    open.string(kEnchantWindowType);
    open.string(proto::chat_text("Enchant"));
    open.u8(0);  // 槽数 0：客户端按容器类型自行决定槽位
    send_packet(proto::play_cb::kOpenWindow, open.data());

    ByteWriter items;
    items.u8(kEnchantWindowId);
    items.i16(kEnchantTotalSlots);
    item::write_slot(items, enchant_state_.item);
    item::write_slot(items, enchant_state_.lapis);
    for (std::size_t idx = 9; idx < 9 + kEnchantPlayerSlots; ++idx) {
        item::write_slot(items, inventory_.slot(idx));
    }
    send_packet(proto::play_cb::kWindowItems, items.data());
    send_enchanting_table_properties();
}

void Connection::close_enchanting_table() {
    if (!enchant_open_) {
        return;
    }
    enchant_open_ = false;
    // 台面上的物品退还背包（ContainerEnchantment.onContainerClosed）
    for (auto* slot : {&enchant_state_.item, &enchant_state_.lapis}) {
        if (slot->empty()) {
            continue;
        }
        const auto leftover = give_item(*slot);
        if (!leftover.empty() && context_.world != nullptr) {
            const auto at = key_position(enchant_key_);
            drop_stack(static_cast<double>(at[0]) + 0.5, static_cast<double>(at[1]) + 0.5,
                       static_cast<double>(at[2]) + 0.5, leftover, 0.0, 0.2, 0.0);
        }
        *slot = item::ItemStack::air();
    }
}

void Connection::refresh_enchanting_table() {
    if (context_.world == nullptr) {
        return;
    }
    const auto pos = key_position(enchant_key_);
    const int power = item::enchant::bookshelf_power(
        [this](std::int32_t x, std::int32_t y, std::int32_t z) {
            return block_id_near(*context_.world, x, y, z);
        },
        pos[0], pos[1], pos[2]);
    item::enchant::refresh_table(enchant_state_, power);
}

void Connection::send_enchanting_table_properties() {
    const auto write_prop = [this](std::int16_t prop, std::int16_t value) {
        ByteWriter w;
        w.u8(kEnchantWindowId);
        w.i16(prop);
        w.i16(value);
        send_packet(proto::play_cb::kWindowProperty, w.data());
    };
    for (std::int32_t i = 0; i < item::enchant::kEnchantButtons; ++i) {
        write_prop(static_cast<std::int16_t>(i),
                   static_cast<std::int16_t>(enchant_state_.levels[static_cast<std::size_t>(i)]));
    }
    write_prop(kPropSeed, static_cast<std::int16_t>(enchant_state_.xp_seed & -16));
    for (std::int32_t i = 0; i < item::enchant::kEnchantButtons; ++i) {
        write_prop(static_cast<std::int16_t>(kPropClueId0 + i),
                   static_cast<std::int16_t>(enchant_state_.clue_id[static_cast<std::size_t>(i)]));
    }
    for (std::int32_t i = 0; i < item::enchant::kEnchantButtons; ++i) {
        write_prop(static_cast<std::int16_t>(kPropWorldClue0 + i),
                   static_cast<std::int16_t>(enchant_state_.clue_level[static_cast<std::size_t>(i)]));
    }
}

void Connection::apply_enchant_click(std::int16_t slot, std::uint8_t button, std::int32_t mode,
                                     const item::ItemStack& clicked) {
    (void)clicked;  // 游标比对由调用方 finish_click 统一处理
    if (!enchant_open_) {
        return;
    }
    // 台面 2 格（0/1）+ 玩家背包 36 格（窗口 2..37）
    if (slot < kEnchantOwnSlots) {
        auto& target = slot == 0 ? enchant_state_.item : enchant_state_.lapis;
        auto in_slot = target;
        if (mode == 1) {
            // shift 取出：退回背包
            if (!in_slot.empty()) {
                auto moving = in_slot;
                (void)merge_into_range(moving, 9, 44);
                target = moving;
                send_slot(kEnchantWindowId, slot, target);
                send_slot(0, static_cast<std::int16_t>(slot == 0 ? 0 : 1), target);
                refresh_enchanting_table();
                send_enchanting_table_properties();
                return;
            }
        }
        if (button == 0) {
            if (cursor_item_.stacks_with(in_slot)) {
                const int total =
                    static_cast<int>(in_slot.count) + static_cast<int>(cursor_item_.count);
                const int keep = std::min(total, static_cast<int>(item::kMaxStack));
                in_slot.count = static_cast<std::uint8_t>(keep);
                cursor_item_.count = static_cast<std::uint8_t>(total - keep);
                if (cursor_item_.count == 0) {
                    cursor_item_ = item::ItemStack::air();
                }
            } else {
                std::swap(cursor_item_, in_slot);
            }
        } else if (button == 1) {
            if (cursor_item_.empty()) {
                if (!in_slot.empty()) {
                    const auto take = static_cast<std::uint8_t>((in_slot.count + 1) / 2);
                    cursor_item_ = in_slot;
                    cursor_item_.count = take;
                    in_slot.count = static_cast<std::uint8_t>(in_slot.count - take);
                    if (in_slot.count == 0) {
                        in_slot = item::ItemStack::air();
                    }
                }
            } else if (in_slot.empty()) {
                in_slot = cursor_item_;
                in_slot.count = 1;
                --cursor_item_.count;
                if (cursor_item_.count == 0) {
                    cursor_item_ = item::ItemStack::air();
                }
            }
        }
        target = in_slot;
        send_slot(kEnchantWindowId, slot, target);
        send_slot(0, static_cast<std::int16_t>(slot == 0 ? 0 : 1), target);
        // onCraftMatrixChanged：物品变了就重算三档
        refresh_enchanting_table();
        send_enchanting_table_properties();
        return;
    }
    if (slot >= kEnchantOwnSlots && slot < kEnchantTotalSlots) {
        // 玩家背包：窗口 2..37 → 背包 9..44（idx = slot + 7）
        const auto idx = static_cast<std::size_t>(slot + 7);
        auto in_slot = inventory_.slot(idx);
        if (mode == 1 && !in_slot.empty()) {
            auto moving = in_slot;
            // shift：可附魔物品进台面槽 0，青金石进槽 1
            if (item::enchant::is_item_enchantable(moving) && enchant_state_.item.empty()) {
                enchant_state_.item = moving;
                send_slot(kEnchantWindowId, 0, enchant_state_.item);
                send_slot(0, 0, enchant_state_.item);
                inventory_.set_slot(idx, item::ItemStack::air());
                send_slot(kEnchantWindowId, slot, item::ItemStack::air());
                send_slot(0, static_cast<std::int16_t>(idx), item::ItemStack::air());
                refresh_enchanting_table();
                send_enchanting_table_properties();
                return;
            }
            if (moving.id == 351 && moving.damage == 4 && enchant_state_.lapis.empty()) {
                enchant_state_.lapis = moving;
                send_slot(kEnchantWindowId, 1, enchant_state_.lapis);
                send_slot(0, 1, enchant_state_.lapis);
                inventory_.set_slot(idx, item::ItemStack::air());
                send_slot(kEnchantWindowId, slot, item::ItemStack::air());
                send_slot(0, static_cast<std::int16_t>(idx), item::ItemStack::air());
                send_enchanting_table_properties();
                return;
            }
            if (idx >= 36) {
                (void)merge_into_range(moving, 9, 35);
            } else {
                (void)merge_into_range(moving, 36, 44);
            }
            in_slot = moving;
            inventory_.set_slot(idx, in_slot);
            send_slot(kEnchantWindowId, slot, in_slot);
            send_slot(0, static_cast<std::int16_t>(idx), in_slot);
            return;
        }
        if (button == 0) {
            if (cursor_item_.stacks_with(in_slot)) {
                const int total =
                    static_cast<int>(in_slot.count) + static_cast<int>(cursor_item_.count);
                const int keep = std::min(total, static_cast<int>(item::kMaxStack));
                in_slot.count = static_cast<std::uint8_t>(keep);
                cursor_item_.count = static_cast<std::uint8_t>(total - keep);
                if (cursor_item_.count == 0) {
                    cursor_item_ = item::ItemStack::air();
                }
            } else {
                std::swap(cursor_item_, in_slot);
            }
        } else if (button == 1) {
            if (cursor_item_.empty()) {
                if (!in_slot.empty()) {
                    const auto take = static_cast<std::uint8_t>((in_slot.count + 1) / 2);
                    cursor_item_ = in_slot;
                    cursor_item_.count = take;
                    in_slot.count = static_cast<std::uint8_t>(in_slot.count - take);
                    if (in_slot.count == 0) {
                        in_slot = item::ItemStack::air();
                    }
                }
            } else if (in_slot.empty()) {
                in_slot = cursor_item_;
                in_slot.count = 1;
                --cursor_item_.count;
                if (cursor_item_.count == 0) {
                    cursor_item_ = item::ItemStack::air();
                }
            }
        }
        inventory_.set_slot(idx, in_slot);
        send_slot(kEnchantWindowId, slot, in_slot);
        send_slot(0, static_cast<std::int16_t>(idx), in_slot);
    }
}

// EnchantItem (0x06)：byte windowId | byte button
bool Connection::handle_play_enchant_item(ByteSpan payload) {
    ByteReader reader{payload};
    auto window_id = reader.u8();
    auto button = reader.u8();
    if (!window_id || !button) {
        return false;
    }
    if (!enchant_open_ || *window_id != kEnchantWindowId) {
        return true;
    }
    const bool creative = context_.game_mode == proto::game_mode::kCreative;
    if (!item::enchant::can_enchant(enchant_state_, *button, experience_level_, creative)) {
        return true;
    }
    auto result = item::enchant::apply_enchant(enchant_state_, *button, creative);
    if (!result.applied) {
        return true;
    }
    if (!creative) {
        // 扣青金石
        enchant_state_.lapis.count = static_cast<std::uint8_t>(
            enchant_state_.lapis.count - static_cast<std::uint8_t>(result.lapis_cost));
        if (enchant_state_.lapis.count == 0) {
            enchant_state_.lapis = item::ItemStack::air();
        }
        // onEnchant：扣等级，不足时清零
        experience_level_ -= result.level_cost;
        if (experience_level_ < 0) {
            experience_level_ = 0;
            experience_ = 0.0f;
            experience_total_ = 0;
        }
        ByteWriter exp;
        writers::write_set_experience(exp, experience_, experience_level_, experience_total_);
        send_packet(proto::play_cb::kSetExperience, exp.data());
    }
    // 附魔后台面物品已更新
    send_slot(kEnchantWindowId, 0, enchant_state_.item);
    send_slot(0, 0, enchant_state_.item);
    if (!creative) {
        send_slot(kEnchantWindowId, 1, enchant_state_.lapis);
        send_slot(0, 1, enchant_state_.lapis);
    }
    // 附魔台使用音效（BlockEnchantmentTable：音高 0.9 + rand*0.1）
    ByteWriter sound;
    writers::write_named_sound(sound, 172 /* block.enchantment_table.use */,
                               proto::sound_category::kBlocks,
                               static_cast<std::int32_t>(key_position(enchant_key_)[0]),
                               static_cast<std::int32_t>(key_position(enchant_key_)[1]),
                               static_cast<std::int32_t>(key_position(enchant_key_)[2]),
                               1.0f, 0.9f);
    send_packet(proto::play_cb::kSoundEffect, sound.data());
    // 附魔后重掷 xpSeed 并重算三档
    item::enchant::reroll_xp_seed(enchant_state_, rand());
    refresh_enchanting_table();
    send_enchanting_table_properties();
    return true;
}

}  // namespace cyane::net