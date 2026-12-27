#include "TciLink.h"

#include "tciprotocol.h"

#include <QWebSocket>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{
constexpr int txTimerMs = 20;
constexpr qint64 chronoStaleMs = 150; // no TX chrono for this long: pace TX audio locally
constexpr double txLeadSeconds = 0.06; // local pacing keeps this much audio queued at the server
constexpr size_t maxFramesPerSend = 2048;

qint64 steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

TciLink::TciLink()
{
    guiAlive();
}

void TciLink::guiAlive()
{
    m_guiSeenMs.store(steadyMs(), std::memory_order_relaxed);
}

void TciLink::ensureSocket()
{
    if (m_ws)
        return;
    // Made here, not in the constructor: they belong to the link's thread.
    m_ws = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_ws, &QWebSocket::connected, this, [this]() { emit opened(m_id); });
    connect(m_ws,
            &QWebSocket::disconnected,
            this,
            [this]()
            {
                stopTx();
                emit closed(m_id);
            });
    connect(m_ws, &QWebSocket::textMessageReceived, this, [this](const QString &t) { emit text(m_id, t); });
    connect(m_ws, &QWebSocket::binaryMessageReceived, this, &TciLink::onBinary);
    connect(m_ws,
            &QWebSocket::errorOccurred,
            this,
            [this](QAbstractSocket::SocketError) { emit failed(m_id, m_ws->errorString()); });
    m_txTimer = new QTimer(this);
    m_txTimer->setTimerType(Qt::PreciseTimer);
    m_txTimer->setInterval(txTimerMs);
    connect(m_txTimer, &QTimer::timeout, this, &TciLink::onTxTimer);
}

void TciLink::open(const QUrl &url, int id)
{
    ensureSocket();
    close();
    m_id = id;
    m_ws->open(url);
}

void TciLink::close()
{
    if (m_ws && m_ws->state() != QAbstractSocket::UnconnectedState)
        m_ws->close();
}

void TciLink::shutdown()
{
    if (!m_ws)
        return;
    if (m_txOn && m_ws->state() == QAbstractSocket::ConnectedState)
    {
        m_ws->sendTextMessage(QStringLiteral("trx:0,false;"));
        m_ws->flush();
    }
    stopTx();
    m_ws->disconnect(this);
    m_ws->abort();
    delete m_ws;
    m_ws = nullptr;
    delete m_txTimer;
    m_txTimer = nullptr;
}

void TciLink::sendText(const QString &commands)
{
    if (m_ws && m_ws->state() == QAbstractSocket::ConnectedState)
        m_ws->sendTextMessage(commands);
}

void TciLink::setTxRender(TxRender render)
{
    m_txRender = std::move(render);
}

void TciLink::setTransmit(bool on, const QString &command)
{
    sendText(command);
    if (!on)
    {
        stopTx();
        return;
    }
    if (!m_ws || m_ws->state() != QAbstractSocket::ConnectedState)
        return;
    guiAlive();
    m_txOn = true;
    txFrames = 0;
    m_txClock.start();
    m_txTimer->start();
}

void TciLink::stopTx()
{
    m_txOn = false;
    if (m_txTimer)
        m_txTimer->stop();
}

void TciLink::onBinary(const QByteArray &frame)
{
    tci::Header h;
    if (!tci::readHeader(reinterpret_cast<const uint8_t *>(frame.constData()), size_t(frame.size()), h))
        return;
    if (h.type != uint32_t(tci::StreamType::TxChrono))
    {
        emit rxFrame(m_id, frame);
        return;
    }
    ++chronoWin;
    m_lastChrono.start();
    if (!m_txOn)
        return;
    // length counts all channels.
    size_t frames = h.length / uint32_t(std::max(1, m_txChannels));
    if (h.sampleRate > 0)
        m_txRate = float(h.sampleRate);
    frames = std::min(frames, maxFramesPerSend);
    if (frames == 0)
        frames = maxFramesPerSend;
    txChronoFramesWin += frames;
    sendTxFrames(frames);
}

void TciLink::onTxTimer()
{
    if (!m_txOn)
        return;
    if (steadyMs() - m_guiSeenMs.load(std::memory_order_relaxed) > kGuiLostMs)
    {
        // Nobody is left to end this transmission.
        sendText(QStringLiteral("trx:0,false;"));
        stopTx();
        emit guiLost();
        return;
    }
    // Normal case: the server's TX chrono frames pace the audio.
    if (m_lastChrono.isValid() && m_lastChrono.elapsed() < chronoStaleMs)
        return;
    const double target = (m_txClock.elapsed() / 1000.0 + txLeadSeconds) * m_txRate;
    while (double(txFrames) < target)
    {
        const size_t n = std::min(maxFramesPerSend, size_t(std::ceil(target - double(txFrames))));
        txClockFramesWin += n;
        sendTxFrames(n);
        if (!m_txOn || m_ws->state() != QAbstractSocket::ConnectedState)
            return;
    }
}

void TciLink::sendTxFrames(size_t frames)
{
    if (frames == 0 || m_ws->state() != QAbstractSocket::ConnectedState)
        return;
    const size_t n = frames * size_t(m_txChannels);
    m_txBuf.assign(n, 0.0f);
    if (m_txRender)
        m_txRender(m_txBuf.data(), frames, m_txChannels, m_txRate);
    const std::vector<uint8_t> f
        = tci::makeTxAudioFrame(0, uint32_t(m_txRate), uint32_t(m_txChannels), m_txBuf.data(), n);
    m_ws->sendBinaryMessage(QByteArray(reinterpret_cast<const char *>(f.data()), int(f.size())));
    txFrames += frames;
}
