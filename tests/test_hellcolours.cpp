// Feld Hell receive display colours (engine/hellcolours.h): built-in schemes,
// custom slot keys, the brightness curve, blending and #rrggbb round trips.
#include "hellcolours.h"

#include <cmath>
#include <cstdio>
#include <string>

static int g_fail = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL line %d: %s\n", __LINE__, #cond);                                                      \
            ++g_fail;                                                                                                  \
        }                                                                                                              \
        else                                                                                                           \
            std::printf("  ok   %s\n", #cond);                                                                         \
    } while (0)

using namespace hellcolours;

int main()
{
    std::printf("Built-in schemes\n");
    CHECK(std::string(kBuiltIn[0].key) == "default");
    CHECK(builtIn("bw") && builtIn("amber") && builtIn("green") && builtIn("paper"));
    CHECK(builtIn("custom1") == nullptr);
    CHECK(builtIn("nonsense") == nullptr);
    CHECK((builtIn("bw")->ink == Rgb{255, 255, 255}) && (builtIn("bw")->back == Rgb{0, 0, 0}));
    CHECK((builtIn("amber")->ink == Rgb{255, 176, 0}));
    CHECK((builtIn("green")->ink == Rgb{51, 255, 51}));
    for (const Scheme &s : kBuiltIn)
        CHECK(contrast(s.back, s.ink) >= kLowContrast);

    std::printf("Custom slots\n");
    CHECK(customKey(0) == "custom1" && customKey(2) == "custom3");
    CHECK(customIndex("custom1") == 0 && customIndex("custom3") == 2);
    CHECK(customIndex("custom4") == -1 && customIndex("custom") == -1 && customIndex("amber") == -1);
    CHECK(kCustomSlots >= 2);

    std::printf("Brightness curve and blending\n");
    CHECK(level(0.0) == 0.0 && level(0.15) == 0.0);
    CHECK(level(1.2) == 1.0 && level(5.0) == 1.0);
    CHECK(level(0.5) > level(0.4));
    CHECK((blend({0, 0, 0}, {255, 176, 0}, 0.0) == Rgb{0, 0, 0}));
    CHECK((blend({0, 0, 0}, {255, 176, 0}, 1.0) == Rgb{255, 176, 0}));
    CHECK((blend({255, 255, 255}, {0, 0, 0}, 0.5) == Rgb{128, 128, 128}));
    // the default scheme looks as before (old formula: back + g * (230,220,160) / 235)
    {
        int worst = 0;
        for (int i = 0; i <= 100; ++i)
        {
            const double v = i / 50.0;
            const double t = level(v);
            const int g = int(t * 235.0);
            const Rgb old{16 + g * 230 / 235, 18 + g * 220 / 235, 20 + g * 160 / 235};
            const Rgb now = blend(kBuiltIn[0].back, kBuiltIn[0].ink, std::round(t * 255.0) / 255.0);
            worst = std::max(worst, contrast(old, now));
        }
        std::printf("  default scheme vs old colours: worst difference %d (sum of channels)\n", worst);
        CHECK(worst <= 6);
    }

    std::printf("Hex\n");
    CHECK(toHex({255, 176, 0}) == "#ffb000");
    Rgb c;
    CHECK(fromHex("#33FF33", c) && (c == Rgb{51, 255, 51}));
    CHECK(fromHex("0c0700", c) && (c == Rgb{12, 7, 0}));
    CHECK(!fromHex("", c) && !fromHex("#12345", c) && !fromHex("#12345g", c));
    for (const Scheme &s : kBuiltIn)
    {
        Rgb a, b;
        CHECK(fromHex(toHex(s.back), a) && a == s.back && fromHex(toHex(s.ink), b) && b == s.ink);
    }
    CHECK(contrast({10, 10, 10}, {20, 20, 20}) < kLowContrast);

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
