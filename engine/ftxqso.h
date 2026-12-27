#pragma once

// FT8 / FT4: message parsing and WSJT-X-style QSO sequencing (Qt-free).
//
// The decoders and encoders are WSJT-X's own Fortran code (engine/wsjtx,
// loaded at run time by src/FtxLibrary). This file is the part of WSJT-X's
// main window that decides what to send next: the six standard messages
// (Tx1..Tx6), double-clicking a decode, and auto-sequencing - following
// WSJT-X 3.0's MainWindow::processMessage for the standard (non-contest)
// exchange:
//
//   Tx1  DX MYCALL MYGRID     Tx4  DX MYCALL RR73 (or RRR)
//   Tx2  DX MYCALL -12        Tx5  DX MYCALL 73
//   Tx3  DX MYCALL R-12       Tx6  CQ MYCALL MYGRID
//
// As in WSJT-X with Auto Seq on: the first 73 or RR73 we send logs the QSO
// and turns Enable Tx off (the next message becomes Tx6).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace ftx
{

enum class Mode
{
    FT8,
    FT4
};

struct ModeInfo
{
    const char *name;
    double periodSec; // T/R period
    int decodeSamples; // 12 kHz samples handed to the decoder, from the slot start
    double txDelaySec; // the signal starts this far into the slot (WSJT-X Modulator)
    double txSec; // length of the transmission
    double widthHz; // signal bandwidth
    // A transmission may start this late into the slot (its start is cut off), as in WSJT-X:
    // up to 75 % of the period, so Enable Tx / a double-click in your own period sends at once.
    double lateStartSec;
    // A message changed while transmitting (late decode, Now) is swapped in this long after the start.
    double swapSec;
};

inline const ModeInfo &info(Mode m)
{
    static const ModeInfo ft8 {"FT8", 15.0, 180000, 0.5, 79 * 1920 / 12000.0, 50.0, 0.75 * 15.0, 2.0};
    static const ModeInfo ft4 {"FT4", 7.5, 72576, 0.3, 105 * 576 / 12000.0, 83.3, 0.75 * 7.5, 1.0};
    return m == Mode::FT4 ? ft4 : ft8;
}

// The audio frequency used everywhere (as in WSJT-X) is that of the lowest tone. The middle of the
// signal is this much above it: FT8 8 tones 6.25 Hz apart, FT4 4 tones 20.83 Hz apart.
inline double centreOffsetHz(Mode m)
{
    return m == Mode::FT4 ? 1.5 * 12000.0 / 576.0 : 3.5 * 6.25;
}

// Slot arithmetic (UTC milliseconds).
inline long long periodMs(Mode m)
{
    return m == Mode::FT4 ? 7500 : 15000;
}
inline long long slotStart(Mode m, long long utcMs)
{
    const long long p = periodMs(m);
    return utcMs - ((utcMs % p) + p) % p;
}
// WSJT-X "Tx even/1st": the first slot of each pair (FT8 :00 and :30, FT4 :00.0 :15.0 ...).
inline bool isFirstSlot(Mode m, long long slotMs)
{
    const long long p = periodMs(m);
    return ((slotMs / p) % 2) == 0;
}
// hhmmss of a slot (the decoder's nutc).
inline int hhmmss(long long utcMs)
{
    const long long s = ((utcMs / 1000) % 86400 + 86400) % 86400;
    return int(s / 3600) * 10000 + int((s / 60) % 60) * 100 + int(s % 60);
}

// ---------------------------------------------------------------------------
// Words, calls, grids, reports
// ---------------------------------------------------------------------------

inline std::string upper(std::string s)
{
    for (char &c : s)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
inline std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}
inline std::vector<std::string> words(const std::string &s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s)
    {
        if (c == ' ' || c == '\t')
        {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        }
        else
            cur.push_back(c);
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}
inline std::string stripHash(std::string w) // "<W1AW>" -> "W1AW"
{
    w.erase(std::remove(w.begin(), w.end(), '<'), w.end());
    w.erase(std::remove(w.begin(), w.end(), '>'), w.end());
    return w;
}
inline bool isGrid4(const std::string &w)
{
    if (w.size() != 4 || w == "RR73")
        return false;
    return w[0] >= 'A' && w[0] <= 'R' && w[1] >= 'A' && w[1] <= 'R' && std::isdigit(static_cast<unsigned char>(w[2]))
        && std::isdigit(static_cast<unsigned char>(w[3]));
}
inline bool isGrid(const std::string &g) // 4 or 6 characters, any case
{
    const std::string u = upper(g);
    if (u.size() == 4)
        return isGrid4(u);
    if (u.size() == 6)
        return isGrid4(u.substr(0, 4)) && u[4] >= 'A' && u[4] <= 'X' && u[5] >= 'A' && u[5] <= 'X';
    return false;
}
inline std::string grid4(const std::string &g)
{
    const std::string u = upper(trim(g));
    return u.size() >= 4 && isGrid4(u.substr(0, 4)) ? u.substr(0, 4) : std::string();
}
// Something that looks like a call sign: letters and digits (and '/'), at least one of each.
inline bool isCall(const std::string &w)
{
    if (w.size() < 3 || w.size() > 13 || w == "RR73" || w == "RRR")
        return false;
    bool digit = false, alpha = false;
    for (char c : w)
    {
        if (std::isdigit(static_cast<unsigned char>(c)))
            digit = true;
        else if (std::isalpha(static_cast<unsigned char>(c)))
            alpha = true;
        else if (c != '/')
            return false;
    }
    return digit && alpha;
}
// The call without a prefix or suffix ("PJ4/K1ABC/P" -> "K1ABC"), as WSJT-X compares calls.
inline std::string baseCall(const std::string &call)
{
    const std::string c = upper(stripHash(trim(call)));
    const size_t a = c.find('/');
    if (a == std::string::npos)
        return c;
    const std::string first = c.substr(0, a);
    const std::string rest = c.substr(a + 1);
    const size_t b = rest.find('/');
    const std::string second = b == std::string::npos ? rest : rest.substr(0, b);
    // The longer part with a digit is the call (K1ABC/P, VE3/K1ABC); suffixes are short.
    if (b != std::string::npos)
        return second; // PFX/CALL/SFX
    if (second.size() <= 3 && first.size() > second.size())
        return first; // CALL/P, CALL/QRP
    return second.size() >= first.size() ? second : first;
}
inline bool sameCall(const std::string &a, const std::string &b)
{
    return !a.empty() && !b.empty() && baseCall(a) == baseCall(b);
}
// A report word: "-12", "+05", "R-12", "R+05".
inline bool parseReport(const std::string &w, int &value, bool &roger)
{
    size_t i = 0;
    roger = false;
    if (!w.empty() && w[0] == 'R')
    {
        roger = true;
        i = 1;
    }
    if (w.size() != i + 3 || (w[i] != '+' && w[i] != '-'))
        return false;
    if (!std::isdigit(static_cast<unsigned char>(w[i + 1])) || !std::isdigit(static_cast<unsigned char>(w[i + 2])))
        return false;
    value = (w[i + 1] - '0') * 10 + (w[i + 2] - '0');
    if (w[i] == '-')
        value = -value;
    return true;
}
// WSJT-X's report format: sign and two digits, -50..+49.
inline std::string formatReport(int snr)
{
    snr = std::clamp(snr, -50, 49);
    char b[8];
    std::snprintf(b, sizeof(b), "%+03d", snr);
    return b;
}

// ---------------------------------------------------------------------------
// A decoded (or typed) message
// ---------------------------------------------------------------------------

struct Message
{
    std::string text; // as decoded, trimmed
    std::vector<std::string> w; // words, <> removed
    bool cq = false; // CQ, QRZ (and "CQ DX", "CQ POTA", "CQ 123" ...)
    std::string cqMod; // "DX", "POTA", ...
    std::string to; // first call ("CQ" for a CQ)
    std::string from; // second call: who sent it
    std::string grid; // 4-character locator, if sent
    bool hasReport = false;
    bool roger = false; // "R-12", or "R" before a grid
    int report = 0;
    bool rrr = false, rr73 = false, s73 = false;
    bool standard = false; // a standard two-call message or a CQ (not free text)
};

inline Message parse(const std::string &text)
{
    Message m;
    m.text = trim(text);
    for (const std::string &x : words(upper(m.text)))
        m.w.push_back(stripHash(x));
    const auto &w = m.w;
    if (w.empty())
        return m;
    if (w[0] == "CQ" || w[0] == "QRZ")
    {
        m.cq = true;
        m.to = w[0];
        if (w.size() == 2)
            m.from = w[1];
        else if (w.size() == 3)
        {
            if (isGrid4(w[2]))
            {
                m.from = w[1];
                m.grid = w[2];
            }
            else
            {
                m.cqMod = w[1];
                m.from = w[2];
            }
        }
        else if (w.size() >= 4)
        {
            m.cqMod = w[1];
            m.from = w[2];
            if (isGrid4(w[3]))
                m.grid = w[3];
        }
        m.standard = isCall(m.from);
        return m;
    }
    if (w.size() < 2)
        return m;
    m.to = w[0];
    m.from = w[1];
    m.standard = (isCall(m.to) || m.to == "DE") && isCall(m.from) && w.size() <= 4;
    if (w.size() >= 3)
    {
        const std::string &x = w[2];
        int v = 0;
        bool r = false;
        if (x == "RRR")
            m.rrr = true;
        else if (x == "RR73")
            m.rr73 = true;
        else if (x == "73")
            m.s73 = true;
        else if (parseReport(x, v, r))
        {
            m.hasReport = true;
            m.report = v;
            m.roger = r;
        }
        else if (isGrid4(x))
            m.grid = x;
        else if (x == "R" && w.size() >= 4)
        {
            m.roger = true;
            if (isGrid4(w[3]))
                m.grid = w[3];
            else if (parseReport(w[3], v, r))
            {
                m.hasReport = true;
                m.report = v;
            }
        }
        else
            m.standard = false;
    }
    return m;
}

inline bool isSignoff(const Message &m)
{
    return m.rr73 || m.s73;
}

// ---------------------------------------------------------------------------
// The QSO in progress and what to send next
// ---------------------------------------------------------------------------

enum Progress
{
    Calling = 0, // calling CQ (Tx6)
    Replying = 1, // calling a station (Tx1)
    Report = 2, // sent / sending the report (Tx2)
    RogerReport = 3, // Tx3
    Rogers = 4, // Tx4 RR73 / RRR
    Signoff = 5 // Tx5 73
};

struct QsoOptions
{
    bool rr73 = true; // Tx4 is RR73 (else RRR)
    bool skipTx1 = false; // answer a CQ with the report (Tx2), as WSJT-X with Tx1 disabled
};

class Qso
{
public:
    QsoOptions opt;
    // UTC now, kept up to date by the caller: ages what is remembered about each station.
    long long nowMs = 0;

    // What a QSO got to with one station: kept when you change to another station and come back.
    struct Station
    {
        bool hasSent = false; // a report was really transmitted
        int rptSent = 0;
        std::string rptRcvd;
        long long startMs = 0; // our first transmission to it
        long long lastMs = 0;
        bool logged = false;
    };
    static constexpr long long keepStationMs = 30LL * 60 * 1000;
    // nullptr: nothing, or too long ago.
    const Station *station(const std::string &call) const
    {
        const auto it = m_stations.find(baseCall(upper(trim(call))));
        return it != m_stations.end() && nowMs - it->second.lastMs <= keepStationMs ? &it->second : nullptr;
    }
    // The grid a station sent (its CQ, or a call to anyone), for a QSO that starts without one.
    void learnGrid(const std::string &call, const std::string &grid)
    {
        if (!isCall(call) || !isGrid(grid))
            return;
        if (m_grids.size() > 5000)
            m_grids.clear();
        m_grids[baseCall(upper(call))] = upper(grid);
    }
    std::string knownGrid(const std::string &call) const
    {
        const auto it = m_grids.find(baseCall(upper(trim(call))));
        return it == m_grids.end() ? std::string() : it->second;
    }

    void setMyCall(const std::string &c)
    {
        m_my = upper(trim(c));
    }
    void setMyGrid(const std::string &g)
    {
        m_myGrid = grid4(g);
    }
    std::string myCall() const
    {
        return m_my;
    }
    std::string myGrid4() const
    {
        return m_myGrid;
    }

    std::string dxCall() const
    {
        return m_dx;
    }
    std::string dxGrid() const
    {
        return m_dxGrid;
    }
    // Our report of them (from their SNR).
    int reportSent() const
    {
        return m_rptSent;
    }
    // Their report of us, as received ("-07"); empty until received.
    std::string reportRcvd() const
    {
        return m_rptRcvd;
    }
    Progress progress() const
    {
        return m_progress;
    }
    int nextTx() const
    {
        return m_next;
    }
    bool loggedThisQso() const
    {
        return m_logged;
    }

    void setDx(const std::string &call, const std::string &grid)
    {
        const std::string c = upper(trim(call));
        const std::string g = upper(trim(grid));
        if (!sameCall(c, m_dx))
        {
            m_rptRcvd.clear();
            m_logged = false;
            // Back to a station worked a moment ago: go on from there.
            if (const Station *s = c.empty() ? nullptr : station(c))
            {
                m_rptRcvd = s->rptRcvd;
                m_logged = s->logged;
                if (s->hasSent)
                    m_rptSent = s->rptSent;
            }
            m_dxGrid = g.empty() ? knownGrid(c) : g;
        }
        else
            m_dxGrid = g;
        m_dx = c;
        learnGrid(c, g);
    }
    void setDxGrid(const std::string &grid)
    {
        m_dxGrid = upper(trim(grid));
    }
    void setReportSent(int snr)
    {
        m_rptSent = std::clamp(snr, -50, 49);
    }
    void setReportRcvd(const std::string &r)
    {
        m_rptRcvd = r;
    }
    void setNext(int n) // choosing a message by hand (WSJT-X's radio buttons / Now)
    {
        m_next = std::clamp(n, 1, 6);
        m_progress = progressFor(m_next);
    }
    void clearDx()
    {
        m_dx.clear();
        m_dxGrid.clear();
        m_rptRcvd.clear();
        m_logged = false;
    }
    void callCq()
    {
        m_next = 6;
        m_progress = Calling;
    }
    void markLogged()
    {
        m_logged = true;
        remember();
    }

    // The six standard messages (empty where they cannot be made yet).
    std::string standard(int n) const
    {
        const std::string dx = m_dx;
        const std::string me = m_my;
        if (me.empty())
            return std::string();
        if (n == 6)
            return trim("CQ " + me + (m_myGrid.empty() || me.find('/') != std::string::npos ? "" : " " + m_myGrid));
        if (dx.empty())
            return std::string();
        const std::string head = dx + " " + me;
        switch (n)
        {
        case 1:
            return trim(head
                        + (m_myGrid.empty() || me.find('/') != std::string::npos || dx.find('/') != std::string::npos
                               ? ""
                               : " " + m_myGrid));
        case 2:
            return head + " " + formatReport(m_rptSent);
        case 3:
            return head + " R" + formatReport(m_rptSent);
        case 4:
            return head + (opt.rr73 ? " RR73" : " RRR");
        case 5:
            return head + " 73";
        default:
            return std::string();
        }
    }

    static Progress progressFor(int n)
    {
        switch (n)
        {
        case 1:
            return Replying;
        case 2:
            return Report;
        case 3:
            return RogerReport;
        case 4:
            return Rogers;
        case 5:
            return Signoff;
        default:
            return Calling;
        }
    }

    // Is this decode for us to act on while auto-sequencing (WSJT-X readFromStdout)?
    // Addressed to us, and from the station we work - or anyone while we call CQ.
    bool wantsAuto(const Message &m, bool sentFirst73) const
    {
        if (!m.standard || m.cq || m_my.empty())
            return false;
        if (!sameCall(m.to, m_my))
            return false;
        if (m_progress == Calling)
            return true;
        return !sentFirst73 && sameCall(m.from, m_dx);
    }

    // While we call a station (Tx1, or Tx2 with Tx1 skipped) it works someone else near our
    // TX frequency: WSJT-X halts the transmission so as not to QRM them.
    bool shouldHaltFor(const Message &m) const
    {
        if (!(m_progress == Replying || (opt.skipTx1 && m_progress == Report)))
            return false;
        if (!m.standard || m.cq || m.to == "DE" || sameCall(m.to, m_my))
            return false;
        return sameCall(m.from, m_dx);
    }

    struct Result
    {
        bool acted = false; // the next message (or the QSO) changed
        bool logNow = false; // log the QSO now (73 received after our RR73)
        bool stopTx = false; // turn Enable Tx off (QSO over)
    };

    // React to a message (auto-sequencing, or doubleClick when the user double-clicked it).
    // snr: the decode's SNR (our report for them).
    Result process(const Message &m, int snr, bool doubleClick)
    {
        const Result r = react(m, snr, doubleClick);
        if (r.acted)
        {
            if (doubleClick)
                m_last73 = false; // chosen by hand: a 73 / RR73 now is the first of this answer
            remember();
        }
        return r;
    }

    // Our transmission of message n is starting. Returns true the first time a 73 / RR73 of
    // this QSO goes out (WSJT-X logs then, and with Auto Seq turns Enable Tx off).
    bool txStarting(int n, const std::string &text)
    {
        const Message m = parse(text);
        const bool toDx = !m_dx.empty() && sameCall(m.to, m_dx);
        const bool is73 = isSignoff(m) && toDx;
        // Not the first only if the message before was one to the same station: two QSOs can end
        // one right after the other.
        const bool first = is73 && !(m_last73 && sameCall(m_last73Call, m_dx));
        m_last73 = is73;
        m_last73Call = is73 ? m_dx : std::string();
        m_sentFirst73 = first;
        if (toDx)
        {
            Station &s = remember();
            if (s.startMs == 0)
                s.startMs = nowMs;
            if (m.hasReport)
            {
                s.hasSent = true;
                s.rptSent = m.report;
            }
        }
        (void)n;
        return first;
    }
    // The transmission just started was the first 73 / RR73 of the QSO (WSJT-X m_sentFirst73).
    bool sentFirst73() const
    {
        return m_sentFirst73;
    }

private:
    Station &remember()
    {
        Station &s = m_stations[baseCall(m_dx)];
        if (nowMs - s.lastMs > keepStationMs)
            s = Station();
        s.rptRcvd = m_rptRcvd;
        s.logged = m_logged;
        s.lastMs = nowMs;
        if (m_stations.size() > 2000)
        {
            const Station keep = s;
            m_stations.clear();
            return m_stations[baseCall(m_dx)] = keep;
        }
        return s;
    }
    // A new QSO with this station, also when the last one with it is already logged.
    void beginWith(const std::string &his, const std::string &grid)
    {
        setDx(his, grid.empty() ? knownGrid(his) : grid);
        const Station *s = station(his);
        if (m_logged || (s && nowMs - s->lastMs > 5 * 60 * 1000))
        {
            m_logged = false;
            m_rptRcvd.clear();
            m_stations.erase(baseCall(m_dx));
        }
    }

    Result react(const Message &m, int snr, bool doubleClick)
    {
        Result r;
        if (m.w.size() < 2 || m_my.empty())
            return r;
        std::string his = m.from;
        if (his.empty() || (doubleClick && sameCall(his, m_my)))
            return r; // no QSO with yourself
        if (!m.standard && !isSignoff(m) && m.text.find('<') == std::string::npos)
            return r;

        const bool toMe = sameCall(m.to, m_my);
        if (toMe)
        {
            // Don't call CQ when double-clicking the final 73 of our own QSO.
            if (doubleClick && m.s73)
                return r;
            const bool fromDx = sameCall(his, m_dx);
            if (!(fromDx || doubleClick || m_progress == Calling))
                return r;
            if (!m.grid.empty() && !m.roger)
            {
                // "MYCALL DX GRID": they answer our CQ (or call us) -> report.
                beginWith(his, m.grid);
                setReportSent(snr);
                setNext(2);
                r.acted = true;
                return r;
            }
            if (m.rrr || m.rr73 || (m.s73 && m_progress == Rogers))
            {
                if ((m_progress > Calling && m_progress < Rogers) || m.rrr || m.rr73)
                    setNextKeep(5);
                else if (m_progress == Rogers)
                {
                    // 73 after our RR73: the QSO is complete.
                    r.logNow = !m_logged;
                    r.stopTx = true;
                    m_next = 6;
                }
                else
                {
                    workThem(his, m.grid, snr);
                    r.acted = true;
                    return r;
                }
                if (m_progress >= RogerReport)
                    m_progress = Signoff;
                if (doubleClick && !sameCall(his, m_dx))
                    setDx(his, m.grid);
                r.acted = true;
                return r;
            }
            if (m.roger && (m.hasReport || !m.grid.empty()) && m_progress >= Replying)
            {
                // "MYCALL DX R-07"
                if (doubleClick && !sameCall(his, m_dx))
                    switchTo(his, m.grid, snr);
                if (m.hasReport)
                    m_rptRcvd = "R" + formatReport(m.report);
                m_next = 4;
                m_progress = Rogers;
                r.acted = true;
                return r;
            }
            if (m.hasReport)
            {
                // "MYCALL DX -07": they skipped Tx1 / answered our CQ with a report.
                if (!m.roger && m_logged && sameCall(his, m_dx))
                    beginWith(his, std::string());
                if (!sameCall(his, m_dx))
                {
                    if (m.roger)
                        switchTo(his, std::string(), snr);
                    else
                    {
                        beginWith(his, std::string());
                        setReportSent(snr);
                    }
                }
                m_rptRcvd = formatReport(m.report);
                if (m.roger)
                {
                    m_next = 4;
                    m_progress = Rogers;
                }
                else
                {
                    m_next = 3;
                    m_progress = RogerReport;
                }
                r.acted = true;
                return r;
            }
            if (m.s73 && m_progress >= Rogers)
            {
                m_next = 5;
                m_progress = Signoff;
                r.acted = true;
                return r;
            }
            if (!doubleClick)
                return r;
            if (!isSignoff(m))
            {
                // Anything else to us, double-clicked: send the report.
                setDx(his, m.grid);
                setReportSent(snr);
                m_next = 2;
                m_progress = Report;
                r.acted = true;
            }
            return r;
        }
        if (!doubleClick)
            return r;
        // Not to us: work the sender (a CQ, or a station in another QSO).
        if (m.cq || isCall(his))
        {
            if (!isCall(his))
                return r;
            workThem(his, m.grid, snr);
            r.acted = true;
        }
        return r;
    }

    // To a station that rogers our report: the report it had from us stays, if we sent one.
    void switchTo(const std::string &his, const std::string &grid, int snr)
    {
        setDx(his, grid);
        const Station *s = station(his);
        if (!s || !s->hasSent)
            setReportSent(snr);
    }
    void setNextKeep(int n)
    {
        m_next = n;
        if (n == 4)
            m_progress = Rogers;
        else if (n == 5)
            m_progress = Signoff;
    }
    void workThem(const std::string &his, const std::string &grid, int snr)
    {
        beginWith(his, grid);
        setReportSent(snr);
        if (opt.skipTx1)
        {
            m_next = 2;
            m_progress = Report;
        }
        else
        {
            m_next = 1;
            m_progress = Replying;
        }
    }

    std::string m_my, m_myGrid;
    std::string m_dx, m_dxGrid;
    int m_rptSent = -10;
    std::string m_rptRcvd;
    Progress m_progress = Calling;
    int m_next = 6;
    bool m_logged = false;
    bool m_last73 = false;
    std::string m_last73Call;
    std::map<std::string, Station> m_stations; // by base call
    std::map<std::string, std::string> m_grids;
    bool m_sentFirst73 = false;
};

// ---------------------------------------------------------------------------
// Doubtful calls to us
// ---------------------------------------------------------------------------

// WSJT-X marks a decode "?" below this quality.
constexpr double kLowQuality = 0.17;

// A decode of a-priori type 2 ("MyCall ??? ???") had our own call filled in by the decoder, over the
// whole band and in every period. Now and then noise passes the checksum that way: our call is always
// right in it, and the caller and the grid are random. So such a line is doubtful until its caller has
// been decoded another way, or in another period: a real station calls again, a made-up one does not.
class CallerCheck
{
public:
    static constexpr long long keepMs = 60LL * 60 * 1000;

    // Judges one decode and remembers its sender. Give it every decode once, in order.
    bool doubtful(const Message &m, int ap, double qual, long long slotMs)
    {
        const std::string from = upper(stripHash(m.from));
        const bool known = isCall(from);
        const bool sure = ap == 0 && qual >= kLowQuality;
        bool heard = false;
        if (known)
        {
            const auto it = m_heard.find(baseCall(from));
            heard = it != m_heard.end() && slotMs - it->second.slotMs <= keepMs
                && (it->second.sure || it->second.slotMs != slotMs);
            Heard &h = m_heard[baseCall(from)];
            // The first period stays, so a second message in the same period does not count as "again".
            if (!heard)
                h = {slotMs, sure};
            else
                h = {slotMs, true};
            if (m_heard.size() > 5000)
                forget(slotMs);
        }
        return ap == 2 && !heard;
    }

private:
    struct Heard
    {
        long long slotMs = 0;
        bool sure = false; // decoded without our call filled in, or in two periods
    };
    void forget(long long nowMs)
    {
        for (auto it = m_heard.begin(); it != m_heard.end();)
            it = nowMs - it->second.slotMs > keepMs ? m_heard.erase(it) : std::next(it);
    }
    std::map<std::string, Heard> m_heard; // by base call
};

} // namespace ftx
