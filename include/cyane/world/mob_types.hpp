#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cyane::world {

// 1.12.2 生物物种表。type 即 SpawnMob(0x03) 的网络实体类型 id，也是刷怪蛋的 damage。
//
// 来源（R-022）：
//   类型 id   — spigot `EntityTypes` 静态注册（0 起自增，与项目既有的猪90/羊91/牛92/鸡93 吻合）
//   尺寸      — 各 Entity* 构造器的 setSize()
//   血量/速度 — 各 Entity* initAttributes() 的 maxHealth / MOVEMENT_SPEED（默认 20）
//   攻击力    — EntityZombie 3.0、EntityMonster 默认 2.0（蜘蛛/骷髅）
//   掉落      — vanilla server.jar 的 assets/minecraft/loot_tables/entities/<name>.json
//   音效 id   — tests/fixtures/sound_registry_ids.txt（同 R-020 的注册表顺序）
struct MobDrop {
    std::int16_t item_id{0};  // 0 = 表尾
    std::int16_t damage{0};
    std::uint8_t min_count{1};
    std::uint8_t max_count{1};
    std::uint8_t chance_percent{100};
};

struct MobType {
    std::int32_t type{0};
    std::string_view name;
    std::string_view nbt_id;
    float width{0.6f};
    float height{1.8f};
    float health{20.0f};
    float speed{0.25f};  // 格/tick
    float stroll_scale{1.0f};  // RandomStroll 速度倍率（各 Entity*.r() 的构造参数）
    float panic_scale{1.25f};  // EntityAIPanic 倍率（猪/羊 1.25、牛 2.0、鸡 1.4）
    float attack_damage{2.0f};
    int armor_points{0};  // GenericAttributes.ARMOR（仅僵尸 initAttributes 设 2.0）
    float follow_range{16.0f};  // 目标选择距离（GenericAttributes.FOLLOW_RANGE 默认 16）
    float attack_range{1.2f};   // 进入攻击/开火的距离（骷髅为射程，苦力怕为引信触发距离）
    bool hostile{false};
    bool ranged{false};   // 骷髅：保持距离射箭
    bool explodes{false}; // 苦力怕：近身引信后爆炸
    bool burns_in_daylight{false};  // 僵尸/骷髅：白天露天着火
    // EnumCreatureAttribute：亡灵(1)/节肢(2)/其它(0)，决定亡灵杀手与节肢杀手是否生效
    std::uint8_t creature{0};
    std::int32_t ambient_sound{0};
    std::int32_t hurt_sound{0};
    std::int32_t death_sound{0};
    std::int32_t talk_interval{80}; // ticks between ambient sound checks
    int xp_value{0};  // 击杀时掉落的经验值（vanilla EntityLiving.getExperiencePoints）
    std::array<MobDrop, 4> drops{};
    // 特殊 AI 开关（默认沿用通用行为）
    bool can_despawn{true};      // EntityLiving.canDespawn（EntityGolem/EntityVillager 覆写为 false）
    bool panics{true};           // 受伤是否触发 EntityAIPanic（村民的 AI 列表里没有 panic）
    bool immobile{false};        // 潜影贝：onLivingUpdate 清零动量，位置钉在附着方块上
    bool throws_potions{false};  // 女巫：EntityAIAttackRanged + EntityPotion
    bool fire_immune{false};     // Entity.isImmuneToFire（潜影贝）
    bool no_fall_damage{false};  // EntityGolem.fall 是空实现（潜影贝）
    bool merchant{false};        // 村民：IMerchant 交易表
    bool xp_from_animal{false};  // EntityAnimal.getExperiencePoints：1 + rand(3)
};

[[nodiscard]] constexpr std::optional<MobType> mob_type(std::int32_t type) noexcept {
    switch (type) {
        case 50:  // 苦力怕
            return MobType{.type = 50, .name = "creeper", .nbt_id = "minecraft:creeper",
                           .width = 0.6f, .height = 1.7f, .health = 20.0f, .speed = 0.25f,
                           .stroll_scale = 0.8f,
                           .attack_range = 3.0f, .hostile = true, .explodes = true,
                           .burns_in_daylight = false,
                           .ambient_sound = 0, .hurt_sound = 172,
                           .death_sound = 171,
                           .talk_interval = 0, // no ambient sound
                           .xp_value = 5,
                           .drops = {{{289, 0, 0, 2}, {}, {}, {}}}};
        case 51:  // 骷髅
            return MobType{.type = 51, .name = "skeleton", .nbt_id = "minecraft:skeleton",
                           .width = 0.6f, .height = 1.99f, .health = 20.0f, .speed = 0.25f,
                           .attack_damage = 2.0f, .follow_range = 16.0f, .attack_range = 15.0f,
                           .hostile = true, .ranged = true, .burns_in_daylight = true,
                           .creature = 1,  // UNDEAD
                           .ambient_sound = 404, .hurt_sound = 406, .death_sound = 405,
                           .talk_interval = 80,
                           .xp_value = 5,
                           .drops = {{{262, 0, 0, 2}, {352, 0, 0, 2}, {}, {}}}};
        case 52:  // 蜘蛛
            return MobType{.type = 52, .name = "spider", .nbt_id = "minecraft:spider",
                           .width = 1.4f, .height = 0.9f, .health = 16.0f, .speed = 0.3f,
                           .stroll_scale = 0.8f,
                           .attack_damage = 2.0f, .attack_range = 1.2f, .hostile = true,
                           .creature = 2,  // ARTHROPOD
                           .ambient_sound = 429, .hurt_sound = 431,
                           .death_sound = 430,
                           .talk_interval = 80,
                           .xp_value = 5,
                           .drops = {{{287, 0, 0, 2}, {375, 0, 0, 1, 33}, {}, {}}}};
        case 54:  // 僵尸
            return MobType{.type = 54, .name = "zombie", .nbt_id = "minecraft:zombie",
                           .width = 0.6f, .height = 1.95f, .health = 20.0f, .speed = 0.23f,
                           .attack_damage = 3.0f, .armor_points = 2,
                           .follow_range = 35.0f, .attack_range = 1.2f,
                           .hostile = true, .burns_in_daylight = true,
                           .creature = 1,  // UNDEAD
                           .ambient_sound = 480, .hurt_sound = 485,
                           .death_sound = 484,
                           .talk_interval = 80,
                           .xp_value = 5,
                           .drops = {{{367, 0, 0, 2}, {265, 0, 1, 1, 3}, {391, 0, 1, 1, 3},
                                      {392, 0, 1, 1, 3}}}};
        case 90:  // 猪
            return MobType{.type = 90, .name = "pig", .nbt_id = "minecraft:pig", .width = 0.9f,
                           .height = 0.9f, .health = 10.0f, .speed = 0.25f,
                           .ambient_sound = 352, .hurt_sound = 354,
                           .death_sound = 353,
                           .talk_interval = 80,
                           .xp_value = 1,
                           .drops = {{{319, 0, 1, 3}, {}, {}, {}}},
                           .xp_from_animal = true};
        case 91:  // 羊
            return MobType{.type = 91, .name = "sheep", .nbt_id = "minecraft:sheep", .width = 0.9f,
                           .height = 1.3f, .health = 8.0f, .speed = 0.23f, .panic_scale = 1.25f,
                           .ambient_sound = 385, .hurt_sound = 387,
                           .death_sound = 386,
                           .talk_interval = 80,
                           .xp_value = 1,
                           .drops = {{{423, 0, 1, 2}, {35, 0, 1, 1}, {}, {}}},
                           .xp_from_animal = true};
        case 92:  // 牛
            return MobType{.type = 92, .name = "cow", .nbt_id = "minecraft:cow", .width = 0.9f,
                           .height = 1.4f, .health = 10.0f, .speed = 0.2f, .panic_scale = 2.0f,
                           .ambient_sound = 166, .hurt_sound = 168,
                           .death_sound = 167,
                           .talk_interval = 80,
                           .xp_value = 1,
                           .drops = {{{334, 0, 0, 2}, {363, 0, 1, 3}, {}, {}}},
                           .xp_from_animal = true};
        case 63:  // 末影龙（EntityDragon：200 血、16×8、不走地面 AI）
            return MobType{.type = 63, .name = "ender_dragon", .nbt_id = "minecraft:ender_dragon",
                           .width = 16.0f, .height = 8.0f, .health = 200.0f, .speed = 0.0f,
                           .follow_range = 128.0f, .attack_range = 6.0f, .hostile = true,
                           .ambient_sound = 188, .hurt_sound = 192, .death_sound = 189,
                           .talk_interval = 0, .xp_value = 0};
        case 93:  // 鸡
            return MobType{.type = 93, .name = "chicken", .nbt_id = "minecraft:chicken", .width = 0.4f,
                           .height = 0.7f, .health = 4.0f, .speed = 0.25f, .panic_scale = 1.4f,
                           .ambient_sound = 161, .hurt_sound = 164,
                           .death_sound = 162,
                           .talk_interval = 80,
                           .xp_value = 1,
                           .drops = {{{288, 0, 0, 2}, {365, 0, 1, 1}, {}, {}}},
                           .xp_from_animal = true};
        case 66:  // 女巫（EntityWitch：26 血；EntityAIAttackRanged(this, 1.0D, 60, 10.0F)）
            return MobType{.type = 66, .name = "witch", .nbt_id = "minecraft:witch",
                           .width = 0.6f, .height = 1.95f, .health = 26.0f, .speed = 0.25f,
                           .attack_damage = 2.0f, .follow_range = 16.0f, .attack_range = 10.0f,
                           .hostile = true,
                           .burns_in_daylight = false,
                           .creature = 0,  // EntityWitch 未覆写 getCreatureAttribute → UNDEFINED
                           .ambient_sound = 456, .hurt_sound = 459, .death_sound = 457,
                           .talk_interval = 80,
                           .xp_value = 5,           // EntityMob 构造器 experienceValue = 5
                           .throws_potions = true};
        case 69:  // 潜影贝（EntityShulker：30 血、1×1、附着方块不移动）
            return MobType{.type = 69, .name = "shulker", .nbt_id = "minecraft:shulker",
                           .width = 1.0f, .height = 1.0f, .health = 30.0f, .speed = 0.25f,
                           .follow_range = 16.0f, .attack_range = 20.0f,  // AIAttack：distSq < 400
                           .hostile = true,
                           .creature = 0,
                           .ambient_sound = 390, .hurt_sound = 393, .death_sound = 392,
                           .talk_interval = 120,  // EntityGolem.getTalkInterval
                           .xp_value = 5,         // EntityShulker 构造器 experienceValue = 5
                           .can_despawn = false, .immobile = true, .fire_immune = true,
                           .no_fall_damage = true};
        case 120:  // 村民（EntityVillager：20 血、移速 0.5、EntityAIWanderAvoidWater(0.6D)）
            return MobType{.type = 120, .name = "villager", .nbt_id = "minecraft:villager",
                           .width = 0.6f, .height = 1.95f, .health = 20.0f, .speed = 0.5f,
                           .stroll_scale = 0.6f,
                           .creature = 0,
                           .ambient_sound = 447, .hurt_sound = 449, .death_sound = 448,
                           .talk_interval = 80,
                           .xp_value = 0,  // EntityAgeable 不走 EntityAnimal 的 1+rand(3)
                           .can_despawn = false, .panics = false, .merchant = true};
        default:
            return std::nullopt;
    }
}

// 存档 NBT 的 id → 网络类型 id（非本表物种返回 nullopt，调用方原样透传）
[[nodiscard]] constexpr std::optional<std::int32_t> mob_type_from_nbt(
    std::string_view nbt_id) noexcept {
    if (nbt_id == "minecraft:creeper") {
        return 50;
    }
    if (nbt_id == "minecraft:skeleton") {
        return 51;
    }
    if (nbt_id == "minecraft:spider") {
        return 52;
    }
    if (nbt_id == "minecraft:zombie") {
        return 54;
    }
    if (nbt_id == "minecraft:pig") {
        return 90;
    }
    if (nbt_id == "minecraft:sheep") {
        return 91;
    }
    if (nbt_id == "minecraft:cow") {
        return 92;
    }
    if (nbt_id == "minecraft:chicken") {
        return 93;
    }
    if (nbt_id == "minecraft:ender_dragon") {
        return 63;
    }
    if (nbt_id == "minecraft:witch") {
        return 66;
    }
    if (nbt_id == "minecraft:shulker") {
        return 69;
    }
    if (nbt_id == "minecraft:villager") {
        return 120;
    }
    return std::nullopt;
}

// 刷怪蛋（item 383）的 damage 就是实体类型 id
[[nodiscard]] constexpr std::optional<std::int32_t> spawn_egg_type(std::int16_t item_id,
                                                                   std::int16_t damage) noexcept {
    if (item_id != 383) {
        return std::nullopt;
    }
    if (auto type = mob_type(damage); type.has_value()) {
        return type->type;
    }
    return std::nullopt;
}

}  // namespace cyane::world
