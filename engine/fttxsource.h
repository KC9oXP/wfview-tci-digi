#pragma once

// FT8 / FT4 transmit audio: the message's waveform (made by WSJT-X's own
// gen_ft8wave / gen_ft4wave through FtxLibrary), played in step with the UTC
// clock as WSJT-X's Modulator does: the signal starts txDelay (FT8 0.5 s,
// FT4 0.3 s) into the slot; a transmission started late, or a message changed
// while it is going out, carries on from where the clock says it should be.

#include "modemtxsource.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

class FtTxSource : public ModemTxSource
{
public:
    // The message for the next start() (or now, if transmitting: it is swapped in place).
    void setMessage(std::vector<float> wave, double waveRate, long long slotStartUtcMs, double delaySec)
    {
        std::lock_guard<std::mutex> lock(mutex());
        m_wave = std::move(wave);
        m_rate = waveRate;
        m_slot = slotStartUtcMs;
        m_delay = delaySec;
        m_sync = true;
        if (active())
            m_playing = !m_wave.empty();
    }
    // 0..1 through the message.
    double progress() const
    {
        std::lock_guard<std::mutex> lock(mutex());
        return m_wave.empty() ? 0.0 : std::clamp(m_pos / double(m_wave.size()), 0.0, 1.0);
    }
    bool sending() const
    {
        std::lock_guard<std::mutex> lock(mutex());
        return m_playing;
    }
    // For tests: use this clock instead of the system clock (UTC ms).
    void setClockForTest(long long (*now)())
    {
        std::lock_guard<std::mutex> lock(mutex());
        m_now = now;
    }

protected:
    void modClear() override
    {
        m_playing = false;
    }
    void modPreroll(double) override
    {
        m_playing = !m_wave.empty();
        m_sync = true;
    }
    size_t modQueueChar(char) override
    {
        return 0;
    }
    void modTail(double) override { }
    bool modIdle() const override
    {
        return !m_playing;
    }
    size_t modUnitsSent() const override
    {
        return 0;
    }
    void modSetCarrier(double) override { }
    void modRender(float *mono, size_t n, double fs) override
    {
        if (!m_playing || m_wave.empty() || fs <= 0.0)
        {
            std::fill(mono, mono + n, 0.0f);
            return;
        }
        if (m_sync)
        {
            const long long now = m_now ? m_now()
                                        : std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::system_clock::now().time_since_epoch())
                                              .count();
            m_pos = (double(now - m_slot) / 1000.0 - m_delay) * m_rate;
            m_sync = false;
        }
        const double step = m_rate / fs;
        const size_t len = m_wave.size();
        for (size_t i = 0; i < n; ++i)
        {
            float v = 0.0f;
            if (m_pos >= 0.0)
            {
                const size_t k = size_t(m_pos);
                if (k + 1 >= len)
                {
                    m_playing = false;
                    std::fill(mono + i, mono + n, 0.0f);
                    return;
                }
                const double f = m_pos - double(k);
                v = float(m_wave[k] * (1.0 - f) + m_wave[k + 1] * f);
            }
            mono[i] = v;
            m_pos += step;
        }
    }

private:
    std::vector<float> m_wave;
    double m_rate = 48000.0;
    long long m_slot = 0;
    double m_delay = 0.5;
    double m_pos = 0.0;
    bool m_sync = true;
    bool m_playing = false;
    long long (*m_now)() = nullptr;
};
