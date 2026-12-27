// Transmit audio must keep flowing while the window is busy (TciLink's own thread).
// A small TCI server on another thread asks for audio every 21 ms, as wfview does; the
// main thread is then frozen on purpose and the server looks for gaps in what it gets.
#include "TciClient.h"
#include "tciprotocol.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>

static int g_fail = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        const bool ok_ = (cond);                                                                                       \
        std::printf("  %s %s\n", ok_ ? "ok  " : "FAIL", #cond);                                                        \
        if (!ok_)                                                                                                      \
            ++g_fail;                                                                                                  \
    } while (0)

static bool waitFor(const std::function<bool()> &cond, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return cond();
}

struct Server : QObject
{
    std::atomic<int> port {0};
    std::atomic<bool> ptt {false};
    std::atomic<int> frames {0}, silent {0}, maxGapMs {0}, connections {0};
    QWebSocketServer *srv = nullptr;
    QWebSocket *ws = nullptr;
    QTimer *chrono = nullptr;
    QElapsedTimer last;

    void begin()
    {
        srv = new QWebSocketServer(QStringLiteral("t"), QWebSocketServer::NonSecureMode, this);
        srv->listen(QHostAddress::LocalHost);
        chrono = new QTimer(this);
        chrono->setTimerType(Qt::PreciseTimer);
        chrono->setInterval(21);
        QObject::connect(chrono,
                         &QTimer::timeout,
                         this,
                         [this]()
                         {
                             std::vector<uint8_t> f = tci::makeTxAudioFrame(0, 48000, 2, nullptr, 0);
                             const uint32_t length = 2048, type = uint32_t(tci::StreamType::TxChrono);
                             std::memcpy(f.data() + 20, &length, 4);
                             std::memcpy(f.data() + 24, &type, 4);
                             if (ws)
                                 ws->sendBinaryMessage(
                                     QByteArray(reinterpret_cast<const char *>(f.data()), int(f.size())));
                         });
        QObject::connect(srv,
                         &QWebSocketServer::newConnection,
                         this,
                         [this]()
                         {
                             ws = srv->nextPendingConnection();
                             ++connections;
                             QWebSocket *mine = ws;
                             QObject::connect(mine, &QWebSocket::textMessageReceived, this, &Server::text);
                             QObject::connect(mine, &QWebSocket::binaryMessageReceived, this, &Server::audio);
                             QObject::connect(mine,
                                              &QWebSocket::disconnected,
                                              this,
                                              [this, mine]()
                                              {
                                                  if (ws == mine)
                                                      ws = nullptr;
                                                  mine->deleteLater();
                                              });
                             ws->sendTextMessage(QStringLiteral("protocol:wfview,3.0;device:TEST;ready;"));
                         });
        port = srv->serverPort();
    }
    void text(const QString &t)
    {
        if (t.contains(QStringLiteral("trx:0,true")))
        {
            ptt = true;
            last.start();
            chrono->start();
        }
        if (t.contains(QStringLiteral("trx:0,false")))
        {
            ptt = false;
            chrono->stop();
        }
        if (ws && t.contains(QStringLiteral("trx:")))
            ws->sendTextMessage(ptt ? QStringLiteral("trx:0,true;") : QStringLiteral("trx:0,false;"));
    }
    void audio(const QByteArray &b)
    {
        tci::Header h;
        std::vector<float> s;
        const auto *d = reinterpret_cast<const uint8_t *>(b.constData());
        if (!tci::readHeader(d, size_t(b.size()), h) || !tci::readSamples(d, size_t(b.size()), h, s))
            return;
        float peak = 0.0f;
        for (float v : s)
            peak = std::max(peak, std::fabs(v));
        if (peak < 0.1f)
            ++silent;
        ++frames;
        maxGapMs = std::max(maxGapMs.load(), int(last.restart()));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QThread thread;
    Server server;
    server.moveToThread(&thread);
    thread.start();
    QMetaObject::invokeMethod(&server, [&server]() { server.begin(); }, Qt::BlockingQueuedConnection);

    auto client = std::make_unique<TciClient>();
    auto phase = std::make_shared<double>(0.0);
    client->setTxRender(
        [phase](float *out, size_t n, int ch, float rate)
        {
            for (size_t i = 0; i < n; ++i)
            {
                *phase += 2.0 * 3.14159265358979 * 1500.0 / double(rate);
                for (int c = 0; c < ch; ++c)
                    out[i * size_t(ch) + size_t(c)] = 0.5f * float(std::sin(*phase));
            }
        });
    client->connectToServer(QStringLiteral("127.0.0.1"), quint16(server.port.load()));
    CHECK(waitFor([&] { return client->isReady(); }, 5000));

    std::printf("The window frozen for 1.5 s while transmitting\n");
    client->setTransmit(true);
    CHECK(waitFor([&] { return client->radioTransmitting() && server.frames > 20; }, 3000));
    server.maxGapMs = 0;
    server.frames = 0;
    QThread::msleep(1500);
    const int during = server.frames, gap = server.maxGapMs;
    std::printf("  audio frames received meanwhile: %d, longest gap %d ms, silent frames %d\n",
                during,
                gap,
                server.silent.load());
    CHECK(during > 50);
    CHECK(gap < 150);
    CHECK(server.silent == 0);
    CHECK(client->transmitRequested());
    client->setTransmit(false);
    CHECK(waitFor([&] { return !server.ptt && !client->radioTransmitting(); }, 2000));

    std::printf("Connecting again at once while connected\n");
    client->connectToServer(QStringLiteral("127.0.0.1"), quint16(server.port.load()));
    CHECK(waitFor([&] { return client->isReady() && server.connections == 2; }, 5000));
    waitFor([] { return false; }, 300);
    CHECK(client->isReady()); // the old connection's end does not count against the new one

    std::printf("A window that never comes back: PTT is released\n");
    client->setTransmit(true);
    CHECK(waitFor([&] { return server.ptt.load(); }, 2000));
    QThread::msleep(13500);
    CHECK(server.ptt.load()); // a whole FT8 message gets out
    QThread::msleep(3500);
    CHECK(!server.ptt.load());
    CHECK(waitFor([&] { return !client->transmitRequested() && !client->radioTransmitting(); }, 2000));

    std::printf("Closing the program while transmitting releases PTT\n");
    client->setTransmit(true);
    CHECK(waitFor([&] { return server.ptt.load(); }, 2000));
    client.reset();
    CHECK(waitFor([&] { return !server.ptt.load(); }, 2000));

    QMetaObject::invokeMethod(
        &server,
        [&server]()
        {
            delete server.srv;
            delete server.chrono;
            server.moveToThread(QCoreApplication::instance()->thread());
        },
        Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
