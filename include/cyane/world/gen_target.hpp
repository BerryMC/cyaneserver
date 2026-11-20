#pragma once

#include <cstdint>
#include <functional>

namespace cyane::world::gen {

// 结构/特征的读写目标。用回调而不是 World&：populate 期间 World 的互斥量
// 已被持有，再走 world.block_at/set_block 会自锁（std::mutex 不可重入）。
// 越界坐标由调用方决定如何处理（World 侧转发给 spill writer 或丢弃）。
struct BlockTarget {
    std::function<std::uint16_t(std::int32_t, std::int32_t, std::int32_t)> get;
    std::function<void(std::int32_t, std::int32_t, std::int32_t, std::uint16_t)> set;
};

}  // namespace cyane::world::gen
