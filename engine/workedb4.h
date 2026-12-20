#pragma once

// Worked before and decode highlighting as in WSJT-X (logbook/WorkedBefore.cpp,
// widgets/displaytext.cpp, models/DecodeHighlightingModel.cpp): the log's calls,
// grids, DXCC entities, continents and CQ / ITU zones, overall and per band
// (optionally per mode), and the highlight list in priority order with
// WSJT-X's default colours. Qt-free.

#include "ctydat.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wb
{

// The order is WSJT-X's default priority (first wins).
enum Highlight
{
    MyCall,
    Continent,
    ContinentBand,
    CQZone,
    CQZoneBand,
    ITUZone,
    ITUZoneBand,
    DXCC,
    DXCCBand,
    Grid,
    GridBand,
    Call,
    CallBand,
    LotW,
    CQ,
    Tx,
    Count
};

constexpr std::int32_t kNone = -1; // no colour (keep the other)

struct Style
{
    Highlight type = CQ;
    bool enabled = true;
    std::int32_t fg = kNone; // 0xRRGGBB
    std::int32_t bg = kNone;
};

inline const char *key(Highlight h)
{
    static const char *k[] = {"MyCall",
                              "Continent",
                              "ContinentBand",
                              "CQZone",
                              "CQZoneBand",
                              "ITUZone",
                              "ITUZoneBand",
                              "DXCC",
                              "DXCCBand",
                              "Grid",
                              "GridBand",
                              "Call",
                              "CallBand",
                              "LotW",
                              "CQ",
                              "Tx"};
    return h >= 0 && h < Count ? k[h] : "";
}

inline const char *name(Highlight h) // as WSJT-X's Settings > Colors list
{
    static const char *n[] = {"My Call in message",
                              "New Continent",
                              "New Continent on Band",
                              "New CQ Zone",
                              "New CQ Zone on Band",
                              "New ITU Zone",
                              "New ITU Zone on Band",
                              "New DXCC",
                              "New DXCC on Band",
                              "New Grid",
                              "New Grid on Band",
                              "New Call",
                              "New Call on Band",
                              "LoTW User",
                              "CQ in message",
                              "Transmitted message"};
    return h >= 0 && h < Count ? n[h] : "";
}

inline Highlight fromKey(const std::string &k)
{
    for (int i = 0; i < Count; ++i)
        if (k == key(Highlight(i)))
            return Highlight(i);
    return Count;
}

// WSJT-X 3.0's default list (DecodeHighlightingModel::impl::defaults_).
inline std::vector<Style> defaults()
{
    return {{MyCall, true, kNone, 0xff6666},
            {Continent, true, kNone, 0xff0063},
            {ContinentBand, true, kNone, 0xff99c2},
            {CQZone, true, kNone, 0xffbf00},
            {CQZoneBand, true, kNone, 0xffe499},
            {ITUZone, false, kNone, 0xa6ff00},
            {ITUZoneBand, false, kNone, 0xddff99},
            {DXCC, true, kNone, 0xff00ff},
            {DXCCBand, true, kNone, 0xffaaff},
            {Grid, false, kNone, 0xff8000},
            {GridBand, false, kNone, 0xffcc99},
            {Call, false, kNone, 0x00ffff},
            {CallBand, false, kNone, 0x99ffff},
            {LotW, false, 0x990000, kNone},
            {CQ, true, kNone, 0x66ff66},
            {Tx, true, kNone, 0xffff00}};
}

// "#rrggbb" / "" (none) round trip for settings.
inline std::string toHex(std::int32_t c)
{
    if (c < 0)
        return std::string();
    char b[8];
    std::snprintf(b, sizeof(b), "#%06x", unsigned(c) & 0xffffffu);
    return b;
}
inline std::int32_t fromHex(const std::string &s)
{
    if (s.size() != 7 || s[0] != '#')
        return kNone;
    char *end = nullptr;
    const long v = std::strtol(s.c_str() + 1, &end, 16);
    return end && *end == 0 ? std::int32_t(v) : kNone;
}

// Settings text: "Key,enabled,fg,bg;Key,..." in priority order. Missing types are added in
// their default place; unknown ones dropped.
inline std::string save(const std::vector<Style> &list)
{
    std::string out;
    for (const Style &s : list)
    {
        if (!out.empty())
            out += ';';
        out += std::string(key(s.type)) + ',' + (s.enabled ? "1" : "0") + ',' + toHex(s.fg) + ',' + toHex(s.bg);
    }
    return out;
}
inline std::vector<Style> load(const std::string &text)
{
    std::vector<Style> out;
    bool seen[Count] = {};
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find(';', start);
        if (end == std::string::npos)
            end = text.size();
        const std::string item = text.substr(start, end - start);
        start = end + 1;
        std::vector<std::string> f;
        size_t a = 0;
        while (true)
        {
            const size_t b = item.find(',', a);
            f.push_back(item.substr(a, b == std::string::npos ? std::string::npos : b - a));
            if (b == std::string::npos)
                break;
            a = b + 1;
        }
        if (f.size() < 4)
            continue;
        const Highlight h = fromKey(f[0]);
        if (h == Count || seen[h])
            continue;
        seen[h] = true;
        out.push_back({h, f[1] == "1", fromHex(f[2]), fromHex(f[3])});
    }
    // A missing type goes right after the one before it in the default order.
    const std::vector<Style> def = defaults();
    for (size_t i = 0; i < def.size(); ++i)
    {
        if (seen[def[i].type])
            continue;
        size_t at = 0;
        for (size_t j = i; j-- > 0;)
        {
            const auto it = std::find_if(out.begin(), out.end(), [&](const Style &x) { return x.type == def[j].type; });
            if (it != out.end())
            {
                at = size_t(it - out.begin()) + 1;
                break;
            }
        }
        out.insert(out.begin() + std::ptrdiff_t(at), def[i]);
        seen[def[i].type] = true;
    }
    return out;
}

// The colours for a decode with these highlight types: the first enabled entry of the list
// that applies sets the background and/or text colour (a lower one can still give the
// colour the higher one leaves unset), as WSJT-X's set_colours does.
struct Colours
{
    std::int32_t fg = kNone, bg = kNone;
    Highlight top = Count; // the highest-priority type that applied
};
inline Colours pick(const std::vector<Style> &list, const std::vector<Highlight> &types)
{
    Colours c;
    for (auto it = list.rbegin(); it != list.rend(); ++it)
    {
        if (!it->enabled || std::find(types.begin(), types.end(), it->type) == types.end())
            continue;
        if (it->bg != kNone)
            c.bg = it->bg;
        if (it->fg != kNone)
            c.fg = it->fg;
        c.top = it->type;
    }
    return c;
}

// ---------------------------------------------------------------------------
// ADIF bands
// ---------------------------------------------------------------------------

inline std::string bandFor(std::int64_t hz)
{
    static const struct
    {
        std::int64_t lo, hi;
        const char *name;
    } b[] = {{135700, 137800, "2190m"},
             {472000, 479000, "630m"},
             {1800000, 2000000, "160m"},
             {3500000, 4000000, "80m"},
             {5060000, 5450000, "60m"},
             {7000000, 7300000, "40m"},
             {10100000, 10150000, "30m"},
             {14000000, 14350000, "20m"},
             {18068000, 18168000, "17m"},
             {21000000, 21450000, "15m"},
             {24890000, 24990000, "12m"},
             {28000000, 29700000, "10m"},
             {40000000, 45000000, "8m"},
             {50000000, 54000000, "6m"},
             {70000000, 71000000, "4m"},
             {144000000, 148000000, "2m"},
             {222000000, 225000000, "1.25m"},
             {420000000, 450000000, "70cm"}};
    for (const auto &x : b)
        if (hz >= x.lo && hz <= x.hi)
            return x.name;
    return std::string();
}

inline std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------------------
// Minimal ADIF reader (the fields worked-before needs)
// ---------------------------------------------------------------------------

struct AdifQso
{
    std::string call, grid, band, mode;
};

// Calls fn(AdifQso) for each record of an ADIF file's text (header skipped).
template <typename Fn> inline void readAdif(const std::string &text, Fn fn)
{
    size_t pos = 0;
    // header: anything before <EOH> when the file does not start with '<'
    {
        size_t first = text.find_first_not_of(" \t\r\n");
        if (first != std::string::npos && text[first] != '<')
        {
            std::string up = cty::upper(text.substr(0, std::min<size_t>(text.size(), 1 << 20)));
            const size_t eoh = up.find("<EOH>");
            if (eoh != std::string::npos)
                pos = eoh + 5;
        }
    }
    AdifQso q;
    std::string freq, submode;
    while (true)
    {
        const size_t lt = text.find('<', pos);
        if (lt == std::string::npos)
            break;
        const size_t gt = text.find('>', lt);
        if (gt == std::string::npos)
            break;
        const std::string tag = cty::upper(text.substr(lt + 1, gt - lt - 1));
        pos = gt + 1;
        if (tag == "EOR")
        {
            if (q.band.empty() && !freq.empty())
                q.band = bandFor(std::int64_t(std::atof(freq.c_str()) * 1e6 + 0.5));
            if (!submode.empty())
                q.mode = submode;
            if (!q.call.empty())
                fn(q);
            q = AdifQso();
            freq.clear();
            submode.clear();
            continue;
        }
        const size_t c1 = tag.find(':');
        if (c1 == std::string::npos)
            continue;
        const std::string field = tag.substr(0, c1);
        const size_t len = size_t(std::atoi(tag.c_str() + c1 + 1));
        const std::string value = text.substr(pos, std::min(len, text.size() - pos));
        pos += value.size();
        if (field == "CALL")
            q.call = cty::upper(cty::trim(value));
        else if (field == "GRIDSQUARE")
            q.grid = cty::upper(cty::trim(value)).substr(0, 4);
        else if (field == "BAND")
            q.band = lower(cty::trim(value));
        else if (field == "MODE")
            q.mode = cty::upper(cty::trim(value));
        else if (field == "SUBMODE")
            submode = cty::upper(cty::trim(value));
        else if (field == "FREQ")
            freq = cty::trim(value);
    }
}

// ---------------------------------------------------------------------------
// Worked before
// ---------------------------------------------------------------------------

struct Status
{
    bool call = false, callBand = false;
    bool dxcc = false, dxccBand = false;
    bool grid = false, gridBand = false;
    bool cont = false, contBand = false;
    bool cq = false, cqBand = false;
    bool itu = false, ituBand = false;
};

class Book
{
public:
    // mode: "" = any mode (WSJT-X default); otherwise matches only that mode.
    void add(const AdifQso &q, const cty::Database &db)
    {
        const std::string call = cty::upper(q.call);
        if (call.empty())
            return;
        const cty::Record r = db.lookup(call);
        const std::string ent = r.found ? cty::Database::shortName(r.name) : std::string();
        const std::string band = lower(q.band);
        const std::string mode = cty::upper(q.mode);
        const std::string grid = cty::upper(q.grid).substr(0, std::min<size_t>(4, q.grid.size()));
        for (const std::string &m : {std::string(), mode})
        {
            put("c", call, std::string(), m);
            put("c", call, band, m);
            if (!grid.empty())
            {
                put("g", grid, std::string(), m);
                put("g", grid, band, m);
            }
            if (!ent.empty())
            {
                put("d", ent, std::string(), m);
                put("d", ent, band, m);
                put("k", r.continent, std::string(), m);
                put("k", r.continent, band, m);
                put("q", std::to_string(r.cqZone), std::string(), m);
                put("q", std::to_string(r.cqZone), band, m);
                put("i", std::to_string(r.ituZone), std::string(), m);
                put("i", std::to_string(r.ituZone), band, m);
            }
        }
        ++m_count;
    }
    size_t qsos() const
    {
        return m_count;
    }
    void clear()
    {
        m_set.clear();
        m_count = 0;
    }

    Status status(const std::string &callIn,
                  const std::string &gridIn,
                  const std::string &bandIn,
                  const std::string &modeIn,
                  const cty::Database &db) const
    {
        Status s;
        const std::string call = cty::upper(callIn);
        const std::string band = lower(bandIn);
        const std::string mode = cty::upper(modeIn);
        const std::string grid = cty::upper(gridIn).substr(0, std::min<size_t>(4, gridIn.size()));
        s.call = has("c", call, std::string(), mode);
        s.callBand = has("c", call, band, mode);
        // No grid in the message: never "new grid" (WSJT-X).
        s.grid = grid.empty() || has("g", grid, std::string(), mode);
        s.gridBand = grid.empty() || has("g", grid, band, mode);
        const cty::Record r = db.lookup(call);
        if (!r.found)
        {
            // Unknown country: not flagged as new.
            s.dxcc = s.dxccBand = s.cont = s.contBand = s.cq = s.cqBand = s.itu = s.ituBand = true;
            return s;
        }
        const std::string ent = cty::Database::shortName(r.name);
        s.dxcc = has("d", ent, std::string(), mode);
        s.dxccBand = has("d", ent, band, mode);
        s.cont = has("k", r.continent, std::string(), mode);
        s.contBand = has("k", r.continent, band, mode);
        s.cq = has("q", std::to_string(r.cqZone), std::string(), mode);
        s.cqBand = has("q", std::to_string(r.cqZone), band, mode);
        s.itu = has("i", std::to_string(r.ituZone), std::string(), mode);
        s.ituBand = has("i", std::to_string(r.ituZone), band, mode);
        return s;
    }

private:
    void put(const char *kind, const std::string &v, const std::string &band, const std::string &mode)
    {
        m_set.insert(std::string(kind) + '|' + v + '|' + band + '|' + mode);
    }
    bool has(const char *kind, const std::string &v, const std::string &band, const std::string &mode) const
    {
        return m_set.count(std::string(kind) + '|' + v + '|' + band + '|' + mode) > 0;
    }
    std::unordered_set<std::string> m_set;
    size_t m_count = 0;
};

// The highlight types of a CQ (or QRZ) message from a station, as WSJT-X's appendWorkedB4.
inline std::vector<Highlight> cqTypes(const Status &s, bool lotwUser)
{
    std::vector<Highlight> t;
    if (!s.dxcc)
        t.push_back(DXCC);
    if (!s.dxccBand)
        t.push_back(DXCCBand);
    if (!s.grid)
        t.push_back(Grid);
    if (!s.gridBand)
        t.push_back(GridBand);
    if (!s.call)
        t.push_back(Call);
    if (!s.callBand)
        t.push_back(CallBand);
    if (!s.cont)
        t.push_back(Continent);
    if (!s.contBand)
        t.push_back(ContinentBand);
    if (!s.cq)
        t.push_back(CQZone);
    if (!s.cqBand)
        t.push_back(CQZoneBand);
    if (!s.itu)
        t.push_back(ITUZone);
    if (!s.ituBand)
        t.push_back(ITUZoneBand);
    if (lotwUser)
        t.push_back(LotW);
    t.push_back(CQ);
    return t;
}

// What WSJT-X appends after a CQ: the continent / zone for those highlights, else the country.
inline std::string appendage(Highlight top, const cty::Record &r)
{
    if (!r.found)
        return std::string();
    switch (top)
    {
    case Continent:
    case ContinentBand:
        return r.continent;
    case CQZone:
    case CQZoneBand:
        return "CQ Zone " + std::to_string(r.cqZone);
    case ITUZone:
    case ITUZoneBand:
        return "ITU Zone " + std::to_string(r.ituZone);
    default:
        return cty::Database::shortName(r.name);
    }
}

// LoTW users from ARRL's lotw-user-activity.csv ("CALL,YYYY-MM-DD,HH:MM:SS"), as WSJT-X:
// a user is one who uploaded within maxAgeDays of today (days since 1970-01-01).
class LotwUsers
{
public:
    void load(const std::string &csv, long todayDays, int maxAgeDays)
    {
        m_users.clear();
        size_t pos = 0;
        while (pos < csv.size())
        {
            size_t end = csv.find('\n', pos);
            if (end == std::string::npos)
                end = csv.size();
            const std::string line = csv.substr(pos, end - pos);
            pos = end + 1;
            const size_t c1 = line.find(',');
            if (c1 == std::string::npos || c1 + 11 > line.size())
                continue;
            const int y = std::atoi(line.c_str() + c1 + 1), m = std::atoi(line.c_str() + c1 + 6),
                      d = std::atoi(line.c_str() + c1 + 9);
            if (y < 1990 || m < 1 || d < 1)
                continue;
            if (todayDays - daysFromCivil(y, m, d) <= maxAgeDays)
                m_users.insert(cty::upper(line.substr(0, c1)));
        }
    }
    bool user(const std::string &call) const
    {
        return m_users.count(cty::upper(call)) > 0;
    }
    size_t size() const
    {
        return m_users.size();
    }
    static long daysFromCivil(int y, int m, int d) // Howard Hinnant's algorithm
    {
        y -= m <= 2;
        const long era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = unsigned(y - era * 400);
        const unsigned doy = unsigned((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + long(doe) - 719468;
    }

private:
    std::unordered_set<std::string> m_users;
};

// ---------------------------------------------------------------------------
// Importing WSJT-X's own colours from WSJT-X.ini ([Configuration] DecodeHighlighting=@Variant(...)).
// The value is a QDataStream (version Qt 4.0) of WSJT-X's HighlightItems list: per item the
// enum key as a C string, a bool, and two QBrush (style byte + QColor). QSettings writes the
// bytes with C-style escapes.
// ---------------------------------------------------------------------------

inline std::string iniUnescape(std::string v)
{
    v = cty::trim(v);
    std::string out;
    bool quoted = false;
    for (size_t i = 0; i < v.size(); ++i)
    {
        const char c = v[i];
        if (c == '"')
        {
            quoted = !quoted;
            continue;
        }
        if (c != '\\' || i + 1 >= v.size())
        {
            out += c;
            continue;
        }
        const char n = v[++i];
        auto hexv = [](char h) -> int
        {
            if (h >= '0' && h <= '9')
                return h - '0';
            if (h >= 'a' && h <= 'f')
                return h - 'a' + 10;
            if (h >= 'A' && h <= 'F')
                return h - 'A' + 10;
            return -1;
        };
        switch (n)
        {
        case 'a':
            out += '\a';
            break;
        case 'b':
            out += '\b';
            break;
        case 'f':
            out += '\f';
            break;
        case 'n':
            out += '\n';
            break;
        case 'r':
            out += '\r';
            break;
        case 't':
            out += '\t';
            break;
        case 'v':
            out += '\v';
            break;
        case 'x':
        {
            unsigned val = 0;
            while (i + 1 < v.size() && hexv(v[i + 1]) >= 0)
                val = val * 16 + unsigned(hexv(v[++i]));
            out += char(val & 0xff);
            break;
        }
        default:
            if (n >= '0' && n <= '7')
            {
                unsigned val = unsigned(n - '0');
                while (i + 1 < v.size() && v[i + 1] >= '0' && v[i + 1] <= '7')
                    val = val * 8 + unsigned(v[++i] - '0');
                out += char(val & 0xff);
            }
            else
                out += n; // \" \\ and anything else
        }
    }
    (void)quoted;
    return out;
}

namespace detail
{
struct Rd
{
    const std::string &b;
    size_t p;
    bool ok = true;
    unsigned u8()
    {
        if (p >= b.size())
        {
            ok = false;
            return 0;
        }
        return static_cast<unsigned char>(b[p++]);
    }
    unsigned u16()
    {
        const unsigned h = u8();
        return (h << 8) | u8();
    }
    unsigned u32()
    {
        const unsigned h = u16();
        return (h << 16) | u16();
    }
};
// A QBrush (stream version 7): style byte, then QColor: spec byte, alpha, r, g, b, pad (16-bit each).
inline bool brush(Rd &r, std::int32_t &colour)
{
    const unsigned style = r.u8();
    const unsigned spec = r.u8();
    r.u16(); // alpha
    const unsigned red = r.u16(), green = r.u16(), blue = r.u16();
    r.u16(); // pad
    if (!r.ok || style > 1 || spec > 5)
        return false; // only NoBrush / SolidPattern are expected
    colour = (style == 1 && spec == 1) ? std::int32_t(((red >> 8) << 16) | ((green >> 8) << 8) | (blue >> 8)) : kNone;
    return true;
}
} // namespace detail

// WSJT-X's enum names (its keys are ours) -> list in WSJT-X's priority order. Empty on failure.
inline std::vector<Style> fromWsjtxBlob(const std::string &bytes)
{
    // Find the list: a count n followed by n well-formed items reaching the end of the data.
    for (size_t start = 0; start + 4 < bytes.size() && start < 400; ++start)
    {
        detail::Rd r {bytes, start};
        const unsigned n = r.u32();
        if (n == 0 || n > 32)
            continue;
        std::vector<Style> out;
        bool good = true;
        for (unsigned i = 0; i < n && good; ++i)
        {
            const unsigned len = r.u32();
            if (!r.ok || len < 2 || len > 20 || r.p + len > bytes.size() || bytes[r.p + len - 1] != 0)
            {
                good = false;
                break;
            }
            const std::string k = bytes.substr(r.p, len - 1);
            r.p += len;
            const Highlight h = fromKey(k);
            const unsigned en = r.u8();
            Style s;
            s.type = h;
            s.enabled = en == 1;
            if (h == Count || en > 1 || !detail::brush(r, s.fg) || !detail::brush(r, s.bg))
                good = false;
            else
                out.push_back(s);
        }
        if (good && r.ok && out.size() == n && bytes.size() - r.p <= 2)
            return load(save(out)); // adds any types the file lacks
    }
    return {};
}

// Reads WSJT-X.ini text: the [Configuration] colours and the related options.
struct WsjtxIni
{
    std::vector<Style> colours; // empty when not found
    bool byMode = false;
    int lotwDays = 365;
    std::string myCall, myGrid;
};
inline WsjtxIni readWsjtxIni(const std::string &text)
{
    WsjtxIni w;
    std::string group;
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.size() > 1 && line[0] == '[')
        {
            group = line.substr(1, line.find(']') - 1);
            continue;
        }
        if (group != "Configuration")
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = cty::trim(line.substr(0, eq)), v = line.substr(eq + 1);
        if (k == "DecodeHighlighting")
        {
            const std::string raw = iniUnescape(v);
            if (raw.rfind("@Variant(", 0) == 0)
                w.colours = fromWsjtxBlob(raw.substr(9, raw.size() >= 10 ? raw.size() - 10 : 0));
        }
        else if (k == "HighlightByMode")
            w.byMode = cty::trim(v) == "true";
        else if (k == "LotWDaysSinceLastUpload")
            w.lotwDays = std::atoi(cty::trim(v).c_str());
        else if (k == "MyCall")
            w.myCall = cty::trim(v);
        else if (k == "MyGrid")
            w.myGrid = cty::trim(v);
    }
    return w;
}

} // namespace wb
