#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "cyane/world/blocks.hpp"

namespace cyane::world {

inline constexpr std::size_t kLightValueCount = 4096;
inline constexpr std::size_t kLightArrayByteCount = kLightValueCount / 2;

struct LightPos {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t z{};

    [[nodiscard]] constexpr bool operator==(const LightPos&) const noexcept = default;
};

enum class LightType : std::uint8_t { Sky, Block };

[[nodiscard]] constexpr std::uint8_t nibble_get(std::span<const std::uint8_t> bytes,
                                                std::size_t value_index) noexcept {
    const std::size_t byte_index = value_index >> 1;
    if (byte_index >= bytes.size()) {
        return 0;
    }
    const std::uint8_t byte = bytes[byte_index];
    return (value_index & 1u) == 0 ? static_cast<std::uint8_t>(byte & 0x0Fu)
                                   : static_cast<std::uint8_t>((byte >> 4) & 0x0Fu);
}

constexpr void nibble_set(std::span<std::uint8_t> bytes, std::size_t value_index,
                          std::uint8_t value) noexcept {
    const std::size_t byte_index = value_index >> 1;
    if (byte_index >= bytes.size()) {
        return;
    }
    std::uint8_t& byte = bytes[byte_index];
    const auto nibble = static_cast<std::uint8_t>(value & 0x0Fu);
    if ((value_index & 1u) == 0) {
        byte = static_cast<std::uint8_t>((static_cast<unsigned>(byte) & 0xF0u) | nibble);
    } else {
        byte = static_cast<std::uint8_t>((static_cast<unsigned>(byte) & 0x0Fu) |
                                         (static_cast<unsigned>(nibble) << 4U));
    }
}

class LightArray {
public:
    using Storage = std::array<std::uint8_t, kLightArrayByteCount>;

    [[nodiscard]] static constexpr std::size_t index(std::size_t x, std::size_t y,
                                                     std::size_t z) noexcept {
        return (y << 8) | (z << 4) | x;
    }

    [[nodiscard]] constexpr std::uint8_t get(std::size_t x, std::size_t y,
                                             std::size_t z) const noexcept {
        return x < 16 && y < 16 && z < 16 ? get_index(index(x, y, z)) : 0;
    }

    constexpr void set(std::size_t x, std::size_t y, std::size_t z,
                       std::uint8_t value) noexcept {
        if (x < 16 && y < 16 && z < 16) {
            set_index(index(x, y, z), value);
        }
    }

    [[nodiscard]] constexpr std::uint8_t get_index(std::size_t value_index) const noexcept {
        return nibble_get(data_, value_index);
    }

    constexpr void set_index(std::size_t value_index, std::uint8_t value) noexcept {
        nibble_set(data_, value_index, value);
    }

    constexpr void fill(std::uint8_t value) noexcept {
        const auto nibble = static_cast<std::uint8_t>(value & 0x0Fu);
        data_.fill(static_cast<std::uint8_t>(nibble | (nibble << 4)));
    }

    [[nodiscard]] constexpr std::span<std::uint8_t, kLightArrayByteCount> data() noexcept {
        return data_;
    }

    [[nodiscard]] constexpr std::span<const std::uint8_t, kLightArrayByteCount> data() const noexcept {
        return data_;
    }

private:
    Storage data_{};
};

extern const std::array<std::uint8_t, 256> kLightOpacityByBlock;

[[nodiscard]] inline std::uint8_t light_opacity(std::uint16_t state) noexcept {
    const auto id = block_id(state);
    return id < kLightOpacityByBlock.size() ? kLightOpacityByBlock[id] : 15;
}

[[nodiscard]] constexpr std::uint8_t light_emission(std::uint16_t state) noexcept {
    switch (block_id(state)) {
        case 10: case 11: case 51: case 89: case 91: case 119: case 124: case 138: case 169:
        case 209:
            return 15;
        case 50: case 198:
            return 14;
        case 62:
            return 13;
        case 90:
            return 11;
        case 74: case 150:
            return 9;
        case 76: case 130:
            return 7;
        case 213:
            return 3;
        case 39: case 40: case 117: case 120: case 122:
            return 1;
        default:
            return 0;
    }
}

}  // namespace cyane::world
