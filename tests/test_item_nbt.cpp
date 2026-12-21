#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cyane/core/bytes.hpp"
#include "cyane/core/json_parse.hpp"
#include "cyane/item/item_names.hpp"
#include "cyane/item/item_stack.hpp"
#include "cyane/world/loot/loot_table.hpp"
#include "cyane/world/loot/loot_types.hpp"
#include "cyane/world/nbt.hpp"
#include "test_framework.hpp"

using namespace cyane;

namespace {

namespace nbt = cyane::world::nbt;

using world::nbt::Compound;
using world::nbt::List;
using world::nbt::Tag;
using world::nbt::Value;

// 沿路径取子标签（任一层缺失返回 nullptr，避免测试里的裸 -> 崩溃）
[[nodiscard]] const Value* path(const Value* root, std::initializer_list<std::string_view> keys) {
    const Value* current = root;
    for (const auto key : keys) {
        current = current == nullptr ? nullptr : current->find(key);
    }
    return current;
}

// 取标量：tag id 必须严格匹配（vanilla NBTBase.equals 按 id 区分，1 与 1L 不相等）
template <typename T>
[[nodiscard]] std::optional<T> scalar_of(const Value* value, Tag tag) {
    if (value == nullptr || !value->is(tag)) {
        return std::nullopt;
    }
    const auto* raw = value->get_if<T>();
    return raw == nullptr ? std::nullopt : std::optional<T>{*raw};
}

[[nodiscard]] std::optional<std::string_view> text_of(const Value* value) {
    if (value == nullptr || !value->is(Tag::string)) {
        return std::nullopt;
    }
    return value->text();
}

[[nodiscard]] const List* list_of(const Value* value) {
    if (value == nullptr || !value->is(Tag::list)) {
        return nullptr;
    }
    return value->get_if<List>();
}

[[nodiscard]] const Compound* compound_of(const Value* value) {
    if (value == nullptr || !value->is(Tag::compound)) {
        return nullptr;
    }
    return value->get_if<Compound>();
}

[[nodiscard]] Value make_display(std::string name) {
    auto display = nbt::make_compound({});
    display.set("Name", nbt::make_string(std::move(name)));
    return display;
}

[[nodiscard]] item::ItemStack with_tag(Value tag, std::int16_t id = 276) {
    auto extra = std::make_shared<item::ItemExtra>();
    extra->tag = std::move(tag);
    return item::ItemStack{id, 1, 0, std::move(extra)};
}

}  // namespace

// 任意 NBT（多层嵌套 compound / list / 三种数组 / 各标量类型）随 slot 网络往返
CYANE_TEST(item_nbt_arbitrary_payload_survives_network_roundtrip) {
    auto tag = nbt::make_compound({});
    tag.set("display", make_display("\xC2\xA7" "bExcalibur"));

    auto page = nbt::make_compound({});
    page.set("text", nbt::make_string("page 1"));
    auto meta = nbt::make_compound({});
    meta.set("depth", nbt::make_i32(3));
    page.set("meta", std::move(meta));
    tag.set("pages", nbt::make_list(List{std::move(page)}));

    tag.set("ints", nbt::make_int_array({std::int32_t{1}, std::int32_t{-2}, std::int32_t{3}}));
    tag.set("longs", nbt::make_long_array({std::int64_t{1} << 40, std::int64_t{-5}}));
    tag.set("bytes",
            nbt::make_byte_array(Bytes{static_cast<std::byte>(0x01), static_cast<std::byte>(0xFF)}));
    tag.set("ratio", nbt::make_f64(0.5));
    tag.set("small", nbt::make_f32(1.5f));
    tag.set("count", nbt::make_i16(std::int16_t{300}));
    tag.set("big", nbt::make_i64(std::int64_t{1} << 40));
    tag.set("flag", nbt::make_i8(std::int8_t{1}));
    tag.set("empty_list", nbt::make_list({}));
    tag.set("empty_compound", nbt::make_compound({}));
    tag.set("strings", nbt::make_list(List{nbt::make_string("a"), nbt::make_string("b")}));

    const auto original = with_tag(std::move(tag));

    ByteWriter out;
    item::write_slot(out, original);
    ByteReader in{out.data()};
    const auto decoded = item::read_slot(in);
    CYANE_CHECK(decoded.has_value());
    CYANE_CHECK(in.empty());  // NBT 被精确跳过，流不脱节
    if (!decoded || decoded->extra == nullptr || original.extra == nullptr) return;
    CYANE_CHECK_EQ(decoded->id, std::int16_t{276});
    CYANE_CHECK_EQ(decoded->count, std::uint8_t{1});
    CYANE_CHECK(item::nbt_deep_equal(decoded->extra->tag, original.extra->tag));

    const auto& round_tripped = decoded->extra->tag;
    CYANE_CHECK(text_of(path(&round_tripped, {"display", "Name"})) == "\xC2\xA7" "bExcalibur");
    const auto* pages = list_of(round_tripped.find("pages"));
    CYANE_CHECK(pages != nullptr && pages->size() == 1);
    if (pages != nullptr && pages->size() == 1) {
        CYANE_CHECK(text_of((*pages)[0].find("text")) == "page 1");
        CYANE_CHECK(scalar_of<std::int32_t>(path(&(*pages)[0], {"meta", "depth"}), Tag::i32) ==
                    std::int32_t{3});
    }
    const auto* ints = round_tripped.find("ints");
    CYANE_CHECK(ints != nullptr && ints->is(Tag::i32_array));
    if (const auto* values = ints == nullptr ? nullptr : ints->get_if<std::vector<std::int32_t>>();
        values != nullptr) {
        CYANE_CHECK_EQ(values->size(), std::size_t{3});
        CYANE_CHECK_EQ((*values)[1], std::int32_t{-2});
    }
    const auto* longs = round_tripped.find("longs");
    CYANE_CHECK(longs != nullptr && longs->is(Tag::i64_array));
    if (const auto* values = longs == nullptr ? nullptr : longs->get_if<std::vector<std::int64_t>>();
        values != nullptr) {
        CYANE_CHECK_EQ(values->size(), std::size_t{2});
        CYANE_CHECK_EQ((*values)[0], std::int64_t{1} << 40);
    }
    const auto* bytes = round_tripped.find("bytes");
    CYANE_CHECK(bytes != nullptr && bytes->is(Tag::byte_array));
    if (const auto* values = bytes == nullptr ? nullptr : bytes->get_if<Bytes>(); values != nullptr) {
        CYANE_CHECK_EQ(values->size(), std::size_t{2});
        CYANE_CHECK_EQ(std::to_integer<int>((*values)[1]), 0xFF);
    }
    CYANE_CHECK(scalar_of<double>(round_tripped.find("ratio"), Tag::f64) == 0.5);
    CYANE_CHECK(scalar_of<float>(round_tripped.find("small"), Tag::f32) == 1.5f);
    CYANE_CHECK(scalar_of<std::int16_t>(round_tripped.find("count"), Tag::i16) == std::int16_t{300});
    CYANE_CHECK(scalar_of<std::int64_t>(round_tripped.find("big"), Tag::i64) == (std::int64_t{1} << 40));
    CYANE_CHECK(scalar_of<std::int8_t>(round_tripped.find("flag"), Tag::i8) == std::int8_t{1});
    const auto* empty_list = list_of(round_tripped.find("empty_list"));
    CYANE_CHECK(empty_list != nullptr && empty_list->empty());
    CYANE_CHECK(compound_of(round_tripped.find("empty_compound")) != nullptr);
    const auto* strings = list_of(round_tripped.find("strings"));
    CYANE_CHECK(strings != nullptr && strings->size() == 2);
    if (strings != nullptr && strings->size() == 2) {
        CYANE_CHECK(text_of(&(*strings)[1]) == "b");
    }
}

// stacks_with 走完整 NBT 深度比较（ItemStack.areItemStackTagsEqual → NBTTagCompound.equals）
CYANE_TEST(item_nbt_deep_equality_controls_stacking) {
    auto first = nbt::make_compound({});
    first.set("display", make_display("Sword"));
    first.set("Damage", nbt::make_i32(5));

    // 键序不同、内容相同：compound 比较键集合，顺序无关
    auto reordered = nbt::make_compound({});
    reordered.set("Damage", nbt::make_i32(5));
    reordered.set("display", make_display("Sword"));

    auto renamed = nbt::make_compound({});
    renamed.set("display", make_display("Axe"));
    renamed.set("Damage", nbt::make_i32(5));

    // 类型不同：1 与 1L 是两个不同的 NBTBase
    auto retyped = nbt::make_compound({});
    retyped.set("display", make_display("Sword"));
    retyped.set("Damage", nbt::make_i64(5));

    auto extra_key = nbt::make_compound({});
    extra_key.set("display", make_display("Sword"));
    extra_key.set("Damage", nbt::make_i32(5));
    extra_key.set("Unbreakable", nbt::make_i8(std::int8_t{1}));

    // list 顺序敏感（NBTTagList.equals 逐元素比较）
    auto list_a = nbt::make_compound({});
    list_a.set("Lore", nbt::make_list(List{nbt::make_string("a"), nbt::make_string("b")}));
    auto list_b = nbt::make_compound({});
    list_b.set("Lore", nbt::make_list(List{nbt::make_string("b"), nbt::make_string("a")}));

    const auto base = with_tag(std::move(first));
    CYANE_CHECK(base.stacks_with(with_tag(std::move(reordered))));
    CYANE_CHECK(!base.stacks_with(with_tag(std::move(renamed))));
    CYANE_CHECK(!base.stacks_with(with_tag(std::move(retyped))));
    CYANE_CHECK(!base.stacks_with(with_tag(std::move(extra_key))));
    CYANE_CHECK(!with_tag(std::move(list_a)).stacks_with(with_tag(std::move(list_b))));

    // 无标签 vs 空 compound：vanilla stackTagCompound == null 对 != null → 不等
    const item::ItemStack plain{276, 1, 0};
    CYANE_CHECK(!base.stacks_with(plain));
    CYANE_CHECK(!plain.stacks_with(base));
    CYANE_CHECK(plain.stacks_with(item::ItemStack{276, 1, 0}));
    CYANE_CHECK(with_tag(nbt::make_compound({})).stacks_with(with_tag(nbt::make_compound({}))));

    // id / damage 仍然优先，数量不影响堆叠
    CYANE_CHECK(!base.stacks_with(with_tag(nbt::make_compound({}), 277)));
    const item::ItemStack more{276, 5, 0, base.extra};
    CYANE_CHECK(more.stacks_with(base));
}

// 附魔视图与其它 NBT 共存：append_enchantment 同步 tag，setTagCompound 重建视图
CYANE_TEST(item_nbt_enchants_and_other_tags_coexist) {
    item::ItemStack stack{276, 1, 0};
    item::append_enchantment(stack, 16, 5);
    item::append_enchantment(stack, 34, 3);

    // append_enchantment 必须同时更新 tag 的 ench 列表
    const auto* current = item::tag_compound(stack);
    CYANE_CHECK(current != nullptr);
    const auto* ench = list_of(current == nullptr ? nullptr : current->find("ench"));
    CYANE_CHECK(ench != nullptr && ench->size() == 2);
    if (current == nullptr) return;

    // 再塞一个 display 进去（setTagCompound 会从新标签重建附魔视图）
    auto tag = *current;
    tag.set("display", make_display("Sharp"));
    item::set_tag_compound(stack, std::move(tag));
    CYANE_CHECK(stack.extra != nullptr);
    if (stack.extra == nullptr) return;
    CYANE_CHECK_EQ(stack.extra->enchants.size(), std::size_t{2});
    CYANE_CHECK_EQ(stack.extra->enchants[0].id, std::int8_t{16});
    CYANE_CHECK_EQ(stack.extra->enchants[0].level, std::int8_t{5});
    CYANE_CHECK_EQ(stack.extra->enchants[1].id, std::int8_t{34});
    CYANE_CHECK_EQ(stack.extra->enchants[1].level, std::int8_t{3});

    ByteWriter out;
    item::write_slot(out, stack);
    ByteReader in{out.data()};
    const auto decoded = item::read_slot(in);
    CYANE_CHECK(decoded.has_value());
    CYANE_CHECK(in.empty());
    if (!decoded || decoded->extra == nullptr) return;
    CYANE_CHECK_EQ(decoded->extra->enchants.size(), std::size_t{2});
    CYANE_CHECK_EQ(decoded->extra->enchants[0].id, std::int8_t{16});
    CYANE_CHECK_EQ(decoded->extra->enchants[0].level, std::int8_t{5});
    CYANE_CHECK_EQ(decoded->extra->enchants[1].id, std::int8_t{34});
    CYANE_CHECK_EQ(decoded->extra->enchants[1].level, std::int8_t{3});
    CYANE_CHECK(text_of(path(&decoded->extra->tag, {"display", "Name"})) == "Sharp");
    CYANE_CHECK(item::nbt_deep_equal(decoded->extra->tag, stack.extra->tag));

    // 同 id 覆盖等级后往返仍然一致
    item::append_enchantment(stack, 16, 1);
    CYANE_CHECK_EQ(stack.extra->enchants.size(), std::size_t{2});
    CYANE_CHECK_EQ(stack.extra->enchants[0].level, std::int8_t{1});
    ByteWriter again;
    item::write_slot(again, stack);
    ByteReader back{again.data()};
    const auto redecoded = item::read_slot(back);
    CYANE_CHECK(redecoded.has_value());
    if (!redecoded || redecoded->extra == nullptr) return;
    CYANE_CHECK_EQ(redecoded->extra->enchants[0].level, std::int8_t{1});

    // 附魔相同但其它 NBT 不同 → 不能堆叠
    auto twin = stack;
    const auto* twin_tag = item::tag_compound(twin);
    CYANE_CHECK(twin_tag != nullptr);
    if (twin_tag == nullptr) return;
    auto updated = *twin_tag;
    updated.set("display", make_display("Blunt"));
    item::set_tag_compound(twin, std::move(updated));
    CYANE_CHECK(!stack.stacks_with(twin));
    CYANE_CHECK(stack.stacks_with(stack));
}

// 无标签仍是单字节 TAG_End；显式空 compound 按 vanilla 写 0A 00 00 00
CYANE_TEST(item_nbt_empty_payload_byte_layout) {
    ByteWriter plain;
    item::write_slot(plain, item::ItemStack{1, 1, 0});
    CYANE_CHECK_EQ(plain.data().size(), std::size_t{6});  // 2 + 1 + 2 + 1
    CYANE_CHECK_EQ(std::to_integer<int>(plain.data()[5]), 0);
    ByteReader plain_in{plain.data()};
    const auto plain_decoded = item::read_slot(plain_in);
    CYANE_CHECK(plain_decoded.has_value());
    if (plain_decoded) {
        CYANE_CHECK(plain_decoded->extra == nullptr);
        CYANE_CHECK(item::tag_compound(*plain_decoded) == nullptr);
    }

    const auto empty = with_tag(nbt::make_compound({}), 1);
    ByteWriter tagged;
    item::write_slot(tagged, empty);
    CYANE_CHECK_EQ(tagged.data().size(), std::size_t{9});  // 5 + 根 compound(1 + 2 + 1)
    CYANE_CHECK_EQ(std::to_integer<int>(tagged.data()[5]), 0x0A);
    CYANE_CHECK_EQ(std::to_integer<int>(tagged.data()[8]), 0x00);
    ByteReader tagged_in{tagged.data()};
    const auto tagged_decoded = item::read_slot(tagged_in);
    CYANE_CHECK(tagged_decoded.has_value());
    if (tagged_decoded) {
        CYANE_CHECK(tagged_decoded->extra != nullptr);  // 空 compound 不是"无标签"
    }

    // 空堆叠只写 short -1
    ByteWriter air;
    item::write_slot(air, item::ItemStack::air());
    CYANE_CHECK_EQ(air.data().size(), std::size_t{2});
}

// 刷怪蛋：EntityTag.id → damage 翻译保留，其它 NBT 字段不丢
CYANE_TEST(item_nbt_spawn_egg_keeps_entity_tag_and_extra_fields) {
    auto tag = nbt::make_compound({});
    auto entity_tag = nbt::make_compound({});
    entity_tag.set("id", nbt::make_string("minecraft:zombie"));
    entity_tag.set("CustomName", nbt::make_string("Bob"));
    tag.set("EntityTag", std::move(entity_tag));
    tag.set("display", make_display("Egg"));
    const auto egg = with_tag(std::move(tag), item::kSpawnEggItem);

    ByteWriter out;
    item::write_slot(out, egg);
    ByteReader in{out.data()};
    const auto decoded = item::read_slot(in);
    CYANE_CHECK(decoded.has_value());
    CYANE_CHECK(in.empty());
    if (!decoded || decoded->extra == nullptr) return;
    CYANE_CHECK_EQ(decoded->damage, std::int16_t{54});  // EntityTag.id → 类型 id
    CYANE_CHECK(text_of(path(&decoded->extra->tag, {"EntityTag", "CustomName"})) == "Bob");
    CYANE_CHECK(text_of(path(&decoded->extra->tag, {"display", "Name"})) == "Egg");

    // damage 反向重建 EntityTag.id，同时保留标签里的其它字段
    auto payload = std::make_shared<item::ItemExtra>();
    payload->tag = nbt::make_compound({});
    payload->tag.set("display", make_display("Egg"));
    const item::ItemStack named{item::kSpawnEggItem, 1, 54, payload};
    ByteWriter rebuilt_out;
    item::write_slot(rebuilt_out, named);
    ByteReader rebuilt_in{rebuilt_out.data()};
    const auto rebuilt = item::read_slot(rebuilt_in);
    CYANE_CHECK(rebuilt.has_value());
    if (!rebuilt || rebuilt->extra == nullptr) return;
    CYANE_CHECK_EQ(rebuilt->damage, std::int16_t{54});
    CYANE_CHECK(text_of(path(&rebuilt->extra->tag, {"EntityTag", "id"})) == "minecraft:zombie");
    CYANE_CHECK(text_of(path(&rebuilt->extra->tag, {"display", "Name"})) == "Egg");

    // 无标签的蛋按 damage 重建 EntityTag（45 字节黄金向量由 test_item.cpp 覆盖）
    ByteWriter bare;
    item::write_slot(bare, item::ItemStack{item::kSpawnEggItem, 1, 54});
    CYANE_CHECK_EQ(bare.data().size(), std::size_t{45});
}

// set_nbt 的 mergeNbt 语义：compound 递归合并、标量覆盖、新键追加
CYANE_TEST(loot_set_nbt_merge_semantics) {
    auto existing = nbt::make_compound({});
    auto display = nbt::make_compound({});
    display.set("Name", nbt::make_string("Old"));
    display.set("Color", nbt::make_i32(1));
    existing.set("display", std::move(display));
    auto deep = nbt::make_compound({});
    deep.set("keep", nbt::make_string("deep"));
    existing.set("nest", std::move(deep));
    existing.set("Damage", nbt::make_i32(5));
    existing.set("keep", nbt::make_string("me"));
    existing.set("scalar", nbt::make_i32(1));

    item::ItemStack stack{276, 1, 0};
    item::set_tag_compound(stack, std::move(existing));

    world::loot::LootFunction function;
    function.kind = world::loot::LootFunction::Kind::SetNbt;
    auto add = nbt::make_compound({});
    auto add_display = nbt::make_compound({});
    add_display.set("Name", nbt::make_string("New"));                               // 标量覆盖
    add_display.set("Lore", nbt::make_list(List{nbt::make_string("x")}));           // 嵌套新键
    add.set("display", std::move(add_display));
    auto add_nest = nbt::make_compound({});
    add_nest.set("added", nbt::make_i32(7));
    add.set("nest", std::move(add_nest));                                           // 与已有 compound 递归合并
    add.set("Damage", nbt::make_i32(7));                                            // 标量覆盖
    add.set("Unbreakable", nbt::make_i8(std::int8_t{1}));                           // 新键追加
    add.set("keep", nbt::make_i32(9));                                              // 非 compound 覆盖 string
    add.set("scalar", nbt::make_compound({}));                                      // compound 覆盖标量
    function.nbt = std::move(add);

    world::gen::JavaRandom rand{1};
    function.apply(stack, rand, world::loot::LootContext{});

    const auto* tag = item::tag_compound(stack);
    CYANE_CHECK(tag != nullptr);
    if (tag == nullptr) return;
    const auto* merged_display = tag->find("display");
    CYANE_CHECK(merged_display != nullptr);
    CYANE_CHECK(text_of(path(merged_display, {"Name"})) == "New");  // 覆盖
    CYANE_CHECK(scalar_of<std::int32_t>(path(merged_display, {"Color"}), Tag::i32) == std::int32_t{1});  // 保留
    CYANE_CHECK(list_of(path(merged_display, {"Lore"})) != nullptr);  // 新键
    const auto* nest = tag->find("nest");
    CYANE_CHECK(nest != nullptr);
    CYANE_CHECK(text_of(path(nest, {"keep"})) == "deep");  // 递归合并保留旧键
    CYANE_CHECK(scalar_of<std::int32_t>(path(nest, {"added"}), Tag::i32) == std::int32_t{7});
    CYANE_CHECK(scalar_of<std::int32_t>(tag->find("Damage"), Tag::i32) == std::int32_t{7});
    CYANE_CHECK(scalar_of<std::int8_t>(tag->find("Unbreakable"), Tag::i8) == std::int8_t{1});
    CYANE_CHECK(scalar_of<std::int32_t>(tag->find("keep"), Tag::i32) == std::int32_t{9});
    CYANE_CHECK(compound_of(tag->find("scalar")) != nullptr);

    // 物品原本无标签：直接就是函数标签的拷贝
    item::ItemStack bare{276, 1, 0};
    world::loot::LootFunction simple;
    simple.kind = world::loot::LootFunction::Kind::SetNbt;
    auto simple_tag = nbt::make_compound({});
    simple_tag.set("Potion", nbt::make_string("minecraft:water"));
    simple.nbt = simple_tag;
    simple.apply(bare, rand, world::loot::LootContext{});
    const auto* bare_tag = item::tag_compound(bare);
    CYANE_CHECK(bare_tag != nullptr);
    if (bare_tag == nullptr) return;
    CYANE_CHECK(item::nbt_deep_equal(*bare_tag, simple_tag));

    // set_nbt 写入的标签同样决定堆叠
    CYANE_CHECK(!bare.stacks_with(item::ItemStack{276, 1, 0}));
    CYANE_CHECK(bare.stacks_with(with_tag(std::move(simple_tag))));
}

// JSON → NBT 的类型映射：number → i32 / f64，string，bool → byte，object → compound，array → list
CYANE_TEST(loot_json_to_nbt_type_mapping) {
    const auto json = core::JsonValue::parse(R"({
        "int": 42, "neg": -7, "double": 1.5, "big": 4294967296,
        "string": "hi", "true": true, "false": false,
        "object": {"nested": 3},
        "array": [1, 2, 3], "empty": []
    })");
    CYANE_CHECK(json.has_value());
    if (!json) return;
    const auto converted = world::loot::detail::json_to_nbt(*json);
    CYANE_CHECK(converted.has_value());
    if (!converted) return;
    const auto& tag = *converted;
    CYANE_CHECK(tag.is(Tag::compound));
    CYANE_CHECK(scalar_of<std::int32_t>(tag.find("int"), Tag::i32) == std::int32_t{42});
    CYANE_CHECK(scalar_of<std::int32_t>(tag.find("neg"), Tag::i32) == std::int32_t{-7});
    CYANE_CHECK(scalar_of<double>(tag.find("double"), Tag::f64) == 1.5);
    CYANE_CHECK(scalar_of<double>(tag.find("big"), Tag::f64) == 4294967296.0);  // 超出 i32 → f64
    CYANE_CHECK(text_of(tag.find("string")) == "hi");
    CYANE_CHECK(scalar_of<std::int8_t>(tag.find("true"), Tag::i8) == std::int8_t{1});
    CYANE_CHECK(scalar_of<std::int8_t>(tag.find("false"), Tag::i8) == std::int8_t{0});
    CYANE_CHECK(compound_of(tag.find("object")) != nullptr);
    CYANE_CHECK(scalar_of<std::int32_t>(path(&tag, {"object", "nested"}), Tag::i32) == std::int32_t{3});
    const auto* array = list_of(tag.find("array"));
    CYANE_CHECK(array != nullptr && array->size() == 3);
    if (array != nullptr && array->size() == 3) {
        CYANE_CHECK(scalar_of<std::int32_t>(&(*array)[2], Tag::i32) == std::int32_t{3});
    }
    const auto* empty = list_of(tag.find("empty"));
    CYANE_CHECK(empty != nullptr && empty->empty());

    // NBT 表示不了 null 与异构列表
    const auto with_null = core::JsonValue::parse(R"({"a": null})");
    CYANE_CHECK(with_null.has_value());
    if (with_null) {
        CYANE_CHECK(!world::loot::detail::json_to_nbt(*with_null).has_value());
    }
    const auto mixed = core::JsonValue::parse(R"([1, "two"])");
    CYANE_CHECK(mixed.has_value());
    if (mixed) {
        CYANE_CHECK(!world::loot::detail::json_to_nbt(*mixed).has_value());
    }
}

// SNBT（vanilla JsonToNBT）解析：真实资产 "{Potion:\"minecraft:water\"}" 与各类型后缀
CYANE_TEST(loot_snbt_to_nbt_matches_vanilla) {
    namespace detail = world::loot::detail;

    const auto potion = detail::snbt_to_nbt(R"({Potion:"minecraft:water"})");
    CYANE_CHECK(potion.has_value());
    if (potion) {
        CYANE_CHECK(text_of(potion->find("Potion")) == "minecraft:water");
    }

    const auto typed = detail::snbt_to_nbt(
        R"({b:1b,s:2s,l:3l,i:4,f:1.5f,d:2.5d,plain:1.5,flag:true,off:false,bare:hello,quoted:"a\"b\\c",big:2147483648})");
    CYANE_CHECK(typed.has_value());
    if (typed) {
        CYANE_CHECK(scalar_of<std::int8_t>(typed->find("b"), Tag::i8) == std::int8_t{1});
        CYANE_CHECK(scalar_of<std::int16_t>(typed->find("s"), Tag::i16) == std::int16_t{2});
        CYANE_CHECK(scalar_of<std::int64_t>(typed->find("l"), Tag::i64) == std::int64_t{3});
        CYANE_CHECK(scalar_of<std::int32_t>(typed->find("i"), Tag::i32) == std::int32_t{4});
        CYANE_CHECK(scalar_of<float>(typed->find("f"), Tag::f32) == 1.5f);
        CYANE_CHECK(scalar_of<double>(typed->find("d"), Tag::f64) == 2.5);
        CYANE_CHECK(scalar_of<double>(typed->find("plain"), Tag::f64) == 1.5);
        CYANE_CHECK(scalar_of<std::int8_t>(typed->find("flag"), Tag::i8) == std::int8_t{1});
        CYANE_CHECK(scalar_of<std::int8_t>(typed->find("off"), Tag::i8) == std::int8_t{0});
        CYANE_CHECK(text_of(typed->find("bare")) == "hello");
        CYANE_CHECK(text_of(typed->find("quoted")) == "a\"b\\c");
        // Integer.parseInt 溢出 → NumberFormatException → 回落成 String
        CYANE_CHECK(text_of(typed->find("big")) == "2147483648");
    }

    const auto arrays = detail::snbt_to_nbt("{ints:[I;1,2,3],bytes:[B;1b,2b],longs:[L;1l,2l]}");
    CYANE_CHECK(arrays.has_value());
    if (arrays) {
        const auto* ints = arrays->find("ints");
        CYANE_CHECK(ints != nullptr && ints->is(Tag::i32_array));
        if (const auto* values = ints == nullptr ? nullptr : ints->get_if<std::vector<std::int32_t>>();
            values != nullptr) {
            CYANE_CHECK_EQ(values->size(), std::size_t{3});
            CYANE_CHECK_EQ((*values)[2], std::int32_t{3});
        }
        const auto* bytes = arrays->find("bytes");
        CYANE_CHECK(bytes != nullptr && bytes->is(Tag::byte_array));
        if (const auto* values = bytes == nullptr ? nullptr : bytes->get_if<Bytes>(); values != nullptr) {
            CYANE_CHECK_EQ(values->size(), std::size_t{2});
            CYANE_CHECK_EQ(std::to_integer<int>((*values)[0]), 1);
        }
        const auto* longs = arrays->find("longs");
        CYANE_CHECK(longs != nullptr && longs->is(Tag::i64_array));
    }

    const auto nested = detail::snbt_to_nbt(" { a : { b : { c : 1 } } , list : [ { id : 1 } , { id : 2 } ] , } ");
    CYANE_CHECK(nested.has_value());
    if (nested) {
        CYANE_CHECK(scalar_of<std::int32_t>(path(&*nested, {"a", "b", "c"}), Tag::i32) == std::int32_t{1});
        const auto* list = list_of(nested->find("list"));
        CYANE_CHECK(list != nullptr && list->size() == 2);
        if (list != nullptr && list->size() == 2) {
            CYANE_CHECK(scalar_of<std::int32_t>((*list)[1].find("id"), Tag::i32) == std::int32_t{2});
        }
    }

    // 原版整数字面量不允许前导零；Byte.parseByte 溢出 → String
    const auto quirks = detail::snbt_to_nbt("{zero:007,byte_overflow:999b,exp:1e5,dot:1.}");
    CYANE_CHECK(quirks.has_value());
    if (quirks) {
        CYANE_CHECK(text_of(quirks->find("zero")) == "007");
        CYANE_CHECK(text_of(quirks->find("byte_overflow")) == "999b");
        CYANE_CHECK(text_of(quirks->find("exp")) == "1e5");  // 无点且无后缀 → 不是数值
        CYANE_CHECK(scalar_of<double>(quirks->find("dot"), Tag::f64) == 1.0);
    }

    // 失败路径（vanilla 抛 NBTException）
    CYANE_CHECK(!detail::snbt_to_nbt("{a:1} trailing").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt("1").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt("").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt("{a:[1,2b]}").has_value());  // 异构列表
    CYANE_CHECK(!detail::snbt_to_nbt("{a:}").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt("{:1}").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt(R"({a:"unterminated})").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt(R"({a:"bad\n"})").has_value());  // 转义只支持反斜杠+引号/反斜杠+反斜杠
    CYANE_CHECK(!detail::snbt_to_nbt("{a:1").has_value());
    CYANE_CHECK(!detail::snbt_to_nbt("{a:[I;1b]}").has_value());  // 数组元素类型不符
}

// 战利品表 set_nbt 端到端：SNBT 字符串（原版格式）与 JSON 对象扩展都能落成物品标签
CYANE_TEST(loot_table_set_nbt_produces_tagged_items) {
    world::loot::LootTableManager manager{
        [](std::string_view name) -> std::optional<std::int16_t> {
            const auto id = item::item_id_by_name(name);
            return id < 0 ? std::nullopt : std::optional<std::int16_t>(id);
        }};

    CYANE_CHECK(manager.add_table_json("minecraft:test/set_nbt", R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:potion", "weight": 1,
             "functions": [
                {"function": "set_nbt", "tag": "{Potion:\"minecraft:water\",display:{Name:\"Aqua\"}}"},
                {"function": "set_nbt", "tag": "{display:{Color:255}}"}
             ]}
        ]}]
    })"));
    CYANE_CHECK(manager.add_table_json("minecraft:test/set_nbt_json", R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:potion", "weight": 1,
             "functions": [{"function": "set_nbt", "tag": {"Potion": "minecraft:slowness", "CustomModel": 7}}]}
        ]}]
    })"));
    // 非法 SNBT：函数被丢弃，物品原样掉落（原版会整表降级）
    CYANE_CHECK(manager.add_table_json("minecraft:test/set_nbt_broken", R"({
        "pools": [{"rolls": 1, "entries": [
            {"type": "item", "name": "minecraft:stone", "weight": 1,
             "functions": [{"function": "set_nbt", "tag": "{broken"}]}
        ]}]
    })"));

    world::gen::JavaRandom rand{7};
    const auto items = manager.generate("minecraft:test/set_nbt", rand, world::loot::LootContext{});
    CYANE_CHECK_EQ(items.size(), std::size_t{1});
    if (items.empty()) return;
    const auto* tag = item::tag_compound(items[0]);
    CYANE_CHECK(tag != nullptr);
    if (tag == nullptr) return;
    CYANE_CHECK(text_of(tag->find("Potion")) == "minecraft:water");
    CYANE_CHECK(text_of(path(tag, {"display", "Name"})) == "Aqua");  // 第一个函数的键保留
    CYANE_CHECK(scalar_of<std::int32_t>(path(tag, {"display", "Color"}), Tag::i32) == std::int32_t{255});

    const auto json_items = manager.generate("minecraft:test/set_nbt_json", rand, world::loot::LootContext{});
    CYANE_CHECK_EQ(json_items.size(), std::size_t{1});
    if (json_items.empty()) return;
    const auto* json_tag = item::tag_compound(json_items[0]);
    CYANE_CHECK(json_tag != nullptr);
    if (json_tag != nullptr) {
        CYANE_CHECK(text_of(json_tag->find("Potion")) == "minecraft:slowness");
        CYANE_CHECK(scalar_of<std::int32_t>(json_tag->find("CustomModel"), Tag::i32) == std::int32_t{7});
    }

    const auto broken = manager.generate("minecraft:test/set_nbt_broken", rand, world::loot::LootContext{});
    CYANE_CHECK_EQ(broken.size(), std::size_t{1});
    if (!broken.empty()) {
        CYANE_CHECK(item::tag_compound(broken[0]) == nullptr);
    }
}

// 既有行为回归：附魔随 slot 往返、附魔物品不堆叠（与 tests/test_enchant.cpp 同款断言）
CYANE_TEST(item_nbt_enchant_regression_matches_test_enchant) {
    auto payload = std::make_shared<item::ItemExtra>();
    payload->enchants.push_back(item::EnchantedEntry{16, 5});
    payload->enchants.push_back(item::EnchantedEntry{34, 3});
    const item::ItemStack original{276, 1, 0, payload};

    ByteWriter out;
    item::write_slot(out, original);
    ByteReader in{out.data()};
    const auto decoded = item::read_slot(in);
    CYANE_CHECK(decoded.has_value());
    if (!decoded || decoded->extra == nullptr) return;
    CYANE_CHECK_EQ(decoded->extra->enchants.size(), std::size_t{2});
    CYANE_CHECK_EQ(decoded->extra->enchants[0].id, std::int8_t{16});
    CYANE_CHECK_EQ(decoded->extra->enchants[0].level, std::int8_t{5});
    CYANE_CHECK_EQ(decoded->extra->enchants[1].id, std::int8_t{34});
    CYANE_CHECK_EQ(decoded->extra->enchants[1].level, std::int8_t{3});

    ByteWriter plain;
    item::write_slot(plain, item::ItemStack{1, 1, 0});
    ByteReader plain_in{plain.data()};
    const auto plain_decoded = item::read_slot(plain_in);
    CYANE_CHECK(plain_decoded.has_value());
    if (plain_decoded) {
        CYANE_CHECK(plain_decoded->extra == nullptr);
    }

    auto a = std::make_shared<item::ItemExtra>();
    a->enchants.push_back(item::EnchantedEntry{16, 1});
    auto b = std::make_shared<item::ItemExtra>();
    b->enchants.push_back(item::EnchantedEntry{16, 2});
    const item::ItemStack first{276, 1, 0, a};
    const item::ItemStack second{276, 1, 0, b};
    const item::ItemStack same{276, 1, 0, a};
    const item::ItemStack plain_sword{276, 1, 0};
    CYANE_CHECK(!first.stacks_with(second));
    CYANE_CHECK(first.stacks_with(same));
    CYANE_CHECK(!first.stacks_with(plain_sword));
    CYANE_CHECK(plain_sword.stacks_with(item::ItemStack{276, 1, 0}));
}
