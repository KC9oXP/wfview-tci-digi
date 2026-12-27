#include "TxPowerWatch.h"

#include <algorithm>

TxPowerWatch::TxPowerWatch(QObject *parent)
    : QObject(parent)
{
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(kCheckAfterMs);
    connect(&m_checkTimer, &QTimer::timeout, this, &TxPowerWatch::check);
    m_swrTimer.setInterval(100);
    connect(&m_swrTimer, &QTimer::timeout, this, &TxPowerWatch::checkSwr);
}

void TxPowerWatch::setOurTransmit(bool on)
{
    // A transmission counts as ours if we were asking for TX when the radio
    // keyed, or asked while it was keyed. The radio's "back to receive" from
    // an earlier transmission can arrive after a new request, so the request
    // is kept separately and only latched when the radio keys.
    m_requested = on;
    if (on && m_radioTx)
        m_ours = true;
}

void TxPowerWatch::setRadioTransmitting(bool on)
{
    if (on == m_radioTx)
        return;
    m_radioTx = on;
    if (on)
    {
        m_ours = m_requested;
        m_reports = 0;
        m_maxPower = 0.0;
        m_warned = false;
        m_powerSeen = false;
        m_alcRun = 0;
        m_alcSince.invalidate();
        m_alcWarned = false;
        m_peakAlc = 0.0;
        if (m_ours)
            m_peakSwr = 0.0;
        m_swrTold = 0;
        setSwr(0.0);
        m_swrTimer.start();
        m_since.start();
        m_checkTimer.start();
    }
    else
    {
        m_checkTimer.stop();
        m_swrTimer.stop();
        setSwr(0.0);
        if (m_since.isValid() && m_since.elapsed() >= kCheckAfterMs)
            check();
        if (m_ours)
            m_lastMaxPower = m_maxPower;
        m_ours = false;
        if (m_alcHigh)
        {
            m_alcHigh = false;
            emit alcChanged(false);
        }
        emit readout(QString());
    }
}

void TxPowerWatch::onSensors(double alc, double power, double swr)
{
    m_sensorsSeen = true;
    if (!m_radioTx)
        return;
    ++m_reports;
    m_maxPower = std::max(m_maxPower, power);
    if (m_ours)
        m_lastMaxPower = m_maxPower;
    if (!m_powerSeen && power >= m_threshold)
    {
        m_powerSeen = true;
        emit powerSeen();
    }
    m_peakAlc = std::max(m_peakAlc, alc);
    if (swr > 1.0)
    {
        m_swrAlive = true;
        m_swrMissing = false;
    }
    // Without power there is no SWR to measure.
    setSwr(power > 0.0 && swr >= 1.0 ? swr : 0.0);
    const bool high = m_alcLimit > 0.0 && alc > m_alcLimit;
    m_alc = alc;
    m_alcRun = high ? m_alcRun + 1 : 0;
    if (!high)
        m_alcSince.invalidate();
    else if (!m_alcSince.isValid())
        m_alcSince.start();
    showAlc();
    emit readout(tr("Po %1  ALC %2  SWR %3")
                     .arg(power, 0, 'f', 1)
                     .arg(alc, 0, 'f', 1)
                     .arg(m_swrMissing ? QStringLiteral("?") : QString::number(swr, 'f', 1)));
}

void TxPowerWatch::showAlc()
{
    const bool show = m_alcRun >= 2 || (m_alcSince.isValid() && m_alcSince.elapsed() >= kAlcHoldMs);
    if (show != m_alcHigh)
    {
        m_alcHigh = show;
        emit alcChanged(show);
    }
    if (show && !m_alcWarned && (m_ours || m_requested))
    {
        m_alcWarned = true;
        emit alcHigh(m_alc);
    }
}

void TxPowerWatch::setSwr(double swr)
{
    m_swr = swr;
    const auto follow = [swr](QElapsedTimer &since, double limit)
    {
        if (limit <= 0.0 || swr <= limit)
            since.invalidate();
        else if (!since.isValid())
            since.start();
    };
    follow(m_cautionSince, m_swrCaution);
    follow(m_highSince, m_swrHighLimit);
    showSwr();
}

// The meter goes up a level when a limit has been passed for long enough, down at once.
void TxPowerWatch::showSwr()
{
    const auto held = [](const QElapsedTimer &t) { return t.isValid() && t.elapsed() >= kSwrHoldMs; };
    const int now = held(m_highSince) ? 2 : held(m_cautionSince) ? 1 : 0;
    if (now != m_swrShown)
    {
        m_swrShown = now;
        emit swrChanged(now);
    }
}

void TxPowerWatch::checkSwr()
{
    if (!m_radioTx)
        return;
    showSwr();
    showAlc();
    if (!m_ours && !m_requested)
        return;
    if (!m_swrAlive && !m_swrMissing && m_maxPower >= 1.0 && m_since.elapsed() >= 3000
        && (m_swrCaution > 0.0 || m_swrHighLimit > 0.0))
    {
        m_swrMissing = true;
        emit swrMissing();
    }
    // The peak leaves out the first moment, when a reading of the last transmission may still stand.
    if (m_since.elapsed() >= kSwrHoldMs)
        m_peakSwr = std::max(m_peakSwr, m_swr);
    if (m_swrShown > m_swrTold)
    {
        m_swrTold = m_swrShown;
        emit swrLevel(m_swr, m_swrTold);
    }
}

void TxPowerWatch::check()
{
    if (!m_enabled || m_warned || !m_ours || !m_sensorsSeen || m_maxPower >= m_threshold)
        return;
    // Few or no readings this time still count: the server is known to send
    // them, and a send-on-change server says nothing while the radio sits at 0 W.
    m_warned = true;
    emit noPower(m_maxPower);
}
