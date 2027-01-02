// End-to-end test of the TCI client, the RTTY and PSK engines, Feld Hell receive and the CW decoder
// against MockTciServer (which behaves like wfview 3.00's TCI server).
//
//   test_e2e            run the tests (about 40 s, real time)
//   test_e2e --serve N  only run the mock server on port N (to try the app without a radio)
//   test_e2e --new      only the tests of the 0.4.0 / 0.4.1 additions
//   test_e2e --lang FILE.qm --screens DIR  only render the windows, in that language
//   test_e2e --screens DIR  also render the main window at several sizes to PNGs in DIR

#include "AmtorEngine.h"
#include "AppPaths.h"
#include "AudioHub.h"
#include "CwDecoder.h"
#include "CwTxEngine.h"
#include "FreqEdit.h"
#include "HellEngine.h"
#include "HellPanel.h"
#include "HellWidget.h"
#include "LogUploader.h"
#include "AboutDialog.h"
#include "MainWindow.h"
#include "MemoriesDialog.h"
#include "MockTciServer.h"
#include "Mt63Engine.h"
#include "NavtexEngine.h"
#include "OliviaEngine.h"
#include "PskEngine.h"
#include "PskReporter.h"
#include "GridTrackerLink.h"
#include "QsoLog.h"
#include "RttyEngine.h"
#include "RxText.h"
#include "SecretStore.h"
#include "SquelchControl.h"
#include "SquelchMeter.h"
#include "ImageView.h"
#include "SoundAlerts.h"
#include "SstvEngine.h"
#include "SstvPanel.h"
#include "TciClient.h"
#include "TxPowerWatch.h"
#include "FtEngine.h"
#include "FtPanel.h"
#include "WsjtxColoursDialog.h"
#include "WsjtxFiles.h"
#include "AsyncAppend.h"
#include "FtxLibrary.h"
#include "WaterfallWidget.h"
#include "TxTools.h"
#include "WefaxEngine.h"
#include "WwvEngine.h"
#include "modemtxsource.h"
#include "navtexcore.h"
#include "mt63core.h"
#include "oliviacore.h"
#include "rsidcore.h"
#include "rttytxsource.h"
#include "sstvboxes.h"
#include "sstvcore.h"
#include "wavfile.h"
#include "wefaxcore.h"
#include "wwvcore.h"

#include <random>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QDockWidget>
#include <QKeyEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QTabWidget>
#include <QSpinBox>
#include <QTableWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTimer>
#include <QTranslator>
#include <QUdpSocket>
#include <QUrlQuery>
#include <QTimeZone>
#include <QListWidget>
#include <QMessageBox>
#include <QWheelEvent>
#include <cmath>
#include <cstdio>

static int g_fail = 0;
static QString g_alertShots; // --screens DIR: also the Sound alerts window
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL line %d: %s\n", __LINE__, #cond);                                                      \
            ++g_fail;                                                                                                  \
        }                                                                                                              \
        else                                                                                                           \
            std::printf("  ok   %s\n", #cond);                                                                         \
    } while (0)

static bool waitFor(const std::function<bool()> &cond, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return cond();
}

static void pump(int ms)
{
    waitFor([] { return false; }, ms);
}

static void runSession(bool stopRxWhileTx)
{
    std::printf("\n=== session: %s ===\n",
                stopRxWhileTx ? "server stops RX audio while transmitting (local TX clock)"
                              : "server keeps RX audio + TX chrono while transmitting");
    MockTciServer server;
    server.stopRxWhileTx = stopRxWhileTx;
    if (!server.listen())
    {
        std::printf("  FAIL: mock server could not listen\n");
        ++g_fail;
        return;
    }

    TciClient client;
    RttyEngine rtty;
    CwDecoder cw;
    PskEngine psk;
    HellEngine hell;
    CwTxEngine cwTx;
    std::shared_ptr<RttyTxSource> tx = rtty.txSource();
    std::shared_ptr<ModemTxSource> pskTx = psk.txSource();
    std::shared_ptr<ModemTxSource> cwTxSrc = cwTx.txSource();
    client.setTxRender(
        [tx, pskTx, cwTxSrc](float *o, size_t f, int c, float r)
        {
            if (pskTx->active())
                pskTx->render(o, f, c, r);
            else if (cwTxSrc->active())
                cwTxSrc->render(o, f, c, r);
            else
                tx->render(o, f, c, r);
        });
    QObject::connect(&client, &TciClient::radioTransmitChanged, &cwTx, &ModemEngine::setRadioTransmitting);
    QObject::connect(&cwTx, &ModemEngine::transmitRequested, &client, &TciClient::setTransmit);
    TxPowerWatch watch;
    QObject::connect(&client, &TciClient::txSensors, &watch, &TxPowerWatch::onSensors);
    QObject::connect(&client, &TciClient::radioTransmitChanged, &watch, &TxPowerWatch::setRadioTransmitting);
    QObject::connect(&psk, &ModemEngine::transmitRequested, &watch, &TxPowerWatch::setOurTransmit);
    QObject::connect(&cwTx, &ModemEngine::transmitRequested, &watch, &TxPowerWatch::setOurTransmit);
    int noPower = 0;
    QObject::connect(&watch, &TxPowerWatch::noPower, [&noPower]() { ++noPower; });
    QObject::connect(&client, &TciClient::rxAudio, &psk, &ModemEngine::pushAudio);
    QObject::connect(&client, &TciClient::rxAudio, &hell, &ModemEngine::pushAudio);
    QObject::connect(&client, &TciClient::radioTransmitChanged, &psk, &ModemEngine::setRadioTransmitting);
    QObject::connect(&psk, &ModemEngine::transmitRequested, &client, &TciClient::setTransmit);
    QString pskText;
    QObject::connect(&psk, &ModemEngine::textAppended, [&pskText](const QString &t) { pskText += t; });
    int hellCols = 0;
    float hellPeak = 0.0f;
    QObject::connect(&hell,
                     &HellEngine::columns,
                     [&hellCols, &hellPeak](const QVector<float> &c)
                     {
                         hellCols += int(c.size()) / hell::kRows;
                         for (float v : c)
                             hellPeak = std::max(hellPeak, v);
                     });
    QObject::connect(&client, &TciClient::rxAudio, &rtty, &RttyEngine::pushAudio);
    QObject::connect(&client, &TciClient::rxAudio, &cw, &CwDecoder::pushAudio);
    QObject::connect(&client, &TciClient::radioTransmitChanged, &rtty, &RttyEngine::setRadioTransmitting);
    QObject::connect(&client, &TciClient::modulationChanged, &rtty, &RttyEngine::setRadioMode);
    QObject::connect(&rtty, &RttyEngine::transmitRequested, &client, &TciClient::setTransmit);
    QString diag;
    QObject::connect(&client, &TciClient::diagnostics, [&diag](const QString &d) { diag = d; });
    QString note;
    QObject::connect(&client, &TciClient::logLine, [&note](const QString &d) { note += d; });
    QString rxText;
    QObject::connect(&rtty, &RttyEngine::textAppended, [&rxText](const QString &t) { rxText += t; });
    QString status;
    QObject::connect(&rtty, &RttyEngine::statusChanged, [&status](const QString &s) { status = s; });
    int scopeFrames = 0;
    QObject::connect(&rtty, &RttyEngine::scopePoints, [&scopeFrames](const QVector<float> &) { ++scopeFrames; });

    client.connectToServer(QStringLiteral("127.0.0.1"), server.port());
    CHECK(waitFor([&] { return client.isReady(); }, 3000));
    rtty.setConnected(client.isReady(), !client.receiveOnly());
    CHECK(client.device() == QStringLiteral("IC-7610"));
    CHECK(client.frequencyHz() == 14080000);
    CHECK(client.modulation() == QStringLiteral("DIGU"));
    CHECK(rtty.usbEffective());

    // ---- receive
    rtty.setDecoding(true);
    cw.setEnabled(true);
    CHECK(waitFor([&] { return rxText.contains(QStringLiteral("W6EL W6EL")); }, 12000));
    std::printf("  received: %s\n", qPrintable(rxText.simplified().left(120)));
    CHECK(note.contains(QStringLiteral("announced 2")));
    CHECK(scopeFrames > 10);
    CHECK(diag.contains(QStringLiteral("48000 Hz, 2 ch (header 1), 2048 frames/packet")));
    std::printf("  diag: %s\n", qPrintable(diag));

    // auto-tune finds the pair (mark 2295 for USB)
    rtty.setMarkHz(2250);
    rtty.autoTune();
    CHECK(waitFor([&] { return status.startsWith(QStringLiteral("Tuned")); }, 3000));
    std::printf("  %s\n", qPrintable(status));
    CHECK(qAbs(rtty.markHz() - 2295) <= 5);

    // ---- PSK and Hell receive (stations at 1000 and 500 Hz in the same audio)
    psk.loadSettings(nullptr);
    hell.loadSettings(nullptr);
    psk.setConnected(client.isReady(), !client.receiveOnly());
    hell.setConnected(client.isReady(), !client.receiveOnly());
    psk.setCarrierHz(1003.0); // a little off: AFC pulls in
    hell.setCarrierHz(500.0);
    psk.setDecoding(true);
    hell.setDecoding(true);
    CHECK(waitFor([&] { return pskText.contains(QStringLiteral("psk test de W6EL W6EL pse k")); }, 20000));
    std::printf("  PSK received: %s\n", qPrintable(pskText.simplified().left(120)));
    std::printf("  PSK AFC: %.2f Hz\n", psk.carrierHz());
    CHECK(qAbs(psk.carrierHz() - 1000.0) < 1.0);
    CHECK(hellCols > 50);
    CHECK(hellPeak > 0.9f);
    std::printf("  Hell columns painted: %d\n", hellCols);
    hell.setDecoding(false);

    // ---- PSK transmit
    psk.setMyCall(QStringLiteral("KC9OXP"));
    psk.setCall(QStringLiteral("W6EL"));
    psk.setCarrierHz(1000.0);
    psk.sendMacro(1); // "{CALL} {CALL} de {MYCALL} {MYCALL} {MYCALL} k"
    CHECK(psk.transmitting());
    CHECK(waitFor([&] { return client.radioTransmitting(); }, 1000));
    CHECK(waitFor([&] { return !psk.transmitting(); }, 30000));
    std::printf("  server decoded our PSK: %s\n", server.txPskDecoded.c_str());
    CHECK(QString::fromStdString(server.txPskDecoded).contains(QStringLiteral("W6EL W6EL de KC9OXP KC9OXP KC9OXP k")));
    CHECK(waitFor([&] { return !server.transmitting; }, 1000));
    CHECK(pskText.contains(QStringLiteral("[TX] W6EL W6EL de KC9OXP KC9OXP KC9OXP k")));
    // tx_sensors arrived and showed power, so no "no output" hint
    std::printf("  tx_sensors during PSK TX: %d reports, max %.1f W\n", watch.reports(), watch.maxPower());
    CHECK(server.txSensorsEnabled);
    CHECK(watch.reports() >= TxPowerWatch::kMinReports);
    CHECK(watch.maxPower() > 5.0);
    CHECK(noPower == 0);

    // ---- radio ignores our audio (wrong data mode / DATA MOD input): the hint fires
    server.muteTx = true;
    psk.send(QStringLiteral("no power test no power test\n"));
    CHECK(waitFor([&] { return !psk.transmitting(); }, 30000));
    CHECK(waitFor([&] { return !client.radioTransmitting(); }, 1000));
    std::printf(
        "  muted radio: %d reports, max %.1f W, noPower fired %d\n", watch.reports(), watch.maxPower(), noPower);
    CHECK(noPower == 1);
    server.muteTx = false;
    psk.setDecoding(false);
    server.txPskDecoded.clear();

    // ---- CW transmit (audio CW): the server decodes it
    cwTx.loadSettings(nullptr);
    cwTx.setConnected(client.isReady(), !client.receiveOnly());
    cwTx.setMyCall(QStringLiteral("KC9OXP"));
    cwTx.setCall(QStringLiteral("W6EL"));
    cwTx.setWpm(25);
    cwTx.setCarrierHz(650.0);
    server.txCwDecoded.clear();
    QString cwEcho;
    QObject::connect(&cwTx, &ModemEngine::textAppended, [&cwEcho](const QString &t) { cwEcho += t; });
    cwTx.sendMacro(1); // "{CALL} DE {MYCALL} {MYCALL} K "
    CHECK(cwTx.transmitting());
    CHECK(waitFor([&] { return !cwTx.transmitting(); }, 30000));
    pump(1500); // the decoder holds the last word back briefly
    std::printf("  server decoded our CW: %s\n", server.txCwDecoded.c_str());
    std::printf("  CW echo: %s\n", qPrintable(cwEcho.simplified()));
    CHECK(QString::fromStdString(server.txCwDecoded).contains(QStringLiteral("KC9OXP")));
    CHECK(cwEcho.contains(QStringLiteral("W6EL DE KC9OXP KC9OXP K")));
    CHECK(noPower == 1); // CW had power

    // ---- 0.9.24 TX output alarm: on/off, threshold, send-on-change servers
    {
        double lastMax = -1.0;
        QObject::connect(&watch, &TxPowerWatch::noPower, [&lastMax](double w) { lastMax = w; });
        auto pskOver = [&](const QString &text)
        {
            psk.send(text);
            CHECK(waitFor([&] { return !psk.transmitting(); }, 30000));
            CHECK(waitFor([&] { return !client.radioTransmitting(); }, 1000));
        };
        // turned off as a whole: nothing, even with no output
        watch.setEnabled(false);
        server.muteTx = true;
        pskOver(QStringLiteral("alarm off test alarm off test\n"));
        std::printf("  alarm off, muted radio: noPower fired %d (still 1)\n", noPower);
        CHECK(noPower == 1);
        watch.setEnabled(true);
        // a server that only reports changed readings sends nothing while the radio sits at 0 W
        server.alcOnChangeOnly = true;
        const int reportsBefore = server.txSensorReports;
        pskOver(QStringLiteral("on change test on change test\n"));
        std::printf("  send-on-change, muted radio: %d reports this over, noPower fired %d, max %.1f W\n",
                    server.txSensorReports - reportsBefore,
                    noPower,
                    lastMax);
        CHECK(server.txSensorReports - reportsBefore <= 1);
        CHECK(noPower == 2);
        CHECK(lastMax == 0.0);
        server.alcOnChangeOnly = false;
        server.muteTx = false;
        // alarm level above what the radio puts out: trips with the measured power
        watch.setThreshold(150.0);
        pskOver(QStringLiteral("threshold test threshold test\n"));
        std::printf("  alarm below 150 W, radio at %.1f W: noPower fired %d\n", lastMax, noPower);
        CHECK(noPower == 3);
        CHECK(lastMax > 5.0 && lastMax < 150.0);
        CHECK(watch.lastMaxPower() > 5.0);
        // back to the default: real output, no alarm
        watch.setThreshold(TxPowerWatch::kNoPower);
        pskOver(QStringLiteral("normal test normal test\n"));
        CHECK(noPower == 3);
        // ---- 1.0.3 SWR limits
        QStringList swr;
        const auto onSwr = QObject::connect(&watch,
                                            &TxPowerWatch::swrLevel,
                                            [&swr](double v, int level)
                                            { swr << QStringLiteral("%1: %2").arg(level).arg(v, 0, 'f', 1); });
        int hot = 0;
        const auto onHot = QObject::connect(&watch, &TxPowerWatch::swrChanged, [&hot](int level) { hot = level; });
        server.swr = 2.6;
        watch.setSwrLimits(0.0, 0.0);
        pskOver(QStringLiteral("swr limits off test\n"));
        CHECK(swr.isEmpty() && std::abs(watch.lastPeakSwr() - 2.6) < 0.01);
        watch.setSwrLimits(2.0, 3.0);
        // ALC: a steady reading that is sent only once still counts
        {
            int alcHigh = 0;
            const double limit = watch.alcLimit();
            const auto onAlc = QObject::connect(&watch, &TxPowerWatch::alcHigh, [&alcHigh](double) { ++alcHigh; });
            server.swr = 1.1;
            server.alcOnChangeOnly = true; // the mock's ALC stands at 1.5
            watch.setAlcLimit(1.6);
            pskOver(QStringLiteral("alc below the limit test\n"));
            CHECK(alcHigh == 0);
            watch.setAlcLimit(1.4);
            server.swr = 1.2; // so that one new reading goes out
            pskOver(QStringLiteral("alc above the limit test\n"));
            CHECK(alcHigh == 1);
            watch.setAlcLimit(limit);
            server.alcOnChangeOnly = false;
            server.swr = 2.6;
            QObject::disconnect(onAlc);
        }
        // wfview without an SWR meter showing: 1.0 for ever, told once
        int missing = 0;
        const auto onMissing = QObject::connect(&watch, &TxPowerWatch::swrMissing, [&missing]() { ++missing; });
        const auto longOver = [&]() { pskOver(QStringLiteral("a text long enough to be on the air for more than three seconds\n")); };
        longOver();
        CHECK(missing == 0 && !watch.swrNotRead()); // 2.6 was seen before
        watch.resetSensorsSeen();
        server.swr = 1.0;
        longOver();
        longOver();
        CHECK(missing == 1 && watch.swrNotRead());
        server.swr = 1.3; // the meter was turned on
        longOver();
        CHECK(missing == 1 && !watch.swrNotRead());
        QObject::disconnect(onMissing);
        for (const bool onChange : {false, true}) // also a server that sends one reading and then nothing
        {
            swr.clear();
            server.alcOnChangeOnly = onChange;
            server.swr = 1.1;
            pskOver(QStringLiteral("good antenna test\n"));
            CHECK(swr.isEmpty());
            server.swr = 2.6;
            pskOver(QStringLiteral("swr warning test test\n"));
            std::printf("  SWR 2.6, levels 2.0 and 3.0: %s\n", qPrintable(swr.join(QStringLiteral(", "))));
            CHECK(swr == QStringList{QStringLiteral("1: 2.6")}); // once per transmission
            CHECK(hot == 0); // the meter is back to normal after it
            swr.clear();
            server.swr = 4.2;
            pskOver(QStringLiteral("swr stop test test\n"));
            CHECK(swr == QStringList{QStringLiteral("2: 4.2")});
        }
        server.alcOnChangeOnly = false;
        watch.setSwrLimits(0.0, 0.0);
        server.swr = 1.1;
        QObject::disconnect(onSwr);
        QObject::disconnect(onHot);
    }

    // ---- transmit
    rtty.setMyCall(QStringLiteral("KC9OXP"));
    rtty.setCall(QStringLiteral("W6EL"));
    rtty.sendMacro(1); // "{CALL} {CALL} DE {MYCALL} {MYCALL} {MYCALL} K"
    CHECK(rtty.transmitting());
    CHECK(waitFor([&] { return client.radioTransmitting(); }, 1000));
    CHECK(waitFor([&] { return !rtty.transmitting(); }, 20000));
    std::printf("  status after TX: %s\n", qPrintable(status));
    std::printf("  server decoded our TX: %s\n",
                QString::fromStdString(server.txDecoded).simplified().toLatin1().constData());
    CHECK(QString::fromStdString(server.txDecoded).contains(QStringLiteral("W6EL W6EL DE KC9OXP KC9OXP KC9OXP K")));
    CHECK(server.txFramesWhileNotTx == 0);
    CHECK(waitFor([&] { return !server.transmitting; }, 1000));
    CHECK(waitFor([&] { return !client.radioTransmitting(); }, 1000));
    std::printf("  TX frames received by server: %llu\n", (unsigned long long)server.txFramesReceived);
    CHECK(server.txFramesReceived > 48000 * 3);

    // ---- abort mid-transmission
    rtty.send(QStringLiteral("RYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRY\n"));
    pump(1500);
    rtty.abortTx();
    CHECK(!rtty.transmitting());
    pump(300);
    CHECK(waitFor([&] { return !server.transmitting; }, 1000));

    // ---- mode and frequency commands
    client.setModulation(QStringLiteral("DIGL"));
    CHECK(waitFor([&] { return client.modulation() == QStringLiteral("DIGL"); }, 1000));
    CHECK(!rtty.usbEffective());
    client.setFrequency(7080000);
    CHECK(waitFor([&] { return client.frequencyHz() == 7080000; }, 1000));

    // ---- disconnect while transmitting releases cleanly
    client.setModulation(QStringLiteral("DIGU"));
    rtty.startTx();
    pump(500);
    client.disconnectFromServer();
    CHECK(waitFor([&] { return client.state() == TciClient::State::Disconnected; }, 2000));
    rtty.setConnected(false, false);
    CHECK(!rtty.transmitting());
}

// A WAV with Olivia 8/500, NAVTEX, AMTOR FEC, an SSTV Robot 36 picture and a
// short weather fax, played through AudioHub into the app's decoders.
static QString makeTestWav(const QString &dir)
{
    const double fs = 48000.0;
    std::vector<float> a(size_t(fs), 0.0f), b(960);
    const auto gap = [&](double sec) { a.insert(a.end(), size_t(sec * fs), 0.0f); };
    {
        olivia::Config c;
        c.centreHz = 1500;
        OliviaModulator m;
        m.setConfig(c);
        m.preroll(0.5);
        for (char ch : std::string("OLIVIA TEST de KC9OXP\n"))
            m.queueChar(ch);
        bool tailed = false;
        for (int g = 0; g < 100000; ++g)
        {
            if (m.idle())
            {
                if (tailed)
                    break;
                m.tail(0);
                tailed = true;
            }
            m.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(10.0); // let the Olivia receiver integrate past the end
    }
    {
        NavtexEncoder n;
        n.start("ZCZC AA01\nNAVTEX TEST MESSAGE 42\nNNNN\n", 4.0);
        while (!n.done())
        {
            n.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(1.0);
    }
    {
        AmtorFecModulator m;
        m.setCentreHz(1500);
        m.preroll(3.0);
        for (char ch : std::string("CQ AMTOR E2E DE KC9OXP 73\n"))
            m.queueChar(ch);
        m.tail(0.0);
        for (int g = 0; g < 100000 && !m.idle(); ++g)
        {
            m.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(1.0);
    }
    {
        const sstv::ModeInfo &m = sstv::info(sstv::Robot36);
        std::vector<uint32_t> img(size_t(m.width) * m.height);
        for (int y = 0; y < m.height; ++y)
            for (int x = 0; x < m.width; ++x)
                img[size_t(y) * m.width + x] = (uint32_t(x * 255 / m.width) << 16) | uint32_t(y * 255 / m.height);
        SstvEncoder e;
        e.start(sstv::Robot36, img);
        while (!e.done())
        {
            e.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(2.0);
    }
    {
        const int W = wefax::widthForIoc(576);
        std::vector<uint8_t> img(size_t(W) * 30);
        for (size_t i = 0; i < img.size(); ++i)
            img[i] = uint8_t((i % size_t(W)) * 255 / size_t(W));
        WefaxEncoder f;
        f.start(img, W, 120, 576, 10);
        while (!f.done())
        {
            f.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(2.0);
    }
    {
        // An RSID burst for MT63-1000L at 1500 Hz, then MT63 traffic (0.9.14):
        // the app switches to the MT63 tab and decodes it.
        const std::vector<float> id = rsid::makeBurst(12, 1500.0, fs);
        for (float v : id)
            a.push_back(0.3f * v);
        mt63::Config c;
        Mt63Modulator m;
        m.setConfig(c);
        m.preroll(0.0);
        for (char ch : std::string("MT63 TEST de KC9OXP\n"))
            m.queueChar(ch);
        m.tail(0.0);
        for (int g = 0; g < 100000 && !m.idle(); ++g)
        {
            m.render(b.data(), b.size(), fs);
            for (float v : b)
                a.push_back(0.3f * v);
        }
        gap(mt63::delaySeconds(c) + 4.0); // the last characters come out one interleave later
    }
    const QString path = QDir(dir).filePath(QStringLiteral("newmodes.wav"));
    WavWriter w;
    w.open(path.toStdString(), int(fs));
    w.write(a.data(), a.size());
    w.close();
    std::printf("  test WAV: %.1f s\n", a.size() / fs);
    return path;
}

static QString paneText(QWidget *tab)
{
    QString all;
    for (QPlainTextEdit *e : tab->findChildren<QPlainTextEdit *>())
        all += e->toPlainText();
    return all;
}

static void runNewModes()
{
    std::printf("\n=== new modes: WAV playback into Olivia, NAVTEX, SSTV, WEFAX; logs ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    pump(300);
    auto *tabs = w.findChild<QTabWidget *>();
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->objectName() == QStringLiteral("decodeButton") && !b->isChecked())
            b->click();
    auto *hub = w.findChild<AudioHub *>();
    CHECK(hub != nullptr);
    const QString wavPath = makeTestWav(tmp.path());
    QString err;
    CHECK(hub->play(wavPath, 8.0, &err));
    CHECK(waitFor([&] { return !hub->playing(); }, 60000));
    pump(4000);

    QWidget *oliviaTab = nullptr, *navtexTab = nullptr, *amtorTab = nullptr, *mt63Tab = nullptr;
    int readOnlyDivider = -1, amtorIndex = -1, navtexIndex = -1;
    for (int i = 0; i < tabs->count(); ++i)
    {
        if (tabs->tabText(i) == QStringLiteral("Olivia"))
            oliviaTab = tabs->widget(i);
        if (tabs->tabText(i) == QStringLiteral("MT63"))
            mt63Tab = tabs->widget(i);
        if (tabs->tabText(i) == QStringLiteral("NAVTEX"))
        {
            navtexTab = tabs->widget(i);
            navtexIndex = i;
        }
        if (tabs->tabText(i) == QStringLiteral("AMTOR"))
        {
            amtorTab = tabs->widget(i);
            amtorIndex = i;
        }
        if (!tabs->isTabEnabled(i))
            readOnlyDivider = i;
    }
    // Transmit tabs, then the "Read only" divider, then the receive-only tabs.
    CHECK(amtorIndex >= 0 && readOnlyDivider > amtorIndex && navtexIndex > readOnlyDivider);
    CHECK(tabs->tabText(tabs->count() - 1) == QStringLiteral("WWV Time"));
    CHECK(w.findChild<WwvEngine *>() != nullptr);
    const QString ol = paneText(oliviaTab), nav = paneText(navtexTab), am = paneText(amtorTab);
    std::printf("  Olivia pane: [%s]\n  NAVTEX pane: [%s]\n  AMTOR pane: [%s]\n",
                qPrintable(ol.trimmed()),
                qPrintable(nav.trimmed()),
                qPrintable(am.trimmed()));
    CHECK(ol.contains(QStringLiteral("OLIVIA TEST de KC9OXP")));
    CHECK(nav.contains(QStringLiteral("NAVTEX TEST MESSAGE 42")));
    CHECK(am.contains(QStringLiteral("CQ AMTOR E2E DE KC9OXP 73")));
    // MT63 after an RSID burst: the tab was switched to, the ID noted, the text decoded.
    CHECK(mt63Tab != nullptr);
    const QString mt = mt63Tab ? paneText(mt63Tab) : QString();
    std::printf("  MT63 pane: [%s]\n", qPrintable(mt.trimmed()));
    CHECK(mt.contains(QStringLiteral("RSID: MT63-1000L at 15")));
    CHECK(mt.contains(QStringLiteral("MT63 TEST de KC9OXP")));
    const QDir data(tmp.filePath(QStringLiteral("data")));
    const QStringList sstvFiles = QDir(data.filePath(QStringLiteral("sstv"))).entryList({QStringLiteral("*.png")});
    const QStringList faxFiles = QDir(data.filePath(QStringLiteral("wefax"))).entryList({QStringLiteral("*.png")});
    std::printf("  SSTV files %s\n  WEFAX files %s\n", qPrintable(sstvFiles.join(' ')), qPrintable(faxFiles.join(' ')));
    CHECK(sstvFiles.size() == 1 && sstvFiles.value(0).contains(QStringLiteral("Robot-36")));
    CHECK(faxFiles.size() == 1);
    if (faxFiles.size() == 1)
    {
        const QImage fax(QDir(data.filePath(QStringLiteral("wefax"))).filePath(faxFiles.at(0)));
        std::printf("  WEFAX picture %dx%d\n", fax.width(), fax.height());
        CHECK(fax.width() == 1810 && fax.height() >= 28 && fax.height() <= 40);
    }

    // session log
    const QDir logDir(data.filePath(QStringLiteral("logs")));
    std::printf("  logs: %s\n", qPrintable(logDir.entryList(QDir::Files).join(QStringLiteral(", "))));
    const auto readLog = [&](const QString &mode)
    {
        const QStringList f = logDir.entryList({QStringLiteral("* ") + mode + QStringLiteral(".txt")});
        QFile lf(logDir.filePath(f.value(0)));
        return f.size() == 1 && lf.open(QIODevice::ReadOnly) ? QString::fromUtf8(lf.readAll()) : QString();
    };
    const QString olLog = readLog(QStringLiteral("Olivia"));
    CHECK(olLog.contains(QStringLiteral("--- ")) && olLog.contains(QStringLiteral("Olivia 8/500 @ 1500 Hz")));
    CHECK(olLog.contains(QStringLiteral("OLIVIA TEST de KC9OXP")));
    CHECK(readLog(QStringLiteral("NAVTEX")).contains(QStringLiteral("NAVTEX TEST MESSAGE 42")));
    CHECK(readLog(QStringLiteral("AMTOR")).contains(QStringLiteral("AMTOR E2E")));
    CHECK(readLog(QStringLiteral("MT63")).contains(QStringLiteral("MT63 TEST de KC9OXP")));
    CHECK(readLog(QStringLiteral("SSTV")).contains(QStringLiteral("[SSTV] received Robot 36")));
    CHECK(readLog(QStringLiteral("WEFAX")).contains(QStringLiteral("[WEFAX]")));

    // QSO log on the Olivia tab
    tabs->setCurrentWidget(oliviaTab);
    auto *qso = w.findChild<QsoLogDock *>();
    qso->setCall(QStringLiteral("W6EL"));
    for (QPushButton *b : qso->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Log QSO"))
            b->click();
    QFile af(qso->logPath());
    const QList<Qso> q = af.open(QIODevice::ReadOnly) ? Adif::parse(QString::fromUtf8(af.readAll())) : QList<Qso>();
    CHECK(q.size() == 1);
    if (!q.isEmpty())
    {
        std::printf("  ADIF: %s", qPrintable(Adif::record(q.first())));
        CHECK(q.first().call == QStringLiteral("W6EL"));
        CHECK(q.first().mode == QStringLiteral("OLIVIA") && q.first().submode == QStringLiteral("OLIVIA 8/500"));
        CHECK(q.first().myCall == QStringLiteral("KC9OXP"));
        CHECK(q.first().on.isValid());
    }

    // "Fill RST sent with a measured report": only on the tabs that can measure one (SSTV, PSK).
    {
        QCheckBox *measured = nullptr;
        for (QCheckBox *c : qso->findChildren<QCheckBox *>())
            if (c->text().startsWith(QStringLiteral("Fill RST sent with a measured report")))
                measured = c;
        CHECK(measured != nullptr);
        if (measured)
        {
            CHECK(measured->isChecked()); // on by default
            const auto hiddenOn = [&](const QString &tab)
            {
                for (int i = 0; i < tabs->count(); ++i)
                    if (tabs->tabText(i) == tab)
                        tabs->setCurrentIndex(i);
                pump(50);
                return measured->isHidden();
            };
            CHECK(hiddenOn(QStringLiteral("Olivia")));
            CHECK(!hiddenOn(QStringLiteral("SSTV")));
            CHECK(!hiddenOn(QStringLiteral("PSK")));
            CHECK(hiddenOn(QStringLiteral("CW")));
            CHECK(hiddenOn(QStringLiteral("RTTY")));
            CHECK(hiddenOn(QStringLiteral("MT63")));
            tabs->setCurrentWidget(oliviaTab);
        }
    }

    // CW multi-signal list: picking a row copies what it decoded so far into the main pane, once.
    {
        QWidget *cwTab = nullptr;
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabText(i) == QStringLiteral("CW"))
                cwTab = tabs->widget(i);
        auto *cwDec = w.findChild<CwDecoder *>();
        CHECK(cwTab != nullptr && cwDec != nullptr);
        if (cwTab && cwDec)
        {
            cwDec->decodeChannel(733, QStringLiteral("CQ CQ DE W1AW W1AW K"));
            cwDec->decodeChannel(733, QStringLiteral("CQ CQ DE W1AW W1AW K")); // 2nd click of a double-click
            pump(100);
            const QString cwText = paneText(cwTab);
            std::printf("  CW pane after picking 733 Hz: [%s]\n", qPrintable(cwText.trimmed().right(120)));
            CHECK(cwText.contains(QStringLiteral("[now decoding 733 Hz; copied so far:]")));
            CHECK(cwText.count(QStringLiteral("CQ CQ DE W1AW W1AW K")) == 1);
            CHECK(cwDec->fixedPitch() && cwDec->pitchHz() == 733);
        }
    }

    // 0.9.21: PSK multi-signal list: two stations in, two rows out; picking a row copies
    // what it decoded so far into the main pane, once, and tunes there.
    {
        QWidget *pskTab = nullptr;
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabText(i) == QStringLiteral("PSK"))
                pskTab = tabs->widget(i);
        auto *psk = w.findChild<PskEngine *>();
        CHECK(pskTab != nullptr && psk != nullptr);
        if (pskTab && psk)
        {
            tabs->setCurrentWidget(pskTab);
            auto *multiBox = pskTab->findChild<QCheckBox *>(QStringLiteral("pskMulti"));
            auto *table = pskTab->findChild<QTableWidget *>(QStringLiteral("pskMultiTable"));
            CHECK(multiBox != nullptr && table != nullptr);
            if (multiBox && table)
            {
                CHECK(!multiBox->isChecked() && !table->isVisible()); // off by default
                const bool wasDecoding = psk->decoding();
                psk->setSpeed(psk::Bpsk31);
                psk->setDecoding(true);
                multiBox->setChecked(true);
                pump(50);
                CHECK(psk->multiSignal() && table->isVisible());

                const double fs = 12000.0;
                std::vector<float> x(size_t(16.0 * fs), 0.0f);
                const struct
                {
                    const char *text;
                    double hz;
                } st[2] = {{"CQ CQ DE W1AW W1AW K", 900.0}, {"KC9OXP DE N0CALL BTU", 1600.0}};
                for (const auto &one : st)
                {
                    PskModulator m;
                    m.setBaud(31.25);
                    m.setCarrier(one.hz);
                    m.preroll(1.0);
                    for (const char *c = one.text; *c; ++c)
                        m.queueChar(*c);
                    m.tail(0.3);
                    std::vector<float> b(1024);
                    size_t at = size_t(0.5 * fs);
                    while (!m.idle() && at < x.size())
                    {
                        m.render(b.data(), b.size(), fs);
                        for (size_t i = 0; i < b.size() && at + i < x.size(); ++i)
                            x[at + i] += 0.2f * b[i];
                        at += b.size();
                    }
                }
                std::mt19937 rng(21);
                std::normal_distribution<double> nd(0.0, 0.05);
                for (float &v : x)
                    v = float(v + nd(rng));
                for (size_t i = 0; i < x.size(); i += 1200)
                {
                    QVector<float> chunk(int(std::min<size_t>(1200, x.size() - i)));
                    std::copy(x.begin() + long(i), x.begin() + long(i) + chunk.size(), chunk.begin());
                    psk->pushAudio(chunk, float(fs));
                    if (i % 24000 == 0)
                        pump(5);
                }
                const auto rowText = [&](int r) { return table->item(r, 2) ? table->item(r, 2)->text() : QString(); };
                // Audio keeps coming (noise), as from the radio: the list is sent on with it.
                QElapsedTimer feedTimer;
                feedTimer.start();
                CHECK(waitFor(
                    [&]
                    {
                        if (feedTimer.elapsed() >= 100)
                        {
                            feedTimer.restart();
                            QVector<float> quiet(1200);
                            for (float &v : quiet)
                                v = float(nd(rng));
                            psk->pushAudio(quiet, float(fs));
                        }
                        return table->rowCount() == 2 && rowText(0).contains(QStringLiteral("W1AW W1AW K"))
                               && rowText(1).contains(QStringLiteral("N0CALL BTU"));
                    },
                    10000));
                for (int r = 0; r < table->rowCount(); ++r)
                    std::printf("  PSK row %s Hz: [%s]\n",
                                qPrintable(table->item(r, 0) ? table->item(r, 0)->text() : QString()),
                                qPrintable(rowText(r)));
                if (table->rowCount() == 2)
                {
                    const QString picked = table->item(1, 2)->data(Qt::UserRole).toString();
                    const double hz = table->item(1, 0)->data(Qt::UserRole).toDouble();
                    psk->decodeChannel(hz, picked);
                    psk->decodeChannel(hz, picked); // 2nd click of a double-click
                    pump(100);
                    const QString pane = paneText(pskTab);
                    CHECK(pane.contains(QStringLiteral("[now decoding %1 Hz; copied so far:]").arg(qRound(hz))));
                    CHECK(pane.count(QStringLiteral("KC9OXP DE N0CALL BTU")) == 1);
                    CHECK(std::fabs(psk->carrierHz() - 1600.0) < 3.0);
                }
                multiBox->setChecked(false);
                pump(50);
                CHECK(!psk->multiSignal() && table->rowCount() == 0 && !table->isVisible());
                psk->setDecoding(wasDecoding);
            }
        }
    }

    // 0.9.21: Help > Setup checklist (wfview TX codec LPCM 16-bit and the rest)
    {
        bool found = false;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("Setup checklist..."))
                found = true;
        CHECK(found);
    }

    // Options > Language: System language (the default, checked) and English
    {
        int found = 0;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("System language") && a->isCheckable() && a->isChecked())
                ++found;
            if (a->text() == QStringLiteral("English") && a->isCheckable() && !a->isChecked())
                ++found;
        }
        CHECK(found == 2);
    }

    // window screenshot (F12)
    for (QAction *a : w.findChildren<QAction *>())
        if (a->text() == QStringLiteral("Save window screenshot"))
            a->trigger();
    CHECK(QDir(data.filePath(QStringLiteral("screenshots"))).entryList({QStringLiteral("window-*.png")}).size() == 1);
}

static void runNewModesTx()
{
    std::printf("\n=== new modes: Olivia and SSTV transmit to the mock server; save last audio ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(2500);

    auto *hub = w.findChild<AudioHub *>();
    QString err;
    const QString saved = hub->saveLast(60, &err);
    std::printf("  saved last audio: %s %s\n", qPrintable(saved), qPrintable(err));
    std::vector<float> back;
    double rate = 0;
    std::string e;
    CHECK(!saved.isEmpty() && wav::read(saved.toStdString(), back, rate, e) && rate == 48000.0 && back.size() > 48000);

    auto *ol = w.findChild<OliviaEngine *>();
    const quint64 before = server.txFramesReceived;
    ol->send(QStringLiteral("TEST"));
    CHECK(ol->transmitting());
    CHECK(waitFor([&] { return !ol->transmitting(); }, 30000)); // releases by itself when sent
    std::printf("  Olivia TX frames %llu\n", (unsigned long long)(server.txFramesReceived - before));
    CHECK(server.txFramesReceived - before > 48000 * 3);
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 2000));

    auto *sstvEng = w.findChild<SstvEngine *>();
    sstvEng->setTxMode(sstv::Robot36);
    QImage pic(320, 240, QImage::Format_RGB32);
    pic.fill(Qt::blue);
    const quint64 before2 = server.txFramesReceived;
    sstvEng->sendImage(pic);
    CHECK(sstvEng->transmitting());
    CHECK(waitFor([&] { return server.txFramesReceived - before2 > 48000 * 4; }, 10000));
    std::printf("  SSTV progress %.3f of %.1f s\n", sstvEng->txProgress(), sstvEng->txSeconds());
    CHECK(sstvEng->txProgress() > 0.05 && sstvEng->txSeconds() > 36.0);
    sstvEng->abortTx();
    CHECK(!sstvEng->transmitting());
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 2000));

    std::printf("\n=== 0.4.1: AMTOR transmit, Tune tone, CW ID ({CWID}) ===\n");
    auto *amtor = w.findChild<AmtorEngine *>();
    CHECK(amtor != nullptr);
    const quint64 before3 = server.txFramesReceived;
    amtor->send(QStringLiteral("CQ CQ DE KC9OXP"));
    CHECK(amtor->transmitting());
    CHECK(waitFor([&] { return !amtor->transmitting(); }, 30000)); // phasing, text, end of emission
    std::printf("  AMTOR TX frames %llu\n", (unsigned long long)(server.txFramesReceived - before3));
    CHECK(server.txFramesReceived - before3 > 48000 * 3);
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 2000));

    TxTools *tools = TxTools::instance();
    CHECK(tools != nullptr);
    tools->startTune(0.2);
    CHECK(tools->tuning());
    CHECK(waitFor([&] { return client->radioTransmitting(); }, 3000));
    pump(800);
    tools->stopTune();
    CHECK(waitFor([&] { return !tools->tuning(); }, 2000));
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 2000));

    // {CWID}: the PSK text, then the CW ID without dropping PTT, then release.
    auto *psk = w.findChild<PskEngine *>();
    int pttDrops = 0;
    bool wasTx = false;
    QMetaObject::Connection c = QObject::connect(client,
                                                 &TciClient::radioTransmitChanged,
                                                 [&](bool on)
                                                 {
                                                     if (wasTx && !on)
                                                         ++pttDrops;
                                                     wasTx = on;
                                                 });
    psk->send(QStringLiteral("TEST {CWID}"));
    CHECK(psk->transmitting());
    CHECK(waitFor([&] { return tools->cwIdEngine()->transmitting(); }, 20000));
    CHECK(waitFor([&] { return !tools->cwIdEngine()->transmitting(); }, 20000));
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 2000));
    QObject::disconnect(c);
    std::printf("  PTT drops during PSK + CW ID: %d\n", pttDrops);
    CHECK(pttDrops == 1);

    std::printf("\n=== 0.9.3: Auto TX level sets the RTTY TX level for ALC 0.1 ===\n");
    // Mock radio: ALC from -12 dBFS peak, 0.08 per dB, one decimal -> highest level
    // reading 0.1 is -10.5 dB.
    server.alcFromLevel = true;
    auto *rtty = w.findChild<RttyEngine *>();
    CHECK(rtty != nullptr);
    rtty->setTxLevel(std::pow(10.0, -30.0 / 20.0));
    tools->setAutoLevelTarget(0.1);
    TxTools::TestSignal sig;
    sig.hz = rtty->markHz();
    sig.hz2 = rtty->spaceHz();
    sig.holdSec = 1.0 / rtty->baud();
    tools->startAutoLevel(rtty->txLevel(), sig, [rtty](double level) { rtty->setTxLevel(level); });
    CHECK(tools->autoLeveling());
    CHECK(waitFor([&] { return !tools->autoLeveling(); }, 60000));
    const double db = 20.0 * std::log10(rtty->txLevel());
    std::printf("  RTTY TX level after Auto TX level: %.1f dB\n", db);
    CHECK(db >= -11.5 && db <= -10.0);
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));

    std::printf("  target 0: first finds ALC, then backs off to none\n");
    rtty->setTxLevel(std::pow(10.0, -30.0 / 20.0));
    tools->setAutoLevelTarget(0.0);
    tools->startAutoLevel(rtty->txLevel(), sig, [rtty](double level) { rtty->setTxLevel(level); });
    CHECK(waitFor([&] { return !tools->autoLeveling(); }, 60000));
    const double db0 = 20.0 * std::log10(rtty->txLevel());
    std::printf("  RTTY TX level for ALC 0: %.1f dB\n", db0);
    CHECK(db0 >= -13.0 && db0 <= -11.0); // ALC 0 below about -11.4 dB
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
    std::printf("  from full level (0 dB), server reporting ALC only when it changes\n");
    server.alcOnChangeOnly = true;
    rtty->setTxLevel(1.0);
    tools->setAutoLevelTarget(0.1);
    tools->startAutoLevel(rtty->txLevel(), sig, [rtty](double level) { rtty->setTxLevel(level); });
    CHECK(waitFor([&] { return !tools->autoLeveling(); }, 70000));
    const double dbc = 20.0 * std::log10(rtty->txLevel());
    std::printf("  RTTY TX level: %.1f dB\n", dbc);
    CHECK(dbc >= -11.5 && dbc <= -10.0);
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
    server.alcOnChangeOnly = false;
    server.alcFromLevel = false;
}

// 0.9.18: Send, a macro, TX and an SSTV picture turn Decode on in every transmit tab;
// Tune and CW ID leave it off.
static void runDecodeOnSend()
{
    std::printf("\n=== 0.9.18: sending turns Decode on; Tune and CW ID do not ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(1500);
    TxTools *tools = TxTools::instance();
    CHECK(tools != nullptr);

    auto modem = [&](ModemEngine *e, const char *name, int how)
    {
        CHECK(e != nullptr);
        if (!e)
            return;
        e->setDecoding(false);
        CHECK(!e->decoding());
        if (how == 0)
            e->send(QStringLiteral("TEST"));
        else if (how == 1)
            e->sendMacro(0); // CQ ... de {MYCALL}
        else
            e->startTx();
        const bool on = e->decoding();
        std::printf("  %-7s %s -> Decode %s\n", name, how == 0 ? "Send " : how == 1 ? "macro" : "TX   ", on ? "on" : "OFF");
        CHECK(e->transmitting());
        CHECK(on);
        e->abortTx();
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
    };
    modem(w.findChild<PskEngine *>(), "PSK", 0);
    modem(w.findChild<HellEngine *>(), "Hell", 1);
    modem(w.findChild<OliviaEngine *>(), "Olivia", 0);
    modem(w.findChild<Mt63Engine *>(), "MT63", 1);
    modem(w.findChild<AmtorEngine *>(), "AMTOR", 2);

    auto *sstvEng = w.findChild<SstvEngine *>();
    sstvEng->setDecoding(false);
    QImage pic(320, 240, QImage::Format_RGB32);
    pic.fill(Qt::blue);
    sstvEng->setTxMode(sstv::Robot36);
    sstvEng->sendImage(pic);
    std::printf("  SSTV    picture -> Decode %s\n", sstvEng->decoding() ? "on" : "OFF");
    CHECK(sstvEng->transmitting() && sstvEng->decoding());
    sstvEng->abortTx();
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));

    auto *rtty = w.findChild<RttyEngine *>();
    rtty->setDecoding(false);
    rtty->sendMacro(0);
    std::printf("  RTTY    macro -> Decode %s\n", rtty->decoding() ? "on" : "OFF");
    CHECK(rtty->decoding());
    rtty->abortTx();
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));

    // 0.9.22: keyed with TX, each key typed in the box goes out as it is typed (no Send).
    {
        auto *box = w.findChild<QPlainTextEdit *>(QStringLiteral("rttyTxText"));
        CHECK(box != nullptr);
        if (box)
        {
            QString echo;
            const auto conn
                = QObject::connect(rtty, &RttyEngine::textAppended, [&echo](const QString &t) { echo += t; });
            rtty->startTx();
            CHECK(rtty->transmitting());
            pump(300);
            const QString typed = QStringLiteral("LIVE 59");
            for (const QChar c : typed)
            {
                const int key = c == QLatin1Char(' ') ? int(Qt::Key_Space) : int(c.unicode());
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(c));
                QApplication::sendEvent(box, &press);
                QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, QString(c));
                QApplication::sendEvent(box, &release);
                pump(150); // typing, with gaps (diddle / mark in between)
            }
            std::printf("  type box while keyed: [%s]\n", qPrintable(box->toPlainText()));
            CHECK(box->toPlainText() == typed); // shown in the box as it goes out
            CHECK(waitFor([&] { return echo.contains(typed); }, 8000));
            std::printf("  RTTY typed live while keyed, echo: %s\n", qPrintable(echo.simplified()));
            CHECK(rtty->transmitting()); // TX stays keyed until RX
            rtty->finishTx();
            CHECK(waitFor([&] { return !client->radioTransmitting(); }, 5000));
            QObject::disconnect(conn);
            CHECK(box->toPlainText().isEmpty()); // taken out at RX: not sent twice
            // Not keyed: typing fills the box as before.
            QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("A"));
            QApplication::sendEvent(box, &press);
            CHECK(!rtty->transmitting());
            CHECK(box->toPlainText() == QLatin1String("A"));
            box->clear();
        }
    }

    auto *cwDec = w.findChild<CwDecoder *>();
    auto *cwTx = w.findChild<CwTxEngine *>();
    CHECK(cwDec && cwTx);
    cwDec->setEnabled(false);
    cwTx->send(QStringLiteral("TEST"));
    pump(100);
    std::printf("  CW      Send -> Decode %s\n", cwDec->enabled() ? "on" : "OFF");
    CHECK(cwDec->enabled());
    cwTx->abortTx();
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));

    std::printf("  F9 / F10: F9 with text sends (and turns Decode on), empty F10 does not\n");
    {
        auto *p = w.findChild<PskEngine *>();
        CHECK(p->macroNames().size() == 10);
        p->setMacro(8, QStringLiteral("Rig"), QStringLiteral("RIG IC-7610 DE {MYCALL}\n"));
        p->setDecoding(false);
        p->sendMacro(9);
        CHECK(!p->transmitting());
        p->sendMacro(8);
        CHECK(p->transmitting() && p->decoding());
        p->abortTx();
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
        rtty->setMacro(9, QStringLiteral("Stn"), QStringLiteral("STN IC-7610 DE {MYCALL}\n"));
        rtty->sendMacro(9);
        CHECK(rtty->transmitting());
        rtty->abortTx();
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
        // The buttons: ten on the PSK tab, F9 / F10 labels.
        bool f9 = false, f10 = false;
        for (QPushButton *b : w.findChildren<QPushButton *>())
        {
            f9 = f9 || b->text() == QLatin1String("F9 Rig");
            f10 = f10 || b->text() == QLatin1String("F10 Stn");
        }
        CHECK(f9 && f10);
    }

    // Tune and CW ID leave Decode as it was.
    auto *psk = w.findChild<PskEngine *>();
    psk->setDecoding(false);
    rtty->setDecoding(false);
    cwDec->setEnabled(false);
    tools->startTune(0.2);
    CHECK(waitFor([&] { return client->radioTransmitting(); }, 3000));
    pump(300);
    tools->stopTune();
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
    tools->sendCwId(0.2);
    CHECK(waitFor([&] { return tools->cwIdEngine()->transmitting(); }, 3000));
    tools->cwIdEngine()->abortTx();
    CHECK(waitFor([&] { return !client->radioTransmitting(); }, 3000));
    pump(100);
    std::printf("  after Tune + CW ID: PSK %s, RTTY %s, CW %s\n",
                psk->decoding() ? "ON" : "off",
                rtty->decoding() ? "ON" : "off",
                cwDec->enabled() ? "ON" : "off");
    CHECK(!psk->decoding() && !rtty->decoding() && !cwDec->enabled());
}

// 0.9.18: RST rcvd from the report in the received text (not on SSTV; typed wins).
static void runRcvdFromText()
{
    std::printf("\n=== 0.9.18: RST rcvd from the received text ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    // No MainWindow here: point the data folder at this test's settings (the last window's
    // settings are gone), and let go of them at the end.
    AppPaths::init(&settings);
    struct Release
    {
        ~Release()
        {
            AppPaths::init(nullptr);
        }
    } release;
    QsoLogDock dock(&settings);
    auto *rcvd = dock.findChild<QLineEdit *>(QStringLiteral("rstRcvd"));
    CHECK(rcvd != nullptr);
    if (!rcvd)
        return;
    dock.setMyCall(QStringLiteral("KC9OXP"));
    dock.setMode(QStringLiteral("RTTY"), QString(), QStringLiteral("RTTY"));
    CHECK(rcvd->text() == QLatin1String("599"));
    dock.receivedText(QStringLiteral("CQ CQ DE K1LNF\nKC9OXP DE K1LNF GM UR RST "));
    dock.receivedText(QStringLiteral("579 579 NAME GAV BTU"));
    std::printf("  RTTY: rcvd %s (%s)\n", qPrintable(rcvd->text()), qPrintable(rcvd->toolTip()));
    CHECK(rcvd->text() == QLatin1String("579"));
    dock.setCall(QStringLiteral("K1LNF"));
    CHECK(rcvd->text() == QLatin1String("579"));
    // Typed by hand: kept.
    rcvd->setText(QStringLiteral("559"));
    dock.receivedText(QStringLiteral(" KC9OXP DE K1LNF UR 589"));
    CHECK(rcvd->text() == QLatin1String("559"));
    // CW cut numbers after a new mode.
    dock.setMode(QStringLiteral("CW"), QString(), QStringLiteral("CW"));
    dock.receivedText(QStringLiteral(" KC9OXP DE K1LNF TU UR 4NN 4NN"));
    std::printf("  CW: rcvd %s\n", qPrintable(rcvd->text()));
    CHECK(rcvd->text() == QLatin1String("499"));
    // SSTV: never from text.
    dock.setMode(QStringLiteral("SSTV"), QString(), QStringLiteral("SSTV"));
    dock.receivedText(QStringLiteral(" KC9OXP DE K1LNF UR 455"));
    std::printf("  SSTV: rcvd %s\n", qPrintable(rcvd->text()));
    CHECK(rcvd->text() == QLatin1String("595"));
}

// 0.9.18: settings saved with 8 macros load unchanged; F9 and F10 start empty.
// 0.9.20: squelch on every decoding tab: a slider (CW too), 0 = off, a dB box per tab
// (each scale keeps its own setting), the meter in two looks, the old CW on/off setting carried over.
static void runSquelch()
{
    std::printf("\n=== 0.9.20: squelch controls ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("CW/Squelch"), false); // 0.9.19: the checkbox was off
    settings.setValue(QStringLiteral("RTTY/Squelch"), 0.6);
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        const QList<SquelchControl *> ctls = w.findChildren<SquelchControl *>();
        std::printf("  %d squelch controls\n", int(ctls.size()));
        CHECK(ctls.size() == 5);
        auto *cw = w.findChild<CwDecoder *>();
        auto *psk = w.findChild<PskEngine *>();
        auto *rtty = w.findChild<RttyEngine *>();
        auto *mt = w.findChild<Mt63Engine *>();
        CHECK(cw && cw->squelch() == 0.0); // old "off" -> 0 (off)
        CHECK(rtty && std::fabs(rtty->squelch() - 0.6) < 1e-9 && !rtty->squelchInDb()); // old value kept
        CHECK(psk && std::fabs(psk->squelch() - 0.30) < 1e-9 && !psk->squelchInDb());
        SquelchControl *pskCtl = nullptr, *cwCtl = nullptr, *mtCtl = nullptr;
        for (SquelchControl *c : ctls)
        {
            const QString tip = c->findChild<QSlider *>(QStringLiteral("squelchSlider"))->toolTip();
            if (tip.startsWith(QStringLiteral("Phase-quality")))
                pskCtl = c;
            else if (tip.startsWith(QStringLiteral("Hold off decoding noise")))
                cwCtl = c;
            else if (tip.startsWith(QStringLiteral("Minimum S/N (dB")))
                mtCtl = c;
        }
        CHECK(pskCtl && cwCtl && mtCtl);
        if (!pskCtl || !cwCtl || !mtCtl || !cw || !psk || !mt)
            return;
        auto *value = pskCtl->findChild<QLabel *>(QStringLiteral("squelchValue"));
        auto *slider = pskCtl->findChild<QSlider *>(QStringLiteral("squelchSlider"));
        auto *db = pskCtl->findChild<QCheckBox *>(QStringLiteral("squelchDb"));
        std::printf("  PSK: %s\n", qPrintable(value->text()));
        CHECK(value->text() == QStringLiteral("0.30"));
        db->setChecked(true);
        pump(50);
        std::printf("  PSK dB: %s\n", qPrintable(value->text()));
        CHECK(psk->squelchInDb() && std::fabs(psk->squelch() - 3.0) < 1e-9);
        CHECK(value->text() == QStringLiteral("3.0 dB"));
        slider->setValue(10); // 5 dB
        CHECK(std::fabs(psk->squelch() - 5.0) < 1e-9);
        db->setChecked(false);
        pump(50);
        CHECK(!psk->squelchInDb() && std::fabs(psk->squelch() - 0.30) < 1e-9);
        CHECK(value->text() == QStringLiteral("0.30"));
        slider->setValue(0);
        CHECK(psk->squelch() == 0.0 && value->text() == QStringLiteral("off"));
        db->setChecked(true);
        pump(50);
        CHECK(std::fabs(psk->squelch() - 5.0) < 1e-9); // the dB setting was kept

        // CW and MT63: dB only (box ticked, not changeable); CW slider in 0.5 dB steps
        CHECK(!cwCtl->findChild<QCheckBox *>(QStringLiteral("squelchDb"))->isEnabled());
        CHECK(mtCtl->findChild<QCheckBox *>(QStringLiteral("squelchDb"))->isChecked());
        cwCtl->findChild<QSlider *>(QStringLiteral("squelchSlider"))->setValue(17);
        CHECK(std::fabs(cw->squelch() - 8.5) < 1e-9);
        CHECK(cwCtl->findChild<QLabel *>(QStringLiteral("squelchValue"))->text() == QStringLiteral("8.5 dB"));
        mtCtl->findChild<QSlider *>(QStringLiteral("squelchSlider"))->setValue(0);
        CHECK(mt->squelch() == 0.0);

        // Options > Squelch meter > Magic eye
        QAction *eye = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("Magic eye"))
                eye = a;
        CHECK(eye != nullptr);
        if (eye)
            eye->trigger();
        pump(50);
        CHECK(SquelchMeter::style() == SquelchMeter::Style::Eye);
        CHECK(settings.value(QStringLiteral("UI/SquelchMeter")).toString() == QStringLiteral("eye"));
        SquelchMeter *m = pskCtl->meter();
        CHECK(m->sizeHint().width() == m->sizeHint().height());
        pskCtl->setReading(4.0, false, true);
        CHECK(m->toolTip().contains(QStringLiteral("closed")));
        pskCtl->setReading(6.0, true, true);
        CHECK(m->toolTip().contains(QStringLiteral("open")));
        QImage img(m->size(), QImage::Format_ARGB32);
        m->render(&img); // paints without trouble
        CHECK(!img.isNull());
        w.close();
        pump(100);
    }
    // kept for the next start; the CW setting is now saved in dB
    {
        MainWindow w(&settings);
        pump(100);
        auto *psk = w.findChild<PskEngine *>();
        auto *cw = w.findChild<CwDecoder *>();
        CHECK(psk->squelchInDb() && std::fabs(psk->squelch() - 5.0) < 1e-9);
        std::printf("  CW after restart: %.1f dB (saved %s)\n",
                    cw->squelch(),
                    qPrintable(settings.value(QStringLiteral("CW/SquelchDb")).toString()));
        CHECK(std::fabs(cw->squelch() - 8.5) < 1e-9);
        CHECK(SquelchMeter::style() == SquelchMeter::Style::Eye);
    }
    SquelchMeter::setStyleAll(SquelchMeter::Style::Bar);
}

static void runMacroMigration()
{
    std::printf("\n=== 0.9.18: 8 saved macros -> 10 (F9, F10 empty) ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    QStringList names, texts;
    for (int i = 0; i < 8; ++i)
    {
        names << QStringLiteral("Mine%1").arg(i + 1);
        texts << QStringLiteral("my text %1\n").arg(i + 1);
    }
    for (const char *g : {"PSK", "RTTY"})
    {
        settings.setValue(QStringLiteral("%1/MacroNames").arg(QLatin1String(g)), names);
        settings.setValue(QStringLiteral("%1/MacroTexts").arg(QLatin1String(g)), texts);
    }
    PskEngine psk;
    psk.loadSettings(&settings);
    RttyEngine rtty;
    rtty.loadSettings(&settings);
    for (const QStringList &n : {psk.macroNames(), rtty.macroNames()})
    {
        std::printf("  %d macros: F1 %s, F8 %s, F9 %s, F10 %s\n",
                    int(n.size()),
                    qPrintable(n.value(0)),
                    qPrintable(n.value(7)),
                    qPrintable(n.value(8)),
                    qPrintable(n.value(9)));
        CHECK(n.size() == 10);
        CHECK(n.value(0) == QLatin1String("Mine1") && n.value(7) == QLatin1String("Mine8"));
    }
    CHECK(psk.macroTexts().value(7) == QLatin1String("my text 8\n"));
    CHECK(psk.macroTexts().value(8).isEmpty() && psk.macroTexts().value(9).isEmpty());
    CHECK(rtty.macroTexts().value(8).isEmpty() && rtty.macroTexts().value(9).isEmpty());
    // Saved again with ten, and read back.
    psk.setMacro(9, QStringLiteral("Ten"), QStringLiteral("ten\n"));
    PskEngine again;
    again.loadSettings(&settings);
    CHECK(again.macroNames().value(9) == QLatin1String("Ten") && again.macroNames().value(0) == QLatin1String("Mine1"));
}

// 0.9.19: SSTV Custom 1 / Custom 2 boxes: drag and resize on the preview, kept for the next start, text and
// picture boxes in the composed picture, a missing picture left out, no editing while sending.
static void mouse(QWidget *w, QEvent::Type t, QPoint pos, Qt::MouseButtons buttons)
{
    QMouseEvent e(t, QPointF(pos), w->mapToGlobal(QPointF(pos)), Qt::LeftButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}
static void dragOn(QWidget *w, QPoint from, QPoint to)
{
    mouse(w, QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int k = 1; k <= 4; ++k)
        mouse(w, QEvent::MouseMove, from + (to - from) * k / 4, Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, to, Qt::NoButton);
    pump(50);
}
static int countPixels(const QImage &img, const QRect &r, const std::function<bool(QRgb)> &want)
{
    int n = 0;
    const QRect c = r.intersected(img.rect());
    for (int y = c.top(); y <= c.bottom(); ++y)
        for (int x = c.left(); x <= c.right(); ++x)
            n += want(img.pixel(x, y)) ? 1 : 0;
    return n;
}
static QRect boxPixels(QSettings &s, int i, const QImage &img)
{
    const QString b = QStringLiteral("SSTV/Box%1/").arg(i + 1);
    const sstvbox::PixRect p = sstvbox::toPixels(sstvbox::Frac{s.value(b + QStringLiteral("X")).toDouble(),
                                                               s.value(b + QStringLiteral("Y")).toDouble(),
                                                               s.value(b + QStringLiteral("W")).toDouble(),
                                                               s.value(b + QStringLiteral("H")).toDouble()},
                                                 img.width(),
                                                 img.height());
    return QRect(p.x, p.y, p.w, p.h);
}

static void runSstvRedecode()
{
    std::printf("\n=== 0.9.23: SSTV kept audio: another mode, Try all modes ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), false);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("SSTV/AutoStart"), false);
    MainWindow w(&settings);
    w.resize(1400, 900);
    w.show();
    auto *eng = w.findChild<SstvEngine *>();
    auto *panel = w.findChild<SstvPanel *>();
    CHECK(eng != nullptr && panel != nullptr);
    if (!eng || !panel)
        return;
    auto *tryAll = panel->findChild<QPushButton *>(QStringLiteral("sstvTryAll"));
    QComboBox *modeBox = nullptr;
    for (QComboBox *c : panel->findChildren<QComboBox *>())
        if (c->count() == sstv::ModeCount && c->itemText(0) == QLatin1String(sstv::info(0).name))
            modeBox = c; // the receive mode list (the send list shows the seconds too)
    CHECK(tryAll != nullptr && modeBox != nullptr);
    if (!tryAll || !modeBox)
        return;
    pump(300);
    CHECK(!eng->canRedecode() && !tryAll->isEnabled());

    // A Robot 36 picture, started by hand as Martin M1 (VIS header skipped).
    const double fs = 48000.0;
    const sstv::ModeInfo &m = sstv::info(sstv::Robot36);
    std::vector<uint32_t> img(size_t(m.width) * m.height);
    for (int y = 0; y < m.height; ++y)
        for (int x = 0; x < m.width; ++x)
            img[size_t(y) * m.width + x] = x < m.width / 2 ? 0xff0000u : 0x0000ffu;
    SstvEncoder enc;
    enc.start(sstv::Robot36, img);
    std::vector<float> a, b(4800);
    while (!enc.done())
    {
        enc.render(b.data(), b.size(), fs);
        for (float v : b)
            a.push_back(0.4f * v);
    }
    a.insert(a.end(), size_t(2.0 * fs), 0.0f);
    const size_t start = size_t((0.910 + 0.05) * fs);
    // Decode was off and no audio has come yet: the start waits for the first audio (0.9.23-2).
    eng->startManual(sstv::Martin1);
    CHECK(waitFor([&] { return eng->receiving(); }, 3000));
    for (size_t pos = start; pos < a.size(); pos += 4800)
    {
        const size_t n = std::min<size_t>(4800, a.size() - pos);
        eng->pushAudio(QVector<float>(a.begin() + std::ptrdiff_t(pos), a.begin() + std::ptrdiff_t(pos + n)), float(fs));
    }
    // Stats come with the audio (every 200 ms): keep a little silence going while waiting,
    // 50 ms every 50 ms (waitFor's loop does not wait when nothing is queued).
    const QVector<float> hush(2400, 0.0f);
    QElapsedTimer hushTimer;
    hushTimer.start();
    CHECK(waitFor(
        [&]
        {
            if (hushTimer.elapsed() >= 50)
            {
                hushTimer.restart();
                eng->pushAudio(hush, float(fs));
            }
            return eng->keptSeconds() > 36.0;
        },
        20000));
    CHECK(eng->canRedecode() && eng->keptSeconds() < 60.0);
    std::printf("  kept %.1f s, receiving %s as %s\n",
                eng->keptSeconds(),
                eng->receiving() ? "yes" : "no",
                eng->rxMode() >= 0 ? sstv::info(eng->rxMode()).name : "-");
    CHECK(waitFor([&] { return tryAll->isEnabled(); }, 2000));

    tryAll->click();
    QDialog *dlg = nullptr;
    QListWidget *list = nullptr;
    CHECK(waitFor(
        [&]
        {
            dlg = panel->findChild<QDialog *>(QStringLiteral("sstvTryDialog"));
            list = dlg ? dlg->findChild<QListWidget *>(QStringLiteral("sstvTryList")) : nullptr;
            return dlg && dlg->isVisible() && list && list->count() == sstv::ModeCount;
        },
        20000));
    if (!list)
        return;
    std::printf("  first: %s\n", qPrintable(list->item(0)->text().replace(QLatin1Char('\n'), QLatin1String(" | "))));
    CHECK(list->item(0)->data(Qt::UserRole).toInt() == sstv::Robot36);
    CHECK(list->item(0)->text().startsWith(QStringLiteral("Best: ")));
    CHECK(!list->item(0)->icon().isNull());
    // The best is used: shown as Robot 36, the mode list follows.
    CHECK(waitFor([&] { return eng->rxMode() == sstv::Robot36 && modeBox->currentData().toInt() == sstv::Robot36; },
                  5000));
    const QImage shown = eng->lastImage();
    CHECK(!shown.isNull() && shown.width() == m.width);
    if (!shown.isNull())
    {
        const QRgb l = shown.pixel(m.width / 4, m.height / 2), r = shown.pixel(3 * m.width / 4, m.height / 2);
        std::printf("  picture left %d,%d,%d right %d,%d,%d\n", qRed(l), qGreen(l), qBlue(l), qRed(r), qGreen(r), qBlue(r));
        CHECK(qRed(l) > 180 && qBlue(l) < 80 && qBlue(r) > 180 && qRed(r) < 80);
    }
    // Clicking another mode in the list uses it.
    QListWidgetItem *martin = nullptr;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole).toInt() == sstv::Martin1)
            martin = list->item(i);
    CHECK(martin != nullptr);
    if (martin)
    {
        emit list->itemClicked(martin);
        CHECK(waitFor([&] { return eng->rxMode() == sstv::Martin1; }, 5000));
    }
    // Picking a mode in the receive mode list does too.
    const int ri = modeBox->findData(int(sstv::Robot36));
    modeBox->setCurrentIndex(ri);
    emit modeBox->activated(ri);
    CHECK(waitFor([&] { return eng->rxMode() == sstv::Robot36; }, 5000));
    // Trying modes shows pictures; it does not fill the folder with them.
    pump(300);
    const QStringList files = QDir(AppPaths::sstv()).entryList({QStringLiteral("*.png")});
    std::printf("  saved files: %d\n", int(files.size()));
    CHECK(files.isEmpty());
    dlg->hide();
}

static void runSstvBoxes()
{
    std::printf("\n=== 0.9.19: SSTV Custom 1 / Custom 2 boxes ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("SSTV/MsgChoice"), 0); // no bottom text
    // A plain grey picture to send, and a red "logo" for box 2.
    const QString pic = tmp.filePath(QStringLiteral("grey.png")), logo = tmp.filePath(QStringLiteral("logo.png"));
    {
        QImage g(320, 240, QImage::Format_RGB32);
        g.fill(QColor(128, 128, 128));
        g.save(pic);
        QImage l(80, 40, QImage::Format_RGB32);
        l.fill(QColor(255, 0, 0));
        l.save(logo);
    }
    settings.setValue(QStringLiteral("SSTV/TxImage"), pic);
    settings.setValue(QStringLiteral("SSTV/Box2/On"), true);
    settings.setValue(QStringLiteral("SSTV/Box2/Kind"), QStringLiteral("picture"));
    settings.setValue(QStringLiteral("SSTV/Box2/Image"), logo);
    settings.setValue(QStringLiteral("SSTV/Box2/Background"), false);
    // A saved place for box 2 (box 1 starts from its default and is saved when turned on).
    settings.setValue(QStringLiteral("SSTV/Box2/X"), 0.54);
    settings.setValue(QStringLiteral("SSTV/Box2/Y"), 0.10);
    settings.setValue(QStringLiteral("SSTV/Box2/W"), 0.42);
    settings.setValue(QStringLiteral("SSTV/Box2/H"), 0.22);

    const auto isRed = [](QRgb c) { return qRed(c) > 200 && qGreen(c) < 60 && qBlue(c) < 60; };
    const auto isWhite = [](QRgb c) { return qRed(c) > 220 && qGreen(c) > 220 && qBlue(c) > 220; };
    {
        MainWindow w(&settings);
        w.resize(1400, 900);
        w.show();
        auto *panel = w.findChild<SstvPanel *>();
        CHECK(panel != nullptr);
        if (!panel)
            return;
        auto *tabs = w.findChild<QTabWidget *>();
        for (int i = 0; tabs && i < tabs->count(); ++i)
            if (tabs->widget(i) == panel || tabs->widget(i)->isAncestorOf(panel))
                tabs->setCurrentIndex(i);
        auto *preview = panel->findChild<ImageView *>(QStringLiteral("sstvTxPreview"));
        auto *on1 = panel->findChild<QCheckBox *>(QStringLiteral("sstvBox1On"));
        auto *text1 = panel->findChild<QLineEdit *>(QStringLiteral("sstvBox1Text"));
        CHECK(preview && on1 && text1);
        if (!preview || !on1 || !text1)
            return;
        auto *client = w.findChild<TciClient *>();
        CHECK(waitFor([&] { return client->isReady(); }, 5000));
        pump(500);

        CHECK(preview->boxOnScreen(0).isEmpty()); // box 1 off: no outline
        CHECK(!preview->boxOnScreen(1).isEmpty());
        QImage before = preview->image();
        const QRect r2 = boxPixels(settings, 1, before);
        std::printf("  box 2 (picture) at %d,%d %dx%d of %dx%d: %d red px\n",
                    r2.x(), r2.y(), r2.width(), r2.height(), before.width(), before.height(), countPixels(before, r2, isRed));
        CHECK(countPixels(before, r2, isRed) > r2.width() * r2.height() / 3);

        // Box 1: text, on; text in white over a dark background.
        on1->setChecked(true);
        text1->setFocus();
        text1->setText(QStringLiteral("{MYCALL}"));
        emit text1->textEdited(text1->text());
        pump(50);
        CHECK(!preview->boxOnScreen(0).isEmpty());
        QImage withText = preview->image();
        const QRect r1 = boxPixels(settings, 0, withText);
        const int white = countPixels(withText, r1, isWhite);
        std::printf("  box 1 (text) at %d,%d %dx%d: %d white px\n", r1.x(), r1.y(), r1.width(), r1.height(), white);
        CHECK(white > 50);

        // Drag box 1 right and down by a quarter of the preview; then its bottom-right corner out.
        const QRect s1 = preview->boxOnScreen(0);
        const double x0 = settings.value(QStringLiteral("SSTV/Box1/X")).toDouble();
        const double y0 = settings.value(QStringLiteral("SSTV/Box1/Y")).toDouble();
        dragOn(preview, s1.center(), s1.center() + QPoint(40, 30));
        const double x1 = settings.value(QStringLiteral("SSTV/Box1/X")).toDouble();
        const double y1 = settings.value(QStringLiteral("SSTV/Box1/Y")).toDouble();
        std::printf("  dragged box 1: %.3f,%.3f -> %.3f,%.3f\n", x0, y0, x1, y1);
        CHECK(x1 > x0 + 0.02 && y1 > y0 + 0.02);
        const QRect s1b = preview->boxOnScreen(0);
        const double w0 = settings.value(QStringLiteral("SSTV/Box1/W")).toDouble();
        dragOn(preview, s1b.bottomRight(), s1b.bottomRight() + QPoint(30, 10));
        const double w1 = settings.value(QStringLiteral("SSTV/Box1/W")).toDouble();
        std::printf("  resized box 1: width %.3f -> %.3f\n", w0, w1);
        CHECK(w1 > w0 + 0.02);
        CHECK(std::fabs(settings.value(QStringLiteral("SSTV/Box1/X")).toDouble() - x1) < 1e-9); // left edge stayed
        // Drag far off the picture: stays inside.
        const QRect s1c = preview->boxOnScreen(0);
        dragOn(preview, s1c.center(), s1c.center() + QPoint(5000, 5000));
        const double xe = settings.value(QStringLiteral("SSTV/Box1/X")).toDouble();
        const double we = settings.value(QStringLiteral("SSTV/Box1/W")).toDouble();
        std::printf("  dragged off the edge: x %.3f + w %.3f\n", xe, we);
        CHECK(xe + we <= 1.0 + 1e-9 && xe >= 0.0);
        {
            const QImage img = preview->image();
            const QRect r = boxPixels(settings, 0, img);
            CHECK(countPixels(img, r, isWhite) > 50); // the text moved with the box
            CHECK(countPixels(img, img.rect(), isWhite) == countPixels(img, r, isWhite));
        }

        // No editing while sending: the picture goes out as composed.
        auto *sstvEng = w.findChild<SstvEngine *>();
        sstvEng->setTxMode(sstv::Robot36);
        sstvEng->sendImage(preview->image());
        CHECK(waitFor([&] { return sstvEng->transmitting(); }, 2000));
        CHECK(!preview->boxesEditable() && preview->boxOnScreen(0).isEmpty() && !on1->isEnabled());
        const double xb = settings.value(QStringLiteral("SSTV/Box1/X")).toDouble();
        dragOn(preview, s1c.center(), s1c.center() - QPoint(60, 0));
        CHECK(std::fabs(settings.value(QStringLiteral("SSTV/Box1/X")).toDouble() - xb) < 1e-9);
        sstvEng->abortTx();
        CHECK(waitFor([&] { return !sstvEng->transmitting(); }, 3000));
        CHECK(preview->boxesEditable() && on1->isEnabled());
    }

    // Next start: same places, same boxes.
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        auto *panel = w.findChild<SstvPanel *>();
        auto *preview = panel ? panel->findChild<ImageView *>(QStringLiteral("sstvTxPreview")) : nullptr;
        CHECK(preview != nullptr);
        if (!preview)
            return;
        const QImage img = preview->image();
        const QRect r1 = boxPixels(settings, 0, img), r2 = boxPixels(settings, 1, img);
        std::printf("  after restart: box 1 %d,%d %dx%d, box 2 %d,%d\n", r1.x(), r1.y(), r1.width(), r1.height(), r2.x(), r2.y());
        // All the white (box 1 text) and red (box 2 logo) is inside the saved places.
        CHECK(countPixels(img, r1, isWhite) > 50);
        CHECK(countPixels(img, img.rect(), isWhite) == countPixels(img, r1, isWhite));
        CHECK(countPixels(img, img.rect(), isRed) == countPixels(img, r2, isRed));
        CHECK(countPixels(img, r2, isRed) > r2.width() * r2.height() / 3);
    }

    // Picture file gone: box left out with a note, nothing else breaks.
    settings.setValue(QStringLiteral("SSTV/Box2/Image"), tmp.filePath(QStringLiteral("gone.png")));
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        auto *panel = w.findChild<SstvPanel *>();
        auto *preview = panel ? panel->findChild<ImageView *>(QStringLiteral("sstvTxPreview")) : nullptr;
        auto *note = panel ? panel->findChild<QLabel *>(QStringLiteral("sstvBox2Note")) : nullptr;
        CHECK(preview && note);
        if (!preview || !note)
            return;
        std::printf("  missing picture note: %s\n", qPrintable(note->text()));
        CHECK(note->text().contains(QStringLiteral("not found")));
        const QImage img = preview->image();
        CHECK(countPixels(img, boxPixels(settings, 1, img), isRed) == 0);
        CHECK(countPixels(img, boxPixels(settings, 0, img), isWhite) > 50);
    }

    // 0.9.23: Use shown puts the received picture shown on the left in box 2, kept after a restart.
    const auto isGreen = [](QRgb c) { return qGreen(c) > 200 && qRed(c) < 60 && qBlue(c) < 60; };
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        auto *panel = w.findChild<SstvPanel *>();
        auto *preview = panel ? panel->findChild<ImageView *>(QStringLiteral("sstvTxPreview")) : nullptr;
        auto *rxView = panel ? panel->findChild<ImageView *>(QStringLiteral("sstvRxView")) : nullptr;
        auto *use2 = panel ? panel->findChild<QPushButton *>(QStringLiteral("sstvBox2UseShown")) : nullptr;
        auto *note = panel ? panel->findChild<QLabel *>(QStringLiteral("sstvBox2Note")) : nullptr;
        CHECK(preview && rxView && use2 && note);
        if (!preview || !rxView || !use2 || !note)
            return;
        CHECK(use2->isEnabled());
        // Nothing received yet: a note, the box stays as it was.
        const QString imageBefore = settings.value(QStringLiteral("SSTV/Box2/Image")).toString();
        rxView->setImage(QImage());
        use2->click();
        pump(50);
        std::printf("  Use shown with nothing shown: %s\n", qPrintable(note->text()));
        CHECK(note->text().contains(QStringLiteral("no received picture")));
        CHECK(settings.value(QStringLiteral("SSTV/Box2/Image")).toString() == imageBefore);
        // A (green) received picture shown: it goes in box 2.
        QImage rx(320, 256, QImage::Format_RGB32);
        rx.fill(QColor(0, 255, 0));
        rxView->setImage(rx);
        use2->click();
        pump(50);
        const QString kept = settings.value(QStringLiteral("SSTV/Box2/Image")).toString();
        std::printf("  Use shown kept as %s\n", qPrintable(kept));
        CHECK(kept.endsWith(QStringLiteral("boxes/Custom2-shown.png")) && QFile::exists(kept));
        CHECK(note->text().isEmpty());
        const QImage img = preview->image();
        const QRect r2 = boxPixels(settings, 1, img);
        CHECK(countPixels(img, r2, isGreen) > r2.width() * r2.height() / 3);
        CHECK(countPixels(img, img.rect(), isGreen) == countPixels(img, r2, isGreen));
    }
    // 0.9.23: a text box's Edit... opens a pop-up with all the text.
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        auto *panel = w.findChild<SstvPanel *>();
        auto *edit1 = panel ? panel->findChild<QPushButton *>(QStringLiteral("sstvBox1Pick")) : nullptr;
        auto *text1 = panel ? panel->findChild<QLineEdit *>(QStringLiteral("sstvBox1Text")) : nullptr;
        CHECK(edit1 && text1);
        if (!edit1 || !text1)
            return;
        std::printf("  box 1 button: %s\n", qPrintable(edit1->text()));
        CHECK(edit1->text() == QStringLiteral("Edit...") && edit1->isEnabled());
        edit1->click();
        pump(100);
        auto *dlg = panel->findChild<QDialog *>(QStringLiteral("sstvBoxTextDlg"));
        auto *ed = dlg ? dlg->findChild<QPlainTextEdit *>(QStringLiteral("sstvBoxTextEdit")) : nullptr;
        CHECK(dlg && ed && dlg->isVisible());
        if (!dlg || !ed)
            return;
        CHECK(ed->toPlainText() == settings.value(QStringLiteral("SSTV/Box1/Text")).toString());
        ed->setPlainText(QStringLiteral("{MYCALL} de a long line of text\nthat goes on"));
        dlg->accept();
        pump(100);
        const QString t = settings.value(QStringLiteral("SSTV/Box1/Text")).toString();
        std::printf("  box 1 text after Edit...: %s\n", qPrintable(t));
        CHECK(t == QStringLiteral("{MYCALL} de a long line of text that goes on"));
        CHECK(text1->text() == t);
        // Cancel leaves it alone.
        edit1->click();
        pump(100);
        auto *dlg2 = panel->findChild<QDialog *>(QStringLiteral("sstvBoxTextDlg"));
        auto *ed2 = dlg2 ? dlg2->findChild<QPlainTextEdit *>(QStringLiteral("sstvBoxTextEdit")) : nullptr;
        CHECK(dlg2 && ed2);
        if (dlg2 && ed2)
        {
            ed2->setPlainText(QStringLiteral("not kept"));
            dlg2->reject();
            pump(100);
        }
        CHECK(settings.value(QStringLiteral("SSTV/Box1/Text")).toString() == t);
    }
    {
        MainWindow w(&settings);
        w.show();
        pump(300);
        auto *panel = w.findChild<SstvPanel *>();
        auto *preview = panel ? panel->findChild<ImageView *>(QStringLiteral("sstvTxPreview")) : nullptr;
        CHECK(preview != nullptr);
        if (!preview)
            return;
        const QImage img = preview->image();
        const QRect r2 = boxPixels(settings, 1, img);
        CHECK(countPixels(img, r2, isGreen) > r2.width() * r2.height() / 3); // still there after a restart
        // Not in the received-pictures strip.
        const auto strip = panel->findChildren<QListWidget *>();
        bool inStrip = false;
        for (QListWidget *l : strip)
            for (int k = 0; k < l->count(); ++k)
                inStrip = inStrip || l->item(k)->toolTip().contains(QStringLiteral("Custom2-shown"))
                          || l->item(k)->data(Qt::UserRole).toString().contains(QStringLiteral("Custom2-shown"));
        CHECK(!inStrip);
    }
}

// WWV Time: 200 s of synthesized WWV straight into the engine (its own worker thread).
static void runWwv()
{
    std::printf("\n=== 0.5.0: WWV Time engine decodes and verifies a time ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    WwvEngine eng(&settings);
    eng.setGrid(QStringLiteral("EN71ar"));
    eng.setDecoding(true);
    wwv::Time t;
    t.year = 2026;
    t.dayOfYear = 319;
    t.hour = 22;
    t.minute = 40;
    t.dut1 = 0.1;
    WwvEncoder enc;
    enc.start(t, 30, false);
    std::vector<float> b(960);
    for (int i = 0; i < 50 * 200; ++i)
    {
        enc.render(b.data(), b.size(), 48000.0);
        QVector<float> v(int(b.size()));
        for (int k = 0; k < v.size(); ++k)
            v[k] = 0.3f * b[size_t(k)];
        eng.pushAudio(v, 48000.0f);
        if (i % 500 == 499)
            pump(5);
    }
    CHECK(waitFor([&] { return eng.snap().st.timeVerified; }, 60000));
    pump(500);
    const WwvSnapshot s = eng.snap();
    std::printf("  ticks %d code %d verified %d: day %d %02d:%02d:%02d, clock %+.1f ppm\n",
                s.st.ticks,
                s.st.code,
                s.st.timeVerified,
                s.st.time.dayOfYear,
                s.st.time.hour,
                s.st.time.minute,
                s.st.secondInMinute,
                s.st.clockPpm);
    CHECK(s.st.ticks && s.st.code);
    CHECK(s.st.time.dayOfYear == 319 && s.st.time.hour == 22 && s.st.time.minute >= 42 && s.st.time.minute <= 43);
    CHECK(std::fabs(s.st.clockPpm) < 3.0);
    double ms = 0, km = 0;
    CHECK(eng.pathDelay(ms, km) && km > 1500 && km < 1750);
    CHECK(WwvEngine::nearestStandard(9999000) == 10000000 && WwvEngine::nearestStandard(14074000) == 0);
}

static void renderScreens(const QString &dir)
{
    std::printf("\n=== window screenshots ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Hell/Carrier"), 500.0); // the mock's Hell station
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    pump(1500);
    auto *tabs = w.findChild<QTabWidget *>();
    // Switch Decode on in every tab so the scope, waterfall and decode panes are live.
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->objectName() == QStringLiteral("decodeButton") && !b->isChecked())
            b->click();
    pump(12000); // enough for a few Hell words
    const QList<QSize> sizes = {QSize(1100, 760), QSize(640, 520), QSize(1600, 1000)};
    static const char *const names[]
        = {"cw", "rtty", "psk", "hell", "olivia", "mt63", "sstv", "amtor", "ft8", "wspr", "divider", "navtex", "wefax"};
    for (int tab = 0; tab < tabs->count() && tab < 13; ++tab)
    {
        if (!tabs->isTabEnabled(tab))
            continue;
        tabs->setCurrentIndex(tab);
        std::printf("  tab %s minimum %dx%d\n",
                    names[tab],
                    tabs->widget(tab)->minimumSizeHint().width(),
                    tabs->widget(tab)->minimumSizeHint().height());
        for (const QSize &s : sizes)
        {
            w.resize(s);
            pump(1200);
            const QString f
                = QDir(dir).filePath(QStringLiteral("%1-%2x%3.png").arg(names[tab]).arg(s.width()).arg(s.height()));
            w.grab().save(f);
            std::printf("  %s (actual %dx%d)\n", qPrintable(f), w.width(), w.height());
        }
    }
    std::printf("  minimum size: %dx%d\n", w.minimumSizeHint().width(), w.minimumSizeHint().height());
    if (QWidget *hint = w.findChild<QWidget *>(QStringLiteral("txHint")))
    {
        tabs->setCurrentIndex(2);
        w.resize(QSize(1100, 760));
        hint->show();
        pump(600);
        const QString f = QDir(dir).filePath(QStringLiteral("no-power-hint-1100x760.png"));
        w.grab().save(f);
        std::printf("  %s\n", qPrintable(f));
        hint->hide();
    }
    // My call is shared: set in settings for the new modes, it reaches every tab.
    int calls = 0;
    for (QLineEdit *e : w.findChildren<QLineEdit *>())
        if (e->text() == QStringLiteral("KC9OXP"))
            ++calls;
    std::printf("  My call fields showing KC9OXP: %d\n", calls);
    CHECK(calls == 9); // RTTY, PSK, Hell, CW, Olivia, MT63, AMTOR, FT8/FT4, WSPR
}

static void runMemoriesOldDefaults()
{
    std::printf("\n=== 0.9.16-8: unedited old built-in memories move off FT8/FT4 ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    pump(300);
    // A user's file from an older version: PSK31 17 m on FT8 (unedited), RTTY 20 m
    // with the user's own comment, and a memory of their own.
    const QString path = MemoriesDialog::filePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    {
        QFile f(path);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("Name,Tab,Sub-mode,Dial MHz,Sideband,Band,Classes,Comment\n"
                "PSK31 17 m,PSK,BPSK31,18.100,USB,17 m,\"General, Advanced, Extra\",ARRL band plan: 18.100-18.105 RTTY\n"
                "RTTY 20 m,RTTY,45.45/170,14.080,USB,20 m,\"General, Advanced, Extra\",my contest spot\n"
                "My net,PSK,BPSK31,14.0705,USB,20 m,\"General, Advanced, Extra\",Tuesday net\n");
    }
    QPushButton *memBtn = nullptr;
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Memories"))
            memBtn = b;
    CHECK(memBtn != nullptr);
    if (!memBtn)
        return;
    memBtn->click();
    pump(500);
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    std::printf("  file now:\n%s\n", qPrintable(text));
    CHECK(text.contains(QStringLiteral("PSK31 17 m,PSK,BPSK31,18.097")));
    CHECK(text.contains(QStringLiteral("RTTY 20 m,RTTY,45.45/170,14.080")));
    CHECK(text.contains(QStringLiteral("my contest spot")));
    CHECK(text.contains(QStringLiteral("My net")));
    auto *dlg = w.findChild<MemoriesDialog *>();
    if (dlg)
        dlg->close();
}

static void runRsidSideband()
{
    std::printf("\n=== 0.9.16-9: mirrored Olivia RSID on DIGL -> DIGU, dial moved, stays there when the tab goes back ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(300);
    auto *tabs = w.findChild<QTabWidget *>();
    QWidget *oliviaTab = nullptr;
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->tabText(i) == QStringLiteral("Olivia"))
            oliviaTab = tabs->widget(i);
    CHECK(oliviaTab != nullptr);
    if (!oliviaTab)
        return;
    // The client reports modes in capitals (DIGL); the mock keeps what was sent (digl).
    auto radioIs = [&](qint64 hz, const char *mode)
    {
        const QString m = QString::fromLatin1(mode);
        return client->frequencyHz() == hz && client->modulation().compare(m, Qt::CaseInsensitive) == 0
            && server.freq == hz && server.lastMode.compare(m, Qt::CaseInsensitive) == 0;
    };
    auto show = [&](const char *what)
    {
        std::printf("  %s: client %lld %s, mock %lld %s\n",
                    what,
                    (long long)client->frequencyHz(),
                    qPrintable(client->modulation()),
                    (long long)server.freq,
                    qPrintable(server.lastMode));
    };
    auto setRadio = [&](qint64 hz, const char *mode)
    {
        client->setModulation(QString::fromLatin1(mode));
        client->setFrequency(hz);
        CHECK(waitFor([&] { return radioIs(hz, mode); }, 3000));
        show("set");
    };
    tabs->setCurrentIndex(0); // CW
    pump(200);
    QWidget *startTab = tabs->currentWidget();
    setRadio(3586000, "digl");

    // The user's case: Olivia 8/500 (code 72) heard mirrored at 2003 Hz.
    QMetaObject::invokeMethod(
        &w, "onRsid", Qt::DirectConnection, Q_ARG(int, 72), Q_ARG(double, 2003.0), Q_ARG(bool, true), Q_ARG(int, 0));
    CHECK(waitFor([&] { return radioIs(3581994, "digu"); }, 3000));
    show("after the ID");
    CHECK(tabs->currentWidget() == oliviaTab);
    const QString pane = paneText(oliviaTab);
    std::printf("  Olivia pane: [%s]\n", qPrintable(pane.trimmed()));
    CHECK(pane.contains(QStringLiteral("radio set to DIGU 3.581.994")));

    // Text arrives, then 10 s of nothing: back to CW, but the radio stays on DIGU 3.581994.
    QMetaObject::invokeMethod(&w, "markActivity", Qt::DirectConnection, Q_ARG(QWidget *, oliviaTab));
    CHECK(waitFor([&] { return tabs->currentWidget() == startTab; }, 15000));
    pump(2000);
    CHECK(radioIs(3581994, "digu"));
    show("after going back");

    // Radio already on DIGU: a mirrored ID means the sender is inverted; nothing is retuned.
    tabs->setCurrentIndex(0);
    pump(200);
    setRadio(7072000, "digu");
    QMetaObject::invokeMethod(
        &w, "onRsid", Qt::DirectConnection, Q_ARG(int, 72), Q_ARG(double, 1500.0), Q_ARG(bool, true), Q_ARG(int, 0));
    pump(2000);
    show("mirrored on DIGU");
    CHECK(radioIs(7072000, "digu"));
    CHECK(paneText(oliviaTab).contains(QStringLiteral("inverted sideband; it will not decode here")));

    // Right way up on DIGL: no change either.
    setRadio(3586000, "digl");
    QMetaObject::invokeMethod(
        &w, "onRsid", Qt::DirectConnection, Q_ARG(int, 72), Q_ARG(double, 1500.0), Q_ARG(bool, false), Q_ARG(int, 0));
    pump(2000);
    show("not mirrored on DIGL");
    CHECK(radioIs(3586000, "digl"));
}

static void runMemories()
{
    std::printf("\n=== 0.6.0: memories window tunes tab, sub-mode, dial and sideband ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(500);
    auto *tabs = w.findChild<QTabWidget *>();
    tabs->setCurrentIndex(0); // CW

    QPushButton *memBtn = nullptr;
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Memories"))
            memBtn = b;
    CHECK(memBtn != nullptr);
    if (!memBtn)
        return;
    memBtn->click();
    pump(300);
    auto *dlg = w.findChild<MemoriesDialog *>();
    CHECK(dlg != nullptr && dlg->isVisible());
    if (!dlg)
        return;
    // First open: memories.csv made from the built-in list.
    const QString path = MemoriesDialog::filePath();
    std::printf("  file %s\n", qPrintable(QDir::toNativeSeparators(path)));
    CHECK(path.startsWith(tmp.filePath(QStringLiteral("data"))));
    CHECK(QFileInfo::exists(path));
    CHECK(MemoriesDialog::builtIn().size() >= 40);
    auto *table = dlg->findChild<QTableWidget *>();
    CHECK(table && table->rowCount() == int(MemoriesDialog::builtIn().size()));

    const auto rowOf = [&](const QString &name)
    {
        for (int r = 0; r < table->rowCount(); ++r)
            if (table->item(r, 0)->text() == name)
                return r;
        return -1;
    };
    const auto click = [&](const QString &name)
    {
        const int r = rowOf(name);
        if (r < 0)
            return false;
        table->selectRow(r);
        emit table->cellClicked(r, 0);
        return true;
    };

    // PSK31 20 m: PSK tab, BPSK31, 14.070 USB
    auto *psk = w.findChild<PskEngine *>();
    psk->setSpeed(psk::Bpsk63);
    CHECK(click(QStringLiteral("PSK31 20 m")));
    CHECK(waitFor([&] { return server.freq == 14070000; }, 3000));
    CHECK(tabs->tabText(tabs->currentIndex()) == QStringLiteral("PSK"));
    CHECK(psk->speed() == psk::Bpsk31);

    // RTTY 40 m: RTTY tab, 45.45 / 170
    auto *rtty = w.findChild<RttyEngine *>();
    rtty->setBaud(75);
    CHECK(click(QStringLiteral("RTTY 40 m")));
    CHECK(waitFor([&] { return server.freq == 7080000; }, 3000));
    CHECK(tabs->tabText(tabs->currentIndex()) == QStringLiteral("RTTY"));
    CHECK(std::fabs(rtty->baud() - 45.45) < 0.01 && rtty->shift() == 170);

    // SSTV 40 m: LSB (stays a data mode: digl)
    CHECK(click(QStringLiteral("SSTV 40 m")));
    CHECK(waitFor([&] { return server.freq == 7171000; }, 3000));
    CHECK(waitFor([&] { return server.lastMode.toLower() == QStringLiteral("digl"); }, 3000));
    std::printf("  mode after SSTV 40 m: %s\n", qPrintable(server.lastMode));

    // Classes: the 40 m SSTV spot is Advanced/Extra only, so a General filter hides it.
    QComboBox *classBox = nullptr;
    for (QComboBox *c : dlg->findChildren<QComboBox *>())
        if (c->findText(QStringLiteral("Any class")) >= 0)
            classBox = c;
    CHECK(classBox != nullptr);
    if (classBox)
    {
        CHECK(rowOf(QStringLiteral("SSTV 40 m")) >= 0);
        classBox->setCurrentIndex(classBox->findText(QStringLiteral("General")));
        CHECK(rowOf(QStringLiteral("SSTV 40 m")) < 0);
        CHECK(rowOf(QStringLiteral("SSTV 20 m")) >= 0);
        CHECK(rowOf(QStringLiteral("NAVTEX 518 kHz")) >= 0); // receive-only always listed
        classBox->setCurrentIndex(classBox->findText(QStringLiteral("Technician")));
        CHECK(rowOf(QStringLiteral("PSK31 10 m")) >= 0);
        CHECK(rowOf(QStringLiteral("PSK31 20 m")) < 0);
        classBox->setCurrentIndex(0);
    }

    // Edited outside the app (Excel): a new row shows up.
    {
        QFile f(path);
        CHECK(f.open(QIODevice::Append));
        f.write("My net,Olivia,Olivia 16/500,7.0725,USB,,,Sunday net\r\n");
    }
    CHECK(waitFor([&] { return rowOf(QStringLiteral("My net")) >= 0; }, 5000));
    auto *olivia = w.findChild<OliviaEngine *>();
    CHECK(click(QStringLiteral("My net")));
    CHECK(waitFor([&] { return server.freq == 7072500; }, 3000));
    CHECK(olivia->tones() == 16 && olivia->bandwidth() == 500 && !olivia->contestia());
    const int netRow = rowOf(QStringLiteral("My net"));
    CHECK(netRow >= 0 && table->item(netRow, 6)->text() == QStringLiteral("General, Advanced, Extra"));

    // 0.7.0: the Other class (outside the US amateur rules)
    {
        QFile f(path);
        CHECK(f.open(QIODevice::Append));
        f.write("CB 19,SSTV,,27.185,AM,,Other,11 m\r\n");
    }
    CHECK(waitFor([&] { return rowOf(QStringLiteral("CB 19")) >= 0; }, 5000));
    if (classBox)
    {
        CHECK(classBox->findText(QStringLiteral("Other")) >= 0);
        classBox->setCurrentIndex(classBox->findText(QStringLiteral("Other")));
        CHECK(rowOf(QStringLiteral("CB 19")) >= 0);
        CHECK(rowOf(QStringLiteral("PSK31 20 m")) < 0);
        classBox->setCurrentIndex(classBox->findText(QStringLiteral("General")));
        CHECK(rowOf(QStringLiteral("CB 19")) < 0);
        classBox->setCurrentIndex(0);
    }
    bool hasNew = false;
    for (QPushButton *b : dlg->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("New..."))
            hasNew = true;
    CHECK(hasNew);
    dlg->close();
}

static void runPskReporterAndFreqBox()
{
    std::printf("\n=== 0.7.0: frequency box, click-to-log, PSK Reporter datagram ===\n");
    MockTciServer server;
    server.listen();
    QUdpSocket fake; // stands in for report.pskreporter.info
    CHECK(fake.bind(QHostAddress::LocalHost, 0));
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("PskReporter/DebugHost"), QStringLiteral("127.0.0.1"));
    settings.setValue(QStringLiteral("PskReporter/DebugPort"), fake.localPort());
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(500);

    // Frequency box: 9 digits with leading zeros; a click steps a digit and never starts typing.
    auto *freq = w.findChild<FreqEdit *>();
    CHECK(freq != nullptr);
    if (freq)
    {
        CHECK(waitFor([&] { return freq->text() == QStringLiteral("014.080.000"); }, 3000));
        std::printf("  box shows %s\n", qPrintable(freq->text()));
        const qint64 before = server.freq;
        const QPointF mid(freq->width() / 2.0, 3); // top half of a middle digit: step up
        QMouseEvent press(
            QEvent::MouseButtonPress, mid, freq->mapToGlobal(mid), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(freq, &press);
        QMouseEvent release(
            QEvent::MouseButtonRelease, mid, freq->mapToGlobal(mid), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(freq, &release);
        CHECK(!freq->hasFocus()); // no text cursor
        CHECK(waitFor([&] { return server.freq > before; }, 2000));
        std::printf("  click: %lld -> %lld Hz\n", (long long)before, (long long)server.freq);
        const qint64 after = server.freq;
        QWheelEvent wheel(mid,
                          freq->mapToGlobal(mid),
                          QPoint(),
                          QPoint(0, -120),
                          Qt::NoButton,
                          Qt::NoModifier,
                          Qt::NoScrollPhase,
                          false);
        QApplication::sendEvent(freq, &wheel);
        CHECK(waitFor([&] { return server.freq < after; }, 2000));
        CHECK(!freq->hasFocus());
        // 160 m: the 10 MHz digit is a 0 that can be turned up
        client->setFrequency(1810000);
        CHECK(waitFor([&] { return freq->text() == QStringLiteral("001.810.000"); }, 3000));
    }

    // Click-to-log: the callsign under a point in a receive pane, and picking it fills the QSO log.
    {
        QPlainTextEdit pane;
        pane.setPlainText(QStringLiteral("CQ CQ DE W1AW/P W1AW/P K"));
        pane.resize(500, 100);
        pane.show();
        pump(100);
        QTextCursor c(pane.document());
        c.setPosition(QStringLiteral("CQ CQ DE W1").size());
        const QPoint at = pane.cursorRect(c).center();
        CHECK(RxCalls::callAt(&pane, at) == QStringLiteral("W1AW/P"));
        c.setPosition(1);
        CHECK(RxCalls::callAt(&pane, pane.cursorRect(c).center()).isEmpty()); // "CQ"
        emit RxCalls::instance() -> callPicked(QStringLiteral("W1AW/P"), QStringLiteral("PSK"));
        auto *qso = w.findChild<QsoLogDock *>();
        bool shown = false;
        for (QLineEdit *e : qso->findChildren<QLineEdit *>())
            if (e->text() == QStringLiteral("W1AW/P"))
                shown = true;
        CHECK(shown && qso->isVisible());
    }

    // PSK Reporter: off at first; turned on with auto-detect; a call seen after CQ / DE is sent.
    auto *pskr = w.findChild<PskReporter *>();
    CHECK(pskr != nullptr);
    if (!pskr)
        return;
    QPushButton *pskrBtn = nullptr;
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->text().startsWith(QStringLiteral("PSKR")))
            pskrBtn = b;
    CHECK(pskrBtn && pskrBtn->text() == QStringLiteral("PSKR off"));
    CHECK(!pskr->enabled());
    CHECK(pskr->configured());
    pskr->setAutoDetect(true);
    pskrBtn->click(); // configured: turns straight on
    CHECK(pskr->enabled());
    CHECK(pskrBtn->text() == QStringLiteral("PSKR 0"));
    client->setFrequency(14070000);
    CHECK(waitFor([&] { return client->frequencyHz() == 14070000; }, 3000));
    pskr->feedText(QStringLiteral("PSK"),
                   PskReporter::modeFor(QStringLiteral("PSK"), QStringLiteral("BPSK31")),
                   QStringLiteral("CQ CQ DE W1AW W1AW W1AW PSE K "),
                   14071000);
    CHECK(pskr->waiting() == 1);
    pskr->sendNow();
    CHECK(waitFor([&] { return fake.hasPendingDatagrams(); }, 3000));
    QByteArray d(int(fake.pendingDatagramSize()), 0);
    fake.readDatagram(d.data(), d.size());
    std::printf("  datagram %d bytes\n", int(d.size()));
    CHECK(d.size() > 16 && quint8(d[0]) == 0x00 && quint8(d[1]) == 0x0A);
    CHECK(((quint8(d[2]) << 8) | quint8(d[3])) == d.size());
    CHECK(d.contains("KC9OXP") && d.contains("EN71ar") && d.contains("W1AW") && d.contains("PSK31"));
    CHECK(d.contains("wfview TCI Digi"));
    CHECK(pskr->spotsSent() == 1 && pskr->waiting() == 0);
    CHECK(waitFor([&] { return pskrBtn->text() == QStringLiteral("PSKR 1"); }, 1000));
    // the same call again straight away: not reported twice
    pskr->feedText(QStringLiteral("PSK"), QStringLiteral("PSK31"), QStringLiteral("CQ DE W1AW W1AW W1AW K "), 14071000);
    CHECK(pskr->waiting() == 0);
    // my own call never; logged QSOs are reported
    pskr->addSpot(QStringLiteral("KC9OXP"), 14070000, QStringLiteral("PSK31"));
    CHECK(pskr->waiting() == 0);
    auto *qso = w.findChild<QsoLogDock *>();
    qso->setCall(QStringLiteral("K3WW"));
    for (QPushButton *b : qso->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Log QSO"))
            b->click();
    CHECK(pskr->waiting() == 1);
    // a call picked from a receive pane is reported too
    emit RxCalls::instance() -> callPicked(QStringLiteral("K1ABC"), QStringLiteral("CW"));
    CHECK(pskr->waiting() == 2);
    // FT8: a doubtful call to us and a "?" decode are not reported; a good one is
    if (auto *ft = w.findChild<FtEngine *>())
    {
        FtDecode f;
        f.slotMs = 1700000000000LL;
        f.freq = 1200;
        f.msg = QStringLiteral("KC9OXP L23IQG R DO36");
        f.ap = 2;
        f.qual = 0.3;
        f.doubtful = true;
        emit ft->decoded(f.slotMs, 0, {f});
        f.msg = QStringLiteral("CQ N5LOW EM12");
        f.ap = 1;
        f.qual = 0.1;
        f.doubtful = false;
        emit ft->decoded(f.slotMs, 0, {f});
        CHECK(pskr->waiting() == 2);
        f.msg = QStringLiteral("CQ N5GUD EM12");
        f.ap = 0;
        f.qual = 0.9;
        emit ft->decoded(f.slotMs, 0, {f});
        CHECK(pskr->waiting() == 3);
    }
    else
        CHECK(false);
    pskrBtn->click(); // off
    CHECK(!pskr->enabled() && pskrBtn->text() == QStringLiteral("PSKR off"));
}

// GridTracker link: status (dial, mode, call, grid) and heard calls as WSJT-X-format
// datagrams to a local UDP port.
static QList<QByteArray> readAll(QUdpSocket &s)
{
    QList<QByteArray> out;
    while (s.hasPendingDatagrams())
    {
        QByteArray d(int(s.pendingDatagramSize()), 0);
        s.readDatagram(d.data(), d.size());
        out << d;
    }
    return out;
}

static quint32 typeOf(const QByteArray &d)
{
    if (d.size() < 12 || quint8(d[0]) != 0xad || quint8(d[1]) != 0xbc)
        return 0xffffffffU;
    return (quint32(quint8(d[8])) << 24) | (quint32(quint8(d[9])) << 16) | (quint32(quint8(d[10])) << 8)
           | quint32(quint8(d[11]));
}

static void runGridTracker()
{
    std::printf("\n=== 0.9.7: GridTracker live link ===\n");
    MockTciServer server;
    server.listen();
    QUdpSocket gt; // stands in for GridTracker2 on 2237
    CHECK(gt.bind(QHostAddress::LocalHost, 0));
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("GridTracker/Port"), gt.localPort());
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    auto *link = w.findChild<GridTrackerLink *>();
    CHECK(link != nullptr);
    if (!link)
        return;
    CHECK(!link->enabled()); // off until turned on
    pump(300);
    CHECK(readAll(gt).isEmpty());

    link->setEnabled(true);
    client->setFrequency(7080000);
    CHECK(waitFor([&] { return client->frequencyHz() == 7080000; }, 3000));
    // heartbeat + status arrive; status carries the dial, call and grid
    bool beat = false, status = false;
    CHECK(waitFor(
        [&]
        {
            for (const QByteArray &d : readAll(gt))
            {
                if (typeOf(d) == 0)
                    beat = true;
                // dial 7080000 = 0x00000000006C0840 as quint64
                if (typeOf(d) == 1 && d.contains(QByteArray::fromHex("00000000006c0840")) && d.contains("KC9OXP")
                    && d.contains("EN71ar"))
                    status = true;
            }
            return beat && status;
        },
        3000));
    std::printf("  heartbeat %d, status with dial/call/grid %d\n", int(beat), int(status));

    // a heard call goes out as a Decode, once a minute at most
    link->feedText(QStringLiteral("RTTY"),
                   QStringLiteral("RTTY"),
                   QStringLiteral("CQ CQ DE W1AW W1AW K "),
                   1500,
                   7081500,
                   12.0);
    QByteArray dec;
    CHECK(waitFor(
        [&]
        {
            for (const QByteArray &d : readAll(gt))
                if (typeOf(d) == 2)
                    dec = d;
            return !dec.isEmpty();
        },
        3000));
    CHECK(dec.contains("CQ W1AW") && dec.contains("RTTY"));
    CHECK(link->decodesSent() == 1);
    link->feedText(QStringLiteral("RTTY"), QStringLiteral("RTTY"), QStringLiteral("CQ DE W1AW K "), 1500, 7081500, 12.0);
    CHECK(link->decodesSent() == 1); // not again within the minute
    link->feedText(QStringLiteral("CW"), QStringLiteral("CW"), QStringLiteral("KC9OXP DE K3WW K "), 700, 7030700, 9.0);
    CHECK(link->sentMessages().contains(QStringLiteral("KC9OXP K3WW")));
    link->feedText(QStringLiteral("CW"), QStringLiteral("CW"), QStringLiteral("CQ DE KC9OXP K "), 700, 7030700, 9.0);
    CHECK(link->decodesSent() == 2); // own call never

    link->setEnabled(false);
    pump(300);
    readAll(gt);
    link->feedText(QStringLiteral("CW"), QStringLiteral("CW"), QStringLiteral("CQ DE N0AX K "), 700, 7030700, 9.0);
    pump(300);
    CHECK(readAll(gt).isEmpty());
}

// A stand-in for logbook.qrz.com: plain HTTP on localhost, answers from a list.
class FakeQrz : public QObject
{
public:
    QTcpServer server;
    QStringList bodies;
    QStringList answers; // next answers; "RESULT=OK&LOGID=1&COUNT=1" when empty
    FakeQrz()
    {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server,
                         &QTcpServer::newConnection,
                         this,
                         [this]()
                         {
                             QTcpSocket *s = server.nextPendingConnection();
                             auto *buf = new QByteArray();
                             QObject::connect(
                                 s,
                                 &QTcpSocket::readyRead,
                                 s,
                                 [this, s, buf]()
                                 {
                                     buf->append(s->readAll());
                                     const int he = buf->indexOf("\r\n\r\n");
                                     if (he < 0)
                                         return;
                                     int len = 0;
                                     for (const QByteArray &l : buf->left(he).split('\n'))
                                         if (l.toLower().startsWith("content-length:"))
                                             len = l.mid(15).trimmed().toInt();
                                     if (buf->size() < he + 4 + len)
                                         return;
                                     bodies << QString::fromUtf8(buf->mid(he + 4, len));
                                     const QByteArray a
                                         = (answers.isEmpty() ? QStringLiteral("RESULT=OK&LOGID=1&COUNT=1")
                                                              : answers.takeFirst())
                                               .toUtf8();
                                     s->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "
                                              + QByteArray::number(a.size()) + "\r\nConnection: close\r\n\r\n" + a);
                                     s->disconnectFromHost();
                                     buf->clear();
                                 });
                             QObject::connect(s,
                                              &QTcpSocket::disconnected,
                                              s,
                                              [s, buf]()
                                              {
                                                  delete buf;
                                                  s->deleteLater();
                                              });
                         });
    }
};

static QString fakeTqslPath()
{
    const QDir app(QCoreApplication::applicationDirPath());
    for (const QString &n : {QStringLiteral("fake_tqsl.exe"), QStringLiteral("fake_tqsl")})
        for (const QString &d : {app.path(), app.filePath(QStringLiteral(".."))})
            if (QFileInfo(QDir(d).filePath(n)).isFile())
                return QDir(d).absoluteFilePath(n);
    return QString();
}

static void runUploads()
{
    std::printf("\n=== 0.8.0: logged QSO to GridTracker (UDP ADIF), QRZ and LoTW; secrets never shown ===\n");
    SecretStore::setTestMode(true); // never touch the real Credential Manager

    // protected memory: round trip, last 4
    {
        SecretBuffer b("hello", 5);
        QString seen;
        b.reveal([&](const char *p, size_t n) { seen = QString::fromUtf8(p, int(n)); });
        CHECK(seen == QStringLiteral("hello") && b.tail4() == QStringLiteral("ello") && b.size() == 5);
    }

    MockTciServer server;
    server.listen();
    QUdpSocket gridTracker;
    CHECK(gridTracker.bind(QHostAddress::LocalHost, 0));
    FakeQrz qrz;
    LogUploader::setQrzUrlForTests(QUrl(QStringLiteral("http://127.0.0.1:%1/api").arg(qrz.server.serverPort())));
    const QString fake = fakeTqslPath();
    std::printf("  fake TQSL: %s\n", fake.isEmpty() ? "(not built: LoTW part skipped)" : qPrintable(fake));
    LogUploader::setTqslPathForTests(fake);
    QTemporaryDir tmp;
    const QString tqslLog = tmp.filePath(QStringLiteral("tqsl.log"));
    qputenv("FAKE_TQSL_LOG", QFile::encodeName(tqslLog));
    qputenv("FAKE_TQSL_STATUS", "0");
    // TQSL's station_data with the location the settings use (never the real one in %APPDATA%)
    const QString stationFile = tmp.filePath(QStringLiteral("station_data"));
    const auto writeStations = [&](const QString &xml)
    {
        QFile f(stationFile);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(xml.toUtf8());
    };
    writeStations(QStringLiteral("<StationDataFile>\n<StationData name=\"Home EN71ar\"><CALL>KC9OXP</CALL>"
                                 "</StationData>\n<StationData name=\"Portable\"><CALL>KC9OXP</CALL>"
                                 "</StationData>\n</StationDataFile>\n"));
    LogUploader::setTqslStationFileForTests(stationFile);

    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("Upload/UdpEnabled"), true);
    settings.setValue(QStringLiteral("Upload/UdpHost"), QStringLiteral("127.0.0.1"));
    settings.setValue(QStringLiteral("Upload/UdpPort"), gridTracker.localPort());
    settings.setValue(QStringLiteral("Upload/QrzEnabled"), true);
    settings.setValue(QStringLiteral("Upload/LotwEnabled"), !fake.isEmpty());
    settings.setValue(QStringLiteral("Upload/LotwLocation"), QStringLiteral("Home EN71ar"));
    const QString keyText = QStringLiteral("ABCD-0A0B-1C1D-2E2F");
    const QString pwText = QStringLiteral("pa ss&word -x");
    {
        QString k = keyText, p = pwText;
        CHECK(SecretStore::save(QStringLiteral("qrz-key"), k) && k.isEmpty()); // the caller's copy is wiped
        CHECK(SecretStore::save(QStringLiteral("tqsl-password"), p) && p.isEmpty());
    }

    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    pump(500);
    auto *up = w.findChild<LogUploader *>();
    CHECK(up != nullptr);
    if (!up)
        return;
    auto *qso = w.findChild<QsoLogDock *>();
    const auto logQso = [&](const QString &call)
    {
        qso->setCall(call);
        for (QPushButton *b : qso->findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("Log QSO"))
                b->click();
    };
    logQso(QStringLiteral("W1AW"));

    // GridTracker: the ADIF record in one datagram
    CHECK(waitFor([&] { return gridTracker.hasPendingDatagrams(); }, 3000));
    QByteArray d(int(gridTracker.pendingDatagramSize()), 0);
    gridTracker.readDatagram(d.data(), d.size());
    std::printf("  UDP: %s", d.constData());
    CHECK(d.contains("<CALL:4>W1AW") && d.contains("<EOR>") && d.contains("<STATION_CALLSIGN:6>KC9OXP"));

    // QRZ: INSERT with the key, everything encoded
    CHECK(waitFor([&] { return qrz.bodies.size() == 1 && up->qrzWaiting() == 0; }, 5000));
    if (!qrz.bodies.isEmpty())
    {
        const QUrlQuery body(qrz.bodies.first());
        CHECK(body.queryItemValue(QStringLiteral("KEY")) == keyText);
        CHECK(body.queryItemValue(QStringLiteral("ACTION")) == QStringLiteral("INSERT"));
        CHECK(body.queryItemValue(QStringLiteral("ADIF"), QUrl::FullyDecoded).contains(QStringLiteral("<CALL:4>W1AW")));
        CHECK(!qrz.bodies.first().contains(QLatin1Char('<'))); // encoded, nothing raw
    }
    CHECK(up->qrzState() == LogUploader::State::Ok);

    // LoTW: TQSL run with the password as one argument, the station location, the file
    if (!fake.isEmpty())
    {
        CHECK(waitFor([&] { return up->lotwWaiting() == 0 && up->lotwState() == LogUploader::State::Ok; }, 10000));
        QFile f(tqslLog);
        QString t = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        t.remove(QLatin1Char('\r')); // line endings as written on Windows
        std::printf("  fake TQSL saw:\n%s", qPrintable(t.left(600)));
        CHECK(t.contains(QStringLiteral("arg: -p\narg: ") + pwText + QLatin1Char('\n')));
        CHECK(t.contains(QStringLiteral("arg: -l\narg: Home EN71ar\n")));
        CHECK(t.contains(QStringLiteral("arg: -u\n")) && t.contains(QStringLiteral("arg: -x\n")));
        CHECK(t.contains(QStringLiteral("<CALL:4>W1AW")));
    }

    // Secrets never in the TCI log
    QPlainTextEdit *tciLog = nullptr;
    for (QDockWidget *dock : w.findChildren<QDockWidget *>())
        if (dock->objectName() == QStringLiteral("tciLog"))
            tciLog = dock->findChild<QPlainTextEdit *>();
    CHECK(tciLog != nullptr);
    if (tciLog)
    {
        const QString t = tciLog->toPlainText();
        CHECK(!t.contains(keyText) && !t.contains(QStringLiteral("pa ss")));
        if (!fake.isEmpty())
            CHECK(t.contains(QStringLiteral("-p ********")));
    }

    // QRZ refuses the key: stops, keeps the QSO; Test key passes again and it goes.
    qrz.answers << QStringLiteral("RESULT=AUTH&REASON=insufficient privileges");
    logQso(QStringLiteral("K3WW"));
    CHECK(waitFor([&] { return up->qrzState() == LogUploader::State::Problem; }, 5000));
    CHECK(up->qrzWaiting() == 1);
    logQso(QStringLiteral("W6EL")); // stopped: no request with a refused key
    pump(500);
    CHECK(qrz.bodies.size() == 2 && up->qrzWaiting() == 2);
    bool passed = false;
    QString passText;
    QObject::connect(up,
                     &LogUploader::qrzTestResult,
                     up,
                     [&](bool p, const QString &t)
                     {
                         passed = p;
                         passText = t;
                     });
    qrz.answers << QStringLiteral("RESULT=OK&DATA=CALLSIGN=KC9OXP&amp;COUNT=42");
    up->testQrz();
    CHECK(waitFor([&] { return !passText.isEmpty(); }, 5000));
    std::printf("  Test key: %s\n", qPrintable(passText));
    CHECK(passed && passText.contains(QStringLiteral("KC9OXP")) && passText.contains(QStringLiteral("42")));
    CHECK(QUrlQuery(qrz.bodies.at(2)).queryItemValue(QStringLiteral("ACTION")) == QStringLiteral("STATUS"));
    CHECK(waitFor([&] { return up->qrzWaiting() == 0; }, 5000)); // a good key: the two waiting went
    qrz.answers << QStringLiteral("RESULT=FAIL&REASON=invalid api key");
    passText.clear();
    up->testQrz();
    CHECK(waitFor([&] { return !passText.isEmpty(); }, 5000));
    CHECK(!passed && passText.startsWith(QStringLiteral("Fail")));

    // LoTW: no internet -> waits; a TQSL error -> stops with the reason
    if (!fake.isEmpty())
    {
        qputenv("FAKE_TQSL_STATUS", "11");
        logQso(QStringLiteral("N1MM"));
        CHECK(waitFor([&] { return up->lotwState() == LogUploader::State::Waiting; }, 10000));
        CHECK(up->lotwWaiting() == 1 && up->lotwText().contains(QStringLiteral("reach")));
        qputenv("FAKE_TQSL_STATUS", "4");
        up->retryNow();
        CHECK(waitFor([&] { return up->lotwState() == LogUploader::State::Problem; }, 10000));
        std::printf("  LoTW after status 4: %s\n", qPrintable(up->lotwText()));
        qputenv("FAKE_TQSL_STATUS", "0");
        up->retryNow();
        CHECK(waitFor([&] { return up->lotwWaiting() == 0 && up->lotwState() == LogUploader::State::Ok; }, 10000));

        // the station location is not one TQSL has: stop before running TQSL, name the ones it has
        CHECK(up->tqslStations() == QStringList({QStringLiteral("Home EN71ar"), QStringLiteral("Portable")}));
        writeStations(QStringLiteral("<StationDataFile><StationData name=\"Portable\"></StationData>"
                                     "</StationDataFile>"));
        QFile::remove(tqslLog);
        logQso(QStringLiteral("K1ABC"));
        CHECK(waitFor([&] { return up->lotwState() == LogUploader::State::Problem; }, 10000));
        std::printf("  LoTW with an unknown station location: %s\n", qPrintable(up->lotwText()));
        CHECK(up->lotwText().contains(QStringLiteral("not in TQSL"))
              && up->lotwText().contains(QStringLiteral("Portable")) && up->lotwWaiting() == 1);
        CHECK(!QFile::exists(tqslLog)); // TQSL was not run
        writeStations(QStringLiteral("<StationDataFile><StationData name=\"Home EN71ar\"></StationData>"
                                     "</StationDataFile>"));
        up->retryNow();
        CHECK(waitFor([&] { return up->lotwWaiting() == 0 && up->lotwState() == LogUploader::State::Ok; }, 10000));
    }

    // a QSO whose call is not a call sign: ADIF file only
    const int before = qrz.bodies.size();
    logQso(QStringLiteral("TEST TEST"));
    pump(500);
    CHECK(qrz.bodies.size() == before);

    // status bar
    QPushButton *qrzBtn = nullptr;
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->text().startsWith(QStringLiteral("QRZ")))
            qrzBtn = b;
    CHECK(qrzBtn && qrzBtn->isVisible());
    SecretStore::forget(QStringLiteral("qrz-key"));
    SecretStore::forget(QStringLiteral("tqsl-password"));
    CHECK(!SecretStore::has(QStringLiteral("qrz-key")));
    LogUploader::setTqslStationFileForTests(QString());
}

// 0.9.22: a call typed into the QSO log fills every tab's Call box; the log's RST sent is
// {RST} in the macros and the SSTV picture RST (Auto; typed values stay).
static void runLogToTabs()
{
    std::printf("\n=== 0.9.22: QSO log call and RST sent to the tabs ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    pump(200);
    auto *qso = w.findChild<QsoLogDock *>();
    auto *rtty = w.findChild<RttyEngine *>();
    auto *psk = w.findChild<PskEngine *>();
    auto *cw = w.findChild<CwTxEngine *>();
    auto *sstv = w.findChild<SstvEngine *>();
    auto *panel = w.findChild<SstvPanel *>();
    CHECK(qso && rtty && psk && cw && sstv && panel);
    if (!qso || !rtty || !psk || !cw || !sstv || !panel)
        return;
    auto *call = qso->findChild<QLineEdit *>(QStringLiteral("qsoCall"));
    auto *rstS = qso->findChild<QLineEdit *>(QStringLiteral("rstSent"));
    auto *sRst = panel->findChild<QLineEdit *>(QStringLiteral("sstvRst"));
    auto *autoRst = panel->findChild<QCheckBox *>(QStringLiteral("sstvAutoRst"));
    CHECK(call && rstS && sRst && autoRst);
    if (!call || !rstS || !sRst || !autoRst)
        return;

    // Call typed into the log (Enter): every tab.
    call->setText(QStringLiteral("k1lnf"));
    emit call->editingFinished();
    pump(50);
    std::printf("  calls: RTTY %s, PSK %s, CW %s, SSTV %s\n",
                qPrintable(rtty->call()),
                qPrintable(psk->call()),
                qPrintable(cw->call()),
                qPrintable(sstv->call()));
    CHECK(rtty->call() == QLatin1String("K1LNF"));
    CHECK(psk->call() == QLatin1String("K1LNF"));
    CHECK(cw->call() == QLatin1String("K1LNF"));
    CHECK(sstv->call() == QLatin1String("K1LNF"));
    CHECK(call->text() == QLatin1String("K1LNF") || call->text() == QLatin1String("k1lnf"));

    // RST sent -> {RST} in the text tabs.
    qso->setMode(QStringLiteral("PSK"), QStringLiteral("BPSK31"), QStringLiteral("BPSK31"));
    rstS->setText(QStringLiteral("579"));
    CHECK(psk->report() == QLatin1String("579"));
    CHECK(rtty->report() == QLatin1String("579"));

    // SSTV: Auto fills the picture RST from the log ...
    autoRst->setChecked(true);
    qso->setMode(QStringLiteral("SSTV"), QString(), QStringLiteral("SSTV"));
    rstS->setText(QStringLiteral("243"));
    std::printf("  SSTV picture RST %s (log %s)\n", qPrintable(sRst->text()), qPrintable(rstS->text()));
    CHECK(sRst->text() == QLatin1String("243"));
    // ... a typed value stays ...
    sRst->setText(QStringLiteral("595"));
    emit sRst->textEdited(QStringLiteral("595"));
    rstS->setText(QStringLiteral("353"));
    CHECK(sRst->text() == QLatin1String("595"));
    // ... until Auto is ticked again.
    autoRst->setChecked(false);
    autoRst->setChecked(true);
    CHECK(sRst->text() == QLatin1String("353"));
    // Auto off: left alone.
    autoRst->setChecked(false);
    rstS->setText(QStringLiteral("455"));
    CHECK(sRst->text() == QLatin1String("353"));
    // Not on SSTV: the picture RST does not follow another mode's report.
    autoRst->setChecked(true);
    qso->setMode(QStringLiteral("RTTY"), QString(), QStringLiteral("RTTY"));
    rstS->setText(QStringLiteral("589"));
    CHECK(sRst->text() == QLatin1String("455"));
    CHECK(rtty->report() == QLatin1String("589"));
}

// 0.9.24: Feld Hell receive colours: built-in schemes and saved custom slots.
static void runHellColours()
{
    std::printf("\n=== 0.9.24: Hell receive colours ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Hell/Colours"), QStringLiteral("custom2"));
    settings.setValue(QStringLiteral("Hell/Custom2/Name"), QStringLiteral("My amber"));
    settings.setValue(QStringLiteral("Hell/Custom2/Back"), QStringLiteral("#000000"));
    settings.setValue(QStringLiteral("Hell/Custom2/Ink"), QStringLiteral("#ffb000"));
    HellEngine hell;
    HellPanel panel(&hell, &settings);
    panel.resize(900, 600);
    auto *combo = panel.findChild<QComboBox *>(QStringLiteral("hellColours"));
    auto *edit = panel.findChild<QPushButton *>(QStringLiteral("hellEditColours"));
    auto *rx = panel.findChild<HellWidget *>(QStringLiteral("hellRx"));
    CHECK(combo && edit && rx);
    if (!combo || !edit || !rx)
        return;
    std::printf("  colours shown: %s\n", qPrintable(combo->currentText()));
    CHECK(combo->currentText() == QStringLiteral("My amber"));
    CHECK(combo->findText(QStringLiteral("CRT amber")) >= 0);
    CHECK(combo->findText(QStringLiteral("Phosphor green")) >= 0);
    CHECK(combo->findText(QStringLiteral("Black and white (white on black)")) >= 0);
    CHECK(combo->findText(QStringLiteral("Custom 1")) >= 0 && combo->findText(QStringLiteral("Custom 3")) >= 0);
    CHECK((rx->ink() == hellcolours::Rgb{255, 176, 0}) && (rx->background() == hellcolours::Rgb{0, 0, 0}));
    CHECK(edit->isEnabled());

    // 20 full columns, then 20 empty: the saved picture uses the colours
    QVector<float> cols;
    for (int c = 0; c < 40; ++c)
        for (int r = 0; r < hell::kRows; ++r)
            cols << (c < 20 ? 1.0f : 0.0f);
    rx->addColumns(cols);
    const QImage img = rx->render(rx->firstColumn(), rx->endColumn(), 40, 1);
    CHECK(!img.isNull());
    if (!img.isNull())
    {
        const QRgb ink = img.pixel(5, 5), back = img.pixel(70, 5);
        std::printf("  picture: ink %s, background %s\n",
                    qPrintable(QColor(ink).name()),
                    qPrintable(QColor(back).name()));
        CHECK(QColor(ink).name() == QStringLiteral("#ffb000"));
        CHECK(QColor(back).name() == QStringLiteral("#000000"));
    }

    // picking a built-in scheme: saved, applied, Edit... off
    const int green = combo->findData(QStringLiteral("green"));
    CHECK(green >= 0);
    combo->setCurrentIndex(green);
    emit combo->activated(green);
    CHECK(settings.value(QStringLiteral("Hell/Colours")).toString() == QStringLiteral("green"));
    CHECK((rx->ink() == hellcolours::Rgb{51, 255, 51}));
    CHECK(!edit->isEnabled());
    // an unknown saved key falls back to the default
    settings.setValue(QStringLiteral("Hell/Colours"), QStringLiteral("nonsense"));
    HellPanel panel2(&hell, &settings);
    auto *rx2 = panel2.findChild<HellWidget *>(QStringLiteral("hellRx"));
    CHECK(rx2 && (rx2->ink() == hellcolours::kBuiltIn[0].ink));
}

static void runFtPanel()
{
    std::printf("\n=== 0.9.25: FT8 / FT4 tab ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    FtEngine ft;
    ft.loadSettings(&settings);
    FtPanel panel(&ft, &settings);
    panel.resize(1200, 800);
    auto *mode = panel.findChild<QComboBox *>(QStringLiteral("ftMode"));
    auto *band = panel.findChild<QTableWidget *>(QStringLiteral("ftBandActivity"));
    auto *dx = panel.findChild<QLineEdit *>(QStringLiteral("ftDxCall"));
    auto *tx1 = panel.findChild<QLineEdit *>(QStringLiteral("ftTx1"));
    auto *tx6 = panel.findChild<QLineEdit *>(QStringLiteral("ftTx6"));
    auto *first = panel.findChild<QCheckBox *>(QStringLiteral("ftTxFirst"));
    auto *rxHz = panel.findChild<QSpinBox *>(QStringLiteral("ftRxHz"));
    CHECK(mode && band && dx && tx1 && tx6 && first && rxHz);
    if (!mode || !band || !dx || !tx1 || !tx6 || !first || !rxHz)
        return;
    waitFor([&] { return ft.libraryChecked(); }, 10000); // loaded in the background
    std::printf("  decoder library: %s\n",
                ft.libraryReady() ? qPrintable(FtxLibrary::instance().path()) : qPrintable(ft.libraryError()));
    CHECK(mode->count() == 2 && mode->currentText() == QStringLiteral("FT8"));
    CHECK(tx6->text() == QStringLiteral("CQ KC9OXP EN71"));
    CHECK(!ft.txEnabled());

    // Decodes shown in Band Activity (a separator for the period, then the lines).
    const qint64 slot = ftx::slotStart(ftx::Mode::FT8, QDateTime::currentMSecsSinceEpoch()) - 15000;
    FtDecode cq;
    cq.slotMs = slot;
    cq.snr = -12;
    cq.dt = 0.1;
    cq.freq = 1234;
    cq.msg = QStringLiteral("CQ W1AW FN31");
    FtDecode other = cq;
    other.freq = 2000;
    other.msg = QStringLiteral("K1ABC N0XYZ -05");
    emit ft.decoded(slot, 0, QVector<FtDecode> {cq, other});
    QCoreApplication::processEvents();
    CHECK(panel.bandActivityRows() == 3);
    CHECK(band->item(1, 4) && band->item(1, 4)->text().contains(QStringLiteral("CQ W1AW FN31")));
    // Double-click the CQ: W1AW is called with Tx1 on its frequency, in the other period.
    emit band->cellDoubleClicked(1, 0);
    QCoreApplication::processEvents();
    std::printf("  DX %s, Tx1 \"%s\", Rx %d Hz, Tx %d Hz\n",
                qPrintable(dx->text()),
                qPrintable(tx1->text()),
                rxHz->value(),
                qRound(ft.txHz()));
    CHECK(dx->text() == QStringLiteral("W1AW"));
    CHECK(tx1->text() == QStringLiteral("W1AW KC9OXP EN71"));
    CHECK(ft.nextTx() == 1);
    CHECK(rxHz->value() == 1234 && qRound(ft.txHz()) == 1500); // Hold Tx Freq is on by default
    CHECK(first->isChecked() == !ftx::isFirstSlot(ftx::Mode::FT8, slot));
    CHECK(ft.txEnabled()); // double-click turns Enable Tx on
    ft.haltTx();
    CHECK(!ft.txEnabled());
    // Band Activity filter: CQ only hides the other QSO; Find keeps lines with the text.
    auto *filter = panel.findChild<QComboBox *>(QStringLiteral("ftFilter"));
    auto *find = panel.findChild<QLineEdit *>(QStringLiteral("ftFind"));
    CHECK(filter && find);
    if (filter && find)
    {
        filter->setCurrentIndex(filter->findText(QStringLiteral("CQ only")));
        CHECK(!band->isRowHidden(1) && band->isRowHidden(2) && !band->isRowHidden(0));
        filter->setCurrentIndex(0);
        CHECK(!band->isRowHidden(2));
        find->setText(QStringLiteral("n0xyz"));
        CHECK(band->isRowHidden(1) && !band->isRowHidden(2));
        find->clear();
        CHECK(!band->isRowHidden(1));
        CHECK(settings.value(QStringLiteral("FT/Filter")).toInt() == 0);
    }
    // Right-click on the waterfall sets the Tx frequency (Ctrl+right-click is the menu).
    {
        WaterfallWidget *wf = panel.waterfall();
        wf->resize(1000, 200);
        const double before = ft.txHz();
        QContextMenuEvent ev(QContextMenuEvent::Mouse, QPoint(800, 100), wf->mapToGlobal(QPoint(800, 100)));
        QCoreApplication::sendEvent(wf, &ev);
        std::printf("  right-click: Tx %d -> %d Hz\n", qRound(before), qRound(ft.txHz()));
        CHECK(std::fabs(ft.txHz() - before) > 100.0 );
    }
    // The Time menu: too few stations for the average; a selected station can be matched and undone.
    {
        auto *time = panel.findChild<QPushButton *>(QStringLiteral("ftTime"));
        auto *menu = panel.findChild<QMenu *>(QStringLiteral("ftTimeMenu"));
        CHECK(time && menu);
        if (time && menu)
        {
            const auto act = [menu](const char *name) -> QAction *
            {
                emit menu->aboutToShow();
                return menu->findChild<QAction *>(QLatin1String(name));
            };
            CHECK(act("ftSetPcClock") && !act("ftSetPcClock")->isEnabled());
            CHECK(!act("ftShiftAverage")->isEnabled() && !act("ftMeasureDelay")->isEnabled());
            CHECK(!act("ftTimeBack")->isEnabled());
            FtDecode late = cq;
            late.dt = 1.8;
            late.msg = QStringLiteral("CQ W7LATE DM33");
            emit ft.decoded(slot, 0, QVector<FtDecode> {late});
            QCoreApplication::processEvents();
            band->selectRow(band->rowCount() - 1);
            QAction *m = act("ftMatchStation");
            CHECK(m && m->isEnabled() && m->text().contains(QStringLiteral("W7LATE")));
            if (m)
                m->trigger();
            std::printf("  time button: \"%s\"\n", qPrintable(time->text()));
            CHECK(ft.timeShiftMs() == -1800 && time->text().contains(QStringLiteral("W7LATE")));
            QAction *b = act("ftTimeBack");
            CHECK(b && b->isEnabled());
            if (b)
                b->trigger();
            CHECK(ft.timeShiftMs() == 0 && !time->text().contains(QStringLiteral("W7LATE")));
        }
    }
    // FT4 and back; the mode is saved.
    mode->setCurrentIndex(1);
    CHECK(ft.mode() == ftx::Mode::FT4);
    CHECK(settings.value(QStringLiteral("FT/Mode")).toString() == QStringLiteral("FT4"));
    mode->setCurrentIndex(0);
    CHECK(ft.mode() == ftx::Mode::FT8);
    if (ft.libraryReady())
    {
        CHECK(ft.checkMessage(QStringLiteral("w1aw kc9oxp en71")) == QStringLiteral("W1AW KC9OXP EN71"));
    }
}

// How long the tab takes to show decodes on a full Band Activity (the GUI must not stall).
static void runFtBusyBand()
{
    std::printf("\n=== 0.9.25: busy band: decodes into a full Band Activity ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    FtEngine ft;
    ft.loadSettings(&settings);
    ft.setRadio(14074000, QStringLiteral("USB"), false);
    FtPanel panel(&ft, &settings);
    panel.resize(1200, 800);
    panel.show();
    auto *filter = panel.findChild<QComboBox *>(QStringLiteral("ftFilter"));
    const char *calls[] = {"W1AW", "K7XYZ", "JA1ABC", "VK3GG", "G4ABC", "DL1XX", "N0ABC", "PY2AA", "ZL1AB", "EA5XX"};
    auto batch = [&](qint64 slot, int n)
    {
        QVector<FtDecode> v;
        for (int i = 0; i < n; ++i)
        {
            FtDecode d;
            d.slotMs = slot;
            d.snr = -10 + i % 20;
            d.freq = 300 + i * 60;
            d.msg = (i % 3 == 0) ? QStringLiteral("CQ %1 FN31").arg(QLatin1String(calls[i % 10]))
                                 : QStringLiteral("%1 %2 -12").arg(QLatin1String(calls[i % 10]),
                                                                  QLatin1String(calls[(i + 3) % 10]));
            d.msg += QString(); // distinct per batch is not needed by the panel
            v.push_back(d);
        }
        return v;
    };
    for (int pass = 0; pass < 2; ++pass)
    {
        if (filter)
            filter->setCurrentIndex(pass == 0 ? 0 : 1); // All, then CQ only
        QElapsedTimer t;
        t.start();
        qint64 slot = 1700000000000LL;
        for (int k = 0; k < 80; ++k) // 80 periods of 40 decodes: past the row limit
        {
            slot += 15000;
            emit ft.decoded(slot, 0, batch(slot, 40));
        }
        QCoreApplication::processEvents();
        const qint64 fill = t.elapsed();
        // Now the measure: one period's decodes arriving one by one (as the decoder streams them).
        slot += 15000;
        QVector<FtDecode> b = batch(slot, 40);
        t.restart();
        qint64 worst = 0;
        for (const FtDecode &d : b)
        {
            QElapsedTimer one;
            one.start();
            emit ft.decoded(slot, 0, QVector<FtDecode>{d});
            QCoreApplication::processEvents();
            worst = std::max(worst, one.elapsed());
        }
        std::printf("  filter %s: fill %lld ms, 40 streamed decodes %lld ms (worst %lld ms), rows %d\n",
                    pass == 0 ? "All" : "CQ only", (long long)fill, (long long)t.elapsed(), (long long)worst,
                    panel.bandActivityRows());
        CHECK(worst < 100);
    }
}

// 1.0.4: every finished QSO is offered for the log, with its own details; Log QSO in the QSO log uses
// them too; the Presets box lists the mode in use; the waterfall's bins.
static void runFtLogPresetsBins()
{
    std::printf("\n=== 1.0.4: FT log prompt, Log QSO, presets per mode, bins ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("WSJTX/FirstRunDone"), true);
    settings.setValue(QStringLiteral("FT/Mode"), QStringLiteral("FT4"));
    MainWindow w(&settings);
    w.resize(1300, 850);
    w.show();
    auto *client = w.findChild<TciClient *>();
    auto *ft = w.findChild<FtEngine *>();
    auto *panel = w.findChild<FtPanel *>();
    auto *tabs = w.findChild<QTabWidget *>();
    auto *dock = w.findChild<QsoLogDock *>();
    CHECK(client && ft && panel && tabs && dock);
    if (!client || !ft || !panel || !tabs || !dock)
        return;
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    tabs->setCurrentWidget(panel);
    client->setFrequency(14080000);
    CHECK(waitFor([&] { return client->frequencyHz() == 14080000; }, 3000));

    // ---- presets
    QComboBox *box = nullptr;
    for (QComboBox *b : w.findChildren<QComboBox *>())
        if (b->itemText(0) == QStringLiteral("Presets"))
            box = b;
    CHECK(box);
    const auto count = [&](const char *t)
    {
        int n = 0;
        for (int i = 0; box && i < box->count(); ++i)
            n += box->itemText(i).contains(QLatin1String(t)) ? 1 : 0;
        return n;
    };
    std::printf("  FT4: %d FT4, %d FT8 presets\n", count("FT4"), count("FT8"));
    CHECK(count("FT4") == 8 && count("FT8") == 0);
    CHECK(box && box->currentText().contains(QStringLiteral("20 m FT4")));
    ft->setMode(ftx::Mode::FT8);
    CHECK(count("FT8") == 11 && count("FT4") == 0);
    ft->setMode(ftx::Mode::FT4);
    CHECK(count("FT4") == 8 && count("FT8") == 0);
    // Choosing from the shorter list still goes to the right one.
    const int i40 = box ? box->findText(QStringLiteral("40 m FT4"), Qt::MatchContains) : -1;
    if (i40 > 0)
        emit box->activated(i40);
    CHECK(waitFor([&] { return client->frequencyHz() == 7047500; }, 3000));
    client->setFrequency(14080000);
    CHECK(waitFor([&] { return client->frequencyHz() == 14080000; }, 3000));

    // ---- bins
    WaterfallWidget *wf = panel->waterfall();
    auto *bins = panel->findChild<QCheckBox *>(QStringLiteral("ftBins"));
    CHECK(bins && bins->isChecked());
    const auto press = [&](const QPointF &at)
    {
        QMouseEvent down(QEvent::MouseButtonPress, at, wf->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(wf, &down);
        const QPointF near = at + QPointF(3, 1); // a small slip while clicking
        QMouseEvent move(QEvent::MouseMove, near, wf->mapToGlobal(near), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(wf, &move);
    };
    const double rx0 = ft->rxHz();
    for (const auto m : {ftx::Mode::FT4, ftx::Mode::FT8})
    {
        ft->setMode(m);
        const double wide = ftx::info(m).widthHz;
        CHECK(wf->binCount() == int((wf->maxHz() - 200.0) / wide + 1e-6));
        press(wf->binDot(9));
        const double middle = 200.0 + 9.5 * wide;
        std::printf("  %s: %d bins of %.1f Hz; dot 10 at %.1f Hz -> Tx %.0f, middle %.1f\n",
                    ftx::info(m).name, wf->binCount(), wide, middle, ft->txHz(), ft->txHz() + ftx::centreOffsetHz(m));
        CHECK(std::fabs(ft->txHz() + ftx::centreOffsetHz(m) - middle) <= 0.51);
        CHECK(ft->rxHz() == rx0); // Rx stays, also when the mouse slips
    }
    const double tx1 = ft->txHz();
    press(wf->binDot(20) + QPointF(0, 40)); // below the dots: Rx as before
    CHECK(ft->txHz() == tx1 && ft->rxHz() != rx0);
    if (bins)
        bins->setChecked(false);
    CHECK(wf->binCount() == 0 && !settings.value(QStringLiteral("FT/Bins")).toBool());
    if (bins)
        bins->setChecked(true);

    // ---- K8USN calls, we answer; then its QSO is logged with the QSO log's own button
    ft->setMode(ftx::Mode::FT4);
    ft->setTxHz(2327);
    const qint64 slot = ftx::slotStart(ftx::Mode::FT4, QDateTime::currentMSecsSinceEpoch()) - 7500;
    const auto dec = [&](const char *msg, int snr)
    {
        FtDecode d;
        d.slotMs = slot;
        d.mode = 1;
        d.snr = snr;
        d.freq = 856;
        d.msg = QLatin1String(msg);
        return d;
    };
    CHECK(ft->answer(dec("KC9OXP K8USN EM90", -5), false));
    ft->setTxEnabled(false);
    CHECK(ft->answer(dec("KC9OXP K8USN R+07", -2), false));
    ft->setTxEnabled(false);
    pump(100);
    const auto readLog = [&]()
    {
        QFile f(dock->logPath());
        f.open(QIODevice::ReadOnly);
        return QString::fromUtf8(f.readAll());
    };
    dock->setCall(QStringLiteral("K8USN"));
    for (QPushButton *b : dock->findChildren<QPushButton *>())
        if (b->text() == QStringLiteral("Log QSO"))
            b->click();
    QString log = readLog().section(QLatin1Char('\n'), -2);
    std::printf("  %s\n", qPrintable(log));
    CHECK(log.contains(QStringLiteral("K8USN")) && log.contains(QStringLiteral("EM90")));
    CHECK(log.contains(QStringLiteral("FT4 Sent: -05 Rcvd: +07")));
    CHECK(log.contains(QStringLiteral("<RST_RCVD:3>+07")) && !log.contains(QStringLiteral(">59")));
    CHECK(log.contains(QStringLiteral("14.082327")) && log.contains(QStringLiteral("FT4")));

    // ---- the prompt: the next QSO begins while it is open, and is not disturbed by the answer
    ft->setDx(QStringLiteral("NE5RO"), QStringLiteral("EL29"));
    int asked = 0;
    bool open = false;
    QTimer::singleShot(200,
                       &w,
                       [&]()
                       {
                           auto *q = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                           open = q != nullptr;
                           if (!q)
                               return;
                           ++asked;
                           CHECK(q->text().contains(QStringLiteral("NE5RO")));
                           ft->answer(dec("KC9OXP W5NEW EM12", -7), false);
                           q->button(QMessageBox::Yes)->click();
                       });
    ft->logQsoNow();
    CHECK(asked == 0); // the engine is not held up by the question
    pump(800);
    CHECK(open && asked == 1);
    CHECK(readLog().contains(QStringLiteral("NE5RO")));
    CHECK(ft->dxCall() == QStringLiteral("W5NEW") && ft->dxGrid() == QStringLiteral("EM12") && ft->txEnabled()
          && ft->nextTx() == 2);
    ft->haltTx();
    press(wf->binDot(20));
    if (g_alertShots.size())
        w.grab().save(QDir(g_alertShots).filePath(QStringLiteral("ft-bins.png")));
}

// FT8 / FT4 needs USB: a radio in AM while the tab decodes gets a red bar and one pop-up; the mode
// is left for the user to change (DIGU would make wfview pick Data 1).
static void runFtDataMode()
{
    std::printf("\n=== 0.9.25: FT8/FT4 warns when the radio is in AM (and leaves the mode alone) ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("WSJTX/FirstRunDone"), true);
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    auto *ft = w.findChild<FtEngine *>();
    auto *panel = w.findChild<FtPanel *>();
    auto *tabs = w.findChild<QTabWidget *>();
    auto *banner = panel ? panel->findChild<QLabel *>(QStringLiteral("ftModeBanner")) : nullptr;
    CHECK(client && ft && panel && tabs && banner);
    if (!client || !ft || !panel || !tabs || !banner)
        return;
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    tabs->setCurrentWidget(panel);
    ft->setDecoding(true);
    pump(300);
    CHECK(ft->setDataMode()); // the warning is on by default
    CHECK(banner->isHidden()); // DIGU: fine
    auto popups = [&]()
    {
        int n = 0;
        for (QMessageBox *b : w.findChildren<QMessageBox *>(QStringLiteral("ftModeBox")))
            n += b->isVisible() ? 1 : 0;
        return n;
    };
    client->setModulation(QStringLiteral("am"));
    CHECK(waitFor([&] { return !banner->isHidden() && popups() == 1; }, 3000));
    std::printf("  banner: %s\n", qPrintable(banner->text()));
    CHECK(banner->text().contains(QStringLiteral("AM")));
    pump(2500);
    CHECK(client->modulation() == QStringLiteral("AM")); // not changed for the user
    CHECK(popups() == 1); // one pop-up per wrong mode
    client->setModulation(QStringLiteral("digu"));
    CHECK(waitFor([&] { return banner->isHidden() && popups() == 0; }, 3000));
    // Off: nothing.
    ft->setSetDataMode(false);
    client->setModulation(QStringLiteral("am"));
    pump(1500);
    CHECK(banner->isHidden() && popups() == 0);
}

// QSO log Power: the radio's average output while transmitting, or a fixed value; logged as TX_PWR.
static void runQsoPower()
{
    std::printf("\n=== 1.0.0: QSO log power (radio average / fixed) ===\n");
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    AppPaths::init(&settings);
    struct Release
    {
        ~Release()
        {
            AppPaths::init(nullptr);
        }
    } release;
    QsoLogDock dock(&settings);
    auto *power = dock.findChild<QLineEdit *>(QStringLiteral("qsoPower"));
    auto *mode = dock.findChild<QComboBox *>(QStringLiteral("qsoPowerMode"));
    auto *call = dock.findChild<QLineEdit *>(QStringLiteral("qsoCall"));
    auto *logBtn = dock.findChild<QPushButton *>(QStringLiteral("qsoLogButton"));
    CHECK(power && mode && call && logBtn);
    if (!power || !mode || !call || !logBtn)
        return;
    dock.setMyCall(QStringLiteral("KC9OXP"));
    dock.setMode(QStringLiteral("RTTY"), QString(), QStringLiteral("RTTY"));
    dock.setRadio(14083000, QStringLiteral("DIGU"));
    CHECK(mode->currentData().toString() == QStringLiteral("radio") && power->text().isEmpty());
    // 40 W then 60 W for about the same time: about 50 W. Not transmitting: not counted.
    dock.setTxPower(100);
    pump(600);
    dock.setRadioTransmitting(true);
    dock.setTxPower(40);
    pump(1000);
    dock.setTxPower(60);
    pump(1000);
    dock.setRadioTransmitting(false);
    pump(500);
    std::printf("  radio average: %s W\n", qPrintable(power->text()));
    CHECK(std::abs(power->text().toDouble() - 50.0) <= 6.0);
    call->setText(QStringLiteral("W1AW"));
    logBtn->click();
    auto readLog = [&]()
    {
        QFile f(dock.logPath());
        f.open(QIODevice::ReadOnly | QIODevice::Text);
        return QString::fromUtf8(f.readAll());
    };
    const QString first = readLog();
    CHECK(first.contains(QStringLiteral("<CALL:4>W1AW")) && first.contains(QStringLiteral("<TX_PWR:")));
    CHECK(power->text().isEmpty()); // the next QSO starts a new average
    // Typed over: kept for this QSO.
    dock.setRadioTransmitting(true);
    dock.setTxPower(80);
    pump(600);
    power->setText(QStringLiteral("75"));
    pump(600);
    CHECK(power->text() == QStringLiteral("75"));
    dock.setRadioTransmitting(false);
    // The FT8 tab's path (logExternal) gets it too.
    Qso q;
    q.call = QStringLiteral("K7XYZ");
    q.mode = QStringLiteral("FT8");
    q.freqHz = 14075500;
    CHECK(dock.logExternal(q, false, nullptr));
    CHECK(readLog().contains(QStringLiteral("<CALL:5>K7XYZ")) && readLog().contains(QStringLiteral("<TX_PWR:2>75")));
    // Fixed: the box keeps its value from QSO to QSO and after a restart.
    mode->setCurrentIndex(mode->findData(QStringLiteral("fixed")));
    power->clear();
    power->insert(QStringLiteral("100")); // as typed (emits textEdited)
    CHECK(settings.value(QStringLiteral("QsoLog/PowerFixed")).toString() == QStringLiteral("100"));
    call->setText(QStringLiteral("JA1ABC"));
    logBtn->click();
    CHECK(readLog().contains(QStringLiteral("<CALL:6>JA1ABC")) && readLog().contains(QStringLiteral("<TX_PWR:3>100")));
    CHECK(power->text() == QStringLiteral("100"));
    {
        QsoLogDock again(&settings);
        auto *p2 = again.findChild<QLineEdit *>(QStringLiteral("qsoPower"));
        auto *m2 = again.findChild<QComboBox *>(QStringLiteral("qsoPowerMode"));
        CHECK(p2 && m2 && m2->currentData().toString() == QStringLiteral("fixed") && p2->text() == QStringLiteral("100"));
    }
    const QList<Qso> back = Adif::parse(readLog());
    CHECK(back.size() == 3 && back.last().txPwr == QStringLiteral("100"));
}

static void runWsjtxFiles()
{
    std::printf("\n=== 0.9.25: WSJT-X files, worked before, colours, auto answer ===\n");
    QTemporaryDir tmp;
    const QString wdir = tmp.filePath(QStringLiteral("WSJT-X"));
    QDir().mkpath(wdir);
    {
        QFile f(QDir(wdir).filePath(QStringLiteral("wsjtx_log.adi")));
        f.open(QIODevice::WriteOnly);
        f.write("ADIF Export\n<adif_ver:5>3.1.1\n<programid:6>WSJT-X\n<eoh>\n"
                "<call:4>W1AW <gridsquare:4>FN31 <mode:3>FT8 <rst_sent:3>-10 <rst_rcvd:3>-12 <qso_date:8>20261201 "
                "<time_on:6>120000 <band:3>20m <freq:9>14.075500 <station_callsign:6>KC9OXP <eor>\n");
        QFile i(QDir(wdir).filePath(QStringLiteral("WSJT-X.ini")));
        i.open(QIODevice::WriteOnly);
        i.write(R"INI([Configuration]
DecodeHighlighting=@Variant(\0\0\0\x7f\0\0\0\xfHighlightItems\0\0\0\0\x5\0\0\0\x3\x43Q\0\x1\0\x1\xff\xff\0\0\0\0\0\0\0\0\x1\x1\xff\xff\x66\x66\xff\xff\x66\x66\0\0\0\0\0\aMyCall\0\x1\0\x1\xff\xff\0\0\0\0\0\0\0\0\x1\x1\xff\xff\xff\xff\x66\x66\x66\x66\0\0\0\0\0\x3Tx\0\x1\0\x1\xff\xff\0\0\0\0\0\0\0\0\x1\x1\xff\xff\xff\xff\xff\xff\0\0\0\0\0\0\0\x5\x44XCC\0\0\x1\x1\xff\xff\x12\x12\x34\x34VV\0\0\x1\x1\xff\xff\xff\xff\0\0\xff\xff\0\0\0\0\0\x5LotW\0\0\x1\x1\xff\xff\x99\x99\0\0\0\0\0\0\0\x1\xff\xff\0\0\0\0\0\0\0\0)
HighlightByMode=true
MyCall=KC9OXP
)INI");
    }
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("WSJTX/Dir"), wdir);
    // The decodes below go into ft-all.txt: in this test's folder (the last window's settings are gone).
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    AppPaths::init(&settings);
    struct Release
    {
        ~Release()
        {
            AppPaths::init(nullptr);
        }
    } release;
    // First start, WSJT-X not where it was looked for: the question offers to choose the folder.
    {
        const QString empty = tmp.filePath(QStringLiteral("nothing"));
        QDir().mkpath(empty);
        QSettings s2(tmp.filePath(QStringLiteral("s2.ini")), QSettings::IniFormat);
        s2.setValue(QStringLiteral("WSJTX/Dir"), empty);
        WsjtxFiles f2(&s2);
        WsjtxFirstRunDialog dlg(&f2);
        auto *use = dlg.findChild<QPushButton *>(QStringLiteral("wfUse"));
        auto *skip = dlg.findChild<QPushButton *>(QStringLiteral("wfSkip"));
        auto *info = dlg.findChild<QLabel *>(QStringLiteral("wfInfo"));
        CHECK(use && skip && info && use->isHidden() && skip->text() == QStringLiteral("Not now"));
        CHECK(info && info->text().contains(QStringLiteral("not found")));
        CHECK(!dlg.chooseFolder(empty)); // no WSJT-X files there
        CHECK(dlg.chooseFolder(wdir));
        CHECK(f2.found() && use && !use->isHidden() && info->text().contains(QStringLiteral("were found")));
    }
    WsjtxFiles files(&settings);
    // Nothing taken from WSJT-X until the first-start question is answered.
    CHECK(!files.colours().empty() && files.colours()[0].type == wb::MyCall);
    {
        WsjtxFirstRunDialog dlg(&files);
        auto *colours = dlg.findChild<QCheckBox *>(QStringLiteral("wfColours"));
        auto *use = dlg.findChild<QPushButton *>(QStringLiteral("wfUse"));
        CHECK(colours && colours->isEnabled() && colours->isChecked() && use && !use->isHidden());
        dlg.useThem();
    }
    // The colours came from WSJT-X.ini (there CQ is first, New DXCC off), with Highlight by mode.
    CHECK(!files.colours().empty() && files.colours()[0].type == wb::CQ);
    CHECK(files.byMode() && files.useLog() && files.writeLog() && files.writeAllTxt());
    files.setOptions(true, true, true, false, false, 365); // not by mode, not this app's own log
    files.reload();
    CHECK(waitFor([&] { return !files.loading() && files.status().contains(QStringLiteral("1 QSO")); }, 10000));
    std::printf("  %s\n", qPrintable(files.status()));
    CHECK(files.found());
    CHECK(files.allTxtPath() == QDir(wdir).filePath(QStringLiteral("ALL.TXT")));
    WsjtxFiles::Info w = files.classify(QStringLiteral("W1AW"), QStringLiteral("FN31"), true, false, 14074000,
                                        QStringLiteral("FT8"));
    CHECK(w.colours.top == wb::CQ && w.append == QStringLiteral("CT, U.S.A."));
    w = files.classify(QStringLiteral("VK3GG"), QStringLiteral("QF22"), true, false, 14074000, QStringLiteral("FT8"));
    // That list puts CQ first, so it wins over New Continent: WSJT-X's priority order.
    CHECK(w.colours.top == wb::CQ && w.append == QStringLiteral("VIC, Australia"));
    CHECK(std::find(w.types.begin(), w.types.end(), wb::Continent) != w.types.end());
    // Back to WSJT-X's defaults (New DXCC on) for the panel check.
    files.setColours(wb::defaults());

    // The tab colours its lines that way and puts the country after a CQ.
    FtEngine ft;
    ft.loadSettings(&settings);
    ft.setRadio(14074000, QStringLiteral("USB"), false);
    FtPanel panel(&ft, &settings);
    panel.setWsjtx(&files);
    auto *band = panel.findChild<QTableWidget *>(QStringLiteral("ftBandActivity"));
    auto *colours = panel.findChild<QPushButton *>(QStringLiteral("ftColours"));
    auto *autoAnswer = panel.findChild<QCheckBox *>(QStringLiteral("ftAutoAnswer"));
    CHECK(band && colours && colours->isEnabled() && autoAnswer && !autoAnswer->isChecked());
    if (!band || !autoAnswer)
        return;
    autoAnswer->setChecked(true);
    CHECK(ft.autoAnswer() && settings.value(QStringLiteral("FT/AutoAnswer")).toBool());
    autoAnswer->setChecked(false);
    const qint64 slot = ftx::slotStart(ftx::Mode::FT8, QDateTime::currentMSecsSinceEpoch()) - 15000;
    FtDecode a;
    a.slotMs = slot;
    a.snr = -5;
    a.freq = 1000;
    a.msg = QStringLiteral("CQ W1AW FN31");
    FtDecode b = a;
    b.freq = 1500;
    b.msg = QStringLiteral("CQ VK3GG QF22");
    FtDecode c = a;
    c.freq = 1800;
    c.msg = QStringLiteral("CQ JA1ABC PM95");
    FtDecode me = a;
    me.freq = 2000;
    me.msg = QStringLiteral("KC9OXP K7XYZ DN31");
    emit ft.decoded(slot, 0, QVector<FtDecode>{a, b, c, me});
    QCoreApplication::processEvents();
    CHECK(panel.bandActivityRows() == 5);
    auto bgOf = [&](int row) { return band->item(row, 4) ? band->item(row, 4)->background().color().rgb() & 0xffffff : 0u; };
    auto textOf = [&](int row) { return band->item(row, 4) ? band->item(row, 4)->text() : QString(); };
    for (int r = 1; r <= 4; ++r)
        std::printf("  #%06x %s\n", bgOf(r), qPrintable(textOf(r)));
    CHECK(bgOf(1) == 0x66ff66u && textOf(1).endsWith(QStringLiteral("CT, U.S.A."))); // worked: plain CQ, state from the grid
    CHECK(bgOf(2) == 0xff0063u && textOf(2).endsWith(QStringLiteral(" OC"))); // new continent
    CHECK(bgOf(3) == 0xff0063u && textOf(3).endsWith(QStringLiteral(" AS")));
    CHECK(bgOf(4) == 0xff6666u); // my call
    CHECK(band->item(1, 4)->foreground().color() == QColor(Qt::black)); // readable on WSJT-X's light green

    // 1.0.4: a call to us that the decoder filled in itself (a2) is dimmed and not answered until the
    // station is heard again.
    {
        const auto pass = [&](qint64 at, const char *msg, int ap, double qual)
        {
            FtPass p;
            p.slotMs = at;
            p.ok = true;
            p.final = true;
            FtDecode d;
            d.slotMs = at;
            d.snr = -20;
            d.freq = 2100;
            d.msg = QLatin1String(msg);
            d.ap = ap;
            d.qual = qual;
            p.decodes = {d};
            CHECK(QMetaObject::invokeMethod(&ft, "onPassDone", Qt::DirectConnection, Q_ARG(FtPass, p)));
            QCoreApplication::processEvents();
        };
        const auto last = [&](QTableWidget *t) { return t->item(t->rowCount() - 1, 4); };
        ft.setAutoAnswer(true);
        const qint64 s0 = slot - 40 * 15000;
        pass(s0, "KC9OXP NT3VOO R CC75", 2, 0.1);
        std::printf("  doubtful: #%06x on #%06x \"%s\"\n",
                    last(band)->foreground().color().rgb() & 0xffffff,
                    last(band)->background().color().rgb() & 0xffffff,
                    qPrintable(last(band)->text()));
        CHECK(last(band)->text().contains(QStringLiteral("NT3VOO")) && last(band)->text().contains(QStringLiteral("a2 ?")));
        CHECK((last(band)->background().color().rgb() & 0xffffff) != 0xff6666u && !last(band)->toolTip().isEmpty());
        CHECK(!ft.txEnabled() && ft.dxCall() != QStringLiteral("NT3VOO"));
        pass(s0 + 15000, "KC9OXP K7DBT DN31", 2, 0.4); // no "?", still only heard once
        CHECK(!ft.txEnabled() && !last(band)->toolTip().isEmpty());
        pass(s0 + 45000, "KC9OXP K7DBT DN31", 2, 0.4); // calls again: a real one
        CHECK((last(band)->background().color().rgb() & 0xffffff) == 0xff6666u && last(band)->toolTip().isEmpty());
        CHECK(ft.txEnabled() && ft.dxCall() == QStringLiteral("K7DBT"));
        ft.haltTx();
        pass(s0 + 60000, "KC9OXP N7SURE CN85", 0, 0.9); // decoded without help: answered at once
        CHECK(ft.txEnabled() && ft.dxCall() == QStringLiteral("N7SURE"));
        ft.haltTx();
        ft.setAutoAnswer(false);
    }

    // A logged FT8 QSO goes into WSJT-X's log as WSJT-X writes it, and counts at once.
    Qso q;
    q.call = QStringLiteral("VK3GG");
    q.grid = QStringLiteral("QF22");
    q.mode = QStringLiteral("FT8");
    q.rstSent = QStringLiteral("-10");
    q.rstRcvd = QStringLiteral("-15");
    q.on = QDateTime(QDate(2026, 12, 20), QTime(15, 1, 0), QTimeZone::utc());
    q.off = q.on.addSecs(90);
    q.freqHz = 14074000 + 1500;
    q.myCall = QStringLiteral("KC9OXP");
    q.myGrid = QStringLiteral("EN71ar");
    q.comment = QStringLiteral("FT8 Sent: -10 Rcvd: -15");
    files.qsoLogged(q);
    Qso q4 = q;
    q4.call = QStringLiteral("JA1ABC");
    q4.mode = QStringLiteral("MFSK");
    q4.submode = QStringLiteral("FT4");
    q4.freqHz = 14080000 + 1200;
    files.qsoLogged(q4);
    AsyncAppend::flush();
    QFile adi(QDir(wdir).filePath(QStringLiteral("wsjtx_log.adi")));
    adi.open(QIODevice::ReadOnly | QIODevice::Text);
    const QString text = QString::fromUtf8(adi.readAll());
    std::printf("%s", qPrintable(text.section(QLatin1Char('\n'), 5)));
    CHECK(text.contains(QStringLiteral(
        "<call:5>VK3GG <gridsquare:4>QF22 <mode:3>FT8 <rst_sent:3>-10 <rst_rcvd:3>-15 <qso_date:8>20261220 "
        "<time_on:6>150100 <qso_date_off:8>20261220 <time_off:6>150230 <band:3>20m <freq:9>14.075500 "
        "<station_callsign:6>KC9OXP <my_gridsquare:6>EN71ar <comment:23>FT8 Sent: -10 Rcvd: -15 <eor>")));
    CHECK(text.contains(QStringLiteral("<call:6>JA1ABC <gridsquare:4>QF22 <mode:4>MFSK <submode:3>FT4 ")));
    QFile csv(QDir(wdir).filePath(QStringLiteral("wsjtx.log")));
    csv.open(QIODevice::ReadOnly | QIODevice::Text); // CRLF on Windows, as WSJT-X writes it
    const QString lines = QString::fromUtf8(csv.readAll());
    std::printf("%s", qPrintable(lines));
    CHECK(lines.startsWith(QStringLiteral(
        "2026-12-20,15:01:00,2026-12-20,15:02:30,VK3GG,QF22,14.075500,FT8,-10,-15,,FT8 Sent: -10 Rcvd: -15,,,,,\n")));
    w = files.classify(QStringLiteral("VK3GG"), QStringLiteral("QF22"), true, false, 14074000, QStringLiteral("FT8"));
    CHECK(w.colours.top == wb::CQ); // worked now
    // Reading the file again (as when WSJT-X changes it) gives the same.
    files.reload();
    CHECK(waitFor([&] { return !files.loading() && files.status().contains(QStringLiteral("3 QSO")); }, 10000));

    // The colours dialog shows WSJT-X's list.
    {
        WsjtxColoursDialog dlg(&files);
        auto *list = dlg.findChild<QListWidget *>(QStringLiteral("wbColours"));
        CHECK(list && list->count() == int(wb::Count));
        CHECK(list && list->item(0)->text() == QStringLiteral("My Call in message")
              && list->item(0)->checkState() == Qt::Checked);
    }
}

// Options > Sound alerts...: all off at first; what is ticked sounds, in the ticked modes only, held
// while transmitting; the settings window; the sounds themselves (not played here).
static void runSoundAlerts()
{
    std::printf("\n=== 1.0.3: sound alerts ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    MainWindow w(&settings);
    w.show();
    auto *client = w.findChild<TciClient *>();
    CHECK(waitFor([&] { return client->isReady(); }, 5000));
    auto *al = w.findChild<SoundAlerts *>();
    auto *cw = w.findChild<CwDecoder *>();
    auto *rtty = w.findChild<RttyEngine *>();
    auto *ft = w.findChild<FtEngine *>();
    auto *sstv = w.findChild<SstvEngine *>();
    auto *qso = w.findChild<QsoLogDock *>();
    CHECK(al && cw && rtty && ft && sstv && qso);
    w.findChild<TxPowerWatch *>()->setAlcLimit(0.0); // the mock's ALC of 1.5 is not what this is about
    if (!al || !cw || !rtty || !ft || !sstv || !qso)
        return;
    for (QPushButton *b : w.findChildren<QPushButton *>())
        if (b->objectName() == QStringLiteral("decodeButton") && b->isChecked())
            b->click(); // only this test's texts
    pump(300);
    QStringList got;
    QObject::connect(al,
                     &SoundAlerts::playing,
                     al,
                     [&got](int e, const QString &call) { got << QStringLiteral("%1:%2").arg(e).arg(call); });
    const auto ftMsg = [&](const char *m)
    {
        FtDecode d;
        d.slotMs = 1700000000000LL;
        d.freq = 1200;
        d.msg = QLatin1String(m);
        emit ft->decoded(d.slotMs, 0, {d});
    };
    const auto everything = [&]()
    {
        ftMsg("KC9OXP WL7OU BP51");
        emit cw->textAppended(QStringLiteral("KC9OXP DE W1AW K "));
        emit sstv->pictureStarting();
        emit sstv->pictureReceived();
        emit qso->qsoLogged(Qso());
        Qso byAuto;
        byAuto.autoLogged = true;
        emit qso->qsoLogged(byAuto);
        emit ft->halted(QStringLiteral("test"));
        pump(200);
    };
    // Off until ticked, all of it.
    CHECK(!al->config().on);
    bool anyTick = false;
    for (const AlertConfig::Row &r : al->config().rows)
        anyTick = anyTick || r.any() || !r.modes.isEmpty();
    CHECK(!anyTick);
    everything();
    CHECK(got.isEmpty());

    // The settings window: ticks, test buttons, hint; OK saves.
    bool seen = false;
    QTimer::singleShot(300,
                       &w,
                       [&]()
                       {
                           auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                           CHECK(dlg && dlg->objectName() == QStringLiteral("soundAlertsDialog"));
                           if (!dlg)
                               return;
                           seen = true;
                           const auto box = [dlg](const char *n) { return dlg->findChild<QCheckBox *>(QLatin1String(n)); };
                           int ticked = 0;
                           for (QCheckBox *b : dlg->findChildren<QCheckBox *>())
                               ticked += b->isChecked();
                           CHECK(ticked == 0);
                           auto *hint = dlg->findChild<QLabel *>(QStringLiteral("alertsHint"));
                           auto *test = dlg->findChild<QPushButton *>(QStringLiteral("alertCallingTest"));
                           CHECK(hint && test && !test->isEnabled() && hint->isHidden());
                           if (g_alertShots.size())
                               dlg->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-first.png")));
                           box("alertCallingVoice")->click();
                           CHECK(test->isEnabled() && hint->text().contains(QStringLiteral("off"))
                                 && hint->text().contains(QStringLiteral("mode")));
                           dlg->findChild<QPushButton *>(QStringLiteral("alertsOn"))->click();
                           box("alertCallingModeFT")->click();
                           CHECK(hint->isHidden());
                           box("alertCallingChime")->click();
                           // SWR and ALC rows: a style each, whatever the others have
                           const auto style = [dlg](const char *n) { return dlg->findChild<QComboBox *>(QLatin1String(n)); };
                           for (const char *n : {"alertCautionSwrStyle", "alertHighSwrStyle", "alertHighAlcStyle"})
                               CHECK(style(n) && !style(n)->isEnabled() && style(n)->currentIndex() == 0);
                           box("alertCautionSwrVoice")->click();
                           box("alertHighSwrVoice")->click();
                           CHECK(style("alertHighSwrStyle")->isEnabled() && !style("alertHighAlcStyle")->isEnabled());
                           style("alertCautionSwrStyle")->setCurrentIndex(2);
                           style("alertHighSwrStyle")->setCurrentIndex(1);
                           if (g_alertShots.size())
                               dlg->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-styles.png")));
                           box("alertCautionSwrVoice")->click();
                           box("alertHighSwrVoice")->click();
                           CHECK(box("alertCallingSpell")->isEnabled() && !box("alertWatchedSpell")->isEnabled());
                           CHECK(!dlg->findChild<QCheckBox *>(QStringLiteral("alertNoPowerMorse")));
                           test->click(); // silent here; must not crash
                           if (g_alertShots.size())
                               dlg->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-set.png")));
                           dlg->accept();
                       });
    al->editSettings(&w);
    CHECK(seen);
    CHECK(settings.value(QStringLiteral("Alerts/On")).toBool()
          && settings.value(QStringLiteral("Alerts/Calling/Voice")).toBool()
          && settings.value(QStringLiteral("Alerts/Calling/Modes")).toStringList() == QStringList{QStringLiteral("FT")});
    CHECK(al->config().rows[alerts::CautionSwr].style == QStringLiteral("boeing")
          && al->config().rows[alerts::HighSwr].style == QStringLiteral("airbus")
          && al->config().rows[alerts::HighAlc].style.isEmpty()); // mixed
    everything();
    std::printf("  heard: %s\n", qPrintable(got.join(QLatin1Char(' '))));
    CHECK(got == QStringList{QStringLiteral("0:WL7OU")}); // only calling, only FT8
    {
        FtDecode d; // a doubtful call to us is silent
        d.slotMs = 1700000000000LL;
        d.freq = 1200;
        d.msg = QStringLiteral("KC9OXP NT3VOO R CC75");
        d.ap = 2;
        d.doubtful = true;
        emit ft->decoded(d.slotMs, 0, {d});
        pump(100);
        CHECK(got.size() == 1);
    }
    // Every message to me sounds, the same station's too; my own and other people's do not.
    for (const char *m : {"KC9OXP WL7OU -12", "KC9OXP WL7OU -12", "KC9OXP WL7OU RR73", "KC9OXP <...> -10"})
        ftMsg(m);
    ftMsg("WL7OU KC9OXP R-10");
    ftMsg("W1AW WL7OU -10");
    pump(100);
    CHECK(got.size() == 5 && got.last() == QStringLiteral("0:"));
    {
        AlertConfig once = al->config();
        CHECK(!once.ftFirstOnly && !once.rows[alerts::Calling].spell);
        once.ftFirstOnly = true;
        al->setConfig(once);
        got.clear();
        for (const char *m : {"KC9OXP WL7OU BP51", "KC9OXP WL7OU -12", "KC9OXP K7XYZ RR73"})
            ftMsg(m);
        pump(100);
        CHECK(got == QStringList{QStringLiteral("0:WL7OU")});
        once.ftFirstOnly = false;
        al->setConfig(once);
        // The callsign in phonetics is an option of its own: without it the voice is much shorter.
        once.rows[alerts::Calling].chime = false;
        const auto length = [&]() { return SoundAlerts::render(once, alerts::Calling, QStringLiteral("WL7OU"), QString()).size(); };
        const auto shortOne = length();
        once.rows[alerts::Calling].spell = true;
        CHECK(shortOne > 0 && length() > 3 * shortOne);
    }

    AlertConfig c = al->config();
    c.watch = QStringLiteral("VK9* W1AW");
    for (AlertConfig::Row &r : c.rows)
        r.voice = true;
    c.rows[alerts::Calling].modes = {QStringLiteral("CW")};
    c.rows[alerts::Watched].modes = {QStringLiteral("FT"), QStringLiteral("RTTY"), QStringLiteral("CW")};
    al->setConfig(c);
    AlertConfig back;
    back.load(&settings);
    CHECK(back.on && back.watch == c.watch && back.rows[alerts::Watched].modes == c.rows[alerts::Watched].modes
          && back.rows[alerts::LinkLost].voice && !back.rows[alerts::LinkLost].chime);
    got.clear();
    everything();
    std::printf("  heard: %s\n", qPrintable(got.join(QLatin1Char(' '))));
    // W1AW is on the watch list and calling: one alert.
    CHECK(got.contains(QStringLiteral("0:W1AW")) && !got.contains(QStringLiteral("1:W1AW"))
          && !got.contains(QStringLiteral("0:WL7OU")));
    for (const char *e : {"2:", "3:", "4:", "5:", "6:"})
        CHECK(got.contains(QLatin1String(e)));
    got.clear();
    emit rtty->textAppended(QStringLiteral("CQ CQ DE VK9XY VK9XY K "));
    pump(100);
    CHECK(got == QStringList{QStringLiteral("1:VK9XY")});

    // Transmitting: a logged QSO waits for the end, no output power does not; our own echo is not a call.
    got.clear();
    auto *psk = w.findChild<PskEngine *>();
    psk->send(QStringLiteral("test test test test test test\n"));
    CHECK(waitFor([&] { return client->radioTransmitting(); }, 4000));
    emit qso->qsoLogged(Qso());
    emit cw->textAppended(QStringLiteral("KC9OXP DE K7XYZ K "));
    pump(700);
    CHECK(got.isEmpty());
    al->trigger(alerts::Calling, QStringLiteral("K7XYZ"), QStringLiteral("CW")); // a call does not wait
    CHECK(got == QStringList{QStringLiteral("0:K7XYZ")});
    got.clear();
    al->trigger(alerts::NoPower);
    CHECK(got == QStringList{QStringLiteral("7:")});
    CHECK(waitFor([&] { return !client->radioTransmitting() && got.size() == 2; }, 20000));
    CHECK(got.last() == QStringLiteral("4:"));

    // Auto log has its own row; settings from before it had one sound as "QSO logged" did.
    {
        QTemporaryDir t;
        QSettings old(t.filePath(QStringLiteral("old.ini")), QSettings::IniFormat);
        old.setValue(QStringLiteral("Alerts/Logged/Chime"), true);
        old.setValue(QStringLiteral("Alerts/Logged/Morse"), true);
        old.setValue(QStringLiteral("Alerts/Logged/ChimeFile"), QStringLiteral("x.wav"));
        AlertConfig o;
        o.load(&old);
        const AlertConfig::Row &a = o.rows[alerts::AutoLogged];
        CHECK(a.chime && !a.voice && a.morse && o.chimeFile[alerts::AutoLogged] == QStringLiteral("x.wav"));
        o.rows[alerts::AutoLogged] = AlertConfig::Row(); // turned off on its own, and it stays off
        o.save(&old);
        o.load(&old);
        CHECK(!o.rows[alerts::AutoLogged].any() && o.rows[alerts::Logged].chime);
    }

    // The sounds: every clip is there, and the volume works.
    AlertConfig r;
    for (AlertConfig::Row &row : r.rows)
    {
        row.voice = true;
        row.spell = true;
    }
    r.volume = 100;
    const double perSec = 2.0 * SoundAlerts::sampleRate;
    for (const char *voice : {"man", "woman"})
    {
        r.voiceName = QLatin1String(voice);
        const QByteArray none = SoundAlerts::render(r, alerts::Calling, QStringLiteral("A"), QString());
        int missing = 0;
        for (const QChar ch : QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/"))
        {
            // each letter, digit and slash adds at least 0.15 s
            const QByteArray two
                = SoundAlerts::render(r, alerts::Calling, QStringLiteral("A") + ch + QStringLiteral("A"), QString());
            const QByteArray one = SoundAlerts::render(r, alerts::Calling, QStringLiteral("AA"), QString());
            if (two.size() - one.size() < 0.15 * perSec)
                ++missing;
        }
        CHECK(missing == 0 && !none.isEmpty());
        for (int e = 0; e < alerts::EventCount; ++e)
            CHECK(SoundAlerts::render(r, alerts::Event(e), QString(), QString()).size() > 0.8 * perSec);
    }
    const auto peak = [](const QByteArray &b)
    {
        int m = 0;
        for (qsizetype i = 0; i + 1 < b.size(); i += 2)
            m = std::max(m, std::abs(int(*reinterpret_cast<const qint16 *>(b.constData() + i))));
        return m;
    };
    for (const char *style : {"marimba", "soft-bell", "radio-beep"})
        for (int e = 0; e < alerts::EventCount; ++e)
        {
            AlertConfig ch;
            ch.chimeStyle = QLatin1String(style);
            ch.volume = 100;
            ch.rows[e].chime = true;
            CHECK(peak(SoundAlerts::render(ch, alerts::Event(e), QString(), QString())) > 3000);
        }
    const int loud = peak(SoundAlerts::render(r, alerts::Logged, QString(), QString()));
    r.volume = 50;
    CHECK(std::abs(peak(SoundAlerts::render(r, alerts::Logged, QString(), QString())) - loud / 4) < loud / 20);
    AlertConfig m;
    m.rows[alerts::Calling].morse = true;
    m.volume = 100;
    const QByteArray cwPcm = SoundAlerts::render(m, alerts::Calling, QStringLiteral("PARIS"), QString());
    CHECK(std::abs(cwPcm.size() / perSec - 0.25 - 46 * 1.2 / 25) < 0.15); // PARIS: 43 dits + the last letter space

    // High ALC through the window.
    {
        auto *watch = w.findChild<TxPowerWatch *>();
        const double limit = watch->alcLimit();
        got.clear();
        watch->setAlcLimit(1.4);
        psk->send(QStringLiteral("alc test alc test alc test\n"));
        CHECK(waitFor([&] { return got.contains(QStringLiteral("11:")); }, 6000));
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 20000));
        CHECK(got.count(QStringLiteral("11:")) == 1);
        watch->setAlcLimit(limit);
        QTimer::singleShot(300,
                           &w,
                           [&]()
                           {
                               auto *d = QApplication::activeModalWidget();
                               auto *n = d ? d->findChild<QDoubleSpinBox *>() : nullptr;
                               CHECK(n && std::abs(n->singleStep() - 0.1) < 1e-9);
                               if (auto *dd = qobject_cast<QDialog *>(d))
                                   dd->reject();
                           });
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("ALC warning..."))
                a->trigger();
        watch->setAlcLimit(0.0);
    }

    // High SWR through the window: warned while it goes on; the stop limit ends it and turns Enable Tx off.
    {
        auto *watch = w.findChild<TxPowerWatch *>();
        CHECK(watch && watch->swrCaution() == 2.0 && watch->swrHighLimit() == 3.0);
        AlertConfig s = al->config();
        CHECK(s.rows[alerts::HighSwr].voice);
        got.clear();
        server.swr = 2.5;
        psk->send(QStringLiteral("swr test swr test swr test\n"));
        CHECK(waitFor([&] { return got.contains(QStringLiteral("9:")); }, 6000));
        CHECK(client->radioTransmitting());
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 20000));
        CHECK(!got.contains(QStringLiteral("10:")));
        // Climbing through both: caution, then high; the stop is off at first, so it goes on.
        got.clear();
        psk->send(QStringLiteral("swr test swr test swr test swr test\n"));
        CHECK(waitFor([&] { return got.contains(QStringLiteral("9:")); }, 6000));
        server.swr = 3.8;
        CHECK(waitFor([&] { return got.contains(QStringLiteral("10:")); }, 4000));
        pump(300);
        CHECK(client->radioTransmitting() && got == QStringList({QStringLiteral("9:"), QStringLiteral("10:")}));
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 20000));
        server.swr = 2.5;
        QTimer::singleShot(300,
                           &w,
                           [&]()
                           {
                               auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                               CHECK(d && d->objectName() == QStringLiteral("swrLimitsDialog"));
                               if (!d)
                                   return;
                               auto *on = d->findChild<QCheckBox *>(QStringLiteral("swrStop"));
                               auto *val = d->findChild<QDoubleSpinBox *>(QStringLiteral("swrHigh"));
                               auto *low = d->findChild<QDoubleSpinBox *>(QStringLiteral("swrCaution"));
                               CHECK(!on->isChecked() && val->isEnabled() && std::abs(val->value() - 3.0) < 1e-9);
                               on->click();
                               low->setValue(5.0);
                               CHECK(std::abs(val->value() - 5.1) < 1e-9); // level 2 stays the higher one
                               low->setValue(2.0);
                               val->setValue(2.4);
                               if (g_alertShots.size())
                                   d->grab().save(QDir(g_alertShots).filePath(QStringLiteral("swr-limits.png")));
                               d->accept();
                           });
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("SWR limits..."))
                a->trigger();
        CHECK(std::abs(watch->swrHighLimit() - 2.4) < 1e-9);
        ft->setTxEnabled(true);
        CHECK(ft->txEnabled());
        QElapsedTimer t;
        psk->send(QStringLiteral("a long text that would take a good while to send at this speed if nothing stopped it "
                                 "and it goes on and on and on\n"));
        CHECK(waitFor([&] { return client->radioTransmitting(); }, 4000));
        t.start();
        CHECK(waitFor([&] { return !client->radioTransmitting(); }, 20000));
        std::printf("  stopped %lld ms after keying\n", (long long)t.elapsed());
        CHECK(t.elapsed() < 2500 && !psk->transmitting() && !ft->txEnabled());
        auto *box = w.findChild<QMessageBox *>(QStringLiteral("swrStopBox"));
        CHECK(box && box->isVisible() && box->text().contains(QStringLiteral("2.5")));
        if (box)
            box->close();
        server.swr = 1.1;
        CHECK(got.last() == QStringLiteral("10:"));
    }

    // Alerts ticked but the switch at the top off: OK asks, and Yes turns them on.
    {
        const AlertConfig keep = al->config();
        AlertConfig off = keep;
        off.on = false;
        al->setConfig(off);
        QTimer::singleShot(300,
                           &w,
                           [&]()
                           {
                               auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                               auto *sw = d ? d->findChild<QPushButton *>(QStringLiteral("alertsOn")) : nullptr;
                               CHECK(sw && !sw->isChecked() && sw->text().contains(QStringLiteral("OFF")));
                               if (!sw)
                                   return;
                               if (g_alertShots.size())
                                   d->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-off.png")));
                               QTimer::singleShot(300,
                                                  &w,
                                                  [&]()
                                                  {
                                                      auto *mb = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                                                      CHECK(mb && mb->button(QMessageBox::Yes));
                                                      if (mb)
                                                          mb->button(QMessageBox::Yes)->click();
                                                  });
                               d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                           });
        al->editSettings(&w);
        CHECK(al->config().on);
        al->setConfig(keep);
    }

    // Own sounds: a file per alert, an own voice folder; what cannot be used falls back to the built-in one.
    {
        const QDir own(tmp.filePath(QStringLiteral("t\u00f6ne")));
        QDir().mkpath(own.path());
        const auto tone = [&](const QString &name, int rate, double sec)
        {
            std::vector<float> x(size_t(rate * sec));
            for (size_t i = 0; i < x.size(); ++i)
                x[i] = float(0.5 * std::sin(2 * 3.14159265 * 440 * double(i) / rate));
            WavWriter f;
            CHECK(f.open(own.filePath(name).toUtf8().toStdString(), rate));
            f.write(x.data(), x.size());
            f.close();
            return own.filePath(name);
        };
        const double pad = 0.25;
        // cockpit styles: a clip for each of the three rows, the same whichever voice is chosen
        struct Style
        {
            alerts::Event e;
            const char *name;
            double sec;
        };
        const Style styles[] = {{alerts::CautionSwr, "airbus", 4.79}, {alerts::HighSwr, "airbus", 5.56},
                                {alerts::HighAlc, "airbus", 3.06},    {alerts::CautionSwr, "boeing", 3.13},
                                {alerts::HighSwr, "boeing", 2.88},    {alerts::HighAlc, "boeing", 2.81}};
        for (const Style &st : styles)
            for (const char *voice : {"man", "woman"})
            {
                AlertConfig a;
                a.voiceName = QLatin1String(voice);
                a.rows[st.e].voice = true;
                const double plain = SoundAlerts::render(a, st.e, QString(), QString()).size() / perSec - pad;
                a.rows[st.e].style = QLatin1String(st.name);
                const double styled = SoundAlerts::render(a, st.e, QString(), QString()).size() / perSec - pad;
                std::printf("  event %d %s, %s: %.2f s, normal voice %.2f s\n", int(st.e), st.name, voice, styled, plain);
                CHECK(plain > 1.0 && plain < 2.5 && std::abs(styled - st.sec) < 0.05);
                QSettings sa(tmp.filePath(QStringLiteral("style.ini")), QSettings::IniFormat);
                a.save(&sa);
                AlertConfig a2;
                a2.load(&sa);
                CHECK(a2.rows[st.e].style == a.rows[st.e].style);
            }
        {
            // the Airbus ticks of the earlier test builds
            QSettings so(tmp.filePath(QStringLiteral("old.ini")), QSettings::IniFormat);
            so.setValue(QStringLiteral("Alerts/AirbusSwr"), true);
            AlertConfig a;
            a.load(&so);
            CHECK(a.rows[alerts::CautionSwr].style == QStringLiteral("airbus")
                  && a.rows[alerts::HighSwr].style == QStringLiteral("airbus") && a.rows[alerts::HighAlc].style.isEmpty());
        }
        const auto secs = [&](const QByteArray &b) { return b.size() / perSec - pad; };
        AlertConfig o;
        o.volume = 100;
        o.rows[alerts::Logged].chime = true;
        o.chimeFile[alerts::Logged] = tone(QStringLiteral("chime.wav"), 44100, 2.0);
        QStringList bad;
        const QByteArray mineOwn = SoundAlerts::render(o, alerts::Logged, QString(), QString(), &bad);
        std::printf("  own chime: %.3f s, peak %d\n", secs(mineOwn), peak(mineOwn));
        CHECK(std::abs(secs(mineOwn) - 2.0) < 0.02 && std::abs(peak(mineOwn) - 16384) < 700 && bad.isEmpty());
        o.chimeFile[alerts::Logged] = tone(QStringLiteral("long.wav"), 8000, 40.0);
        CHECK(std::abs(secs(SoundAlerts::render(o, alerts::Logged, QString(), QString())) - 30.0) < 0.1);
        // gone, or not a WAV: the built-in chime, and told
        o.chimeFile[alerts::Logged].clear();
        const QByteArray builtIn = SoundAlerts::render(o, alerts::Logged, QString(), QString());
        QFile junk(own.filePath(QStringLiteral("junk.wav")));
        CHECK(junk.open(QIODevice::WriteOnly) && junk.write("not a sound") > 0);
        junk.close();
        for (const QString &f : {own.filePath(QStringLiteral("gone.wav")), junk.fileName()})
        {
            o.chimeFile[alerts::Logged] = f;
            bad.clear();
            CHECK(SoundAlerts::render(o, alerts::Logged, QString(), QString(), &bad) == builtIn && bad.size() == 1);
        }
        // the voice: an own "Calling you"; with phonetics the folder's letters, the rest built-in
        o.rows[alerts::Calling].voice = true;
        o.voiceFile[alerts::Calling] = tone(QStringLiteral("calling.wav"), 48000, 1.5);
        CHECK(std::abs(secs(SoundAlerts::render(o, alerts::Calling, QStringLiteral("K1A"), QString())) - 1.5) < 0.02);
        o.rows[alerts::Calling].spell = true;
        const double before = secs(SoundAlerts::render(o, alerts::Calling, QStringLiteral("K1A"), QString()));
        const QDir set(tmp.filePath(QStringLiteral("set")));
        QDir().mkpath(set.path());
        const int written = SoundAlerts::exportVoice(QStringLiteral("man"), set.path());
        std::printf("  voice set: %d files\n", written);
        CHECK(written == 52 && SoundAlerts::exportVoice(QStringLiteral("man"), set.path()) == 0);
        o.voiceFolder = set.path();
        CHECK(std::abs(secs(SoundAlerts::render(o, alerts::Calling, QStringLiteral("K1A"), QString())) - before) < 0.01);
        CHECK(QFile::remove(set.filePath(QStringLiteral("k.wav"))) && QFile::remove(set.filePath(QStringLiteral("a.wav"))));
        CHECK(QFile::copy(tone(QStringLiteral("k.wav"), 22050, 3.0), set.filePath(QStringLiteral("k.wav"))));
        bad.clear();
        CHECK(secs(SoundAlerts::render(o, alerts::Calling, QStringLiteral("K1A"), QString(), &bad)) > before + 2.0
              && bad.isEmpty());
        // kept in the settings
        QSettings s2(tmp.filePath(QStringLiteral("own.ini")), QSettings::IniFormat);
        o.save(&s2);
        AlertConfig o2;
        o2.load(&s2);
        CHECK(o2.voiceFolder == o.voiceFolder && o2.voiceFile[alerts::Calling] == o.voiceFile[alerts::Calling]
              && o2.chimeFile[alerts::Logged] == o.chimeFile[alerts::Logged] && o2.rows[alerts::Calling].spell);
        // the window: a bad file is told and keeps it open, a good one is taken
        AlertConfig keep = al->config();
        QTimer::singleShot(300,
                           &w,
                           [&]()
                           {
                               auto *dlg = QApplication::activeModalWidget();
                               auto *btn = dlg ? dlg->findChild<QPushButton *>(QStringLiteral("alertsOwn")) : nullptr;
                               CHECK(btn);
                               QTimer::singleShot(
                                   300,
                                   &w,
                                   [&]()
                                   {
                                       auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                                       CHECK(d && d->objectName() == QStringLiteral("ownSoundsDialog"));
                                       if (!d)
                                           return;
                                       auto *e = d->findChild<QLineEdit *>(QStringLiteral("ownLoggedChime"));
                                       auto *st = d->findChild<QLabel *>(QStringLiteral("ownStatus"));
                                       auto *ok = d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                                       e->setText(junk.fileName());
                                       ok->click();
                                       CHECK(d->isVisible() && st->text().contains(QStringLiteral("WAV")));
                                       if (g_alertShots.size())
                                           d->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-own.png")));
                                       e->setText(QDir::toNativeSeparators(own.filePath(QStringLiteral("chime.wav"))));
                                       ok->click();
                                   });
                               if (btn)
                                   btn->click();
                               if (dlg && g_alertShots.size())
                                   dlg->grab().save(QDir(g_alertShots).filePath(QStringLiteral("alerts-main.png")));
                               if (auto *d0 = qobject_cast<QDialog *>(dlg))
                                   d0->accept();
                           });
        al->editSettings(&w);
        CHECK(al->config().chimeFile[alerts::Logged] == own.filePath(QStringLiteral("chime.wav")));
        al->setConfig(keep);
    }

    // The connection drops: said once. Disconnect by hand: not.
    got.clear();
    QMetaObject::invokeMethod(&w, "toggleConnection");
    CHECK(waitFor([&] { return client->state() == TciClient::State::Disconnected; }, 3000));
    pump(300);
    CHECK(got.isEmpty());
    {
        MockTciServer second;
        second.listen();
        w.findChild<QSpinBox *>(QStringLiteral("tciPort"))->setValue(second.port());
        QMetaObject::invokeMethod(&w, "toggleConnection");
        CHECK(waitFor([&] { return client->isReady(); }, 5000));
    } // the server is gone
    CHECK(waitFor([&] { return !got.isEmpty(); }, 5000));
    pump(6000); // a failed try to reconnect
    CHECK(got == QStringList{QStringLiteral("8:")});
}

// Help > About shows the copyright notice WSJT-X requires, and the notices file holds it too.
static void runAbout()
{
    std::printf("-- Help > About: WSJT-X's copyright notice, licenses\n");
    const QString notice = AboutDialog::wsjtxNotice();
    CHECK(notice.startsWith(QStringLiteral("The algorithms, source code, look-and-feel of WSJT-X and related programs")));
    CHECK(notice.endsWith(QStringLiteral("and other members of the WSJT Development Group.")));
    for (const char *call : {"K1JT", "G4WJS", "K9AN", "IV3NWV", "DG2YCB", "N9ADG", "G4KLA", "DL3WDG", "W3SZ", "KI7MT",
                             "W9MDB", "PY2SDR", "KA9Q"})
        CHECK(notice.contains(QLatin1String(call)));
    CHECK(AboutDialog::notices().simplified().contains(notice));
    CHECK(AboutDialog::notices().contains(QStringLiteral("Matteo Frigo"))); // FFTW
    CHECK(QFile::exists(QStringLiteral(":/LICENSE")));

    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("about.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("WSJTX/FirstRunDone"), true);
    settings.setValue(QStringLiteral("Update/Auto"), false);
    MainWindow w(&settings);
    w.show();
    bool shown = false;
    QTimer::singleShot(500,
                       &w,
                       [&]()
                       {
                           auto *dlg = qobject_cast<AboutDialog *>(QApplication::activeModalWidget());
                           CHECK(dlg);
                           if (!dlg)
                               return;
                           auto *l = dlg->findChild<QLabel *>(QStringLiteral("wsjtxNotice"));
                           shown = l && l->isVisible() && l->text().contains(notice.toHtmlEscaped());
                           if (!g_alertShots.isEmpty())
                               dlg->grab().save(g_alertShots + QStringLiteral("/about.png"));
                           dlg->accept();
                       });
    for (QAction *a : w.findChildren<QAction *>())
        if (a->text() == QStringLiteral("About"))
            a->trigger();
    CHECK(shown);
}

// 1.0.6: Auto log. On the text modes a macro with 73 logs the QSO when its transmission ends;
// on FT8 / FT4 the box is the Options setting "When a QSO ends".
template<class E>
static void autoLogOn(MainWindow &w, E *e, const QString &tab, const QString &adifMode, bool full = true)
{
    std::printf("  -- %s\n", qPrintable(tab));
    auto *dock = w.findChild<QsoLogDock *>();
    auto *tabs = w.findChild<QTabWidget *>();
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->tabText(i) == tab)
            tabs->setCurrentIndex(i);
    auto *box = tabs->currentWidget()->findChild<QCheckBox *>(QStringLiteral("autoLog"));
    CHECK(tabs->tabText(tabs->currentIndex()) == tab && box && box->isVisible());
    if (!box)
        return;
    const auto count = [&](const QString &call)
    {
        QFile f(dock->logPath());
        f.open(QIODevice::ReadOnly);
        int n = 0;
        for (const Qso &q : Adif::parse(QString::fromUtf8(f.readAll())))
            n += q.call == call && q.mode == adifMode ? 1 : 0;
        return n;
    };
    const auto sent = [&]() { return waitFor([&] { return !e->transmitting(); }, 60000); };
    int byAuto = 0, byHand = 0;
    QObject guard;
    QObject::connect(dock, &QsoLogDock::qsoLogged, &guard, [&](const Qso &q) { ++(q.autoLogged ? byAuto : byHand); });
    CHECK(!box->isChecked()); // off until you turn it on
    CHECK(box->text().contains(QStringLiteral("(F4)")) && box->toolTip().contains(QStringLiteral("F4 TU 73")));
    e->setMacro(1, QStringLiteral("Report"), QStringLiteral("{CALL} 5"));
    e->setMacro(3, QStringLiteral("End"), QStringLiteral("TU 73"));
    e->setMacro(8, QStringLiteral("Bye"), QStringLiteral("73 {CALL}"));
    CHECK(box->text().contains(QStringLiteral("(F4, F9)")));

    if (full)
    {
        e->setCall(QStringLiteral("W1OFF"));
        e->sendMacro(3);
        CHECK(e->transmitting() && sent());
        CHECK(count(QStringLiteral("W1OFF")) == 0);
    }

    box->click();
    CHECK(e->autoLog());
    e->setCall(QStringLiteral("W1AW"));
    if (full)
    {
        e->sendMacro(1); // no 73
        CHECK(sent());
        CHECK(count(QStringLiteral("W1AW")) == 0);
    }
    e->sendMacro(3);
    CHECK(e->transmitting() && count(QStringLiteral("W1AW")) == 0); // not before it has gone out
    CHECK(sent());
    CHECK(count(QStringLiteral("W1AW")) == 1);
    CHECK(byAuto == 1 && byHand == 0);
    if (!full) // the slow modes: the same code from here on
        return;
    e->sendMacro(3); // once more: the same QSO
    CHECK(sent());
    CHECK(count(QStringLiteral("W1AW")) == 1);

    // stopped: not logged
    e->setCall(QStringLiteral("K2BAD"));
    e->sendMacro(3);
    e->abortTx();
    CHECK(count(QStringLiteral("K2BAD")) == 0);
    // typed text does not log
    e->send(QStringLiteral("73"));
    CHECK(sent());
    CHECK(count(QStringLiteral("K2BAD")) == 0);
    // the next call entered while the 73 is still going out
    e->setCall(QStringLiteral("K3ONE"));
    e->sendMacro(8);
    e->setCall(QStringLiteral("K4TWO"));
    CHECK(sent());
    CHECK(count(QStringLiteral("K3ONE")) == 1 && count(QStringLiteral("K4TWO")) == 0);
    CHECK(e->call() == QStringLiteral("K4TWO"));
    // logged by hand while its 73 goes out: once
    e->sendMacro(3);
    dock->findChild<QPushButton *>(QStringLiteral("qsoLogButton"))->click();
    CHECK(sent());
    CHECK(count(QStringLiteral("K4TWO")) == 1);
    CHECK(byAuto == 2 && byHand == 1);
    // no macro with 73: the box says so
    e->setMacro(3, QStringLiteral("End"), QStringLiteral("TU"));
    e->setMacro(8, QStringLiteral("Bye"), QStringLiteral("QSY 14073"));
    CHECK(box->text().contains(QStringLiteral("no macro")));
    e->setMacro(3, QStringLiteral("TU 73"), QStringLiteral("{CALL} TU 73 DE {MYCALL} SK"));
}

static void runAutoLog()
{
    std::printf("\n=== 1.0.6: Auto log ===\n");
    MockTciServer server;
    server.listen();
    QTemporaryDir tmp;
    QSettings settings(tmp.filePath(QStringLiteral("s.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("TCI/Port"), server.port());
    settings.setValue(QStringLiteral("TCI/ConnectOnStart"), true);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Paths/Data"), tmp.filePath(QStringLiteral("data")));
    settings.setValue(QStringLiteral("WSJTX/FirstRunDone"), true);
    {
        MainWindow w(&settings);
        w.show();
        auto *client = w.findChild<TciClient *>();
        CHECK(waitFor([&] { return client->isReady(); }, 5000));
        pump(500);
        autoLogOn(w, w.findChild<CwTxEngine *>(), QStringLiteral("CW"), QStringLiteral("CW"));
        autoLogOn(w, w.findChild<RttyEngine *>(), QStringLiteral("RTTY"), QStringLiteral("RTTY"));
        autoLogOn(w, w.findChild<PskEngine *>(), QStringLiteral("PSK"), QStringLiteral("PSK"));
        autoLogOn(w, w.findChild<OliviaEngine *>(), QStringLiteral("Olivia"), QStringLiteral("OLIVIA"), false);
        autoLogOn(w, w.findChild<Mt63Engine *>(), QStringLiteral("MT63"), QStringLiteral("MT63"), false);
        int boxes = 0;
        for (QCheckBox *b : w.findChildren<QCheckBox *>(QStringLiteral("autoLog")))
            boxes += b ? 1 : 0;
        CHECK(boxes == 5); // not on Hell, SSTV, AMTOR ...

        // FT8 / FT4: the box and Options are one setting
        auto *ft = w.findChild<FtEngine *>();
        auto *box = w.findChild<QCheckBox *>(QStringLiteral("ftAutoLog"));
        CHECK(ft && box);
        if (!ft || !box)
            return;
        auto *tabs = w.findChild<QTabWidget *>();
        tabs->setCurrentWidget(w.findChild<FtPanel *>());
        CHECK(ft->logMode() == 0 && !box->isChecked());
        ft->setLogMode(2);
        CHECK(!box->isChecked() && ft->logMode() == 2); // "Don't log" stays
        ft->setLogMode(1);
        CHECK(box->isChecked());
        box->click();
        CHECK(ft->logMode() == 0);
        box->click();
        CHECK(ft->logMode() == 1);
        // the sound: "QSO logged by Auto log", not "QSO logged"
        auto *al = w.findChild<SoundAlerts *>();
        AlertConfig c = al->config();
        c.on = true;
        c.rows[alerts::Logged].chime = c.rows[alerts::AutoLogged].voice = true;
        al->setConfig(c);
        QList<int> heard;
        QObject::connect(al, &SoundAlerts::playing, &w, [&heard](int e, const QString &) { heard << e; });
        emit ft->logRequested(QStringLiteral("K5FT"),
                              QStringLiteral("EM12"),
                              QStringLiteral("-05"),
                              QStringLiteral("-07"),
                              QDateTime::currentDateTimeUtc(),
                              QStringLiteral("FT8"),
                              false);
        CHECK(waitFor([&] { return !heard.isEmpty(); }, 4000));
        CHECK(heard == QList<int>{alerts::AutoLogged});
        std::printf("  FT tab: least width %d\n", w.findChild<FtPanel *>()->minimumSizeHint().width());
        if (g_alertShots.size())
            for (int i : {0, 1, 2, 4, 5, 8})
            {
                tabs->setCurrentIndex(i);
                pump(200);
                w.grab().save(QDir(g_alertShots).filePath(QStringLiteral("autolog-%1.png").arg(i)));
            }
    }
    MainWindow again(&settings); // kept for the next start
    CHECK(again.findChild<FtEngine *>()->logMode() == 1 && again.findChild<PskEngine *>()->autoLog()
          && again.findChild<RttyEngine *>()->autoLog());
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // Unbuffered, so the log shows how far a test got if one crashes.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // No first-start WSJT-X question in every window the tests open (its own test builds it).
    app.setProperty("noFirstRunQuestions", true);
    app.setProperty("silentAlerts", true); // no sounds from the computer running the tests
    const QStringList args = app.arguments();
    const int serve = args.indexOf(QStringLiteral("--serve"));
    if (serve >= 0)
    {
        MockTciServer server;
        const quint16 port = quint16(args.value(serve + 1, QStringLiteral("50001")).toUInt());
        if (!server.listen(port))
        {
            std::printf("cannot listen on %u\n", port);
            return 1;
        }
        std::printf("mock wfview TCI server on 127.0.0.1:%u (Ctrl+C to stop)\n", port);
        return app.exec();
    }

    // --lang FILE.qm --screens DIR: only render the windows, in that language (layout check).
    const int lang = args.indexOf(QStringLiteral("--lang"));
    if (lang >= 0)
    {
        QTranslator tr;
        if (!tr.load(args.value(lang + 1)))
        {
            std::printf("cannot load %s\n", qPrintable(args.value(lang + 1)));
            return 1;
        }
        app.installTranslator(&tr);
        renderScreens(args.value(args.indexOf(QStringLiteral("--screens")) + 1, QStringLiteral(".")));
        return 0; // the checks look for English texts; the pictures are the result
    }

    if (args.contains(QStringLiteral("--screens")))
        g_alertShots = args.value(args.indexOf(QStringLiteral("--screens")) + 1, QStringLiteral("."));
    if (args.contains(QStringLiteral("--about"))) // only this part
    {
        runAbout();
        std::printf(g_fail ? "\nFAILED: %d\n" : "\nALL PASSED\n", g_fail);
        return g_fail ? 1 : 0;
    }
    const bool onlyAlerts = args.contains(QStringLiteral("--alerts")), onlyAutoLog = args.contains(QStringLiteral("--autolog"));
    if (onlyAlerts || onlyAutoLog) // only these parts
    {
        if (onlyAlerts)
            runSoundAlerts();
        if (onlyAutoLog)
            runAutoLog();
        std::printf(g_fail ? "\nFAILED: %d\n" : "\nALL PASSED\n", g_fail);
        return g_fail ? 1 : 0;
    }
    const bool onlyNew = args.contains(QStringLiteral("--new"));
    if (!onlyNew)
    {
        runSession(false);
        runSession(true);
    }
    runAbout();
    runNewModes();
    runNewModesTx();
    runDecodeOnSend();
    runRcvdFromText();
    runLogToTabs();
    runMacroMigration();
    runSquelch();
    runSstvBoxes();
    runHellColours();
    runFtPanel();
    runWsjtxFiles();
    runFtBusyBand();
    runFtDataMode();
    runFtLogPresetsBins();
    runQsoPower();
    runAutoLog();
    runSoundAlerts();
    runSstvRedecode();
    runWwv();
    runMemories();
    runRsidSideband();
    runMemoriesOldDefaults();
    runPskReporterAndFreqBox();
    runGridTracker();
    runUploads();
    const int screens = args.indexOf(QStringLiteral("--screens"));
    if (screens >= 0)
        renderScreens(args.value(screens + 1, QStringLiteral(".")));
    std::printf(g_fail ? "\nFAILED: %d\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
