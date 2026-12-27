#pragma once

// Country lookup from AD1C's cty.dat (country-files.com), as WSJT-X does it
// (logbook/AD1CCty.cpp): longest matching prefix, exact "=CALL" entries, the
// (CQ) [ITU] {continent} overrides, and WSJT-X's rule for calls with a "/".
// Qt-free.

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace cty
{

struct Entity
{
    std::string name; // "United States"
    std::string prefix; // primary prefix "K"
    std::string continent; // NA, SA, EU, AF, AS, OC, AN
    int cqZone = 0;
    int ituZone = 0;
    bool waeOnly = false;
};

struct Record
{
    bool found = false;
    std::string name, prefix, continent;
    int cqZone = 0, ituZone = 0;
    bool waeOnly = false;
    std::string state; // from a "W1AW/8MI" suffix, else empty
};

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

// WSJT-X Radio::effective_prefix: "PJ4/K1ABC" -> "PJ4", "K1ABC/P" -> "K1ABC", "K1ABC/4" -> "K1ABC".
inline std::string effectivePrefix(const std::string &callIn)
{
    const std::string call = upper(callIn);
    const size_t slash = call.find('/');
    if (slash == std::string::npos)
        return call;
    const size_t right = call.size() - slash - 1;
    if (right >= slash)
        return call.substr(0, slash);
    const std::string suffix = call.substr(slash + 1);
    // Not a prefix: a single digit or A M P Q R, QRP, FD FF, AM MM, LH LT, LGT.
    const bool nonPrefix = (suffix.size() == 1
                            && (std::isdigit(static_cast<unsigned char>(suffix[0]))
                                || std::string("AMPQR").find(suffix[0]) != std::string::npos))
        || suffix == "QRP" || suffix == "FD" || suffix == "FF" || suffix == "AM" || suffix == "MM" || suffix == "LH"
        || suffix == "LT" || suffix == "LGT";
    return nonPrefix ? call.substr(0, slash) : suffix;
}

// US call district and CQ zone of a state ("MI" -> 8, 4); district -1 if it is not one.
struct UsState
{
    int district = -1;
    int cqZone = 0;
};
inline UsState usState(const std::string &s)
{
    static const std::unordered_map<std::string, UsState> t = {
        {"CT", {1, 5}}, {"MA", {1, 5}}, {"ME", {1, 5}}, {"NH", {1, 5}}, {"RI", {1, 5}}, {"VT", {1, 5}}, {"NJ", {2, 5}},
        {"NY", {2, 5}}, {"DC", {3, 5}}, {"DE", {3, 5}}, {"MD", {3, 5}}, {"PA", {3, 5}}, {"AL", {4, 4}}, {"FL", {4, 5}},
        {"GA", {4, 5}}, {"KY", {4, 4}}, {"NC", {4, 5}}, {"SC", {4, 5}}, {"TN", {4, 4}}, {"VA", {4, 5}}, {"AR", {5, 4}},
        {"LA", {5, 4}}, {"MS", {5, 4}}, {"NM", {5, 4}}, {"OK", {5, 4}}, {"TX", {5, 4}}, {"CA", {6, 3}}, {"HI", {6, 31}},
        {"AK", {7, 1}}, {"AZ", {7, 3}}, {"ID", {7, 3}}, {"MT", {7, 4}}, {"NV", {7, 3}}, {"OR", {7, 3}}, {"UT", {7, 3}},
        {"WA", {7, 3}}, {"WY", {7, 4}}, {"MI", {8, 4}}, {"OH", {8, 4}}, {"WV", {8, 5}}, {"IL", {9, 4}}, {"IN", {9, 4}},
        {"WI", {9, 4}}, {"CO", {0, 4}}, {"IA", {0, 4}}, {"KS", {0, 4}}, {"MN", {0, 4}}, {"MO", {0, 4}}, {"ND", {0, 4}},
        {"NE", {0, 4}}, {"SD", {0, 4}}};
    const auto it = t.find(s);
    return it == t.end() ? UsState() : it->second;
}

class Database
{
public:
    // Parses cty.dat text. Returns the number of entities read.
    size_t load(const std::string &text)
    {
        m_entities.clear();
        m_prefixes.clear();
        m_version.clear();
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty() || std::isspace(static_cast<unsigned char>(line[0])))
                continue; // continuation lines are read with their entity
            std::vector<std::string> f;
            std::string cur;
            for (char c : line)
            {
                if (c == ':')
                {
                    f.push_back(trim(cur));
                    cur.clear();
                }
                else
                    cur += c;
            }
            if (f.size() < 8)
                continue;
            Entity e;
            e.name = f[0];
            e.cqZone = std::atoi(f[1].c_str());
            e.ituZone = std::atoi(f[2].c_str());
            e.continent = f[3];
            e.prefix = f[7];
            if (!e.prefix.empty() && e.prefix[0] == '*')
            {
                e.prefix.erase(0, 1);
                e.waeOnly = true;
            }
            const int id = int(m_entities.size());
            m_entities.push_back(e);
            // the prefix list, up to ';'
            std::string detail;
            while (detail.find(';') == std::string::npos && std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                detail += line;
            }
            detail = detail.substr(0, detail.find(';'));
            std::string item;
            std::istringstream items(detail);
            while (std::getline(items, item, ','))
            {
                item = trim(item);
                if (item.empty())
                    continue;
                Prefix p;
                p.entity = id;
                if (item[0] == '=')
                {
                    p.exact = true;
                    item.erase(0, 1);
                }
                // overrides: (CQ) [ITU] <lat/lon> {cont} ~tz~
                std::string key;
                for (size_t i = 0; i < item.size(); ++i)
                {
                    const char c = item[i];
                    const char close = c == '(' ? ')'
                        : c == '['              ? ']'
                        : c == '<'              ? '>'
                        : c == '{'              ? '}'
                        : c == '~'              ? '~'
                                                : 0;
                    if (close)
                    {
                        const size_t end = item.find(close, i + 1);
                        if (end == std::string::npos)
                            break;
                        const std::string v = item.substr(i + 1, end - i - 1);
                        if (c == '(')
                            p.cq = std::atoi(v.c_str());
                        else if (c == '[')
                            p.itu = std::atoi(v.c_str());
                        else if (c == '{')
                            p.continent = v;
                        i = end;
                    }
                    else
                        key += c;
                }
                key = upper(key);
                if (p.exact && key.rfind("VER", 0) == 0 && key.size() == 11)
                    m_version = key;
                m_prefixes[key] = p;
            }
        }
        return m_entities.size();
    }

    size_t entities() const
    {
        return m_entities.size();
    }
    std::string version() const
    {
        return m_version;
    }

    Record lookup(const std::string &callIn) const
    {
        Record r;
        const std::string call = upper(trim(callIn));
        if (call.empty() || ends(call, "/MM") || ends(call, "/AM"))
            return r;
        std::string search = effectivePrefix(call);
        if (search != call)
        {
            const auto it = m_prefixes.find(call);
            if (it != m_prefixes.end() && it->second.exact)
                return make(it->second, call);
            if (usSuffix(call, r))
                return r;
        }
        while (!search.empty())
        {
            const auto it = m_prefixes.find(search);
            if (it != m_prefixes.end() && (!it->second.exact || call.size() == search.size()))
                return make(it->second, call);
            search.pop_back();
        }
        return r;
    }

    // WSJT-X's short form of an entity name for the decode lines ("U.S.A.", "Fed. Rep. of " dropped ...).
    static std::string shortName(std::string n)
    {
        const char *rep[][2] = {{"Islands", "Is."},
                                {"Island", "Is."},
                                {"North ", "N. "},
                                {"Northern ", "N. "},
                                {"South ", "S. "},
                                {"East ", "E. "},
                                {"Eastern ", "E. "},
                                {"West ", "W. "},
                                {"Western ", "W. "},
                                {"Central ", "C. "},
                                {" and ", " & "},
                                {"Republic", "Rep."},
                                {"United States of America", "U.S.A."},
                                {"United States", "U.S.A."},
                                {"Fed. Rep. of ", ""},
                                {"French ", "Fr."},
                                {"Asiatic", "AS"},
                                {"European", "EU"},
                                {"African", "AF"},
                                // WAE entities counted as their DXCC (WSJT-X without "Include extra WAE entities")
                                {"Bear Is.", "Svalbard"},
                                {"Shetland Is.", "Scotland"},
                                {"AF Italy", "Italy"},
                                {"Sicily", "Italy"},
                                {"Vienna Intl Ctr", "Austria"},
                                {"AF Turkey", "Turkey"},
                                {"EU Turkey", "Turkey"}};
        for (const auto &p : rep)
        {
            size_t pos = 0;
            const std::string from = p[0], to = p[1];
            while ((pos = n.find(from, pos)) != std::string::npos)
            {
                n.replace(pos, from.size(), to);
                pos += to.size();
            }
        }
        return n;
    }

private:
    struct Prefix
    {
        int entity = 0;
        bool exact = false;
        int cq = 0, itu = 0;
        std::string continent;
    };
    // Not in WSJT-X, which takes "W1AW/8MI" for Japan (8M) and "W1AW/5LA" for Liberia (5L):
    // a US call with its district and state after the "/" is in that state, and a number of
    // several digits (an anniversary, "/250") says nothing about the country. The state alone
    // ("/PA" is also the Netherlands) only for W1AW, which does not go abroad.
    bool usSuffix(const std::string &call, Record &r) const
    {
        const size_t slash = call.find('/');
        const std::string base = call.substr(0, slash), suffix = call.substr(slash + 1);
        if (suffix.size() >= 2 && suffix.find_first_not_of("0123456789") == std::string::npos)
        {
            r = lookup(base);
            return r.found;
        }
        const bool withDistrict = suffix.size() == 3 && std::isdigit(static_cast<unsigned char>(suffix[0]));
        if (!withDistrict && !(base == "W1AW" && suffix.size() == 2))
            return false;
        const std::string state = withDistrict ? suffix.substr(1) : suffix;
        const UsState us = usState(state);
        // Alaska is also signed with 0 (as KL0).
        if (us.district < 0 || (withDistrict && suffix[0] - '0' != us.district && !(state == "AK" && suffix[0] == '0')))
            return false;
        if (lookup(base).prefix != "K")
            return false;
        r = lookup(state == "AK" ? "KL7" : state == "HI" ? "KH6" : "W" + std::to_string(us.district));
        r.cqZone = us.cqZone;
        r.state = state;
        return r.found;
    }
    static bool ends(const std::string &s, const std::string &t)
    {
        return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
    }
    Record make(const Prefix &p, const std::string &call) const
    {
        Record r;
        if (p.entity < 0 || p.entity >= int(m_entities.size()))
            return r;
        const Entity *e = &m_entities[size_t(p.entity)];
        // WSJT-X: KG4 calls that are not 2x1 / 2x3 are the mainland US, not Guantanamo Bay.
        if (call.rfind("KG4", 0) == 0 && call.size() != 5 && call.size() != 3)
            for (const Entity &x : m_entities)
                if (x.prefix == "K")
                    e = &x;
        r.found = true;
        r.name = e->name;
        r.prefix = e->prefix;
        r.continent = p.continent.empty() ? e->continent : p.continent;
        r.cqZone = p.cq ? p.cq : e->cqZone;
        r.ituZone = p.itu ? p.itu : e->ituZone;
        r.waeOnly = e->waeOnly;
        return r;
    }

    std::vector<Entity> m_entities;
    std::unordered_map<std::string, Prefix> m_prefixes;
    std::string m_version;
};

} // namespace cty
