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
    Logged, // QSO logged by you: Log QSO, or Yes to the question after an FT8 / FT4 QSO
    AutoLogged, // QSO logged by Auto log, without asking
    TxStopped, // FT8 / FT4 stopped transmitting on its own (watchdog)
    NoPower, // TX output alarm
    LinkLost, // connection to wfview lost
    CautionSwr, // SWR level 1
    HighSwr, // SWR level 2
    HighAlc, // above the ALC warning
    EventCount
};

inline bool hasMorse(Event e)
{
    return e == Calling || e == Watched || e == PictureDone || e == Logged || e == AutoLogged;
}
// Goes ahead of what is waiting.
inline bool urgent(Event e)
{
    return e == NoPower || e == LinkLost || e == CautionSwr || e == HighSwr || e == HighAlc;
}
// Told after a transmission of ours. A call is not: an FT8 decode often comes just as the answer
// to it starts going out, and would be told a period late.
inline bool waitsForTx(Event e)
{
    return e == PictureStart || e == PictureDone || e == Logged || e == AutoLogged || e == TxStopped;
}

struct Hit
{
    Event event = Calling;
    std::string call; // empty: not known who
    std::string stream; // where it was heard (tick() only)
    bool signoff = false; // FT8 / FT4: RR73 or 73, the end of a QSO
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
                out.push_back({Calling, std::string(), kv.first, false});
            }
        return out;
    }

    // Every message with your call in it that you did not send yourself, whatever else it says:
    // grid, report, RR73, 73, contest exchange, Fox / Hound, free text, a caller not known ("<...>").
    std::vector<Hit> ft(const std::string &msg) const
    {
        std::vector<Hit> out;
        const ftx::Message m = ftx::parse(msg);
        std::vector<std::string> w;
        bool fox = false; // "W1AW RR73; KC9OXP <K1ABC> -10": two stations at once
        for (std::string x : ftx::words(ftx::upper(msg)))
        {
            if (!x.empty() && x.back() == ';')
            {
                x.pop_back();
                fox = fox || x == "RR73";
                if (x == "TU")
                    continue; // "TU; KC9OXP W1AW 559 IN"
            }
            w.push_back(x);
        }
        size_t me = w.size();
        for (size_t i = 0; i < w.size() && me == w.size(); ++i)
            if (!myCall.empty() && ftx::sameCall(ftx::stripHash(w[i]), myCall))
                me = i;
        const bool mine = me == 1 && !fox && (ftx::isCall(ftx::stripHash(w[0])) || w[0] == "DE" || w[0] == "<...>");
        if (me < w.size() && !mine && !m.cq)
        {
            std::string from;
            if (fox)
            {
                for (const std::string &x : w)
                    if (x.front() == '<' && ftx::isCall(ftx::stripHash(x)))
                        from = ftx::stripHash(x);
            }
            else if (me + 1 < w.size() && ftx::isCall(ftx::stripHash(w[me + 1])))
                from = ftx::stripHash(w[me + 1]);
            add(out, Calling, from);
            for (const std::string &x : w)
                out.back().signoff = out.back().signoff || x == "RR73" || x == "73" || x == "RRR";
        }
        if (m.standard && ftx::isCall(m.from) && !ftx::sameCall(m.from, myCall) && onWatchList(watch, m.from))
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
        out.push_back({e, call, std::string(), false});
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

// The clips that say an alert, in order. spell: with the call, "w","l","7","o","u","is_calling_you";
// else just "Calling you" / "Watched call heard".
inline std::vector<std::string> clips(Event e, const std::string &call, bool spell)
{
    std::vector<std::string> out;
    if (!spell && e == Calling)
        return {"calling_you"};
    if (!spell && e == Watched)
        return {"watched_call_heard"};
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
    case AutoLogged:
        return {"qso_logged"};
    case TxStopped:
        return {"transmit_stopped"};
    case NoPower:
        return {"no_output_power"};
    case LinkLost:
        return {"connection_lost"};
    case CautionSwr:
        return {"caution_swr"};
    case HighSwr:
        return {"high_swr"};
    case HighAlc:
        return {"high_alc"};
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
    case AutoLogged:
        return "qso_logged";
    case CautionSwr:
    case HighAlc:
        return "caution";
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
    if (e == Logged || e == AutoLogged)
        return "TU";
    return std::string();
}
} // namespace alerts
