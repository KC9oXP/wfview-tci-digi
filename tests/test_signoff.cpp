// Auto log: which macro texts end a QSO (engine/signoff.h).
#include "signoff.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(c) \
    do \
    { \
        if (!(c)) \
        { \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++g_fail; \
        } \
    } while (0)

int main()
{
    using signoff::has73;
    // the macros the program comes with
    CHECK(has73("{CALL} TU 73 DE {MYCALL} SK\n"));
    CHECK(has73("{CALL} TU 73 DE {MYCALL} <SK> "));
    CHECK(has73("{CALL} tu 73 de {MYCALL} sk\n"));
    CHECK(!has73("CQ CQ DE {MYCALL} {MYCALL} K\n"));
    CHECK(!has73("{CALL} DE {MYCALL} UR {RST} {RST} K\n"));
    // other ways to write it
    CHECK(has73("73"));
    CHECK(has73("TNX 73, GL"));
    CHECK(has73("73s"));
    CHECK(has73("best 73's"));
    CHECK(has73("CU AGN 73."));
    CHECK(has73("TU 73\n"));
    // not a sign-off
    CHECK(!has73(""));
    CHECK(!has73("QSY 14073"));
    CHECK(!has73("QSY 14.073"));
    CHECK(!has73("73.5 MHZ"));
    CHECK(!has73("UR NR 5973"));
    CHECK(!has73("W73AB"));
    CHECK(!has73("73/P"));
    CHECK(!has73("{73}"));
    std::printf(g_fail ? "FAILED: %d\n" : "test_signoff: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
