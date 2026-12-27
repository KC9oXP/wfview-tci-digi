#pragma once

// FT8 / FT4: what the received DTs say about the computer's clock (Qt-free).
//
// Every decode carries a DT: how late (+) the signal started, by this computer's
// clock. One station's DT is its clock error and ours together; averaged over
// many stations theirs cancel and ours is left - plus the time the audio takes
// to get here (radio, wfview, network), which must be taken off, or the clock
// would be set late by that much.
//
//   DT = our clock error (+ fast) + audio delay + their lateness + nominal(mode)
//
// Each station counts once (its median over the window), so one that calls CQ
// for five minutes weighs no more than one heard once, and stations far from the
// rest are left out of the average.

#include "ftxqso.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ftx
{

// DT the decoder gives a station that is exactly on time. WSJT-X's FT4 transmissions start
// 0.3 s into the period with a 0.05 s ramp, while its FT4 decoder counts from 0.5 s
// (test_ftengine measures it).
constexpr double kNominalFt4 = -0.15;
inline double nominalDt(Mode m)
{
    return m == Mode::FT4 ? kNominalFt4 : 0.0;
}

class DtAverage
{
public:
    static constexpr long long kWindowMs = 5 * 60 * 1000;
    static constexpr int kMinStations = 5; // fewer: shown, but not good enough to set a clock by
    static constexpr double kMaxDt = 3.0;

    struct Result
    {
        double average = 0.0; // s, of the stations used
        double spread = 0.0; // s, standard deviation of the stations used
        int used = 0;
        int ignored = 0; // stations too far from the rest
        bool enough() const
        {
            return used >= kMinStations;
        }
    };

    void add(const std::string &station, long long ms, double dt)
    {
        if (station.empty() || !std::isfinite(dt) || std::fabs(dt) > kMaxDt)
            return;
        m_heard[station].emplace_back(ms, dt);
    }
    void clear()
    {
        m_heard.clear();
    }
    Result result(long long nowMs)
    {
        std::vector<double> v;
        for (auto it = m_heard.begin(); it != m_heard.end();)
        {
            auto &q = it->second;
            while (!q.empty() && nowMs - q.front().first > kWindowMs)
                q.pop_front();
            if (q.empty())
            {
                it = m_heard.erase(it);
                continue;
            }
            std::vector<double> own;
            for (const auto &p : q)
                own.push_back(p.second);
            v.push_back(median(own));
            ++it;
        }
        Result r;
        if (v.empty())
            return r;
        const double mid = median(v);
        std::vector<double> off;
        for (double x : v)
            off.push_back(std::fabs(x - mid));
        // 3 sigma from the median deviation, within 0.25 to 0.6 s.
        const double limit = std::clamp(3.0 * 1.4826 * median(off), 0.25, 0.6);
        double sum = 0.0, sq = 0.0;
        for (double x : v)
        {
            if (std::fabs(x - mid) > limit)
            {
                ++r.ignored;
                continue;
            }
            ++r.used;
            sum += x;
            sq += x * x;
        }
        if (r.used == 0) // two groups, nothing near the middle
            return r;
        r.average = sum / r.used;
        r.spread = std::sqrt(std::max(0.0, sq / r.used - r.average * r.average));
        return r;
    }

private:
    static double median(std::vector<double> v)
    {
        std::sort(v.begin(), v.end());
        const size_t n = v.size();
        return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    }
    std::map<std::string, std::deque<std::pair<long long, double>>> m_heard;
};

} // namespace ftx
