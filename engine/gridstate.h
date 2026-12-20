#pragma once

// US state / Canadian province / Australian state from a 4-character grid square, for the
// decode lines (an FT8 CQ carries the grid, not the state). resources/gridstate.txt holds, per
// grid, the areas covering it, most first (made by tools/make-gridstate.py). Qt-free.

#include "ctydat.h"

#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace gs
{

// ISO country of a cty.dat entity, for the countries the table covers ("" otherwise).
inline std::string isoFor(const std::string &entity)
{
    if (entity == "United States" || entity == "Alaska" || entity == "Hawaii")
        return "US";
    if (entity == "Canada")
        return "CA";
    if (entity == "Australia")
        return "AU";
    return std::string();
}

class Table
{
public:
    size_t load(const std::string &text)
    {
        m_map.clear();
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream f(line);
            std::string grid, area;
            f >> grid;
            std::vector<std::string> &v = m_map[cty::upper(grid)];
            while (f >> area)
                v.push_back(area);
        }
        return m_map.size();
    }
    size_t size() const
    {
        return m_map.size();
    }
    // "IN" for ("EN71", "US"): the area of that country covering most of the grid; "" if none.
    std::string lookup(const std::string &grid, const std::string &iso) const
    {
        if (grid.size() < 4 || iso.empty())
            return std::string();
        const auto it = m_map.find(cty::upper(grid.substr(0, 4)));
        if (it == m_map.end())
            return std::string();
        const std::string prefix = iso + '-';
        for (const std::string &a : it->second)
            if (a.compare(0, prefix.size(), prefix) == 0)
                return a.substr(prefix.size());
        return std::string();
    }

private:
    std::unordered_map<std::string, std::vector<std::string>> m_map;
};

} // namespace gs
