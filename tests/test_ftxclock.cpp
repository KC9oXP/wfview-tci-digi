// The average of the received DTs (engine/ftxclock.h).
#include "ftxclock.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        std::printf("  %s %s\n", (cond) ? "ok  " : "FAIL", #cond);                                                     \
        if (!(cond))                                                                                                   \
            ++g_fail;                                                                                                  \
    } while (0)

int main()
{
    ftx::DtAverage a;
    CHECK(a.result(0).used == 0 && !a.result(0).enough());
    // One station heard ten times counts once.
    for (int i = 0; i < 10; ++i)
        a.add("K1AA", i * 1000, 0.5);
    a.add("K2BB", 1000, 0.1);
    a.add("K3CC", 1000, 0.1);
    a.add("K4DD", 1000, 0.1);
    CHECK(!a.result(10000).enough());
    a.add("K5EE", 1000, 0.1);
    a.add("K6FF", 1000, 0.1);
    ftx::DtAverage::Result r = a.result(10000);
    CHECK(r.enough() && r.used == 5 && r.ignored == 1 && std::fabs(r.average - 0.1) < 1e-9);
    // Ordinary scatter is all used.
    a.clear();
    const double dts[] = {0.1, 0.2, 0.0, 0.3, 0.1, 0.15, -0.05};
    for (int i = 0; i < 7; ++i)
        a.add("S" + std::to_string(i), 0, dts[i]);
    a.add("FAR", 0, 2.1);
    a.add("FAR2", 0, -1.4);
    r = a.result(0);
    CHECK(r.used == 7 && r.ignored == 2 && std::fabs(r.average - 0.8 / 7) < 1e-9);
    // Old ones go; nonsense is not taken.
    a.add("NEW", ftx::DtAverage::kWindowMs + 1, 0.4);
    a.add("", ftx::DtAverage::kWindowMs + 1, 0.4);
    a.add("BAD", ftx::DtAverage::kWindowMs + 1, 9.0);
    r = a.result(ftx::DtAverage::kWindowMs + 1);
    CHECK(r.used == 1 && std::fabs(r.average - 0.4) < 1e-9);
    // Two groups with nothing near the middle: no answer rather than a wrong one.
    a.clear();
    a.add("A", 0, 0.0);
    a.add("B", 0, 2.0);
    CHECK(a.result(0).used == 0);
    std::printf(g_fail ? "%d FAILED\n" : "ALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
