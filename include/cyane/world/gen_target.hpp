#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "cyane/world/noise.hpp"

namespace cyane::world::gen {

// 结构/特征的读写目标。用回调而不是 World&：populate 期间 World 的互斥量
// 已被持有，再走 world.block_at/set_block 会自锁（std::mutex 不可重入）。
// 越界坐标由调用方决定如何处理（World 侧转发给 spill writer 或丢弃）。
struct BlockTarget {
    std::function<std::uint16_t(std::int32_t, std::int32_t, std::int32_t)> get;
    std::function<void(std::int32_t, std::int32_t, std::int32_t, std::uint16_t)> set;
};

// 战利品箱标记回调：结构生成时登记"这个箱子该用哪张掉落表"
// （vanilla TileEntityChest.setLootTable + setLootTableSeed）
using LootChestFn =
    std::function<void(std::int32_t, std::int32_t, std::int32_t, std::string_view, std::int64_t)>;

// 生成期生效的战利品箱接收器：结构生成函数内部调用 emit()，
// 由 World::populate 在进入生成前安装、退出时自动还原。
// 用作用域 sink 而非给每个 generate_* 加参数，避免改动既有签名与测试调用点。
class LootSinkScope {
public:
    explicit LootSinkScope(LootChestFn* sink) noexcept : previous_(current()) { current() = sink; }
    ~LootSinkScope() { current() = previous_; }
    LootSinkScope(const LootSinkScope&) = delete;
    LootSinkScope& operator=(const LootSinkScope&) = delete;

    [[nodiscard]] static LootChestFn*& current() noexcept {
        static thread_local LootChestFn* sink = nullptr;
        return sink;
    }

private:
    LootChestFn* previous_;
};

// 结构生成本身调用：登记一个战利品箱（没有安装接收器时是空操作）
inline void emit_loot_chest(std::int32_t x, std::int32_t y, std::int32_t z,
                            std::string_view table, std::int64_t seed) {
    if (auto* sink = LootSinkScope::current(); sink != nullptr && *sink != nullptr) {
        (*sink)(x, y, z, table, seed);
    }
}

// MapGenStructure.generate 的逐区块重播种：
//   rand.setSeed(seed); i = rand.nextLong(); j = rand.nextLong();
//   rand.setSeed((long)x * i ^ (long)z * j ^ seed);
[[nodiscard]] inline std::uint64_t structure_seed(std::uint64_t world_seed, std::int32_t chunk_x,
                                                  std::int32_t chunk_z) {
    JavaRandom derive{world_seed};
    const std::uint64_t i = derive.next_long();
    const std::uint64_t j = derive.next_long();
    // Java 的 long 乘法是回绕的（补码），C++ 侧要在无符号域算才不触发 UB
    const std::uint64_t xi =
        static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_x)) * i;
    const std::uint64_t zj =
        static_cast<std::uint64_t>(static_cast<std::int64_t>(chunk_z)) * j;
    return xi ^ zj ^ world_seed;
}

}  // namespace cyane::world::gen

