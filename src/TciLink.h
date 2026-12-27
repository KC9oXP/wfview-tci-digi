#pragma once

// The WebSocket to the TCI server and the transmit audio, on a thread of their own.
//
//   TciClient (GUI thread) --queued: open, close, text, transmit--> TciLink
//   TciLink --queued: opened, closed, text, receive audio frames--> TciClient
//   server --TX chrono frame--> TxRender callback --> TX audio frame --> server
//
// Transmit audio must reach the server every 20-40 ms. Made here, it keeps flowing
// while the window is busy (a dialog opening, a log file being written, a virus scanner).
// If the window hangs for good, PTT is released after kGuiLostMs.

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <functional>
#include <vector>

class QWebSocket;

class TciLink : public QObject
{
    Q_OBJECT

public:
    using TxRender = std::function<void(float *out, size_t frames, int channels, float sampleRate)>;
    static constexpr int kGuiLostMs = 15000; // longer than an FT8 transmission

    TciLink();

    // All of these run on the link's own thread (TciClient queues them). id: which
    // connection the signals belong to, so late ones of an old connection can be told apart.
    void open(const QUrl &url, int id);
    void close();
    void shutdown();
    void sendText(const QString &commands);
    void setTxRender(TxRender render);
    void setTransmit(bool on, const QString &command);

    // Any thread: the GUI is alive.
    void guiAlive();

    // Read by the GUI thread.
    std::atomic<quint64> txFrames {0};
    std::atomic<quint64> chronoWin {0}; // since the last status line
    std::atomic<quint64> txClockFramesWin {0};
    std::atomic<quint64> txChronoFramesWin {0};

signals:
    void opened(int id);
    void closed(int id);
    void failed(int id, QString error);
    void text(int id, QString message);
    void rxFrame(int id, QByteArray frame);
    void guiLost();

private:
    void ensureSocket();
    void onBinary(const QByteArray &frame);
    void onTxTimer();
    void sendTxFrames(size_t frames);
    void stopTx();

    QWebSocket *m_ws = nullptr;
    int m_id = 0;
    TxRender m_txRender;
    bool m_txOn = false;
    int m_txChannels = 2;
    float m_txRate = 48000.0f;
    QElapsedTimer m_txClock;
    QElapsedTimer m_lastChrono;
    QTimer *m_txTimer = nullptr;
    std::vector<float> m_txBuf;
    std::atomic<qint64> m_guiSeenMs {0};
};
