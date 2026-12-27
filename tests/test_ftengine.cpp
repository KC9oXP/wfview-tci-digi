// FT8 / FT4 engine test, in real time against WSJT-X's own library (FtxLibrary):
//  1. FT8 receive: a station made with the library's encoder is played as receive
//     audio in step with the clock (plus noise) and must be decoded in its slot.
//  2. A whole FT4 QSO with Auto Seq: we call CQ, a simulated W1AW answers with its
//     grid, gets our report, sends R-05; we send RR73, the QSO is offered for
//     logging and Enable Tx goes off. Every transmission is captured as the TCI
//     server would take it and decoded again with the library.
// Needs libftx.so / ftx.dll next to the test (engine/wsjtx/build-ftx.sh). Takes ~1.5 min.
#include "AppPaths.h"
#include "FtEngine.h"
#include "FtxLibrary.h"
#include "audioresampler.h"
#include "fttxsource.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

static int g_fail = 0;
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

static constexpr double kFs = 48000.0;

// Receive audio in step with the clock: scheduled signals plus noise.
struct Air
{
    struct Sig
    {
        qint64 startMs; // UTC ms of the first sample
        std::vector<float> wave;
    };
    std::vector<Sig> sigs;
    std::mt19937 rng {7};
    std::normal_distribution<float> noise {0.0f, 0.03f};
    qint64 nextSample = -1; // in samples since epoch at kFs (as a double count)
    double t0ms = 0.0;
    qint64 n = 0;

    QVector<float> take(qint64 nowMs)
    {
        if (nextSample < 0)
        {
            t0ms = double(nowMs);
            n = 0;
            nextSample = 0;
        }
        const qint64 want = qint64((double(nowMs) - t0ms) * kFs / 1000.0);
        QVector<float> out;
        for (; n < want; ++n)
        {
            const double tms = t0ms + double(n) * 1000.0 / kFs;
            float v = noise(rng);
            for (const Sig &s : sigs)
            {
                const double k = (tms - double(s.startMs)) * kFs / 1000.0;
                if (k >= 0.0 && k < double(s.wave.size()))
                    v += s.wave[size_t(k)];
            }
            out.push_back(v);
        }
        return out;
    }
};

static std::vector<float> makeWave(int mode, const char *msg, double hz, double amp)
{
    // The transmit copy: the engine's decoder thread uses the other one meanwhile.
    FtxLibrary &lib = FtxLibrary::txInstance();
    char sent[40] = {0};
    int tones[110] = {0};
    if (lib.encode(mode, msg, sent, tones) <= 0)
        return {};
    std::vector<float> w(size_t(kFs * 13.0));
    const int n = lib.wave(mode, tones, float(kFs), float(hz), w.data(), int(w.size()));
    w.resize(size_t(std::max(0, n)));
    for (float &v : w)
        v *= float(amp);
    return w;
}

// Decodes 48 kHz audio starting at a slot start with the library (only while the engine is idle).
static QStringList decodeCaptured(int mode, const std::vector<float> &audio48)
{
    AudioResampler rs;
    rs.setRates(kFs, 12000.0);
    std::vector<float> a12;
    rs.process(audio48.data(), audio48.size(), a12);
    const size_t n = mode == 4 ? 72576 : 180000;
    std::vector<std::int16_t> iw(n, 0);
    for (size_t k = 0; k < n && k < a12.size(); ++k)
        iw[k] = std::int16_t(std::lround(std::clamp(a12[k] * 20000.0f, -32767.0f, 32767.0f)));
    QStringList out;
    auto cb = [](void *u, int, float, float, const char *m, int, float)
    { static_cast<QStringList *>(u)->push_back(QString::fromLatin1(m).trimmed()); };
    FtxLibrary &lib = FtxLibrary::instance();
    if (mode == 4)
        lib.ft4Decode(iw.data(), 200, 4000, 1500, 3, 0, 0, 0, "W1AW", "", cb, &out);
    else
        for (int z : {41, 47, 50})
            lib.ft8Decode(iw.data(), 120000, z, 200, 4000, 1500, 1500, 3, 0, 1, 0, 0, "W1AW", "", "", cb, &out);
    out.removeDuplicates();
    return out;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    AppPaths::setBase(tmp.path());
    std::printf("Library\n");
    CHECK(FtxLibrary::instance().load());
    CHECK(FtxLibrary::txInstance().load());
    CHECK(FtxLibrary::txInstance().path() != FtxLibrary::instance().path());
    if (!FtxLibrary::instance().loaded())
    {
        std::printf("  %s\n", qPrintable(FtxLibrary::instance().error()));
        return 1;
    }

    QSettings settings(tmp.filePath(QStringLiteral("t.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("Station/MyCall"), QStringLiteral("KC9OXP"));
    settings.setValue(QStringLiteral("Station/MyGrid"), QStringLiteral("EN71ar"));
    FtEngine e;
    e.loadSettings(&settings);
    CHECK(waitFor([&] { return e.libraryChecked(); }, 10000) && e.libraryReady());
    CHECK(e.txText(6) == QStringLiteral("CQ KC9OXP EN71"));
    CHECK(e.checkMessage(QStringLiteral("cq kc9oxp en71")) == QStringLiteral("CQ KC9OXP EN71"));
    CHECK(e.checkMessage(QStringLiteral("THIS IS FAR TOO LONG FOR FREE TEXT"))
          != QStringLiteral("THIS IS FAR TOO LONG FOR FREE TEXT"));
    e.setConnected(true, true);
    e.setRadio(14074000, QStringLiteral("DIGU"), false);
    // The "radio" follows our PTT a moment later.
    QObject::connect(&e,
                     &ModemEngine::transmitRequested,
                     [&e](bool on) { QTimer::singleShot(60, &e, [&e, on]() { e.setRadioTransmitting(on); }); });

    Air air;
    QTimer feed;
    feed.setInterval(20);
    QObject::connect(&feed,
                     &QTimer::timeout,
                     [&]()
                     {
                         const QVector<float> a = air.take(QDateTime::currentMSecsSinceEpoch());
                         if (!a.isEmpty())
                             e.pushAudio(a, float(kFs));
                     });
    // The TCI server's TX callback: render at the real pace and keep it with its time.
    std::vector<float> txAudio;
    qint64 txT0 = 0, txN = 0;
    QTimer txPull;
    txPull.setInterval(20);
    QObject::connect(&txPull,
                     &QTimer::timeout,
                     [&]()
                     {
                         const qint64 now = QDateTime::currentMSecsSinceEpoch();
                         if (txT0 == 0)
                             txT0 = now;
                         const qint64 want = qint64(double(now - txT0) * kFs / 1000.0);
                         if (want <= txN)
                             return;
                         std::vector<float> buf(size_t(want - txN));
                         e.txSource()->render(buf.data(), buf.size(), 1, float(kFs));
                         txAudio.insert(txAudio.end(), buf.begin(), buf.end());
                         txN = want;
                     });
    feed.start();
    txPull.start();

    QVector<FtDecode> got;
    double firstAt = -1.0; // seconds into its period when the first decode of a period reached the tab
    QObject::connect(&e,
                     &FtEngine::decoded,
                     [&got, &firstAt](qint64 slot, int, const QVector<FtDecode> &d)
                     {
                         if (got.isEmpty())
                             firstAt = double(QDateTime::currentMSecsSinceEpoch() - slot) / 1000.0;
                         got += d;
                     });

    // ---- 1. FT8 receive
    std::printf("FT8 receive\n");
    e.setMode(ftx::Mode::FT8);
    e.setDecoding(true);
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 slot = ftx::slotStart(ftx::Mode::FT8, now) + 15000; // the next full slot
        air.sigs.push_back({slot + 500, makeWave(8, "CQ W1AW FN31", 1200.0, 0.2)});
        air.sigs.push_back({slot + 700, makeWave(8, "K1ABC W9XYZ R-12", 2100.0, 0.05)});
        CHECK(waitFor([&] { return got.size() >= 2; }, 35000));
        bool cq = false, other = false;
        for (const FtDecode &d : got)
        {
            std::printf("    %d %+.1f %4.0f %s\n", d.snr, d.dt, d.freq, qPrintable(d.msg));
            if (d.msg == QStringLiteral("CQ W1AW FN31") && std::fabs(d.freq - 1200.0) < 5.0 && std::fabs(d.dt) < 0.3
                && d.slotMs == slot)
                cq = true;
            if (d.msg == QStringLiteral("K1ABC W9XYZ R-12") && std::fabs(d.dt - 0.2) < 0.3)
                other = true;
        }
        CHECK(cq);
        CHECK(other);
        // Shown as soon as the first (11.8 s) pass finds them, not after the whole period's passes.
        std::printf("    first decode shown %.2f s into the period\n", firstAt);
        CHECK(firstAt > 11.8 && firstAt < 14.0);
        air.sigs.clear();
    }

    // ---- 1b. The average DT, matching a station, setting the PC clock
    std::printf("DT average and time shift\n");
    {
        got.clear();
        const char *calls[] = {"CQ K1AA FN42", "CQ K2BB FN30", "CQ K3CC FM19", "CQ K4DD EM73", "CQ K5EE EM12"};
        const auto playSlot = [&](ftx::Mode m, double lateMs, bool odd)
        {
            const int mode = m == ftx::Mode::FT4 ? 4 : 8;
            const qint64 slot = ftx::slotStart(m, QDateTime::currentMSecsSinceEpoch()) + ftx::periodMs(m); // PC clock
            const double at = double(slot) + 1000.0 * ftx::info(m).txDelaySec + lateMs;
            for (int i = 0; i < 5; ++i)
                air.sigs.push_back({qint64(at) + (i - 2) * 20, makeWave(mode, calls[i], 600.0 + 300.0 * i, 0.08)});
            if (odd)
                air.sigs.push_back({qint64(at) + 1400, makeWave(mode, "CQ W7LATE DM33", 2400.0, 0.08)});
        };
        e.setLive(false); // clears what part 1 left
        e.setLive(true);
        playSlot(ftx::Mode::FT8, 300.0, true);
        CHECK(waitFor([&] { return got.size() >= 6; }, 35000));
        waitFor([] { return false; }, 1500);
        FtEngine::ClockCheck c = e.clockCheck();
        std::printf(
            "    FT8, all 0.30 s late: average %+.3f, %d used, %d left out\n", c.dt.average, c.dt.used, c.dt.ignored);
        CHECK(c.dt.used == 5 && c.dt.ignored == 1 && std::fabs(c.dt.average - 0.30) < 0.06);
        e.setAudioDelayMs(250.0);
        CHECK(std::fabs(e.clockCheck().errorSec - 0.05) < 0.06);
        e.setAudioDelayMs(0.0);

        // Match the far-off one: it is then on time here, and so are we for it.
        FtDecode late;
        for (const FtDecode &d : got)
            if (d.msg.contains(QStringLiteral("W7LATE")))
                late = d;
        CHECK(late.dt > 1.5);
        CHECK(e.matchStation(late));
        std::printf("    W7LATE at DT %+.2f: shift %d ms\n", late.dt, e.timeShiftMs());
        CHECK(std::abs(e.timeShiftMs() + 1700) < 80 && e.timeShiftCall() == QStringLiteral("W7LATE"));
        CHECK(std::abs(e.nowMs() - QDateTime::currentMSecsSinceEpoch() - e.timeShiftMs()) < 20);
        air.sigs.clear();
        got.clear();
        playSlot(ftx::Mode::FT8, 300.0, true);
        CHECK(waitFor([&] { return got.size() >= 6; }, 40000));
        for (const FtDecode &d : got)
            if (d.msg.contains(QStringLiteral("W7LATE")))
            {
                std::printf("    shifted: W7LATE at DT %+.2f, by the PC clock %+.2f\n", d.dt, d.pcDt());
                CHECK(std::fabs(d.dt) < 0.1 && std::fabs(d.pcDt() - 1.7) < 0.1);
            }
        waitFor([] { return false; }, 1500);
        CHECK(std::fabs(e.clockCheck().dt.average - 0.30) < 0.06); // the shift does not bend the average

        // The transmission starts by the shifted time too.
        qint64 txSlot = 0;
        const auto con
            = QObject::connect(&e, &FtEngine::txStarted, [&](qint64 s, double, const QString &) { txSlot = s; });
        e.setTxFirst(!ftx::isFirstSlot(ftx::Mode::FT8, ftx::slotStart(ftx::Mode::FT8, e.nowMs())));
        e.callCq();
        e.setTxEnabled(true);
        CHECK(waitFor([&] { return txSlot != 0; }, 20000));
        const qint64 startedAt = QDateTime::currentMSecsSinceEpoch();
        CHECK(!e.matchStation(late)); // not while transmitting
        CHECK(waitFor([&] { return !e.transmitting(); }, 20000));
        e.setTxEnabled(false);
        QObject::disconnect(con);
        // First sample above silence after the slot start, by the PC clock.
        double onAir = 0.0;
        for (qint64 k = std::max<qint64>(0, qint64(double(txSlot - 3000 - txT0) * kFs / 1000.0));
             k < qint64(txAudio.size());
             ++k)
            if (std::fabs(txAudio[size_t(k)]) > 0.02f)
            {
                onAir = double(txT0) + double(k) * 1000.0 / kFs - double(txSlot);
                break;
            }
        std::printf("    Tx keyed %.2f s, signal %.2f s after the nominal period start\n",
                    double(startedAt - txSlot) / 1000.0,
                    onAir / 1000.0);
        CHECK(std::fabs(onAir - 500.0 + e.timeShiftMs()) < 200.0); // the capture is only as fine as its blocks
        e.clearTimeShift();
        CHECK(e.timeShiftMs() == 0);

        // Setting the PC clock: the opposite of the error; the average starts again.
        qint64 asked = 0;
        e.clockSetter = [&asked](qint64 ms, QString *)
        {
            asked = ms;
            return true;
        };
        CHECK(e.setPcClockFromAverage());
        std::printf("    PC clock asked to move %lld ms\n", static_cast<long long>(asked));
        CHECK(std::llabs(asked + 300) < 60);
        CHECK(e.clockCheck().dt.used == 0 && !e.setPcClockFromAverage());

        // FT4: stations exactly on time must read no clock error.
        e.setMode(ftx::Mode::FT4);
        air.sigs.clear();
        got.clear();
        playSlot(ftx::Mode::FT4, 0.0, false);
        waitFor([&] { return got.size() >= 5; }, 20000);
        waitFor([] { return false; }, 1000);
        c = e.clockCheck();
        std::printf("    FT4, on time: average %+.3f, clock error %+.3f\n", c.dt.average, c.errorSec);
        CHECK(c.dt.used == 5 && std::fabs(c.errorSec) < 0.04);
        air.sigs.clear();
        e.callCq();
    }

    // ---- 2. FT4 QSO, we call CQ
    std::printf("FT4 QSO with Auto Seq\n");
    e.setMode(ftx::Mode::FT4);
    e.setAutoSeq(true);
    e.setTxHz(1500);
    e.setRxHz(1500);
    QStringList sent;
    QList<qint64> sentSlots;
    QObject::connect(&e,
                     &FtEngine::txStarted,
                     [&](qint64 slot, double, const QString &t)
                     {
                         sent << t;
                         sentSlots << slot;
                         // W1AW answers in the next slot, 600 Hz up, as a real station would.
                         const qint64 reply = slot + 7500 + 300;
                         if (t == QStringLiteral("CQ KC9OXP EN71"))
                             air.sigs.push_back({reply, makeWave(4, "KC9OXP W1AW FN31", 2100.0, 0.15)});
                         else if (t.startsWith(QStringLiteral("W1AW KC9OXP -"))
                                  || t.startsWith(QStringLiteral("W1AW KC9OXP +")))
                             air.sigs.push_back({reply, makeWave(4, "KC9OXP W1AW R-05", 2100.0, 0.15)});
                         else if (t == QStringLiteral("W1AW KC9OXP RR73"))
                             air.sigs.push_back({reply, makeWave(4, "KC9OXP W1AW 73", 2100.0, 0.15)});
                     });
    QString logCall, logSent, logRcvd, logMode;
    QObject::connect(&e,
                     &FtEngine::logRequested,
                     [&](const QString &call,
                         const QString &,
                         const QString &s,
                         const QString &r,
                         const QDateTime &,
                         const QString &mode,
                         bool)
                     {
                         logCall = call;
                         logSent = s;
                         logRcvd = r;
                         logMode = mode;
                     });
    got.clear();
    // Start in the next period, not part-way through this one (a late start is cut off).
    e.setTxFirst(
        !ftx::isFirstSlot(ftx::Mode::FT4, ftx::slotStart(ftx::Mode::FT4, QDateTime::currentMSecsSinceEpoch())));
    e.callCq();
    e.setTxEnabled(true);
    CHECK(waitFor([&] { return !logCall.isEmpty() && !e.transmitting() && !e.txEnabled(); }, 75000));
    for (const QString &t : sent)
        std::printf("    sent: %s\n", qPrintable(t));
    CHECK(sent.size() >= 3);
    CHECK(sent.value(0) == QStringLiteral("CQ KC9OXP EN71"));
    CHECK(sent.value(1).startsWith(QStringLiteral("W1AW KC9OXP ")) && sent.value(1).size() == 15);
    CHECK(sent.value(2) == QStringLiteral("W1AW KC9OXP RR73"));
    CHECK(logCall == QStringLiteral("W1AW") && logRcvd == QStringLiteral("-05") && logMode == QStringLiteral("FT4"));
    CHECK(logSent == sent.value(1).section(QLatin1Char(' '), 2));
    CHECK(e.nextTx() == 6);
    CHECK(!e.txEnabled());
    CHECK(e.dxGrid() == QStringLiteral("FN31"));
    CHECK(std::fabs(e.rxHz() - 2100.0) < 5.0); // Rx moved to the station (Tx held at 1500)
    // Slots alternate: ours, theirs, ours ...
    CHECK(sentSlots.size() >= 3 && sentSlots.value(1) - sentSlots.value(0) == 15000
          && sentSlots.value(2) - sentSlots.value(1) == 15000);

    CHECK(e.txText(4) == QStringLiteral("W1AW KC9OXP RR73"));

    // ---- 3. Auto answer: Enable Tx off, a station calls us -> we answer on our own
    std::printf("Auto answer\n");
    CHECK(!e.txEnabled());
    e.setAutoAnswer(true);
    {
        const int before = sent.size();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 slot = ftx::slotStart(ftx::Mode::FT4, now) + 7500;
        // A closing 73 to us must not start anything; a fresh call must.
        air.sigs.push_back({slot + 300, makeWave(4, "KC9OXP W1AW 73", 2100.0, 0.15)});
        air.sigs.push_back({slot + 300, makeWave(4, "KC9OXP K7XYZ DN31", 1800.0, 0.15)});
        CHECK(waitFor([&] { return sent.size() > before && !e.transmitting(); }, 40000));
        e.setTxEnabled(false);
        e.setAutoAnswer(false);
        std::printf("    sent: %s\n", qPrintable(sent.value(before)));
        CHECK(sent.value(before).startsWith(QStringLiteral("K7XYZ KC9OXP ")));
        CHECK(e.dxCall() == QStringLiteral("K7XYZ"));
        CHECK(std::fabs(e.rxHz() - 1800.0) < 5.0);
        air.sigs.clear();
    }

    // ---- decode what we transmitted (engine idle first: the library is single-threaded)
    std::printf("Our transmissions decoded again\n");
    waitFor([] { return false; }, 1500); // the last transmission's slot fully captured
    feed.stop();
    txPull.stop();
    e.setDecoding(false);
    waitFor([] { return false; }, 1500);
    int matched = 0;
    for (int i = 0; i < sent.size(); ++i)
    {
        const qint64 first = qint64(double(sentSlots[i] - txT0) * kFs / 1000.0);
        if (first < 0 || first + qint64(kFs * 6.3) > qint64(txAudio.size()))
            continue;
        std::vector<float> slotAudio(txAudio.begin() + first, txAudio.begin() + first + qint64(kFs * 6.3));
        const QStringList d = decodeCaptured(4, slotAudio);
        std::printf("    slot %d: %s\n", i, qPrintable(d.join(QStringLiteral(" | "))));
        if (d.contains(sent[i]))
            ++matched;
    }
    CHECK(matched == sent.size());

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
