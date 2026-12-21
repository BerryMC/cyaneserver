#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/core/bytes.hpp"
#include "cyane/world/mob_types.hpp"
#include "cyane/world/nbt.hpp"

namespace cyane::item {

// 1.12.2 网络 slot：short id | byte count | short damage | NBT（TAG_End=无，否则为完整 NBT 树）。
// ItemStack 本身只保存 id/count/damage；附加数据放在共享的 ItemExtra 里
// （shared_ptr，拷贝只加引用计数，不让 27/45 格的容器数组变重）。
// ItemExtra.tag 就是 vanilla ItemStack.stackTagCompound（完整 NBTTagCompound）；
// enchants 是 tag.ench 的类型化视图：读入 / setTagCompound 时从 tag 解析，
// 写出 / 堆叠比较时把视图折叠回 tag（外部直接改 enchants 仍然生效）。
// 刷怪蛋的 EntityTag.id 翻译成 damage（1.12.2 的创造栏蛋 damage=0、实体类型只在 NBT 里），
// 写出时按 damage 反向重建 EntityTag。
struct EnchantedEntry {
    std::int8_t id{0};
    std::int8_t level{1};
};

struct ItemExtra {
    std::vector<EnchantedEntry> enchants;
    world::nbt::Value tag{world::nbt::Tag::compound, world::nbt::Compound{}};

    [[nodiscard]] bool empty() const noexcept { return enchants.empty() && tag_empty(); }

    // tag 是否为不含任何字段的 compound（vanilla 侧对应"标签存在但为空"）
    [[nodiscard]] bool tag_empty() const noexcept {
        const auto* fields = tag.get_if<world::nbt::Compound>();
        return fields == nullptr || fields->empty();
    }
};

// ---- NBT 深度相等（NBTBase.equals 家族）----
// 类型 id 必须一致；compound 比较键集合（顺序无关），list 比较 tagType + 逐元素（顺序敏感），
// 标量与数组逐值比较。
template <typename T>
[[nodiscard]] bool same_alternative(const world::nbt::Value& lhs, const world::nbt::Value& rhs) noexcept {
    const auto* a = lhs.get_if<T>();
    const auto* b = rhs.get_if<T>();
    return a != nullptr && b != nullptr && *a == *b;
}

[[nodiscard]] inline bool nbt_deep_equal(const world::nbt::Value& lhs, const world::nbt::Value& rhs) noexcept {
    if (lhs.type != rhs.type) {
        return false;
    }
    switch (lhs.type) {
        case world::nbt::Tag::end:
            return true;
        case world::nbt::Tag::i8:
            return same_alternative<std::int8_t>(lhs, rhs);
        case world::nbt::Tag::i16:
            return same_alternative<std::int16_t>(lhs, rhs);
        case world::nbt::Tag::i32:
            return same_alternative<std::int32_t>(lhs, rhs);
        case world::nbt::Tag::i64:
            return same_alternative<std::int64_t>(lhs, rhs);
        case world::nbt::Tag::f32:
            return same_alternative<float>(lhs, rhs);
        case world::nbt::Tag::f64:
            return same_alternative<double>(lhs, rhs);
        case world::nbt::Tag::byte_array:
            return same_alternative<Bytes>(lhs, rhs);
        case world::nbt::Tag::string:
            return same_alternative<std::string>(lhs, rhs);
        case world::nbt::Tag::i32_array:
            return same_alternative<std::vector<std::int32_t>>(lhs, rhs);
        case world::nbt::Tag::i64_array:
            return same_alternative<std::vector<std::int64_t>>(lhs, rhs);
        case world::nbt::Tag::list: {
            const auto* a = lhs.get_if<world::nbt::List>();
            const auto* b = rhs.get_if<world::nbt::List>();
            if (a == nullptr || b == nullptr || a->size() != b->size()) {
                return false;
            }
            // NBTTagList.equals 还要求 tagType 相同（空列表读写时 tagType 都是 0）
            const auto type_a = a->empty() ? world::nbt::Tag::end : a->front().type;
            const auto type_b = b->empty() ? world::nbt::Tag::end : b->front().type;
            if (type_a != type_b) {
                return false;
            }
            for (std::size_t i = 0; i < a->size(); ++i) {
                if (!nbt_deep_equal((*a)[i], (*b)[i])) {
                    return false;
                }
            }
            return true;
        }
        case world::nbt::Tag::compound: {
            const auto* a = lhs.get_if<world::nbt::Compound>();
            const auto* b = rhs.get_if<world::nbt::Compound>();
            if (a == nullptr || b == nullptr || a->size() != b->size()) {
                return false;
            }
            for (const auto& [name, value] : *a) {
                const auto* other = rhs.find(name);
                if (other == nullptr || !nbt_deep_equal(value, *other)) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}

// ItemStack.getEnchantmentTagList + EnchantmentHelper.getEnchantments：
// ench 必须是 TAG_List，元素取 id / lvl 两个 short；缺字段或类型不符的条目跳过
[[nodiscard]] inline std::vector<EnchantedEntry> parse_enchants(const world::nbt::Value& tag) {
    std::vector<EnchantedEntry> entries;
    const auto* ench = tag.find("ench");
    if (ench == nullptr || !ench->is(world::nbt::Tag::list)) {
        return entries;
    }
    const auto* list = ench->get_if<world::nbt::List>();
    if (list == nullptr) {
        return entries;
    }
    entries.reserve(list->size());
    for (const auto& element : *list) {
        const auto* entry_id = element.find("id");
        const auto* entry_level = element.find("lvl");
        if (entry_id == nullptr || entry_level == nullptr) {
            continue;
        }
        const auto* value = entry_id->get_if<std::int16_t>();
        if (value == nullptr) {
            continue;
        }
        const auto* level = entry_level->get_if<std::int16_t>();
        entries.push_back(EnchantedEntry{static_cast<std::int8_t>(*value),
                                         static_cast<std::int8_t>(level == nullptr ? 1 : *level)});
    }
    return entries;
}

// 把类型化视图写回 tag 的 ench 列表（vanilla 写的正是 id / lvl 两个 short）
inline void apply_enchants_to_tag(world::nbt::Value& tag, const std::vector<EnchantedEntry>& enchants) {
    world::nbt::List list;
    list.reserve(enchants.size());
    for (const auto& entry : enchants) {
        auto element = world::nbt::make_compound({});
        element.set("id", world::nbt::make_i16(entry.id));
        element.set("lvl", world::nbt::make_i16(entry.level));
        list.push_back(std::move(element));
    }
    tag.set("ench", world::nbt::make_list(std::move(list)));
}

// 写出 / 比较用的有效标签：视图非空时以视图为准覆盖 tag 的 ench
[[nodiscard]] inline world::nbt::Value effective_tag(const ItemExtra& extra) {
    if (extra.enchants.empty()) {
        return extra.tag;
    }
    auto tag = extra.tag;
    apply_enchants_to_tag(tag, extra.enchants);
    return tag;
}

struct ItemStack {
    std::int16_t id{-1};
    std::uint8_t count{0};
    std::int16_t damage{0};
    std::shared_ptr<const ItemExtra> extra{};

    [[nodiscard]] bool empty() const noexcept { return id < 0 || count == 0; }

    [[nodiscard]] static ItemStack air() noexcept { return {}; }

    // 两个堆叠可否合并：非空、同 id 同 damage，且 NBT 完全相等
    // （vanilla ItemStack.areItemStackTagsEqual：一方无标签一方有 → false；
    //   否则 NBTTagCompound.equals 深度比较——附魔相同但其它 NBT 不同也不能堆叠）
    [[nodiscard]] bool stacks_with(const ItemStack& other) const noexcept {
        if (empty() || other.empty() || id != other.id || damage != other.damage) {
            return false;
        }
        const auto* a = extra.get();
        const auto* b = other.extra.get();
        if (a == b) {
            return true;
        }
        if ((a == nullptr) != (b == nullptr)) {
            return false;
        }
        if (a == nullptr) {
            return true;
        }
        if (a->enchants.empty() && b->enchants.empty()) {
            return nbt_deep_equal(a->tag, b->tag);
        }
        return nbt_deep_equal(effective_tag(*a), effective_tag(*b));
    }

    // NMS ItemStack.matches 语义：按物品类型（id+damage）比较，不含数量——游标校验用
    [[nodiscard]] bool matches_type(const ItemStack& other) const noexcept {
        return id == other.id && damage == other.damage;
    }
};

// 1.12.2 绝大多数物品堆叠上限 64（工具/盔甲等为 1，本阶段统一按 64 近似）
inline constexpr std::uint8_t kMaxStack = 64;

inline constexpr std::int16_t kSpawnEggItem = 383;
inline constexpr std::int16_t kEnchantedBookItem = 403;

// ItemStack.getTagCompound：没有标签时返回 nullptr（vanilla 返回 null）
[[nodiscard]] inline const world::nbt::Value* tag_compound(const ItemStack& stack) noexcept {
    return stack.extra == nullptr ? nullptr : &stack.extra->tag;
}

// ItemStack.setTagCompound：写时复制，并从新标签重建 enchants 视图
inline void set_tag_compound(ItemStack& stack, world::nbt::Value tag) {
    auto payload = stack.extra != nullptr ? std::make_shared<ItemExtra>(*stack.extra)
                                          : std::make_shared<ItemExtra>();
    payload->tag = std::move(tag);
    payload->enchants = parse_enchants(payload->tag);
    stack.extra = std::move(payload);
}

// ItemStack.addEnchantment：同 id 覆盖等级，否则追加；NBT 的 ench 列表同步重写。放在共享载荷里，写时复制。
inline void append_enchantment(ItemStack& stack, std::int8_t id, std::int8_t level) {
    auto payload = stack.extra != nullptr ? std::make_shared<ItemExtra>(*stack.extra)
                                          : std::make_shared<ItemExtra>();
    for (auto& entry : payload->enchants) {
        if (entry.id == id) {
            entry.level = level;
            apply_enchants_to_tag(payload->tag, payload->enchants);
            stack.extra = std::move(payload);
            return;
        }
    }
    payload->enchants.push_back(EnchantedEntry{id, level});
    apply_enchants_to_tag(payload->tag, payload->enchants);
    stack.extra = std::move(payload);
}

// PacketBuffer.writeItemStack：id / count / damage 后跟 writeCompoundTag(getNBTShareTag(stack))——
// 标签为 null 写单字节 TAG_End，否则 CompressedStreamTools.write（根 compound、根名为空）。
// Item.getShareTag() 默认 true 且 getNBTShareTag 就是 getTagCompound()，所以这里写完整标签。
inline void write_slot(ByteWriter& out, const ItemStack& item) {
    if (item.empty()) {
        out.i16(-1);
        return;
    }
    out.i16(item.id);
    out.u8(item.count);
    out.i16(item.damage);

    std::optional<world::MobType> species;
    if (item.id == kSpawnEggItem) {
        species = world::mob_type(item.damage);
    }
    // 附魔视图非空（要把 ench 折叠进标签）或刷怪蛋要重建 EntityTag.id 时才需要可变副本，
    // 其余情况直接序列化 extra->tag，零拷贝
    world::nbt::Value owned;
    const world::nbt::Value* tag = item.extra == nullptr ? nullptr : &item.extra->tag;
    const bool fold_enchants = item.extra != nullptr && !item.extra->enchants.empty();
    if (fold_enchants || (species.has_value() && tag != nullptr)) {
        owned = fold_enchants ? effective_tag(*item.extra) : *tag;
        tag = &owned;
    }
    if (species.has_value()) {
        // 刷怪蛋写出：按 damage 重建 EntityTag.id（客户端渲染蛋壳斑点与放置语义都依赖它），
        // 标签里的其它字段原样保留
        if (tag == nullptr) {
            owned = world::nbt::Value{world::nbt::Tag::compound, world::nbt::Compound{}};
            tag = &owned;
        }
        if (owned.get_if<world::nbt::Compound>() == nullptr) {
            owned = world::nbt::Value{world::nbt::Tag::compound, world::nbt::Compound{}};  // 标签必须是 compound
        }
        auto* entity_tag = owned.find_mut("EntityTag");
        if (entity_tag == nullptr || !entity_tag->is(world::nbt::Tag::compound)) {
            owned.set("EntityTag", world::nbt::make_compound({}));
            entity_tag = owned.find_mut("EntityTag");
        }
        entity_tag->set("id", world::nbt::make_string(std::string{species->nbt_id}));
    }
    if (tag == nullptr) {
        out.u8(0);  // NBT：TAG_End，无标签
        return;
    }
    if (const auto bytes = world::nbt::serialize("", *tag); bytes.has_value()) {
        out.bytes(ByteSpan{*bytes});
    } else {
        out.u8(0);
    }
}

// PacketBuffer.readItemStack：读 short id（<0 即空）、byte count、short damage，
// 再 readCompoundTag——首字节为 0 即无标签，否则回退并解析整棵命名 NBT 树。
// 解析失败返回 nullopt 交由上层断连（NBT 声称存在却损坏 = 流已不可信）。
[[nodiscard]] inline std::optional<ItemStack> read_slot(ByteReader& in) {
    auto id = in.i16();
    if (!id) {
        return std::nullopt;
    }
    if (*id < 0) {
        return ItemStack::air();
    }
    auto count = in.u8();
    auto damage = in.i16();
    if (!count || !damage || in.remaining() < 1) {
        return std::nullopt;
    }
    std::int16_t effective_damage = *damage;
    std::shared_ptr<const ItemExtra> extra{};
    // tag 字节只窥视不消耗：解析器需要完整的 NBT 树（含根 tag）
    const auto nbt_tag = std::to_integer<std::uint8_t>(in.rest().front());
    if (nbt_tag == 0) {
        in.skip(1);  // TAG_End：无 NBT
    } else {
        auto parsed = world::nbt::parse_with_size(in.rest());
        if (!parsed) {
            return std::nullopt;
        }
        in.skip(parsed->second);
        auto payload = std::make_shared<ItemExtra>();
        payload->tag = std::move(parsed->first);   // readNBTShareTag → setTagCompound：整棵树原样保留
        payload->enchants = parse_enchants(payload->tag);
        // 刷怪蛋：1.12.2 实体类型在 EntityTag.id（damage 常为 0），翻译成 damage 供下游使用
        if (*id == kSpawnEggItem) {
            if (const auto* entity_tag = payload->tag.find("EntityTag"); entity_tag != nullptr) {
                if (const auto* egg_id = entity_tag->find("id"); egg_id != nullptr) {
                    if (const auto text = egg_id->text(); text.has_value()) {
                        if (const auto type = world::mob_type_from_nbt(*text)) {
                            effective_damage = static_cast<std::int16_t>(*type);
                        }
                    }
                }
            }
        }
        extra = std::move(payload);
    }
    ItemStack stack{*id, *count, effective_damage, std::move(extra)};
    return stack;
}

}
