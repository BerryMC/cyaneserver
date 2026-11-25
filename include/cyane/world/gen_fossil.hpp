#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "cyane/world/noise.hpp"
#include "cyane/world/structure_template.hpp"
#include "cyane/world/template_place.hpp"

namespace cyane::world::gen {

// 结构模板缓存：按相对路径加载 structures 目录下的 NBT（原版 TemplateManager）
class TemplateStore {
public:
    static constexpr std::size_t kMaxTemplates = 128;

    // 预留容量：get() 返回的指针在后续加载时不能失效
    TemplateStore() { entries_.reserve(kMaxTemplates); }

    void set_root(std::filesystem::path root) { root_ = std::move(root); }

    // 未命中时尝试从磁盘读；失败返回 nullptr
    [[nodiscard]] const tpl::StructureTemplate* get(std::string_view name) {
        for (const auto& entry : entries_) {
            if (entry.name == name) {
                return &entry.template_;
            }
        }
        if (entries_.size() >= kMaxTemplates) {
            return nullptr;
        }
        auto loaded = tpl::load(root_ / (std::string(name) + ".nbt"));
        if (!loaded) {
            return nullptr;
        }
        entries_.push_back(Entry{std::string(name), std::move(*loaded)});
        return &entries_.back().template_;
    }

    [[nodiscard]] std::size_t loaded() const noexcept { return entries_.size(); }

private:
    struct Entry {
        std::string name;
        tpl::StructureTemplate template_;
    };
    std::filesystem::path root_;
    std::vector<Entry> entries_;
};

namespace detail {
// Rotation.values() 的顺序：NONE / CLOCKWISE_90 / CLOCKWISE_180 / COUNTERCLOCKWISE_90
inline constexpr std::array<tpl::Rotation, 4> kRotations{
    tpl::Rotation::none, tpl::Rotation::clockwise_90, tpl::Rotation::clockwise_180,
    tpl::Rotation::counterclockwise_90};

inline constexpr std::array<std::string_view, 8> kFossils{
    "fossils/fossil_spine_01", "fossils/fossil_spine_02", "fossils/fossil_spine_03",
    "fossils/fossil_spine_04", "fossils/fossil_skull_01", "fossils/fossil_skull_02",
    "fossils/fossil_skull_03", "fossils/fossil_skull_04"};
inline constexpr std::array<std::string_view, 8> kFossilCoal{
    "fossils/fossil_spine_01_coal", "fossils/fossil_spine_02_coal",
    "fossils/fossil_spine_03_coal", "fossils/fossil_spine_04_coal",
    "fossils/fossil_skull_01_coal", "fossils/fossil_skull_02_coal",
    "fossils/fossil_skull_03_coal", "fossils/fossil_skull_04_coal"};

// Chunk.getRandomWithSeed：世界种子与区块坐标派生的确定性随机源
[[nodiscard]] inline JavaRandom chunk_random(std::uint64_t world_seed, std::int32_t chunk_x,
                                             std::int32_t chunk_z,
                                             std::uint64_t salt) noexcept {
    const auto x = static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_x));
    const auto z = static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_z));
    const auto mixed = static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_x) *
                                                  static_cast<std::int64_t>(chunk_x) *
                                                  4987142LL) +
                       static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_x) * 5947611LL) +
                       z * z * static_cast<std::uint64_t>(4392871LL) +
                       z * static_cast<std::uint64_t>(389711LL);
    (void)x;
    return JavaRandom{(world_seed + mixed) ^ salt};
}
}  // namespace detail

// WorldGenFossils.generate：按区块种子选一组模板，骨架 0.9 / 矿石 0.1 完整度。
// height_at(wx, wz) 返回该列的最高非空气 Y（由调用方提供地表高度）。
inline bool generate_fossil(TemplateStore& store, BlockTarget& target,
                            std::uint64_t world_seed, std::int32_t chunk_x,
                            std::int32_t chunk_z, std::int32_t origin_x,
                            std::int32_t origin_z,
                            const std::function<std::int32_t(std::int32_t, std::int32_t)>&
                                height_at) {
    auto rand = detail::chunk_random(world_seed, chunk_x, chunk_z, 987234911ULL);
    const auto rotation = detail::kRotations[static_cast<std::size_t>(rand.next_int(4))];
    const auto index = static_cast<std::size_t>(rand.next_int(8));

    const auto* bone = store.get(detail::kFossils[index]);
    const auto* ore = store.get(detail::kFossilCoal[index]);
    if (bone == nullptr || ore == nullptr) {
        return false;
    }

    auto size_x = bone->size_x;
    auto size_z = bone->size_z;
    tpl::transformed_size(size_x, size_z, rotation);

    const auto offset_x = rand.next_int(16 - size_x);
    const auto offset_z = rand.next_int(16 - size_z);

    // 原版 1.12.2 的两个循环都用 size.getX()（照抄，不做"修正"）
    std::int32_t top = 256;
    for (std::int32_t i = 0; i < size_x; ++i) {
        for (std::int32_t j = 0; j < size_x; ++j) {
            top = std::min(top, height_at(origin_x + i + offset_x, origin_z + j + offset_z));
        }
    }
    const auto base_y = std::max(top - 15 - rand.next_int(10), 10);

    const auto zero = tpl::zero_position_with_transform(
        origin_x + offset_x, base_y, origin_z + offset_z, tpl::Mirror::none, rotation,
        bone->size_x, bone->size_z);

    tpl::PlacementSettings settings{.mirror = tpl::Mirror::none,
                                    .rotation = rotation,
                                    .ignore_structure_block = true,
                                    .integrity = 0.9f};
    (void)tpl::place(*bone, target, zero[0], zero[1], zero[2], settings, &rand);
    settings.integrity = 0.1f;
    (void)tpl::place(*ore, target, zero[0], zero[1], zero[2], settings, &rand);
    return true;
}

}  // namespace cyane::world::gen
