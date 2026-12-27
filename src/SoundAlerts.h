#pragma once

// Options > Sound alerts...: a chime, a voice and / or Morse when someone calls you, a watched call
// is heard, an SSTV picture comes in, a QSO is logged and so on. Everything is off until ticked.
//
// A picture or a logged QSO waits for the end of a transmission; a call is told at once. The sound goes to a
// sound device of this computer, never into the transmit audio. engine/alertcore.h has the rules.

#include "alertcore.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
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
        bool spell = false; // Calling, Watched: the voice says the callsign in phonetics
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
    // Your own WAV files, each instead of the built-in sound of that alert (empty: built-in).
    QString chimeFile[alerts::EventCount];
    QString voiceFile[alerts::EventCount];
    QString voiceFolder; // WAVs named like the built-in clips ("k.wav", "9.wav", "is_calling_you.wav")
    int volume = 70; // %
    int morseWpm = 25;
    QString device; // empty: the system's default
    bool onlyInBackground = false;
    int repeatMin = 5;
    bool airbusSwr = false; // SWR caution and high SWR: the voice is an Airbus style callout
    bool airbusAlc = false; // the same for high ALC
    bool ftFirstOnly = false; // FT8 / FT4: not every message to you, only the first of each station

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
    void trigger(alerts::Event e,
                 const QString &call = QString(),
                 const QString &mode = QString(),
                 bool always = false); // always: not limited by "same caller again after"

    void editSettings(QWidget *parent);
    const AlertConfig &config() const
    {
        return m_cfg;
    }
    void setConfig(const AlertConfig &c); // also saves

    // The whole alert as 16-bit mono at sampleRate, volume applied. Empty when nothing is ticked.
    // problems: own files that could not be used (the built-in sound is played instead).
    static QByteArray render(const AlertConfig &c,
                             alerts::Event e,
                             const QString &call,
                             const QString &myCall,
                             QStringList *problems = nullptr);

    // A WAV file (any rate, 8 to 32 bit, mono or stereo) as 16-bit mono at sampleRate, at most 30 s.
    static QByteArray loadFile(const QString &path, QString *error);
    // Copies the built-in clips of a voice into a folder, to start an own set from.
    static int exportVoice(const QString &voiceName, const QString &folder);

signals:
    void playing(int event, QString call);
    void message(QString text); // for the TCI log

private:
    bool editOwnSounds(QWidget *parent, AlertConfig &c);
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
    QStringList m_toldProblems; // each own file that cannot be used is logged once
    int m_playing = -1; // the alert sounding now
    bool m_silent = false; // tests: nothing goes to a sound device, playing() still tells what would have
};
