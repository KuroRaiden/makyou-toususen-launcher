#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

struct Fighter {
    const char* name;
    uint32_t actorMarker;
    uint32_t stockPalettes;
    uint16_t selection;
};

// The actor marker identifies the live fighter. Its three adjacent stock
// palette records are independently located in the cartridge's graphics data.
inline constexpr std::array<Fighter, 11> fighters{{
    {"Yusuke", 0xc3eca, 0xc695a, 4}, {"Kuwabara", 0xc0eda, 0xc3e4a, 3},
    {"Kurama", 0xbe93a, 0xc0e5a, 2}, {"Hiei", 0xc69da, 0xc972a, 5},
    {"Genkai", 0xbba4a, 0xbe8ba, 1}, {"Chu", 0xd36ba, 0xd63ba, 10},
    {"Jin", 0xcbdba, 0xce90a, 7}, {"Itsuki", 0xce98a, 0xd0fca, 8},
    {"Sensui", 0xc97aa, 0xcbd3a, 6}, {"Elder Toguro", 0xd104a, 0xd363a, 9},
    {"Younger Toguro", 0xd643a, 0xd8e9a, 11},
}};
inline constexpr std::array<const char*, 3> costumeButtons{{"A / Start", "B", "C"}};

// CRAM indices 6–15. The five sprite outline, highlight, and effect entries
// remain under the cartridge's control. A zeroed record means stock colors.
using FighterPalette = std::array<uint16_t, 10>;
using FighterCostumes = std::array<FighterPalette, costumeButtons.size()>;
using PlayerPalettes = std::array<FighterCostumes, fighters.size()>;
using MatchPalettes = std::array<PlayerPalettes, 4>;

inline bool usesStock(const FighterPalette& colors) {
    return std::ranges::all_of(colors, [](uint16_t color) { return color == 0; });
}

inline std::array<int, 3> paletteChannels(uint16_t color) {
    return {color & 7, (color >> 3) & 7, (color >> 6) & 7};
}

inline int paletteLight(uint16_t color) {
    const auto [r, g, b] = paletteChannels(color);
    return 30 * r + 59 * g + 11 * b;
}

inline float paletteHue(uint16_t color) {
    const auto [r, g, b] = paletteChannels(color);
    const auto high = std::max({r, g, b});
    const auto low = std::min({r, g, b});
    if (high - low < 2) return -1.0f;
    const float range = static_cast<float>(high - low);
    if (high == r) return (g - b) / range + (g < b ? 6.0f : 0.0f);
    if (high == g) return (b - r) / range + 2.0f;
    return (r - g) / range + 4.0f;
}

inline const char* paletteIssue(const FighterPalette& colors) {
    if (std::ranges::any_of(colors, [](uint16_t color) { return color > 0x1ff; }))
        return "Choose colors within the Mega Drive palette.";
    if (!colors[8] || !colors[9]) return "Skin shades cannot be #000000.";
    if (paletteLight(colors[9]) - paletteLight(colors[8]) < 35)
        return "Give the skin highlight a lighter shade than the skin shadow.";

    auto sorted = colors;
    std::ranges::sort(sorted);
    const auto unique = std::ranges::unique(sorted).begin() - sorted.begin();
    const auto range = std::ranges::minmax_element(colors, {}, paletteLight);
    if (unique < 4 || paletteLight(*range.max) - paletteLight(*range.min) < 140)
        return "Use at least four distinct shades with both light and dark colors.";

    // An accent must differ in hue by at least 45 degrees, or contrast a
    // saturated color with a visible neutral. Lightness alone is insufficient.
    for (size_t i = 0; i < colors.size(); ++i) {
        for (size_t j = i + 1; j < colors.size(); ++j) {
            const float a = paletteHue(colors[i]), b = paletteHue(colors[j]);
            if (a >= 0 && b >= 0) {
                const float difference = a > b ? a - b : b - a;
                if (std::min(difference, 6.0f - difference) >= 0.75f) return nullptr;
            } else if ((a >= 0 && paletteLight(colors[j]) >= 200) ||
                       (b >= 0 && paletteLight(colors[i]) >= 200)) {
                return nullptr;
            }
        }
    }
    return "Use a contrasting accent so the outfit and skin do not read as one color.";
}

inline bool validPalettes(const PlayerPalettes& palettes) {
    return std::ranges::all_of(palettes, [](const FighterCostumes& costumes) {
        return std::ranges::all_of(costumes, [](const FighterPalette& colors) {
            return usesStock(colors) || !paletteIssue(colors);
        });
    });
}

inline std::array<uint16_t, 16> stockSpriteColors(std::span<const uint8_t> rom, size_t fighter, unsigned variant) {
    // The battle renderer gives every fighter the same fixed outline and
    // effect colors. The editable part follows in each costume's ROM record.
    std::array<uint16_t, 16> colors{0, 0, 0x1ff, 0x007, 0x027, 0x07f};
    const size_t start = fighters[fighter].stockPalettes + variant * 32;
    if (rom.size() < start + 32) return colors;
    for (size_t i = 6; i < colors.size(); ++i) {
        const unsigned value = (rom[start + i * 2] << 8) | rom[start + i * 2 + 1];
        colors[i] = static_cast<uint16_t>(((value >> 1) & 7) | ((value >> 2) & 56) | ((value >> 3) & 448));
    }
    return colors;
}

inline FighterPalette stockPalette(std::span<const uint8_t> rom, size_t fighter, unsigned variant) {
    const auto colors = stockSpriteColors(rom, fighter, variant);
    FighterPalette editable{};
    std::ranges::copy(std::span(colors).subspan<6>(), editable.begin());
    return editable;
}
