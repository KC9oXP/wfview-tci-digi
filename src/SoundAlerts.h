#pragma once

// Options > Sound alerts...: a chime, a voice and / or Morse when someone calls you, a watched call
// is heard, an SSTV picture comes in, a QSO is logged and so on. Everything is off until ticked.
//
// Alerts wait while transmitting (no output power and connection lost do not). The sound goes to a
// sound device of this computer, never into the transmit audio. engine/alertcore.h has the rules.

#include "alertcore.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <functional>

class AlertAudio;
class QSettings;
class QWidget;

struct AlertConfig
{
    struct Row
    {
        bool chime = false;
        bool voice = false;
        bool morse = false;
        QSet<QString> modes; // Calling, Watched: FT, CW, RTTY, PSK, Olivia, MT63, AMTOR
        bool any() const
        {
            return chime || voice || morse;
        }
    };
    bool on = false;
    Row rows[alerts::EventCount];
    QString watch;
    QString voiceName = QStringLiteral("man"); // or "woman"
    QString chimeStyle = QStringLiteral("marimba"); // "soft-bell", "radio-beep"
    int volume = 70; // %
    int morseWpm = 25;
    QString device; // empty: the system's default
    bool onlyInBackground = false;
    int repeatMin = 5;

    void load(QSettings *s);
    void save(QSettings *s) const;
};

class SoundAlerts : public QObject
{
    Q_OBJECT

public:
    explicit SoundAlerts(QSettings *settings, QObject *parent = nullptr);

    static constexpr int sampleRate = 24000;
    static const QStringList &modeKeys(); // FT, CW, RTTY, PSK, Olivia, MT63, AMTOR

    void setMyCall(const QString &call);
    // True while a transmission is going on (asked before each alert).
    void setTransmittingCheck(std::function<bool()> f)
    {
        m_transmitting = std::move(f);
    }

    // Received text; stream: the mode, or "CW#3" for one signal of a multi-signal list.
    void receivedText(const QString &stream, const QString &text);
    void ftDecoded(const QString &message);
    void trigger(alerts::Event e, const QString &call = QString(), const QString &mode = QString());

    void editSettings(QWidget *parent);
    const AlertConfig &config() const
    {
        return m_cfg;
    }
    void setConfig(const AlertConfig &c); // also saves

    // The whole alert as 16-bit mono at sampleRate, volume applied. Empty when nothing is ticked.
    static QByteArray render(const AlertConfig &c, alerts::Event e, const QString &call, const QString &myCall);

signals:
    void playing(int event, QString call);
    void message(QString text); // for the TCI log

private:
    struct Waiting
    {
        alerts::Event event;
        QString call;
        qint64 atMs;
    };
    void hits(const std::vector<alerts::Hit> &list, const QString &mode);
    void next();
    bool wants(alerts::Event e) const
    {
        return m_cfg.on && m_cfg.rows[e].any();
    }

    QSettings *m_settings;
    AlertConfig m_cfg;
    AlertAudio *m_audio = nullptr;
    alerts::CallWatch m_calls;
    alerts::RepeatLimit m_limit;
    QList<Waiting> m_queue;
    QTimer m_tick;
    std::function<bool()> m_transmitting;
    QString m_myCall;
    QString m_lastError;
    bool m_silent = false; // tests: nothing goes to a sound device, playing() still tells what would have
};
