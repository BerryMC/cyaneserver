#include "cyane/world/light_tables.hpp"

#include <array>
#include <cstdint>

namespace cyane::world {

namespace {

[[nodiscard]] consteval std::array<std::uint8_t, 256> make_light_opacity_table() {
    std::array<std::uint8_t, 256> opacity{};
    std::array<bool, 256> assigned{};
    opacity.fill(15);

    const auto assign = [&opacity, &assigned](unsigned id, std::uint8_t value) constexpr {
        if (id >= opacity.size() || assigned[id]) {
            throw "duplicate or invalid block id in light opacity table";
        }
        assigned[id] = true;
        opacity[id] = value;
    };
    const auto set = [&assign](std::uint8_t value, auto ids) constexpr {
        for (const unsigned id : ids) {
            assign(id, value);
        }
    };

    set(0, std::array{
        0u, 6u, 10u, 11u, 20u, 26u, 27u, 28u, 29u, 31u, 32u, 33u, 34u, 36u, 37u, 38u, 39u, 40u,
        50u, 51u, 52u, 54u, 55u, 59u, 63u, 64u, 65u, 66u, 68u, 69u, 70u, 71u, 72u, 75u, 76u,
        77u, 78u, 81u, 83u, 85u, 90u, 92u, 93u, 94u, 95u, 96u, 101u, 102u, 104u, 105u,
        106u, 107u, 111u, 113u, 115u, 116u, 117u, 118u, 119u, 120u, 122u, 127u, 130u, 131u,
        132u, 138u, 139u, 140u, 141u, 142u, 143u, 144u, 145u, 146u, 147u, 148u, 149u,
        150u, 151u, 154u, 157u, 160u, 165u, 167u, 171u, 175u, 176u, 177u, 178u, 183u,
        184u, 185u, 186u, 187u, 188u, 189u, 190u, 191u, 192u, 193u, 194u, 195u, 196u,
        197u, 198u, 199u, 200u, 209u, 217u, 219u, 220u, 221u, 222u, 223u, 224u, 225u,
        207u, 226u, 227u, 228u, 229u, 230u, 231u, 232u, 233u, 234u,
    });
    set(1, std::array{18u, 30u, 161u});
    set(3, std::array{8u, 9u, 79u, 212u});
    set(15, std::array{43u, 44u, 53u, 60u, 67u, 108u, 109u, 114u, 125u, 126u, 128u,
                       134u, 135u, 136u, 156u, 163u, 164u, 180u, 181u, 182u, 203u,
                       204u, 205u, 208u});
    return opacity;
}

}  // namespace

extern const std::array<std::uint8_t, 256> kLightOpacityByBlock = make_light_opacity_table();

}  // namespace cyane::world
