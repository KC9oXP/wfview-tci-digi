// FT8 / FT4 message parsing and WSJT-X-style QSO sequencing (engine/ftxqso.h):
// full QSOs from both sides, double-clicks, the halt rule and slot arithmetic.
#include "ftxqso.h"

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

using namespace ftx;

int main()
{
    std::printf("Parsing\n");
    {
        Message m = parse("CQ KC9OXP EN71");
        CHECK(m.cq && m.from == "KC9OXP" && m.grid == "EN71" && m.standard);
        m = parse("CQ DX W1AW FN31");
        CHECK(m.cq && m.cqMod == "DX" && m.from == "W1AW" && m.grid == "FN31");
        m = parse("CQ POTA K1ABC");
        CHECK(m.cq && m.cqMod == "POTA" && m.from == "K1ABC" && m.grid.empty());
        m = parse("KC9OXP W1AW -07");
        CHECK(m.to == "KC9OXP" && m.from == "W1AW" && m.hasReport && m.report == -7 && !m.roger);
        m = parse("KC9OXP W1AW R+05");
        CHECK(m.hasReport && m.report == 5 && m.roger);
        m = parse("KC9OXP W1AW RR73");
        CHECK(m.rr73 && isSignoff(m) && m.grid.empty());
        m = parse("KC9OXP W1AW RRR");
        CHECK(m.rrr && !isSignoff(m));
        m = parse("KC9OXP <PJ4/K1ABC> 73");
        CHECK(m.s73 && m.from == "PJ4/K1ABC");
        m = parse("TNX BOB 73 GL");
        CHECK(!m.standard);
        m = parse("KC9OXP W1AW R FN31");
        CHECK(m.roger && m.grid == "FN31");
        CHECK(isGrid4("EN71") && !isGrid4("RR73") && isGrid("en71ar") && !isGrid("EN7"));
        CHECK(grid4("en71ar") == "EN71");
        CHECK(formatReport(-7) == "-07" && formatReport(12) == "+12" && formatReport(-60) == "-50");
        CHECK(baseCall("PJ4/K1ABC") == "K1ABC" && baseCall("K1ABC/P") == "K1ABC" && baseCall("<W1AW>") == "W1AW");
        CHECK(sameCall("kc9oxp", "KC9OXP/P"));
    }

    std::printf("Messages\n");
    Qso q;
    q.setMyCall("KC9OXP");
    q.setMyGrid("EN71ar");
    CHECK(q.standard(6) == "CQ KC9OXP EN71");
    CHECK(q.standard(1).empty());
    q.setDx("W1AW", "FN31");
    q.setReportSent(-12);
    CHECK(q.standard(1) == "W1AW KC9OXP EN71");
    CHECK(q.standard(2) == "W1AW KC9OXP -12");
    CHECK(q.standard(3) == "W1AW KC9OXP R-12");
    CHECK(q.standard(4) == "W1AW KC9OXP RR73");
    CHECK(q.standard(5) == "W1AW KC9OXP 73");
    q.opt.rr73 = false;
    CHECK(q.standard(4) == "W1AW KC9OXP RRR");
    q.opt.rr73 = true;

    std::printf("We call CQ, W1AW answers\n");
    q.clearDx();
    q.callCq();
    {
        Message m = parse("KC9OXP W1AW FN31");
        CHECK(q.wantsAuto(m, false));
        Qso::Result r = q.process(m, -9, false);
        CHECK(r.acted && q.nextTx() == 2 && q.dxCall() == "W1AW" && q.dxGrid() == "FN31");
        CHECK(q.standard(2) == "W1AW KC9OXP -09");
        // A second caller in the same period is ignored now.
        Message m2 = parse("KC9OXP K1ABC FN42");
        CHECK(!q.wantsAuto(m2, false));
        CHECK(!q.txStarting(2, q.standard(2)));
        m = parse("KC9OXP W1AW R-11");
        CHECK(q.wantsAuto(m, false));
        r = q.process(m, -9, false);
        CHECK(r.acted && q.nextTx() == 4 && q.reportRcvd() == "R-11");
        // Sending RR73: the first 73 -> log, Enable Tx off.
        CHECK(q.txStarting(4, q.standard(4)));
        CHECK(q.sentFirst73());
        CHECK(!q.txStarting(4, q.standard(4))); // a repeat is not "first"
    }

    std::printf("We answer a CQ\n");
    Qso a;
    a.setMyCall("KC9OXP");
    a.setMyGrid("EN71");
    {
        Message m = parse("CQ W1AW FN31");
        Qso::Result r = a.process(m, -14, true);
        CHECK(r.acted && a.nextTx() == 1 && a.dxCall() == "W1AW" && a.progress() == Replying);
        CHECK(a.standard(1) == "W1AW KC9OXP EN71");
        CHECK(!a.wantsAuto(m, false)); // a CQ is never auto-processed
        // W1AW works someone else on our frequency: halt.
        CHECK(a.shouldHaltFor(parse("K1ABC W1AW -03")));
        CHECK(!a.shouldHaltFor(parse("CQ W1AW FN31")));
        CHECK(!a.shouldHaltFor(parse("KC9OXP W1AW -03")));
        m = parse("KC9OXP W1AW -05");
        CHECK(a.wantsAuto(m, false));
        r = a.process(m, -14, false);
        CHECK(r.acted && a.nextTx() == 3 && a.reportRcvd() == "-05");
        CHECK(a.standard(3) == "W1AW KC9OXP R-14");
        m = parse("KC9OXP W1AW RR73");
        r = a.process(m, -14, false);
        CHECK(r.acted && a.nextTx() == 5 && a.progress() == Signoff);
        CHECK(a.txStarting(5, a.standard(5))); // 73: log and stop
        // Their late 73 to us is not auto-processed after our first 73.
        CHECK(!a.wantsAuto(parse("KC9OXP W1AW 73"), true));
    }

    std::printf("Skip Tx1, and a station sends RRR\n");
    {
        Qso b;
        b.setMyCall("KC9OXP");
        b.setMyGrid("EN71");
        b.opt.skipTx1 = true;
        Qso::Result r = b.process(parse("CQ DX K1ABC FN42"), 3, true);
        CHECK(r.acted && b.nextTx() == 2 && b.standard(2) == "K1ABC KC9OXP +03");
        r = b.process(parse("KC9OXP K1ABC R-01"), 3, false);
        CHECK(r.acted && b.nextTx() == 4);
        b.txStarting(4, b.standard(4));
        // They did not copy RR73 and send 73 anyway: QSO complete -> log + stop.
        Qso c;
        c.setMyCall("KC9OXP");
        c.setDx("K1ABC", "");
        c.setNext(4);
        r = c.process(parse("KC9OXP K1ABC 73"), 0, false);
        CHECK(r.acted && r.logNow && r.stopTx && c.nextTx() == 6);
    }

    std::printf("Double-click a station in another QSO, and our own 73\n");
    {
        Qso d;
        d.setMyCall("KC9OXP");
        d.setMyGrid("EN71");
        Qso::Result r = d.process(parse("K1ABC W1AW RR73"), -2, true);
        CHECK(r.acted && d.dxCall() == "W1AW" && d.nextTx() == 1);
        r = d.process(parse("KC9OXP W1AW 73"), -2, true);
        CHECK(!r.acted); // the final 73 of a QSO is not answered
        r = d.process(parse("KC9OXP KC9OXP -01"), 0, true);
        CHECK(!r.acted); // never with ourselves
        r = d.process(parse("KC9OXP N0CALL -11"), -6, true);
        CHECK(r.acted && d.dxCall() == "N0CALL" && d.nextTx() == 3 && d.reportRcvd() == "-11");
    }

    std::printf("Two QSOs that end back to back (on the air 2026-12-27 16:30, K8USN was never offered)\n");
    {
        Qso q;
        q.setMyCall("KC9OXP");
        q.setMyGrid("EN71");
        long long t = 1798389030000LL;
        const auto rx = [&](const char *m, int snr, bool click)
        {
            q.nowMs = t += 7500;
            return q.process(parse(m), snr, click);
        };
        const auto tx = [&]()
        {
            q.nowMs = t += 7500;
            return q.txStarting(q.nextTx(), q.standard(q.nextTx()));
        };
        rx("KC9OXP K8USN EM90", -5, true);
        CHECK(!tx()); // K8USN KC9OXP -05
        const long long began = t;
        rx("KC9OXP NE5RO +13", 3, true); // to another caller before K8USN's R+07
        CHECK(q.dxCall() == "NE5RO" && q.reportRcvd() == "+13" && !tx()); // R+03
        rx("KC9OXP NE5RO RR73", 0, false);
        CHECK(q.standard(q.nextTx()) == "NE5RO KC9OXP 73" && tx()); // logged
        q.markLogged();
        q.callCq();
        rx("KC9OXP K8USN R+07", -2, true);
        CHECK(q.standard(q.nextTx()) == "K8USN KC9OXP RR73");
        CHECK(q.dxGrid() == "EM90" && q.reportRcvd() == "+07" && q.reportSent() == -5); // what we sent, not -2
        CHECK(tx()); // the fix: this one is offered too
        const Qso::Station *s = q.station("K8USN");
        CHECK(s && s->hasSent && s->rptSent == -5 && s->rptRcvd == "+07" && s->startMs == began);
        q.markLogged();
        q.callCq();
        // They missed it and send R+07 again: one more RR73, which ends the transmitting, not a new QSO.
        rx("KC9OXP K8USN R+07", -2, true);
        CHECK(q.loggedThisQso() && tx() && !tx());
        q.callCq();
        // The same station again, a new QSO: offered again, with nothing left from the first one.
        rx("KC9OXP K8USN EM90", -11, true);
        CHECK(!q.loggedThisQso() && q.reportRcvd().empty() && q.reportSent() == -11);
        // Changing station half-way in the exchange keeps the report just received.
        Qso h;
        h.setMyCall("KC9OXP");
        h.process(parse("CQ W1AW FN31"), -3, true);
        h.process(parse("KC9OXP N0CALL R-09"), -8, true);
        CHECK(h.dxCall() == "N0CALL" && h.reportRcvd() == "R-09" && h.reportSent() == -8 && h.nextTx() == 4);
        // A grid heard earlier fills in for a caller that sends only a report; too old: forgotten.
        h.learnGrid("K2MKR", "FN20");
        h.callCq();
        h.process(parse("KC9OXP K2MKR -07"), 1, false);
        CHECK(h.dxGrid() == "FN20");
        q.nowMs = t + Qso::keepStationMs + 1;
        CHECK(!q.station("NE5RO"));
    }

    std::printf("Doubtful calls to us (a2)\n");
    {
        const long long t = 1798353600000LL, p = 15000;
        CallerCheck c;
        // As heard overnight 2026-12-27: with and without "?", all made of noise.
        CHECK(c.doubtful(parse("KC9OXP NT3VOO R CC75"), 2, 0.10, t));
        CHECK(c.doubtful(parse("KC9OXP L23IQG R DO36"), 2, 0.30, t + 4 * p));
        // The same caller, another message in the same period: still not confirmed.
        CHECK(c.doubtful(parse("KC9OXP L23IQG -10"), 2, 0.30, t + 4 * p));
        // A real station calls again two periods later.
        CHECK(c.doubtful(parse("KC9OXP K7XYZ DN31"), 2, 0.30, t));
        CHECK(!c.doubtful(parse("KC9OXP K7XYZ DN31"), 2, 0.10, t + 2 * p));
        CHECK(!c.doubtful(parse("KC9OXP K7XYZ DN31"), 2, 0.10, t + 2 * p)); // and stays confirmed
        // Heard without help before (its CQ), then calls us: good at once, also as K1ABC/P.
        CHECK(!c.doubtful(parse("CQ K1ABC FN42"), 0, 0.9, t));
        CHECK(!c.doubtful(parse("KC9OXP K1ABC FN42"), 2, 0.12, t + p));
        CHECK(!c.doubtful(parse("KC9OXP K1ABC/P FN42"), 2, 0.12, t + 3 * p));
        // Not a2: never doubtful. A later a2 an hour on is judged afresh.
        CHECK(!c.doubtful(parse("KC9OXP W1AW -05"), 0, 0.05, t));
        CHECK(!c.doubtful(parse("KC9OXP W1AW RR73"), 3, 0.05, t + p));
        CHECK(c.doubtful(parse("KC9OXP K1ABC FN42"), 2, 0.5, t + 3 * p + CallerCheck::keepMs + p));
        // A caller not known cannot be confirmed.
        CHECK(c.doubtful(parse("KC9OXP <...> -10"), 2, 0.5, t));
        CHECK(c.doubtful(parse("KC9OXP <...> -10"), 2, 0.5, t + 2 * p));
    }

    std::printf("Slots\n");
    CHECK(slotStart(Mode::FT8, 1000LL * 3600 + 14999) == 1000LL * 3600);
    CHECK(slotStart(Mode::FT4, 7600) == 7500);
    CHECK(isFirstSlot(Mode::FT8, 30000) && !isFirstSlot(Mode::FT8, 45000));
    CHECK(isFirstSlot(Mode::FT4, 15000) && !isFirstSlot(Mode::FT4, 22500));
    CHECK(hhmmss(((13 * 60 + 34) * 60 + 30) * 1000LL) == 133430);
    CHECK(info(Mode::FT8).txSec > 12.6 && info(Mode::FT8).txSec < 12.7);

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
