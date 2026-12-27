// Sound alerts: who is calling, whether an alert is due, and which clips say it. Qt-free so it can
// be tested with g++.
//
// CallWatch reads decoded text (CW, RTTY, PSK ...) one stream per signal, and FT8 / FT4 messages:
//   "KC9OXP DE W1AW"        W1AW is calling you
//   "KC9OXP KC9OXP K"       someone is calling you (no name; told after genericWaitSec)
//   "CQ DE W1AW", "DE W1AW" W1AW was heard (only if it is on the watch list)
// "DE KC9OXP" and "CQ KC9OXP" are your own call as the sender, so they are not calls to you.
#pragma once

#include "callspot.h"
#include "ftxqso.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace alerts
{
enum Event
{
    Calling, // someone is calling you
    Watched, // a call on the watch list was heard
    PictureStart, // SSTV
    PictureDone,
    Logged, // QSO logged
    TxStopped, // FT8 / FT4 stopped transmitting on its own (watchdog)
    NoPower, // TX output alarm
    LinkLost, // connection to wfview lost
    EventCount
};

inline bool hasMorse(Event e)
{
    return e == Calling || e == Watched || e == PictureDone || e == Logged;
}
// Worth hearing at once, also while transmitting.
inline bool urgent(Event e)
{
    return e == NoPower || e == LinkLost;
}

struct Hit
{
    Event event = Calling;
    std::string call; // empty: not known who
    std::string stream; // where it was heard (tick() only)
};

// The watch list: calls separated by spaces, commas or semicolons; "VK9*" = every call that starts so.
inline std::vector<std::string> watchList(const std::string &text)
{
    std::vector<std::string> out;
    std::string w;
    for (char c : callspot::upper(text) + " ")
    {
        if (callspot::isAlpha(c) || callspot::isDigit(c) || c == '/' || c == '*')
            w += c;
        else if (!w.empty())
        {
            if (w != "*")
                out.push_back(w);
            w.clear();
        }
    }
    return out;
}

inline bool onWatchList(const std::vector<std::string> &list, const std::string &call)
{
    const std::string c = callspot::upper(call);
    for (const std::string &w : list)
    {
        if (w.back() == '*')
        {
            if (c.compare(0, w.size() - 1, w, 0, w.size() - 1) == 0)
                return true;
        }
        else if (ftx::sameCall(w, c))
            return true;
    }
    return false;
}

class CallWatch
{
public:
    static constexpr int genericWaitSec = 12; // time for "DE W1AW" to follow your call (slow CW)

    std::string myCall;
    std::vector<std::string> watch;

    std::vector<Hit> text(const std::string &stream, const std::string &t, std::int64_t nowSec)
    {
        std::vector<Hit> out;
        // Every CQ / DE / 73 / doubled call, each time it is sent (the alert limits repeats).
        m_spotter.myCall = myCall;
        m_spotter.windowSec = 0;
        bool named = false;
        for (const callspot::Spot &s : m_spotter.feed(stream, t, 0, nowSec))
        {
            if (!s.to.empty() && ftx::sameCall(s.to, myCall))
            {
                add(out, Calling, s.call);
                named = true;
            }
            if (onWatchList(watch, s.call))
                add(out, Watched, s.call);
        }
        Stream &st = m_streams[stream];
        ownCall(st, t, nowSec);
        if (named)
            st.pendingAt = -1;
        return out;
    }

    // Call about once a second: your call was sent, and no "DE <call>" came after it.
    std::vector<Hit> tick(std::int64_t nowSec)
    {
        std::vector<Hit> out;
        for (auto &kv : m_streams)
            if (kv.second.pendingAt >= 0 && nowSec - kv.second.pendingAt >= genericWaitSec)
            {
                kv.second.pendingAt = -1;
                out.push_back({Calling, std::string(), kv.first});
            }
        return out;
    }

    std::vector<Hit> ft(const std::string &msg) const
    {
        std::vector<Hit> out;
        const ftx::Message m = ftx::parse(msg);
        if (!m.standard || !ftx::isCall(m.from) || ftx::sameCall(m.from, myCall))
            return out;
        // A sign-off (RR73, 73) ends a QSO; it is not a new call.
        if (!m.cq && ftx::sameCall(m.to, myCall) && !m.s73 && !m.rr73)
            add(out, Calling, m.from);
        if (onWatchList(watch, m.from))
            add(out, Watched, m.from);
        return out;
    }

    void clear()
    {
        m_streams.clear();
        m_spotter.clear();
    }

private:
    struct Stream
    {
        std::string partial, prev;
        std::int64_t pendingAt = -1;
    };

    static void add(std::vector<Hit> &out, Event e, const std::string &call)
    {
        for (const Hit &h : out)
            if (h.event == e && h.call == call)
                return;
        out.push_back({e, call, std::string()});
    }

    void ownCall(Stream &st, const std::string &t, std::int64_t now)
    {
        for (char c0 : t)
        {
            const char c = (c0 >= 'a' && c0 <= 'z') ? char(c0 - 'a' + 'A') : c0;
            if (callspot::isAlpha(c) || callspot::isDigit(c) || c == '/')
            {
                if (st.partial.size() < 32)
                    st.partial += c;
                continue;
            }
            if (st.partial.empty())
                continue;
            const bool sender = st.prev == "DE" || st.prev == "CQ";
            if (!myCall.empty() && ftx::sameCall(st.partial, myCall))
            {
                if (!sender && st.pendingAt < 0)
                    st.pendingAt = now;
                // "DE KC9OXP KC9OXP": the repeat is still the sender, so prev stays.
                if (!sender)
                    st.prev = st.partial;
            }
            else
                st.prev = st.partial;
            st.partial.clear();
        }
    }

    callspot::Spotter m_spotter;
    std::map<std::string, Stream> m_streams;
};

// One alert per caller until the caller has been quiet for the time set: a station calling every
// FT8 period is told once, not again 5 minutes later while still calling.
class RepeatLimit
{
public:
    bool due(Event e, const std::string &call, std::int64_t nowSec, int quietSec)
    {
        std::int64_t &last = m_last[std::to_string(int(e)) + ' ' + ftx::baseCall(call)];
        const bool ok = last == 0 || nowSec - last >= quietSec;
        last = nowSec;
        // "Someone is calling" right after a named caller is most likely the same station.
        if (e == Calling)
        {
            if (!call.empty())
                m_named = nowSec;
            else if (m_named > 0 && nowSec - m_named < quietSec)
                return false;
        }
        return ok;
    }
    void clear()
    {
        m_last.clear();
        m_named = 0;
    }

private:
    std::map<std::string, std::int64_t> m_last;
    std::int64_t m_named = 0;
};

// The clips that say an alert, in order: "w","l","7","o","u","is_calling_you".
inline std::vector<std::string> clips(Event e, const std::string &call)
{
    std::vector<std::string> out;
    switch (e)
    {
    case Calling:
    case Watched:
    {
        std::string c = callspot::upper(call);
        const bool portable = c.size() > 2 && c.compare(c.size() - 2, 2, "/P") == 0;
        if (portable)
            c.resize(c.size() - 2);
        for (char ch : c)
        {
            if (callspot::isAlpha(ch))
                out.push_back(std::string(1, char(ch - 'A' + 'a')));
            else if (callspot::isDigit(ch))
                out.push_back(std::string(1, ch));
            else if (ch == '/')
                out.push_back("slash");
        }
        if (out.empty())
            return {"station_calling_you"};
        if (portable)
            out.push_back("portable");
        out.push_back(e == Calling ? "is_calling_you" : "heard");
        return out;
    }
    case PictureStart:
        return {"picture_starting"};
    case PictureDone:
        return {"picture_received"};
    case Logged:
        return {"qso_logged"};
    case TxStopped:
        return {"transmit_stopped"};
    case NoPower:
        return {"no_output_power"};
    case LinkLost:
        return {"connection_lost"};
    case EventCount:
        break;
    }
    return out;
}

inline std::string chime(Event e)
{
    switch (e)
    {
    case Calling:
        return "calling_you";
    case Watched:
        return "watched_call_heard";
    case PictureStart:
        return "picture_starting";
    case PictureDone:
        return "picture_received";
    case Logged:
        return "qso_logged";
    default:
        return "warning";
    }
}

// What the Morse says: the caller (your own call if not known who), PIC, TU.
inline std::string morseText(Event e, const std::string &call, const std::string &myCall)
{
    if (e == Calling)
        return callspot::upper(call.empty() ? myCall : call);
    if (e == Watched)
        return callspot::upper(call);
    if (e == PictureDone)
        return "PIC";
    if (e == Logged)
        return "TU";
    return std::string();
}
} // namespace alerts
