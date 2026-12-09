#pragma once

// Feld Hell receive display colours (Qt-free): built-in schemes, three
// custom slots, and the mapping from a received half-pixel value to a pixel.
// A scheme is a background (no signal) and an ink (full signal); values in
// between are blended, so any pair of colours works, light or dark.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace hellcolours
{

struct Rgb
{
    int r = 0, g = 0, b = 0;
    bool operator==(const Rgb &o) const
    {
        return r == o.r && g == o.g && b == o.b;
    }
};

struct Scheme
{
    const char *key; // settings value
    const char *name; // shown in the list (translated in the panel)
    Rgb back;
    Rgb ink;
};

// The original look (warm white on near-black) first: it is the default.
inline constexpr Scheme kBuiltIn[] = {
    {"default", "Default (warm white)", {16, 18, 20}, {246, 238, 180}},
    {"bw", "Black and white (white on black)", {0, 0, 0}, {255, 255, 255}},
    {"paper", "Paper (black on white)", {255, 255, 255}, {0, 0, 0}},
    {"amber", "CRT amber", {12, 7, 0}, {255, 176, 0}},
    {"green", "Phosphor green", {0, 12, 0}, {51, 255, 51}},
};
inline constexpr int kBuiltInCount = int(sizeof(kBuiltIn) / sizeof(kBuiltIn[0]));
inline constexpr int kCustomSlots = 3;

// Settings key of custom slot i (0-based): "custom1".."custom3".
inline std::string customKey(int i)
{
    return "custom" + std::to_string(i + 1);
}

// -1 if key is not a custom slot.
inline int customIndex(const std::string &key)
{
    if (key.size() == 7 && key.compare(0, 6, "custom") == 0)
    {
        const int i = key[6] - '1';
        if (i >= 0 && i < kCustomSlots)
            return i;
    }
    return -1;
}

// nullptr if key is not built in.
inline const Scheme *builtIn(const std::string &key)
{
    for (const Scheme &s : kBuiltIn)
        if (key == s.key)
            return &s;
    return nullptr;
}

// What a new custom slot starts as: a copy of the default.
inline Scheme defaultScheme()
{
    return kBuiltIn[0];
}

// The display's brightness curve: v = received value already scaled by
// contrast; 0 = background, 1 = ink.
inline double level(double v)
{
    const double c = std::clamp(v - 0.15, 0.0, 1.0);
    return std::pow(c, 0.8);
}

inline Rgb blend(const Rgb &back, const Rgb &ink, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    auto mix = [t](int a, int b) { return int(std::lround(a + (b - a) * t)); };
    return {mix(back.r, ink.r), mix(back.g, ink.g), mix(back.b, ink.b)};
}

// "#rrggbb"
inline std::string toHex(const Rgb &c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", std::clamp(c.r, 0, 255), std::clamp(c.g, 0, 255),
                  std::clamp(c.b, 0, 255));
    return buf;
}

// Parses "#rrggbb" (or "rrggbb"); false if it is not one.
inline bool fromHex(const std::string &s, Rgb &out)
{
    const std::string h = (!s.empty() && s[0] == '#') ? s.substr(1) : s;
    if (h.size() != 6)
        return false;
    int v[3];
    for (int i = 0; i < 3; ++i)
    {
        int x = 0;
        for (int k = 0; k < 2; ++k)
        {
            const char ch = h[size_t(2 * i + k)];
            int d;
            if (ch >= '0' && ch <= '9')
                d = ch - '0';
            else if (ch >= 'a' && ch <= 'f')
                d = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F')
                d = ch - 'A' + 10;
            else
                return false;
            x = x * 16 + d;
        }
        v[i] = x;
    }
    out = {v[0], v[1], v[2]};
    return true;
}

// Ink that hardly differs from the background makes the display unreadable.
// Sum of absolute channel differences; under ~90 is hard to read.
inline int contrast(const Rgb &a, const Rgb &b)
{
    return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
}
inline constexpr int kLowContrast = 90;

} // namespace hellcolours
