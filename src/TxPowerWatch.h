#pragma once

// Watches the radio's output power (TCI tx_sensors) while this program
// transmits. If the radio keys up but reports no power, the transmit audio is
// almost always going to a modulation input the radio is not using in its
// current data mode (e.g. wfview on LAN with the radio's data mode set to
// take USB audio). noPower() is emitted once per transmission, 2.5 s after
// the radio keys, when the highest power reported is below the alarm
// threshold. Servers that have never sent tx_sensors never trigger it; a
// server that has sent them before but sends none (or too few) during this
// transmission counts as no output, because some servers (wfview) only send a
// reading when it changes, and a radio stuck at 0 W changes nothing.

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

class TxPowerWatch : public QObject
{
    Q_OBJECT

public:
    explicit TxPowerWatch(QObject *parent = nullptr);

    // Default alarm threshold: below this the radio counts as "no output"
    // (W, or % on servers that report percent).
    static constexpr double kNoPower = 1.0;
    static constexpr int kCheckAfterMs = 2500;
    static constexpr int kMinReports = 3;

    double maxPower() const
    {
        return m_maxPower;
    }
    // Highest power of the last finished (or current) transmission of ours.
    double lastMaxPower() const
    {
        return m_lastMaxPower;
    }

    // The no-output alarm as a whole (off: noPower() is never emitted).
    bool enabled() const
    {
        return m_enabled;
    }
    void setEnabled(bool on)
    {
        m_enabled = on;
    }
    // Alarm when the highest power reported stays below this.
    double threshold() const
    {
        return m_threshold;
    }
    void setThreshold(double w)
    {
        m_threshold = w > 0.0 ? w : kNoPower;
    }
    // The server has sent tx_sensors at least once since it connected.
    bool sensorsSeen() const
    {
        return m_sensorsSeen;
    }
    void resetSensorsSeen()
    {
        m_sensorsSeen = false;
    }
    int reports() const
    {
        return m_reports;
    }

    // ALC above this (as the server reports it) for two reports in a row
    // counts as too hot; 0 = no warning.
    double alcLimit() const
    {
        return m_alcLimit;
    }
    void setAlcLimit(double v)
    {
        m_alcLimit = v;
    }
    // Highest ALC reported in the last (or current) transmission.
    double lastPeakAlc() const
    {
        return m_peakAlc;
    }

public slots:
    void setOurTransmit(bool on); // this program asked for TX
    void setRadioTransmitting(bool on); // the server reports TX
    void onSensors(double alc, double power, double swr);

signals:
    // While transmitting, e.g. "Po 48.0  ALC 0.2  SWR 1.1"; empty when back on receive.
    void readout(QString text);
    // maxPower: the highest power reported in the first 2.5 s (0 if none came).
    void noPower(double maxPower);
    void powerSeen(); // output power reported during this transmission
    void alcHigh(double alc); // once per transmission of ours
    void alcChanged(bool high); // for colouring the meter

private:
    void check();

    bool m_requested = false; // this program is asking for TX now
    bool m_ours = false; // the current transmission is this program's
    bool m_radioTx = false;
    QElapsedTimer m_since;
    QTimer m_checkTimer;
    int m_reports = 0;
    double m_maxPower = 0.0;
    bool m_warned = false;
    bool m_powerSeen = false;
    bool m_enabled = true;
    double m_threshold = kNoPower;
    bool m_sensorsSeen = false;
    double m_lastMaxPower = 0.0;
    double m_alcLimit = 1.0;
    int m_alcRun = 0;
    bool m_alcWarned = false;
    bool m_alcHigh = false;
    double m_peakAlc = 0.0;
};
