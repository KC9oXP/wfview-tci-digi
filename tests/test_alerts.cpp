// Sound alerts: who is calling, the repeat limit and the clips (engine/alertcore.h).
#include "alertcore.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(x) \
    do \
    { \
        const bool ok = (x); \
        std::printf("  %s %s\n", ok ? "ok  " : "FAIL", #x); \
        if (!ok) \
            ++g_fail; \
    } while (0)

using namespace alerts;

static std::string show(const std::vector<Hit> &v)
{
    std::string s;
    for (const Hit &h : v)
        s += std::string(h.event == Calling ? "C:" : "W:") + h.call + " ";
    return s;
}
static std::string join(const std::vector<std::string> &v)
{
    std::string s;
    for (const std::string &w : v)
        s += (s.empty() ? "" : " ") + w;
    return s;
}
// Text one character at a time, as the decoders send it.
static std::string typed(CallWatch &w, const std::string &t, std::int64_t now = 100)
{
    std::string s;
    for (char c : t)
        s += show(w.text("CW", std::string(1, c), now));
    return s;
}

int main()
{
    std::printf("Text modes\n");
    {
        CallWatch w;
        w.myCall = "KC9OXP";
        CHECK(typed(w, "KC9OXP DE W1AW ") == "C:W1AW ");
        CHECK(w.tick(200).empty()); // named: no "someone is calling" after it
        CHECK(typed(w, "kc9oxp kc9oxp de k7xyz k ").find("C:K7XYZ") == 0);
        CHECK(w.tick(300).empty());
        CHECK(typed(w, "CQ CQ DE W1AW W1AW K ").empty());
        CHECK(typed(w, "K1ABC DE W1AW ").empty()); // someone else's QSO
        CHECK(w.tick(400).empty());
        CHECK(typed(w, "CQ CQ DE KC9OXP KC9OXP K ").empty()); // our own call as the sender
        CHECK(w.tick(500).empty());
        CHECK(typed(w, "CQ KC9OXP KC9OXP K ").empty());
        CHECK(w.tick(500).empty());
        CHECK(typed(w, "KC9OXP KC9OXP K ", 600).empty());
        CHECK(w.tick(605).empty());
        CHECK(show(w.tick(612)) == "C: ");
        CHECK(w.tick(630).empty()); // once
        CHECK(typed(w, "XKC9OXPQ KC9OX ", 700).empty());
        CHECK(w.tick(720).empty());
    }
    std::printf("Signals are kept apart\n");
    {
        CallWatch w;
        w.myCall = "KC9OXP";
        CHECK(w.text("CW#1", "KC9OXP ", 10).empty());
        CHECK(w.text("CW#2", "DE W1AW ", 11).empty());
        CHECK(show(w.tick(30)) == "C: ");
    }
    std::printf("No own call set: nobody calls you\n");
    {
        CallWatch w;
        CHECK(typed(w, "KC9OXP DE W1AW ").empty() && w.tick(200).empty());
        CHECK(w.ft("KC9OXP W1AW FN31").empty());
    }
    std::printf("FT8 / FT4\n");
    {
        CallWatch w;
        w.myCall = "KC9OXP";
        CHECK(show(w.ft("KC9OXP WL7OU BP51")) == "C:WL7OU ");
        CHECK(show(w.ft("KC9OXP WL7OU -15")) == "C:WL7OU ");
        // Anything with my call in it counts; a sign-off is marked as one.
        for (const char *m : {"KC9OXP WL7OU RR73", "KC9OXP WL7OU 73", "KC9OXP WL7OU RRR"})
            CHECK(show(w.ft(m)) == "C:WL7OU " && w.ft(m)[0].signoff);
        for (const char *m : {"KC9OXP WL7OU", "KC9OXP WL7OU R BP51", "KC9OXP WL7OU R-10", "KC9OXP WL7OU 559 AK",
                              "KC9OXP WL7OU 2A AK", "KC9OXP WL7OU R 1B MI", "TU; KC9OXP WL7OU R 559 AK",
                              "W1AW RR73; KC9OXP <WL7OU> -10"})
            CHECK(show(w.ft(m)) == "C:WL7OU " && !w.ft(m).empty());
        CHECK(!w.ft("KC9OXP WL7OU -10")[0].signoff);
        CHECK(show(w.ft("KC9OXP RR73; W1AW <WL7OU> -10")) == "C:WL7OU ");
        CHECK(show(w.ft("<KC9OXP> PJ4/K1ABC RR73")) == "C:PJ4/K1ABC ");
        CHECK(show(w.ft("KC9OXP <...> -10")) == "C: ");
        CHECK(show(w.ft("KC9OXP TNX 73")) == "C: ");
        // My own messages.
        for (const char *m : {"CQ KC9OXP EN71", "CQ DX KC9OXP EN71", "WL7OU KC9OXP RR73", "<...> KC9OXP -10",
                              "WL7OU KC9OXP R 559 IN", "DE KC9OXP"})
            CHECK(w.ft(m).empty());
        CHECK(w.ft("CQ WL7OU BP51").empty());
        CHECK(w.ft("K1ABC WL7OU -15").empty());
        CHECK(w.ft("WL7OU KC9OXP EN71").empty());
        w.watch = watchList("wl7ou, VK9*;  3Y0J");
        CHECK(w.watch.size() == 3);
        CHECK(show(w.ft("CQ WL7OU BP51")) == "W:WL7OU ");
        CHECK(show(w.ft("K1ABC VK9XY RR73")) == "W:VK9XY ");
        CHECK(show(w.ft("KC9OXP 3Y0J -10")) == "C:3Y0J W:3Y0J ");
        CHECK(w.ft("CQ VK3GG QF22").empty());
        CHECK(typed(w, "CQ CQ DE VK9XY K ") == "W:VK9XY ");
        CHECK(watchList("*").empty() && watchList("").empty());
    }
    std::printf("Repeat limit\n");
    {
        RepeatLimit r;
        CHECK(r.due(Calling, "WL7OU", 1000, 300));
        CHECK(!r.due(Calling, "WL7OU", 1030, 300));
        for (int t = 1060; t < 1600; t += 30)
            if (r.due(Calling, "WL7OU", t, 300))
                ++g_fail;
        CHECK(!r.due(Calling, "WL7OU", 1620, 300)); // still calling after 10 minutes
        CHECK(r.due(Calling, "W1AW", 1621, 300)); // someone else
        CHECK(!r.due(Calling, "", 1640, 300)); // unnamed right after a named one
        CHECK(r.due(Watched, "WL7OU", 1641, 300));
        CHECK(r.due(Calling, "WL7OU", 2000, 300)); // back after a break
        CHECK(r.due(Calling, "", 2400, 300));
    }
    std::printf("Clips\n");
    {
        CHECK(join(clips(Calling, "WL7OU", true)) == "w l 7 o u is_calling_you");
        CHECK(join(clips(Watched, "KC9OXP/P", true)) == "k c 9 o x p portable heard");
        CHECK(join(clips(Calling, "VE3/W1AW", true)) == "v e 3 slash w 1 a w is_calling_you");
        CHECK(join(clips(Calling, "", true)) == "station_calling_you");
        CHECK(join(clips(Calling, "WL7OU", false)) == "calling_you");
        CHECK(join(clips(Watched, "WL7OU", false)) == "watched_call_heard");
        CHECK(morseText(Calling, "WL7OU", "KC9OXP") == "WL7OU" && morseText(Calling, "", "KC9OXP") == "KC9OXP");
        CHECK(morseText(NoPower, "", "KC9OXP").empty());
    }
    std::printf(g_fail ? "\nFAILED: %d\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
