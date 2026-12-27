#include "TciClient.h"

#include "tciprotocol.h"

#include <QThread>
#include <algorithm>
#include <cmath>

namespace
{
std::string toStd(const QString &s)
{
    return s.toStdString();
}
} // namespace

TciClient::TciClient(QObject *parent)
    : QObject(parent)
{
    m_thread = new QThread(this);
    m_thread->setObjectName(QStringLiteral("tciLink"));
    m_link = new TciLink();
    m_link->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_link, &QObject::deleteLater);
    // Queued across the threads; what an earlier connection still had under way is dropped.
    connect(m_link,
            &TciLink::opened,
            this,
            [this](int id)
            {
                if (id == m_linkId)
                    onConnected();
            });
    connect(m_link,
            &TciLink::closed,
            this,
            [this](int id)
            {
                if (id == m_linkId)
                    onDisconnected();
            });
    connect(m_link,
            &TciLink::text,
            this,
            [this](int id, const QString &t)
            {
                if (id == m_linkId)
                    onText(t);
            });
    connect(m_link,
            &TciLink::rxFrame,
            this,
            [this](int id, const QByteArray &f)
            {
                if (id == m_linkId)
                    onBinary(f);
            });
    connect(m_link,
            &TciLink::failed,
            this,
            [this](int id, const QString &error)
            {
                if (id == m_linkId && m_state == State::Connecting)
                    setState(State::Disconnected, tr("Could not connect: %1").arg(error));
            });
    connect(m_link,
            &TciLink::guiLost,
            this,
            [this]()
            {
                m_txOn = false;
                emit logLine(tr("The window did not respond for %1 s: the transmission was stopped.\n")
                                 .arg(TciLink::kGuiLostMs / 1000));
            });
    m_thread->start(QThread::HighPriority);

    m_aliveTimer.setInterval(500);
    connect(&m_aliveTimer, &QTimer::timeout, this, [this]() { m_link->guiAlive(); });
    m_aliveTimer.start();
    m_diagTimer.setInterval(1000);
    connect(&m_diagTimer, &QTimer::timeout, this, &TciClient::onDiagTimer);
}

TciClient::~TciClient()
{
    m_link->disconnect(this);
    TciLink *link = m_link;
    // Waits until PTT is released and the socket is gone; the link never waits for this thread.
    QMetaObject::invokeMethod(link, [link]() { link->shutdown(); }, Qt::BlockingQueuedConnection);
    m_thread->quit();
    m_thread->wait();
}

void TciClient::setTxRender(TxRender render)
{
    TciLink *link = m_link;
    QMetaObject::invokeMethod(link, [link, render]() { link->setTxRender(render); }, Qt::QueuedConnection);
}

void TciClient::connectToServer(const QString &host, quint16 port)
{
    disconnectFromServer();
    if (m_radioTx)
    {
        m_radioTx = false; // the old connection's end is not reported any more
        emit radioTransmitChanged(false);
    }
    m_url = QUrl(QStringLiteral("ws://%1:%2").arg(host.trimmed()).arg(port));
    const int id = ++m_linkId;
    setState(State::Connecting, tr("Connecting to %1 ...").arg(m_url.toString()));
    TciLink *link = m_link;
    QMetaObject::invokeMethod(link, [link, url = m_url, id]() { link->open(url, id); }, Qt::QueuedConnection);
}

void TciClient::disconnectFromServer()
{
    if (m_txOn)
        setTransmit(false);
    TciLink *link = m_link;
    QMetaObject::invokeMethod(link, [link]() { link->close(); }, Qt::QueuedConnection);
    m_diagTimer.stop();
}

void TciClient::setState(State s, const QString &message)
{
    m_state = s;
    emit stateChanged(s, message);
}

void TciClient::onConnected()
{
    m_protocol.clear();
    m_device.clear();
    m_modulations.clear();
    m_announcedChannels = 0;
    m_announcedRate = 0;
    m_isWfview = false;
    m_headerMismatchLogged = false;
    m_smeterAsks = 0;
    m_smeterSeen = false;
    m_smeterAge.invalidate();
    resetStreamStats();
    m_diagTimer.start();
    setState(State::Connected, tr("Connected, waiting for the radio state..."));
}

void TciClient::onDisconnected()
{
    const bool wasTx = m_txOn;
    m_txOn = false;
    m_diagTimer.stop();
    if (m_radioTx)
    {
        m_radioTx = false;
        emit radioTransmitChanged(false);
    }
    if (m_state != State::Disconnected)
        setState(State::Disconnected,
                 wasTx ? tr("Disconnected while transmitting (the server releases PTT when a client drops).")
                       : tr("Disconnected"));
}

void TciClient::sendText(const QString &commands)
{
    TciLink *link = m_link;
    QMetaObject::invokeMethod(link, [link, commands]() { link->sendText(commands); }, Qt::QueuedConnection);
}

void TciClient::setModulation(const QString &mode)
{
    sendText(QString::fromStdString(tci::makeCommand("modulation", {"0", toStd(mode.toLower())})));
}

void TciClient::setFrequency(qint64 hz)
{
    sendText(QString::fromStdString(tci::makeCommand("vfo", {"0", "0", std::to_string(hz)})));
}

// ---------------------------------------------------------------------------
// text
// ---------------------------------------------------------------------------

void TciClient::onText(const QString &message)
{
    for (const tci::Command &c : tci::parseCommands(message.toStdString()))
        handleCommand(c.name, c.args);
}

void TciClient::handleCommand(const std::string &name, const std::vector<std::string> &args)
{
    const auto arg = [&args](size_t i) { return i < args.size() ? args[i] : std::string(); };
    const auto qarg = [&arg](size_t i) { return QString::fromStdString(arg(i)); };

    if (name == "protocol")
    {
        m_protocol = qarg(0) + (args.size() > 1 ? QStringLiteral(" ") + qarg(1) : QString());
        m_isWfview = tci::toLower(arg(0)) == "wfview";
        emit radioInfoChanged();
    }
    else if (name == "device")
    {
        m_device = qarg(0);
        emit radioInfoChanged();
    }
    else if (name == "rx_smeter" && args.size() >= 3)
    {
        // rx_smeter:receiver,channel,dBm;
        bool ok = false;
        const double dbm = qarg(2).toDouble(&ok);
        if (ok && arg(0) == "0" && arg(1) == "0")
        {
            if (!m_smeterSeen)
                emit logLine(tr("S-meter: the server reports rx_smeter (%1 dBm).\n").arg(dbm, 0, 'f', 0));
            m_smeterDbm = dbm;
            m_smeterSeen = true;
            m_smeterAsks = 0;
            m_smeterAge.start();
        }
    }
    else if (name == "receive_only")
    {
        m_receiveOnly = tci::toBool(arg(0));
        emit radioInfoChanged();
    }
    else if (name == "modulations_list")
    {
        m_modulations.clear();
        for (const std::string &m : args)
            if (!m.empty())
                m_modulations << QString::fromStdString(tci::toUpper(m));
        emit radioInfoChanged();
    }
    else if (name == "vfo" && args.size() >= 3)
    {
        if (arg(0) == "0" && arg(1) == "0")
        {
            const qint64 hz = qarg(2).toLongLong();
            if (hz != m_freqHz)
            {
                m_freqHz = hz;
                emit frequencyChanged(hz);
            }
        }
    }
    else if (name == "rx_filter_band" && args.size() >= 3)
    {
        // TCI: receiver, low edge, high edge (Hz from the dial; negative on LSB).
        if (arg(0) == "0")
        {
            const int lo = qarg(1).toInt(), hi = qarg(2).toInt();
            if (lo != m_filterLo || hi != m_filterHi)
            {
                m_filterLo = lo;
                m_filterHi = hi;
                emit filterChanged(lo, hi);
            }
        }
    }
    else if (name == "modulation" && args.size() >= 2)
    {
        if (arg(0) == "0")
        {
            const QString m = qarg(1).toUpper();
            if (m != m_mode)
            {
                m_mode = m;
                emit modulationChanged(m);
            }
        }
    }
    else if (name == "trx" && args.size() >= 2)
    {
        if (arg(0) == "0")
        {
            const bool on = tci::toBool(arg(1));
            if (on != m_radioTx)
            {
                m_radioTx = on;
                emit radioTransmitChanged(on);
            }
        }
    }
    else if (name == "tx_sensors" && args.size() >= 5)
    {
        if (arg(0) == "0")
            emit txSensors(qarg(1).toDouble(), qarg(2).toDouble(), qarg(4).toDouble());
    }
    else if (name == "audio_stream_channels")
    {
        m_announcedChannels = qarg(0).toInt();
    }
    else if (name == "audio_samplerate")
    {
        m_announcedRate = qarg(0).toInt();
    }
    else if (name == "ready")
    {
        // Ask for what wfview sends anyway; other TCI servers honour it.
        sendText(QStringLiteral("audio_samplerate:48000;"));
        sendText(QStringLiteral("audio_stream_sample_type:float32;"));
        sendText(QStringLiteral("audio_stream_channels:2;"));
        sendText(QStringLiteral("audio_start:0;"));
        // Power/ALC/SWR while transmitting. The TCI spec is "enable,interval_ms";
        // wfview 3.00 reads the enable flag from the second argument instead.
        sendText(m_isWfview ? QStringLiteral("tx_sensors_enable:0,true;")
                            : QStringLiteral("tx_sensors_enable:true,200;"));
        setState(State::Ready, tr("Connected to %1").arg(m_device.isEmpty() ? m_url.toString() : m_device));
    }
}

// ---------------------------------------------------------------------------
// binary
// ---------------------------------------------------------------------------

void TciClient::onBinary(const QByteArray &frame)
{
    const auto *data = reinterpret_cast<const uint8_t *>(frame.constData());
    const size_t size = static_cast<size_t>(frame.size());
    tci::Header h;
    if (!tci::readHeader(data, size, h))
        return;

    if (h.type == uint32_t(tci::StreamType::RxAudio))
    {
        std::vector<float> samples;
        if (!tci::readSamples(data, size, h, samples) || samples.empty())
            return;
        const int ch = tci::effectiveChannels(h, m_announcedChannels, m_isWfview);
        if (!m_headerMismatchLogged && int(h.channels) != ch)
        {
            m_headerMismatchLogged = true;
            emit logLine(tr("Note: RX audio header says %1 channel(s) but the server announced %2; using %2.")
                             .arg(h.channels)
                             .arg(ch));
        }
        std::vector<float> mono;
        tci::firstChannel(samples, ch, mono);
        const float rate
            = h.sampleRate > 0 ? float(h.sampleRate) : (m_announcedRate > 0 ? float(m_announcedRate) : 48000.0f);

        ++m_rxPacketsWin;
        m_rxFramesWin += mono.size();
        m_lastRxRate = uint32_t(rate);
        m_lastHeaderCh = h.channels;
        m_lastUsedCh = ch;
        m_lastLength = h.length;
        for (float v : mono)
            m_rxPeak = std::max(m_rxPeak, std::fabs(v));

        emit rxAudio(QVector<float>(mono.begin(), mono.end()), rate);
    }
}

// ---------------------------------------------------------------------------
// transmit
// ---------------------------------------------------------------------------

void TciClient::setTransmit(bool on)
{
    if (on == m_txOn)
        return;
    if (on && m_state != State::Ready)
        return;
    m_txOn = on;
    const QString command = QStringLiteral("trx:0,%1;").arg(on ? QStringLiteral("true") : QStringLiteral("false"));
    TciLink *link = m_link;
    QMetaObject::invokeMethod(link, [link, on, command]() { link->setTransmit(on, command); }, Qt::QueuedConnection);
}

// ---------------------------------------------------------------------------
// diagnostics
// ---------------------------------------------------------------------------

void TciClient::resetStreamStats()
{
    m_diagClock.start();
    m_rxFramesWin = m_rxPacketsWin = 0;
    m_link->chronoWin = 0;
    m_link->txClockFramesWin = 0;
    m_link->txChronoFramesWin = 0;
    m_rxPeak = 0.0f;
}

void TciClient::onDiagTimer()
{
    const double sec = std::max(0.001, m_diagClock.elapsed() / 1000.0);
    QString t;
    if (m_rxPacketsWin == 0)
    {
        t = tr("RX audio: none");
        m_silentWins = 0;
    }
    else
    {
        const double peakDb = 20.0 * std::log10(std::max(1e-6f, m_rxPeak));
        t = tr("RX audio: %1 Hz, %2 ch (header %3), %4 frames/packet, %5 packets/s, %6 frames/s, peak %7 dBFS")
                .arg(m_lastRxRate)
                .arg(m_lastUsedCh)
                .arg(m_lastHeaderCh)
                .arg(m_lastUsedCh > 0 ? m_lastLength / quint32(m_lastUsedCh) : m_lastLength)
                .arg(m_rxPacketsWin / sec, 0, 'f', 1)
                .arg(qRound64(m_rxFramesWin / sec))
                .arg(peakDb, 0, 'f', 1);
        // Packets full of zeros: seen from wfview until it was restarted. Not while transmitting:
        // wfview sends zeros for receive audio then, and that is normal.
        if (m_txOn || m_radioTx)
            m_silentWins = 0;
        else
            m_silentWins = m_rxPeak <= 0.0f ? m_silentWins + 1 : 0;
        if (m_silentWins >= 3)
            t += tr(" - SILENT (all zeros from the server: restart wfview if this stays)");
    }
    t += tr("   TX chrono: %1/s").arg(double(m_link->chronoWin) / sec, 0, 'f', 1);
    if (m_txOn)
    {
        const quint64 clockFrames = m_link->txClockFramesWin, chronoFrames = m_link->txChronoFramesWin;
        t += tr("   TX audio: %1 frames/s (%2)")
                 .arg(qRound64(double(chronoFrames + clockFrames) / sec))
                 .arg(clockFrames > chronoFrames ? tr("local clock") : tr("server chrono"));
    }
    emit diagnostics(t);
    resetStreamStats();

    // S-meter: ask once a second while receiving. A server that never answers is asked
    // 5 times and then left alone (until the next connection).
    if (m_state != State::Disconnected && !m_txOn && !m_radioTx && (m_smeterSeen || m_smeterAsks < 5))
    {
        if (!m_smeterSeen)
            ++m_smeterAsks;
        sendText(QStringLiteral("rx_smeter:0,0;"));
    }
}

double TciClient::sMeterDbm() const
{
    if (!m_smeterSeen || m_txOn || m_radioTx || !m_smeterAge.isValid() || m_smeterAge.elapsed() > 5000)
        return std::nan("");
    return m_smeterDbm;
}
