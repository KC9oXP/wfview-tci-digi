#pragma once

// Plays the sound alerts on a sound device of this computer, on a thread of its own: opening a
// sleepy USB or Bluetooth device can take a second, and that must not hold up the window. Nothing
// here goes to wfview: alerts are never part of the transmit audio.
//
// Windows: waveOut. Linux: paplay (PulseAudio / PipeWire), else aplay. macOS: afplay.

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <atomic>

class QThread;

class AlertAudioWorker : public QObject
{
    Q_OBJECT

public:
    std::atomic<bool> stop{false};

public slots:
    void play(const QByteArray &pcm, int sampleRate, const QString &device);

signals:
    void finished(QString error);
};

class AlertAudio : public QObject
{
    Q_OBJECT

public:
    explicit AlertAudio(QObject *parent = nullptr);
    ~AlertAudio() override;

    // Output devices by name; the system's default is not in the list (it is the empty name).
    static QStringList devices();

    // 16-bit mono. finished() follows, also when it could not be played.
    void play(const QByteArray &pcm, int sampleRate, const QString &device);
    void stop();
    bool busy() const
    {
        return m_busy;
    }

signals:
    void finished(QString error); // empty when it was played
    void request(QByteArray pcm, int sampleRate, QString device);

private:
    QThread *m_thread = nullptr;
    AlertAudioWorker *m_worker = nullptr;
    bool m_busy = false;
};
