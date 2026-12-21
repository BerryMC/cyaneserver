#include "cyane/net/connection.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "connection_detail.hpp"
#include "cyane/item/potion.hpp"
#include "cyane/net/brewing_store.hpp"
#include "cyane/proto/json.hpp"

// 原版来源（1.12.2）：
//   inventory/Container.java              slotClick（QUICK_CRAFT/PICKUP/QUICK_MOVE/SWAP/CLONE/THROW/
//                                         PICKUP_ALL）+ mergeItemStack + canAddItemToSlot + computeStackSize
//   inventory/ContainerBrewingStand.java  槽位（0..2 药水 / 3 材料 / 4 燃料）+ transferStackInSlot
//   tileentity/TileEntityBrewingStand.java getField(0)=brewTime getField(1)=fuel
namespace cyane::net::brewing {

namespace {

using item::ItemStack;

// 窗口槽 → 玩家背包槽（5..31 主背包 = 玩家 9..35，32..40 热区栏 = 玩家 36..44）
[[nodiscard]] std::size_t window_to_player_slot(std::int16_t win_slot) noexcept {
    return detail::container_window_to_player_slot(win_slot, kStandSlots);
}

void send_slot(const Host& host, std::int8_t window_id, std::int16_t slot, const ItemStack& stack) {
    ByteWriter fields;
    fields.u8(static_cast<std::uint8_t>(window_id));
    fields.i16(slot);
    item::potion::write_slot(fields, stack);
    host.conn.send_packet(proto::play_cb::kSetSlot, fields.data());
}

void send_property(const Host& host, std::int16_t property, std::int16_t value) {
    ByteWriter fields;
    fields.u8(kWindowId);
    fields.i16(property);
    fields.i16(value);
    host.conn.send_packet(proto::play_cb::kWindowProperty, fields.data());
}

[[nodiscard]] ItemStack at(const Session& session, const Host& host, std::int16_t slot) {
    if (slot < kStandSlots) {
        return host.store == nullptr
                   ? ItemStack::air()
                   : host.store->slot(session.key, static_cast<std::size_t>(slot));
    }
    return host.inventory.slot(window_to_player_slot(slot));
}

void put(const Session& session, const Host& host, std::int16_t slot, const ItemStack& stack) {
    if (slot < kStandSlots) {
        if (host.store != nullptr) {
            host.store->set_slot(session.key, static_cast<std::size_t>(slot), stack);
        }
        return;
    }
    host.inventory.set_slot(window_to_player_slot(slot), stack);
}

// Slot.isItemValid：药水槽只收药水/玻璃瓶，材料槽只收试剂，燃料槽只收烈焰粉
[[nodiscard]] bool slot_accepts(std::int16_t slot, const ItemStack& stack) noexcept {
    if (slot >= kStandSlots) {
        return true;
    }
    if (stack.empty()) {
        return false;
    }
    switch (slot) {
        case 0:
        case 1:
        case 2: return item::potion::can_hold_potion(stack.id);
        case 3: return item::potion::is_reagent(stack);
        default: return stack.id == item::potion::kBlazePowderItem;
    }
}

// Slot.getItemStackLimit：药水槽 1（ContainerBrewingStand.Potion），其余 64
[[nodiscard]] int slot_stack_limit(std::int16_t slot) noexcept {
    return slot >= 0 && slot < static_cast<std::int16_t>(BrewingState::kBottleSlots)
               ? 1
               : static_cast<int>(item::kMaxStack);
}

// Container.canAddItemToSlot
[[nodiscard]] bool can_add_item_to_slot(const Session& session, const Host& host, std::int16_t slot,
                                        const ItemStack& stack, bool size_matters) {
    const auto existing = at(session, host, slot);
    if (existing.empty()) {
        return true;
    }
    if (!existing.stacks_with(stack)) {
        return false;
    }
    const int extra = size_matters ? 0 : static_cast<int>(stack.count);
    return static_cast<int>(existing.count) + extra <=
           static_cast<int>(item::potion::max_stack_size(stack.id));
}

// Container.computeStackSize（slotStackSize 形参在原版里未使用）
void compute_stack_size(std::size_t slot_count, std::int32_t drag_mode, ItemStack& stack) noexcept {
    switch (drag_mode) {
        case 0:
            stack.count = static_cast<std::uint8_t>(
                static_cast<std::int32_t>(static_cast<float>(stack.count) /
                                          static_cast<float>(std::max<std::size_t>(slot_count, 1))));
            break;
        case 1: stack.count = 1; break;
        default: stack.count = item::potion::max_stack_size(stack.id); break;
    }
}

// Container.mergeItemStack：先叠同类（上限 = min(槽上限, 物品上限)），再填第一个空槽
[[nodiscard]] bool merge_item_stack(const Session& session, const Host& host, ItemStack& moving,
                                    std::int16_t begin, std::int16_t end, bool reverse) {
    bool moved = false;
    const auto step = reverse ? std::int16_t{-1} : std::int16_t{1};
    const auto past = reverse ? static_cast<std::int16_t>(begin - 1) : end;
    const auto in_range = [&](std::int16_t index) {
        return reverse ? index >= begin : index < end;
    };
    const auto advance = [&](std::int16_t& index) {
        index = static_cast<std::int16_t>(index + step);
    };

    // ItemStack.isStackable()：物品上限 > 1
    if (item::potion::max_stack_size(moving.id) > 1) {
        auto index = reverse ? static_cast<std::int16_t>(end - 1) : begin;
        while (!moving.empty() && index != past && in_range(index)) {
            const auto existing = at(session, host, index);
            if (!existing.empty() && existing.stacks_with(moving)) {
                const int total = static_cast<int>(existing.count) + static_cast<int>(moving.count);
                const int limit = std::min(slot_stack_limit(index),
                                           static_cast<int>(item::potion::max_stack_size(moving.id)));
                if (total <= limit) {
                    moving = ItemStack::air();
                    auto merged = existing;
                    merged.count = static_cast<std::uint8_t>(total);
                    put(session, host, index, merged);
                    moved = true;
                } else if (static_cast<int>(existing.count) < limit) {
                    const auto take = static_cast<std::uint8_t>(limit - static_cast<int>(existing.count));
                    moving.count = static_cast<std::uint8_t>(moving.count - take);
                    auto merged = existing;
                    merged.count = static_cast<std::uint8_t>(limit);
                    put(session, host, index, merged);
                    moved = true;
                }
            }
            advance(index);
        }
    }

    if (!moving.empty()) {
        auto index = reverse ? static_cast<std::int16_t>(end - 1) : begin;
        while (index != past && in_range(index)) {
            if (at(session, host, index).empty() && slot_accepts(index, moving)) {
                put(session, host, index, moving);
                moving = ItemStack::air();
                moved = true;
                break;
            }
            advance(index);
        }
    }
    return moved;
}

// ContainerBrewingStand.transferStackInSlot：搬动成功返回原堆叠副本，否则返回空
[[nodiscard]] ItemStack transfer_stack_in_slot(const Session& session, const Host& host,
                                               std::int16_t slot) {
    const auto original = at(session, host, slot);
    if (original.empty()) {
        return ItemStack::air();
    }
    auto moving = original;
    bool moved = false;
    const auto ingredient_slot = static_cast<std::int16_t>(BrewingState::kIngredientSlot);
    const auto fuel_slot = static_cast<std::int16_t>(BrewingState::kFuelSlot);
    const auto bottle_begin = std::int16_t{0};
    const auto bottle_end = static_cast<std::int16_t>(BrewingState::kBottleSlots);
    const auto hotbar_begin = static_cast<std::int16_t>(kStandSlots + 27);
    if (slot >= kStandSlots) {
        if (slot_accepts(ingredient_slot, moving)) {
            moved = merge_item_stack(session, host, moving, ingredient_slot,
                                     static_cast<std::int16_t>(ingredient_slot + 1), false);
        } else if (item::potion::can_hold_potion(moving.id) && moving.count == 1) {
            moved = merge_item_stack(session, host, moving, bottle_begin, bottle_end, false);
        } else if (moving.id == item::potion::kBlazePowderItem) {
            moved = merge_item_stack(session, host, moving, fuel_slot,
                                     static_cast<std::int16_t>(fuel_slot + 1), false);
        } else if (slot < hotbar_begin) {
            moved = merge_item_stack(session, host, moving, hotbar_begin, kWindowSlots, false);
        } else if (slot < kWindowSlots) {
            moved = merge_item_stack(session, host, moving, kStandSlots, hotbar_begin, false);
        } else {
            moved = merge_item_stack(session, host, moving, kStandSlots, kWindowSlots, false);
        }
    } else {
        moved = merge_item_stack(session, host, moving, kStandSlots, kWindowSlots, true);
    }
    put(session, host, slot, moving);
    return moved ? original : ItemStack::air();
}

// 取出 amount 个（Container.Slot.decrStackSize）
[[nodiscard]] ItemStack decr_stack_size(const Session& session, const Host& host, std::int16_t slot,
                                        std::uint8_t amount) {
    auto in_slot = at(session, host, slot);
    if (in_slot.empty()) {
        return ItemStack::air();
    }
    const auto take = static_cast<std::uint8_t>(std::min<int>(amount, in_slot.count));
    auto taken = in_slot;
    taken.count = take;
    in_slot.count = static_cast<std::uint8_t>(in_slot.count - take);
    put(session, host, slot, in_slot.count == 0 ? ItemStack::air() : in_slot);
    return taken;
}

void drop_item(const Host& host, const ItemStack& stack) {
    if (!stack.empty() && host.drop) {
        host.drop(stack);
    }
}

}  // namespace

void open(Session& session, const Host& host, std::int64_t key) {
    if (host.store == nullptr) {
        return;
    }
    if (!host.store->exists(key)) {
        host.store->ensure(key);
    }
    session.key = key;
    session.open = true;
    session.drag.reset();

    // OpenWindow (0x13)：byte windowId | string windowType | chat title | ubyte slotCount
    // （slotCount = TileEntityBrewingStand.getSizeInventory() = 5，客户端自建 41 槽容器）
    ByteWriter open_packet;
    open_packet.u8(kWindowId);
    open_packet.string(kWindowType);
    open_packet.string(proto::chat_text("Brewing Stand"));
    open_packet.u8(static_cast<std::uint8_t>(kStandSlots));
    host.conn.send_packet(proto::play_cb::kOpenWindow, open_packet.data());
    send_all(session, host);
}

void send_all(Session& session, const Host& host) {
    if (!session.open || host.store == nullptr) {
        return;
    }
    const auto state = host.store->snapshot(session.key);
    session.last_slots = state.slots;
    session.last_brew_time = state.brew_time;
    session.last_fuel = state.fuel;

    ByteWriter items;
    items.u8(kWindowId);
    items.i16(kWindowSlots);
    for (std::int16_t i = 0; i < kStandSlots; ++i) {
        item::potion::write_slot(items, state.slots[static_cast<std::size_t>(i)]);
    }
    for (std::int16_t i = kStandSlots; i < kWindowSlots; ++i) {
        item::potion::write_slot(items, host.inventory.slot(window_to_player_slot(i)));
    }
    host.conn.send_packet(proto::play_cb::kWindowItems, items.data());
    send_property(host, kPropBrewTime, static_cast<std::int16_t>(state.brew_time));
    send_property(host, kPropFuel, static_cast<std::int16_t>(state.fuel));
    send_slot(host, -1, -1, host.cursor);
}

void sync_progress(Session& session, const Host& host) {
    if (!session.open || host.store == nullptr) {
        return;
    }
    const auto state = host.store->snapshot(session.key);
    if (state.brew_time != session.last_brew_time) {
        session.last_brew_time = state.brew_time;
        send_property(host, kPropBrewTime, static_cast<std::int16_t>(state.brew_time));
    }
    if (state.fuel != session.last_fuel) {
        session.last_fuel = state.fuel;
        send_property(host, kPropFuel, static_cast<std::int16_t>(state.fuel));
    }
    // 酿造完成会改写药水槽与材料槽：已开窗的客户端需要 SetSlot 才看得见
    for (std::int16_t i = 0; i < kStandSlots; ++i) {
        const auto index = static_cast<std::size_t>(i);
        const auto& current = state.slots[index];
        const auto& last = session.last_slots[index];
        if (current.id != last.id || current.count != last.count || current.damage != last.damage) {
            session.last_slots[index] = current;
            send_slot(host, static_cast<std::int8_t>(kWindowId), i, current);
        }
    }
}

item::ItemStack apply_click(Session& session, const Host& host, std::int16_t slot, std::uint8_t button,
                            std::int32_t mode, const item::ItemStack& clicked) {
    ItemStack expected;
    if (host.store == nullptr || !session.open) {
        return expected;
    }
    if (!host.store->exists(session.key)) {
        host.store->ensure(session.key);
    }
    auto& cursor = host.cursor;
    auto& drag = session.drag;
    const auto drag_type = static_cast<std::int8_t>(button);

    // 创造模式：光标为空且点了窗口外时采信客户端声明（与箱子窗口一致）
    if (host.creative && cursor.empty() && !clicked.empty() && mode == click_type::kPickup &&
        slot == -999) {
        cursor = clicked;
    }

    if (mode == click_type::kQuickCraft) {
        const std::int32_t previous = drag.event;
        drag.event = drag_event_of(drag_type);
        if ((previous != 1 || drag.event != 2) && previous != drag.event) {
            drag.reset();
        } else if (cursor.empty()) {
            drag.reset();
        } else if (drag.event == 0) {
            drag.mode = drag_mode_of(drag_type);
            if (drag.mode == 0 || drag.mode == 1 || (drag.mode == 2 && host.creative)) {
                drag.event = 1;
                drag.slots.clear();
            } else {
                drag.reset();
            }
        } else if (drag.event == 1) {
            if (slot >= 0 && slot < kWindowSlots &&
                can_add_item_to_slot(session, host, slot, cursor, true) &&
                slot_accepts(slot, cursor) &&
                (drag.mode == 2 || static_cast<int>(cursor.count) >
                                       static_cast<int>(drag.slots.size()))) {
                if (std::ranges::find(drag.slots, slot) == drag.slots.end()) {
                    drag.slots.push_back(slot);
                }
            }
        } else if (drag.event == 2) {
            if (!drag.slots.empty()) {
                const auto template_stack = cursor;
                int remaining = static_cast<int>(cursor.count);
                for (const auto target : drag.slots) {
                    if (target < 0 || target >= kWindowSlots) {
                        continue;
                    }
                    if (!can_add_item_to_slot(session, host, target, cursor, true) ||
                        !slot_accepts(target, cursor)) {
                        continue;
                    }
                    if (drag.mode != 2 && static_cast<int>(cursor.count) <
                                              static_cast<int>(drag.slots.size())) {
                        continue;
                    }
                    auto place = template_stack;
                    const auto existing = at(session, host, target);
                    const int existing_count = existing.empty() ? 0 : static_cast<int>(existing.count);
                    compute_stack_size(drag.slots.size(), drag.mode, place);
                    const int limit = std::min(static_cast<int>(item::potion::max_stack_size(place.id)),
                                               slot_stack_limit(target));
                    if (static_cast<int>(place.count) > limit) {
                        place.count = static_cast<std::uint8_t>(limit);
                    }
                    remaining -= static_cast<int>(place.count) - existing_count;
                    put(session, host, target, place);
                }
                auto left = template_stack;
                left.count = static_cast<std::uint8_t>(std::max(0, remaining));
                cursor = left.empty() ? ItemStack::air() : left;
            }
            drag.reset();
        } else {
            drag.reset();
        }
        send_all(session, host);
        return expected;
    }
    if (drag.active()) {
        drag.reset();
    }

    if ((mode == click_type::kPickup || mode == click_type::kQuickMove) && (button == 0 || button == 1)) {
        if (slot == -999) {
            if (!cursor.empty()) {
                if (button == 0) {
                    drop_item(host, cursor);
                    cursor = ItemStack::air();
                } else {
                    auto one = cursor;
                    one.count = 1;
                    cursor.count = static_cast<std::uint8_t>(cursor.count - 1);
                    if (cursor.count == 0) {
                        cursor = ItemStack::air();
                    }
                    drop_item(host, one);
                }
            }
            send_all(session, host);
            return expected;
        }
        if (slot < 0 || slot >= kWindowSlots) {
            send_all(session, host);
            return expected;
        }
        if (mode == click_type::kQuickMove) {
            // 原版循环：反复 transferStackInSlot 直到返回值与槽内物品不再同种
            for (auto moved = transfer_stack_in_slot(session, host, slot);
                 !moved.empty() && at(session, host, slot).matches_type(moved);
                 moved = transfer_stack_in_slot(session, host, slot)) {
                expected = moved;
            }
            send_all(session, host);
            return expected;
        }

        auto in_slot = at(session, host, slot);
        if (!in_slot.empty()) {
            expected = in_slot;
        }
        if (in_slot.empty()) {
            if (!cursor.empty() && slot_accepts(slot, cursor)) {
                int amount = button == 0 ? static_cast<int>(cursor.count) : 1;
                amount = std::min(amount, slot_stack_limit(slot));
                auto placed = cursor;
                placed.count = static_cast<std::uint8_t>(amount);
                cursor.count = static_cast<std::uint8_t>(cursor.count - amount);
                if (cursor.count == 0) {
                    cursor = ItemStack::air();
                }
                put(session, host, slot, placed);
            }
        } else if (cursor.empty()) {
            const auto take = button == 0 ? in_slot.count
                                          : static_cast<std::uint8_t>((in_slot.count + 1) / 2);
            auto taken = in_slot;
            taken.count = take;
            in_slot.count = static_cast<std::uint8_t>(in_slot.count - take);
            cursor = taken;
            put(session, host, slot, in_slot.count == 0 ? ItemStack::air() : in_slot);
        } else if (slot_accepts(slot, cursor)) {
            if (in_slot.stacks_with(cursor)) {
                int amount = button == 0 ? static_cast<int>(cursor.count) : 1;
                amount = std::min(amount, slot_stack_limit(slot) - static_cast<int>(in_slot.count));
                amount = std::min(amount, static_cast<int>(item::potion::max_stack_size(cursor.id)) -
                                            static_cast<int>(in_slot.count));
                if (amount > 0) {
                    const auto moved_count = static_cast<std::uint8_t>(amount);
                    cursor.count = static_cast<std::uint8_t>(cursor.count - moved_count);
                    if (cursor.count == 0) {
                        cursor = ItemStack::air();
                    }
                    in_slot.count = static_cast<std::uint8_t>(in_slot.count + moved_count);
                    put(session, host, slot, in_slot);
                }
            } else if (static_cast<int>(cursor.count) <= slot_stack_limit(slot)) {
                put(session, host, slot, cursor);
                cursor = in_slot;
            }
        } else if (in_slot.stacks_with(cursor) &&
                   item::potion::max_stack_size(cursor.id) > 1) {
            // 槽不接受游标物品但两者同种可叠：把槽内物品吸进游标
            const int slot_count = static_cast<int>(in_slot.count);
            if (slot_count + static_cast<int>(cursor.count) <=
                static_cast<int>(item::potion::max_stack_size(cursor.id))) {
                cursor.count = static_cast<std::uint8_t>(cursor.count + slot_count);
                put(session, host, slot, ItemStack::air());
            }
        }
        send_all(session, host);
        return expected;
    }

    if (mode == click_type::kSwap && button < 9) {
        if (slot < 0 || slot >= kWindowSlots) {
            send_all(session, host);
            return expected;
        }
        // 数字键：与玩家热区栏（玩家背包 36..44）互换
        const auto hotbar_slot = static_cast<std::int16_t>(kWindowSlots - 9 + button);
        const auto hotbar_item = at(session, host, hotbar_slot);
        const auto in_slot = at(session, host, slot);
        if (!hotbar_item.empty() || !in_slot.empty()) {
            if (hotbar_item.empty()) {
                put(session, host, hotbar_slot, in_slot);
                put(session, host, slot, ItemStack::air());
            } else if (in_slot.empty()) {
                if (slot_accepts(slot, hotbar_item)) {
                    const int limit = slot_stack_limit(slot);
                    if (static_cast<int>(hotbar_item.count) > limit) {
                        auto placed = hotbar_item;
                        placed.count = static_cast<std::uint8_t>(limit);
                        auto rest = hotbar_item;
                        rest.count = static_cast<std::uint8_t>(hotbar_item.count - limit);
                        put(session, host, slot, placed);
                        put(session, host, hotbar_slot, rest);
                    } else {
                        put(session, host, slot, hotbar_item);
                        put(session, host, hotbar_slot, ItemStack::air());
                    }
                }
            } else if (slot_accepts(slot, hotbar_item)) {
                const int limit = slot_stack_limit(slot);
                if (static_cast<int>(hotbar_item.count) > limit) {
                    auto placed = hotbar_item;
                    placed.count = static_cast<std::uint8_t>(limit);
                    auto rest = hotbar_item;
                    rest.count = static_cast<std::uint8_t>(hotbar_item.count - limit);
                    put(session, host, slot, placed);
                    put(session, host, hotbar_slot, rest);
                    // 原版：addItemStackToInventory 返回"是否有放入"，false 时整叠丢出；
                    // 部分放入时原版不丢余量（余量丢失，属原版行为）
                    const bool added_anything = host.give && host.give(in_slot).count != in_slot.count;
                    if (!added_anything) {
                        drop_item(host, in_slot);
                    }
                } else {
                    put(session, host, slot, hotbar_item);
                    put(session, host, hotbar_slot, in_slot);
                }
            }
        }
        send_all(session, host);
        return expected;
    }

    if (mode == click_type::kClone && host.creative && cursor.empty() && slot >= 0 &&
        slot < kWindowSlots) {
        const auto in_slot = at(session, host, slot);
        if (!in_slot.empty()) {
            auto clone = in_slot;
            clone.count = item::potion::max_stack_size(in_slot.id);
            cursor = clone;
        }
        send_all(session, host);
        return expected;
    }

    if (mode == click_type::kThrow && cursor.empty() && slot >= 0 && slot < kWindowSlots) {
        const auto in_slot = at(session, host, slot);
        if (!in_slot.empty()) {
            const auto amount = button == 0 ? std::uint8_t{1} : in_slot.count;
            drop_item(host, decr_stack_size(session, host, slot, amount));
        }
        send_all(session, host);
        return expected;
    }

    if (mode == click_type::kPickupAll && slot >= 0 && slot < kWindowSlots) {
        // 原版要求被双击的槽本身是空的
        if (!cursor.empty() && at(session, host, slot).empty()) {
            const int first = button == 0 ? 0 : static_cast<int>(kWindowSlots) - 1;
            const int step = button == 0 ? 1 : -1;
            const int cursor_limit = static_cast<int>(item::potion::max_stack_size(cursor.id));
            for (int pass = 0; pass < 2; ++pass) {
                for (int index = first;
                     index >= 0 && index < static_cast<int>(kWindowSlots) &&
                     static_cast<int>(cursor.count) < cursor_limit;
                     index += step) {
                    const auto target = static_cast<std::int16_t>(index);
                    auto other = at(session, host, target);
                    if (other.empty() ||
                        !can_add_item_to_slot(session, host, target, cursor, true)) {
                        continue;
                    }
                    if (pass == 0 &&
                        static_cast<int>(other.count) ==
                            static_cast<int>(item::potion::max_stack_size(other.id))) {
                        continue;
                    }
                    const int take = std::min(cursor_limit - static_cast<int>(cursor.count),
                                              static_cast<int>(other.count));
                    other.count = static_cast<std::uint8_t>(other.count - take);
                    cursor.count = static_cast<std::uint8_t>(cursor.count + take);
                    put(session, host, target, other.count == 0 ? ItemStack::air() : other);
                }
            }
        }
        send_all(session, host);
        return expected;
    }

    send_all(session, host);
    return expected;
}

void close(Session& session, const Host& host) {
    if (!session.open) {
        return;
    }
    session.open = false;
    session.key = 0;
    session.drag.reset();
    if (host.cursor.empty()) {
        return;
    }
    // 原版 Container.onContainerClosed 直接丢出；本项目其它容器先退回背包再丢余量
    if (host.give) {
        drop_item(host, host.give(host.cursor));
    } else {
        drop_item(host, host.cursor);
    }
    host.cursor = ItemStack::air();
}

}  // namespace cyane::net::brewing
