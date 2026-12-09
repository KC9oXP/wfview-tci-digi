#include "TxPowerWatch.h"

#include <algorithm>

TxPowerWatch::TxPowerWatch(QObject *parent)
    : QObject(parent)
{
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(kCheckAfterMs);
    connect(&m_checkTimer, &QTimer::timeout, this, &TxPowerWatch::check);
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
        m_alcWarned = false;
        m_peakAlc = 0.0;
        m_since.start();
        m_checkTimer.start();
    }
    else
    {
        m_checkTimer.stop();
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
    const bool high = m_alcLimit > 0.0 && alc > m_alcLimit;
    m_alcRun = high ? m_alcRun + 1 : 0;
    const bool show = m_alcRun >= 2;
    if (show != m_alcHigh)
    {
        m_alcHigh = show;
        emit alcChanged(show);
    }
    if (show && !m_alcWarned && (m_ours || m_requested))
    {
        m_alcWarned = true;
        emit alcHigh(alc);
    }
    emit readout(tr("Po %1  ALC %2  SWR %3").arg(power, 0, 'f', 1).arg(alc, 0, 'f', 1).arg(swr, 0, 'f', 1));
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
