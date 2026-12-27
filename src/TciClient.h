#pragma once

// TCI client: connects to wfview (or any TCI server) over a WebSocket, keeps
// the radio state it reports, delivers receive audio and sends transmit audio.
//
//   server --text--> state (vfo, modulation, trx, ...) --> signals
//   server --RX audio frame--> rxAudio(mono, rate)
//   server --TX chrono frame--> TxRender callback --> TX audio frame --> server
//
// The socket and the transmit audio live on their own thread (TciLink), so a busy
// window does not interrupt a transmission; this class is the GUI thread's side.
// The TxRender callback runs on that thread.
//
// Transmit audio is normally paced by the server's TX chrono frames. If they
// stop arriving while transmitting (some servers send them only alongside RX
// audio), a local clock keeps the audio flowing.

#include "TciLink.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVector>

class QThread;

class TciClient : public QObject
{
    Q_OBJECT

public:
    // Fill frames * channels interleaved float samples at sampleRate.
    using TxRender = TciLink::TxRender;

    enum class State
    {
        Disconnected,
        Connecting,
        Connected, // socket open, waiting for "ready;"
        Ready
    };

    explicit TciClient(QObject *parent = nullptr);
    ~TciClient() override;

    void connectToServer(const QString &host, quint16 port);
    void disconnectFromServer();
    State state() const
    {
        return m_state;
    }
    bool isReady() const
    {
        return m_state == State::Ready;
    }

    // Radio state as reported by the server (receiver 0, VFO A).
    QString protocol() const
    {
        return m_protocol;
    }
    QString device() const
    {
        return m_device;
    }
    qint64 frequencyHz() const
    {
        return m_freqHz;
    }
    QString modulation() const
    {
        return m_mode;
    }
    bool radioTransmitting() const
    {
        return m_radioTx;
    }
    bool receiveOnly() const
    {
        return m_receiveOnly;
    }
    QStringList modulations() const
    {
        return m_modulations;
    }
    // Receive S-meter from the server (TCI rx_smeter, dBm), NaN if none in the last 5 s or
    // while transmitting. Asked for every second; if the server never answers, after a
    // few tries it is no longer asked.
    double sMeterDbm() const;

    void setModulation(const QString &mode);
    void setFrequency(qint64 hz);
    void sendText(const QString &commands); // raw "name:args;"

    // Transmit: setTransmit(true) sends trx:0,true and starts feeding audio
    // from the render callback; setTransmit(false) stops both.
    void setTxRender(TxRender render);
    void setTransmit(bool on);
    bool transmitRequested() const
    {
        return m_txOn;
    }
    quint64 txFramesSent() const
    {
        return m_link->txFrames;
    }

signals:
    void stateChanged(TciClient::State state, const QString &message);
    void radioInfoChanged(); // protocol, device, modulations, receive_only
    void frequencyChanged(qint64 hz);
    void modulationChanged(const QString &mode);
    // The receive filter (TCI rx_filter_band), when the server reports it.
    void filterChanged(int lowHz, int highHz);
    void radioTransmitChanged(bool on);
    // While transmitting (tx_sensors): ALC (wfview sends its ALC meter in the
    // "mic" field), output power and SWR as the server reports them.
    void txSensors(double alc, double power, double swr);
    void rxAudio(QVector<float> mono, float sampleRate);
    // About once a second: a one-line summary of the audio streams.
    void diagnostics(const QString &text);
    void logLine(const QString &text);

private slots:
    void onConnected();
    void onDisconnected();
    void onText(const QString &message);
    void onBinary(const QByteArray &frame);
    void onDiagTimer();

private:
    void setState(State s, const QString &message = QString());
    void handleCommand(const std::string &name, const std::vector<std::string> &args);
    void resetStreamStats();

    int m_filterLo = 0;
    int m_filterHi = 0;
    QThread *m_thread = nullptr;
    TciLink *m_link = nullptr; // lives on m_thread
    int m_linkId = 0; // the connection in use
    QTimer m_aliveTimer;
    State m_state = State::Disconnected;
    QUrl m_url;

    QString m_protocol;
    QString m_device;
    QStringList m_modulations;
    bool m_receiveOnly = false;
    double m_smeterDbm = 0.0;
    QElapsedTimer m_smeterAge; // since the last rx_smeter
    int m_smeterAsks = 0; // unanswered requests
    bool m_smeterSeen = false;
    qint64 m_freqHz = 0;
    QString m_mode;
    bool m_radioTx = false;

    int m_announcedChannels = 0;
    int m_announcedRate = 0;
    bool m_isWfview = false;

    // transmit
    bool m_txOn = false;

    // stream statistics for diagnostics()
    QTimer m_diagTimer;
    QElapsedTimer m_diagClock;
    quint64 m_rxFramesWin = 0;
    quint64 m_rxPacketsWin = 0;
    quint32 m_lastRxRate = 0;
    quint32 m_lastHeaderCh = 0;
    int m_lastUsedCh = 0;
    quint32 m_lastLength = 0;
    float m_rxPeak = 0.0f;
    int m_silentWins = 0; // status periods in a row with all-zero RX audio
    bool m_headerMismatchLogged = false;
};
