#include "FtEngine.h"

#include "AppPaths.h"
#include "AsyncAppend.h"
#include "ClockSet.h"
#include "FtxLibrary.h"
#include "RadioModes.h"
#include "fttxsource.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QTextStream>
#include <QThread>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <functional>

namespace
{
constexpr double kWaveRate = 48000.0; // TX waveform rate (resampled to the server's rate when played)
constexpr double kLatencySec = 0.35; // a decode pass is asked for this long after its audio ends
constexpr double kWaitForAudioSec = 2.0; // the worker waits this long for late audio
constexpr double kQrmHz = 100.0; // the halt rule: a station working someone this near our TX frequency

// FT8 passes as in WSJT-X: (nzhsym, seconds of audio) - 41, 47 and 50 half-symbols of 3456 samples.
struct PassAt
{
    int nzhsym;
    double audioSec;
};
const PassAt kFt8Passes[] = {{41, 41 * 3456 / 12000.0}, {47, 47 * 3456 / 12000.0}, {50, 50 * 3456 / 12000.0}};
const PassAt kFt4Pass = {50, 72576 / 12000.0};

QString allTxtPath()
{
    return QDir(AppPaths::logs()).filePath(QStringLiteral("ft-all.txt"));
}
QString utcHms(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::utc()).toString(QStringLiteral("HHmmss"));
}

struct Collect
{
    QVector<FtDecode> *out;
    qint64 slotMs;
    int mode;
    int shiftMs;
    std::function<void(const FtDecode &)> now; // each decode as soon as the decoder finds it
};
void collect(void *user, int snr, float dt, float freq, const char *msg, int nap, float qual)
{
    auto *c = static_cast<Collect *>(user);
    FtDecode d;
    d.slotMs = c->slotMs;
    d.mode = c->mode;
    d.shiftMs = c->shiftMs;
    d.snr = snr;
    d.dt = dt;
    d.freq = freq;
    d.msg = QString::fromLatin1(msg).trimmed();
    d.ap = nap;
    d.qual = qual;
    if (d.msg.isEmpty())
        return;
    c->out->push_back(d);
    if (c->now)
        c->now(d);
}
} // namespace

// ---------------------------------------------------------------------------
// Worker
// ---------------------------------------------------------------------------

void FtWorker::reset()
{
    m_ring.clear();
    m_count = 0;
    m_t0.clear();
    m_lastArrival = 0.0;
    m_fs = 0.0;
}

void FtWorker::pushAudio(QVector<float> mono, float sampleRate, double arrivalMs)
{
    if (mono.isEmpty() || sampleRate <= 0.0f)
        return;
    const size_t ringSize = size_t(kHistorySec * kRate);
    if (double(sampleRate) != m_fs || (m_lastArrival > 0.0 && arrivalMs - m_lastArrival > 2000.0))
    {
        reset();
        m_fs = sampleRate;
        m_rs.setRates(m_fs, kRate);
        m_rs.reset();
    }
    if (m_ring.size() != ringSize)
        m_ring.assign(ringSize, 0.0f);
    m_lastArrival = arrivalMs;
    std::vector<float> out;
    m_rs.process(mono.constData(), size_t(mono.size()), out);
    for (float v : out)
        m_ring[size_t(m_count++ % qint64(ringSize))] = v;
    // Sample 0's time: the earliest arrival over the last 30 s (least delayed by the network).
    const double est = arrivalMs - double(m_count) * 1000.0 / kRate;
    m_t0.emplace_back(arrivalMs, est);
    while (!m_t0.empty() && arrivalMs - m_t0.front().first > 30000.0)
        m_t0.pop_front();
}

double FtWorker::newestMs() const
{
    if (m_t0.empty() || m_count == 0)
        return 0.0;
    double t0 = m_t0.front().second;
    for (const auto &p : m_t0)
        t0 = std::min(t0, p.second);
    return t0 + double(m_count) * 1000.0 / kRate;
}

void FtWorker::loadLibrary()
{
    QElapsedTimer t;
    t.start();
    const bool ok = FtxLibrary::instance().load() && FtxLibrary::txInstance().load();
    if (ok && FtxLibrary::instance().setLive)
        FtxLibrary::instance().setLive(1); // WSJT-X's own time limits for the early passes
    emit libraryLoaded(ok, int(t.elapsed()));
}

void FtWorker::decode(FtJob job)
{
    FtxLibrary &lib = FtxLibrary::instance();
    FtPass p;
    p.slotMs = job.slotMs;
    p.mode = job.mode;
    p.nzhsym = job.nzhsym;
    p.final = job.mode == 1 || job.nzhsym >= 50;
    if (!lib.loaded())
    {
        p.error = lib.error();
        emit passDone(p);
        return;
    }
    const bool ft4 = job.mode == 1;
    const qint64 n = ft4 ? 72576 : 180000;
    const qint64 used = ft4 ? n : qint64(job.nzhsym) * 3456; // samples the pass looks at
    const double startMs = double(job.slotMs - job.shiftMs); // the slot start by the PC clock
    const double needMs = startMs + double(used) * 1000.0 / kRate;
    const double now = double(QDateTime::currentMSecsSinceEpoch());
    if (newestMs() < needMs && now < double(job.deadlineMs))
    {
        // The audio for this pass has not all arrived yet: try again shortly.
        QTimer::singleShot(40, this, [this, job]() { decode(job); });
        return;
    }
    // The early FT8 pass is only worth it while there is time before the next one (WSJT-X
    // stops it at 13.4 s); a late one would only hold up the final pass.
    if (!ft4 && job.nzhsym == 41 && now > startMs + 13200.0)
    {
        p.ok = true;
        p.skipped = true;
        emit passDone(p);
        return;
    }
    if (m_t0.empty() || m_ring.empty())
    {
        p.missingSec = double(used) / kRate;
        emit passDone(p);
        return;
    }
    double t0 = m_t0.front().second;
    for (const auto &q : m_t0)
        t0 = std::min(t0, q.second);
    const qint64 ringSize = qint64(m_ring.size());
    const qint64 first = qint64(std::llround((startMs - t0) * kRate / 1000.0));
    const qint64 oldest = std::max<qint64>(0, m_count - ringSize);
    std::vector<float> audio(size_t(n), 0.0f);
    qint64 missing = 0;
    float peak = 0.0f;
    for (qint64 k = 0; k < used; ++k)
    {
        const qint64 idx = first + k;
        if (idx < oldest || idx >= m_count)
            ++missing;
        else
        {
            const float v = m_ring[size_t(idx % ringSize)];
            audio[size_t(k)] = v;
            peak = std::max(peak, std::fabs(v));
        }
    }
    p.missingSec = double(missing) / kRate;
    if (missing > used / 2)
    {
        emit passDone(p);
        return;
    }
    // To 16 bits as a sound card gives them to WSJT-X, using the full range (no clipping).
    std::vector<std::int16_t> iwave(size_t(n), 0);
    const float gain = peak > 1e-9f ? 0.9f * 32767.0f / peak : 0.0f;
    for (qint64 k = 0; k < used; ++k)
        iwave[size_t(k)] = std::int16_t(std::lround(std::clamp(audio[size_t(k)] * gain, -32767.0f, 32767.0f)));

    QElapsedTimer timer;
    timer.start();
    // Each decode goes to the tab the moment the decoder finds it, as WSJT-X prints them, not
    // when the whole pass is done (a Deep pass on a busy band takes seconds).
    Collect c {&p.decodes,
               job.slotMs,
               job.mode,
               job.shiftMs,
               [this, &job](const FtDecode &d)
               {
                   FtPass one;
                   one.slotMs = job.slotMs;
                   one.mode = job.mode;
                   one.nzhsym = job.nzhsym;
                   one.final = false;
                   one.ok = true;
                   one.decodes.push_back(d);
                   emit passDone(one);
               }};
    const QByteArray my = job.myCall.isEmpty() ? QByteArray() : job.myCall;
    if (ft4)
        lib.ft4Decode(iwave.data(),
                      200,
                      5000,
                      job.nfqso,
                      job.depth,
                      job.qsoProgress,
                      0,
                      0,
                      my.constData(),
                      job.hisCall.constData(),
                      &collect,
                      &c);
    else
        lib.ft8Decode(iwave.data(),
                      ftx::hhmmss(job.slotMs),
                      job.nzhsym,
                      200,
                      5000,
                      job.nfqso,
                      job.nftx,
                      job.depth,
                      job.qsoProgress,
                      job.ap ? 1 : 0,
                      0,
                      0,
                      my.constData(),
                      job.hisCall.constData(),
                      job.hisGrid.constData(),
                      &collect,
                      &c);
    p.decodeSec = timer.elapsed() / 1000.0;
    p.ok = true;
    emit passDone(p);
}

// ---------------------------------------------------------------------------
// Engine
// ---------------------------------------------------------------------------

FtEngine::FtEngine(QObject *parent)
    : ModemEngine(QStringLiteral("FT"), std::make_shared<FtTxSource>(), parent)
{
    qRegisterMetaType<QVector<float>>("QVector<float>");
    qRegisterMetaType<FtJob>("FtJob");
    qRegisterMetaType<FtPass>("FtPass");
    qRegisterMetaType<FtDecode>("FtDecode");
    qRegisterMetaType<QVector<FtDecode>>("QVector<FtDecode>");
    m_carrierHz = 1500.0;

    m_thread = new QThread(this);
    m_thread->setObjectName(QStringLiteral("ftDecoder"));
    m_worker = new FtWorker();
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &FtWorker::passDone, this, &FtEngine::onPassDone);
    m_thread->setStackSize(16u * 1024u * 1024u); // WSJT-X's Fortran keeps large arrays on the stack
    m_thread->start(QThread::NormalPriority); // as WSJT-X's jt9: decodes must not wait for other work
    connect(m_worker,
            &FtWorker::libraryLoaded,
            this,
            [this](bool ok, int ms)
            {
                m_libChecked = true;
                m_libOk = ok;
                if (!ok)
                    m_slotState = libraryError().section(QLatin1Char('\n'), 0, 0);
                emit libraryStateChanged(ok, ms);
                emit slotChanged();
            });
    QMetaObject::invokeMethod(m_worker, "loadLibrary", Qt::QueuedConnection);

    connect(this, &ModemEngine::transmittingChanged, this, &FtEngine::onTransmitting);
    // My call is shared by all tabs: a new one here or elsewhere remakes the messages.
    connect(this,
            &ModemEngine::settingsChanged,
            this,
            [this]()
            {
                if (myCall().toStdString() != m_qso.myCall())
                    regenerate();
            });
    m_batchTimer.setSingleShot(true);
    m_batchTimer.setInterval(150);
    connect(&m_batchTimer, &QTimer::timeout, this, &FtEngine::flushBatch);
    m_tick.setInterval(50);
    connect(&m_tick, &QTimer::timeout, this, &FtEngine::tick);
    m_tick.start();
    m_slot = ftx::slotStart(m_mode, nowMs());
    m_slotState = tr("Waiting for the next slot");
}

FtEngine::~FtEngine()
{
    m_thread->quit();
    m_thread->wait();
}

bool FtEngine::libraryReady() const
{
    return m_libOk;
}

QString FtEngine::libraryError() const
{
    return FtxLibrary::instance().loaded() ? FtxLibrary::txInstance().error() : FtxLibrary::instance().error();
}

void FtEngine::loadSettings(QSettings *s)
{
    if (s)
    {
        s->beginGroup(QStringLiteral("FT"));
        m_mode = s->value(QStringLiteral("Mode"), QStringLiteral("FT8")).toString() == QLatin1String("FT4")
            ? ftx::Mode::FT4
            : ftx::Mode::FT8;
        m_rxHz = std::clamp(s->value(QStringLiteral("RxHz"), 1500.0).toDouble(), kFtMinHz, kFtMaxHz);
        m_carrierHz = std::clamp(s->value(QStringLiteral("TxHz"), 1500.0).toDouble(), kFtMinHz, kFtMaxHz);
        m_holdTx = s->value(QStringLiteral("HoldTxFreq"), true).toBool();
        m_autoAnswer = s->value(QStringLiteral("AutoAnswer"), false).toBool();
        m_setDataMode = s->value(QStringLiteral("SetDataMode"), true).toBool();
        m_txFirst = s->value(QStringLiteral("TxFirst"), false).toBool();
        m_autoSeq = s->value(QStringLiteral("AutoSeq"), true).toBool();
        m_depth = std::clamp(s->value(QStringLiteral("Depth"), 3).toInt(), 1, 3);
        m_ap = s->value(QStringLiteral("AP"), true).toBool();
        m_watchdogMin = std::clamp(s->value(QStringLiteral("WatchdogMin"), 6).toInt(), 1, 99);
        m_logMode = std::clamp(s->value(QStringLiteral("LogMode"), 0).toInt(), 0, 2);
        m_clearDx = s->value(QStringLiteral("ClearDxAfterLog"), false).toBool();
        m_dclickTx = s->value(QStringLiteral("DoubleClickTx"), true).toBool();
        m_qso.opt.rr73 = s->value(QStringLiteral("RR73"), true).toBool();
        m_qso.opt.skipTx1 = s->value(QStringLiteral("SkipTx1"), false).toBool();
        s->endGroup();
        m_grid = s->value(QStringLiteral("Station/MyGrid")).toString().trimmed();
    }
    m_txEnabled = false; // never on at start-up
    m_qso.setMyGrid(m_grid.toStdString());
    ModemEngine::loadSettings(s);
    m_qso.setMyCall(myCall().toStdString());
    m_qso.callCq();
    regenerate();
}

// ---- settings ---------------------------------------------------------------

void FtEngine::setMode(ftx::Mode m)
{
    if (m == m_mode)
        return;
    if (transmitting())
        abortTx();
    m_mode = m;
    save("Mode", QString::fromLatin1(ftx::info(m).name));
    reloadTxLevel();
    m_seen.clear();
    m_dtAverage.clear(); // FT8 and FT4 count DT from different points
    m_slot = ftx::slotStart(m_mode, nowMs());
    m_slotRx = false; // the slot already under way was not recorded in this mode
    m_txThisSlot = true;
    m_passesAsked = 99;
    m_slotState = tr("%1: decoding starts with the next slot").arg(QLatin1String(ftx::info(m).name));
    emit settingsChanged();
    emit slotChanged();
}

void FtEngine::saveFreqs()
{
    save("RxHz", m_rxHz);
    save("TxHz", m_carrierHz);
}

void FtEngine::setRxHz(double hz)
{
    hz = std::clamp(std::round(hz), kFtMinHz, kFtMaxHz);
    if (std::fabs(hz - m_rxHz) < 0.5)
        return;
    m_rxHz = hz;
    saveFreqs();
    emit settingsChanged();
}

void FtEngine::setTxHz(double hz)
{
    hz = std::clamp(std::round(hz), kFtMinHz, kFtMaxHz);
    if (std::fabs(hz - m_carrierHz) < 0.5)
        return;
    m_carrierHz = hz; // not setCarrierHz(): that stops at 3000 Hz
    saveFreqs();
    emit settingsChanged();
}

void FtEngine::setHoldTxFreq(bool on)
{
    m_holdTx = on;
    save("HoldTxFreq", on);
    emit settingsChanged();
}

void FtEngine::setSetDataMode(bool on)
{
    m_setDataMode = on;
    save("SetDataMode", on);
}

void FtEngine::setAutoAnswer(bool on)
{
    m_autoAnswer = on;
    save("AutoAnswer", on);
}

void FtEngine::setTxFirst(bool on)
{
    if (on == m_txFirst)
        return;
    m_txFirst = on;
    save("TxFirst", on);
    emit settingsChanged();
    emit slotChanged();
}

void FtEngine::setAutoSeq(bool on)
{
    m_autoSeq = on;
    save("AutoSeq", on);
    emit settingsChanged();
}

void FtEngine::setDepth(int depth)
{
    m_depth = std::clamp(depth, 1, 3);
    save("Depth", m_depth);
    emit settingsChanged();
}

void FtEngine::setApDecoding(bool on)
{
    m_ap = on;
    save("AP", on);
    emit settingsChanged();
}

void FtEngine::setWatchdogMinutes(int min)
{
    m_watchdogMin = std::clamp(min, 1, 99);
    save("WatchdogMin", m_watchdogMin);
    emit settingsChanged();
}

void FtEngine::setLogMode(int mode)
{
    m_logMode = std::clamp(mode, 0, 2);
    save("LogMode", m_logMode);
    emit settingsChanged();
}

void FtEngine::setClearDxAfterLog(bool on)
{
    m_clearDx = on;
    save("ClearDxAfterLog", on);
    emit settingsChanged();
}

void FtEngine::setDoubleClickEnablesTx(bool on)
{
    m_dclickTx = on;
    save("DoubleClickTx", on);
    emit settingsChanged();
}

void FtEngine::setRr73(bool on)
{
    m_qso.opt.rr73 = on;
    save("RR73", on);
    regenerate();
    emit settingsChanged();
}

void FtEngine::setSkipTx1(bool on)
{
    m_qso.opt.skipTx1 = on;
    save("SkipTx1", on);
    emit settingsChanged();
}

void FtEngine::setGrid(const QString &grid)
{
    const QString g = grid.trimmed(); // kept as typed ("EN71ar", as WSJT-X writes it); 4 characters are sent
    if (g == m_grid)
        return;
    m_grid = g;
    m_qso.setMyGrid(g.toStdString());
    if (settings() && (g.isEmpty() || ftx::isGrid(g.toStdString())))
        settings()->setValue(QStringLiteral("Station/MyGrid"), g);
    regenerate();
    emit settingsChanged();
}

void FtEngine::applyConfig()
{
    txSource()->setLevel(float(txLevel()));
}

void FtEngine::onDecodingChanged(bool on)
{
    ModemEngine::onDecodingChanged(on);
    if (!on)
    {
        m_slotRx = false;
        m_slotState = tr("Monitor is off");
    }
    else
        m_slotState = tr("Decoding starts with the next slot");
    emit slotChanged();
}

// ---- messages ---------------------------------------------------------------

QString FtEngine::txText(int n) const
{
    if (n < 1 || n > 6)
        return QString();
    return m_txTexts[n - 1];
}

bool FtEngine::txCustom(int n) const
{
    return n >= 1 && n <= 6 && m_custom[n - 1];
}

void FtEngine::regenerate()
{
    m_qso.setMyCall(myCall().toStdString());
    for (int i = 0; i < 6; ++i)
        if (!m_custom[i])
            m_txTexts[i] = QString::fromStdString(m_qso.standard(i + 1));
    emit qsoChanged();
}

void FtEngine::generateStdMessages()
{
    for (bool &c : m_custom)
        c = false;
    regenerate();
}

void FtEngine::setTxText(int n, const QString &text)
{
    if (n < 1 || n > 6)
        return;
    const QString t = text.trimmed().toUpper();
    m_txTexts[n - 1] = t;
    m_custom[n - 1] = t != QString::fromStdString(m_qso.standard(n));
    emit qsoChanged();
}

void FtEngine::setDx(const QString &call, const QString &grid)
{
    m_qso.nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool newCall = !ftx::sameCall(call.toStdString(), m_qso.dxCall());
    m_qso.setDx(call.toStdString(), grid.toStdString());
    if (newCall)
    {
        for (bool &c : m_custom)
            c = false;
        m_qsoStart = QDateTime::currentDateTimeUtc();
        setCall(call.trimmed().toUpper());
    }
    regenerate();
}

void FtEngine::setReportSent(int snr)
{
    m_qso.setReportSent(snr);
    regenerate();
}

void FtEngine::setNextTx(int n)
{
    m_qso.setNext(n);
    m_watchStart = QDateTime::currentMSecsSinceEpoch(); // the user is there
    emit qsoChanged();
}

void FtEngine::sendNow(int n)
{
    setNextTx(n);
    if (!m_txEnabled)
        setTxEnabled(true);
    swapIfStillStarting();
}

void FtEngine::callCq()
{
    m_qso.callCq();
    m_watchStart = QDateTime::currentMSecsSinceEpoch();
    emit qsoChanged();
}

void FtEngine::clearDx()
{
    m_qso.clearDx();
    for (bool &c : m_custom)
        c = false;
    setCall(QString());
    regenerate();
}

QString FtEngine::checkMessage(const QString &text, QString *why) const
{
    FtxLibrary &lib = FtxLibrary::txInstance();
    if (!lib.loaded())
    {
        if (why)
            *why = lib.error();
        return QString();
    }
    const QByteArray b = text.trimmed().toUpper().toLatin1();
    if (b.isEmpty())
    {
        if (why)
            *why = tr("The message is empty.");
        return QString();
    }
    char sent[40] = {0};
    int tones[110] = {0};
    const int nt = lib.encode(m_mode == ftx::Mode::FT4 ? 4 : 8, b.constData(), sent, tones);
    if (nt <= 0)
    {
        if (why)
            *why
                = tr("\"%1\" cannot be sent in %2.").arg(QString::fromLatin1(b), QLatin1String(ftx::info(m_mode).name));
        return QString();
    }
    return QString::fromLatin1(sent).trimmed();
}

bool FtEngine::makeWave(const QString &text, std::vector<float> &wave, QString *sent, QString *why) const
{
    FtxLibrary &lib = FtxLibrary::txInstance();
    if (!lib.loaded())
    {
        if (why)
            *why = lib.error();
        return false;
    }
    const int m = m_mode == ftx::Mode::FT4 ? 4 : 8;
    const QByteArray b = text.trimmed().toUpper().toLatin1();
    char s[40] = {0};
    int tones[110] = {0};
    if (b.isEmpty() || lib.encode(m, b.constData(), s, tones) <= 0)
    {
        if (why)
            *why = tr("\"%1\" cannot be sent in %2.").arg(text, QLatin1String(ftx::info(m_mode).name));
        return false;
    }
    if (sent)
        *sent = QString::fromLatin1(s).trimmed();
    const int maxn = int(kWaveRate * 13.0);
    wave.assign(size_t(maxn), 0.0f);
    const int nw = lib.wave(m, tones, float(kWaveRate), float(m_carrierHz), wave.data(), maxn);
    if (nw <= 0)
    {
        if (why)
            *why = tr("The waveform could not be made.");
        return false;
    }
    wave.resize(size_t(nw));
    return true;
}

// ---- transmit ---------------------------------------------------------------

void FtEngine::setTxEnabled(bool on)
{
    if (on == m_txEnabled)
        return;
    m_txEnabled = on;
    if (on)
    {
        m_watchStart = QDateTime::currentMSecsSinceEpoch();
        m_watchText.clear();
    }
    // Off lets a transmission under way finish, as WSJT-X does (Halt Tx stops it).
    emit txEnabledChanged(on);
    emit slotChanged();
}

void FtEngine::haltTx()
{
    setTxEnabled(false);
    if (transmitting())
        abortTx();
}

double FtEngine::txProgress() const
{
    return std::static_pointer_cast<FtTxSource>(txSource())->progress();
}

void FtEngine::startSlotTx()
{
    m_qso.nowMs = QDateTime::currentMSecsSinceEpoch();
    m_txThisSlot = true;
    if (!ready() || !canTransmit())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int n = m_qso.nextTx();
    const QString text = txText(n);
    if (text.isEmpty())
    {
        m_slotState = n == 6 ? tr("Not sent: enter your call (My call) first")
                             : tr("Not sent: Tx%1 is empty (enter the DX call)").arg(n);
        setStatus(m_slotState);
        emit slotChanged();
        return;
    }
    // Tx watchdog (WSJT-X): the same message for too long with no one at the controls.
    if (text != m_watchText)
    {
        m_watchText = text;
        m_watchStart = now;
    }
    else if (now - m_watchStart > qint64(m_watchdogMin) * 60000)
    {
        setTxEnabled(false);
        const QString why
            = tr("Tx watchdog: \"%1\" was sent for %2 minutes; Enable Tx turned off.").arg(text).arg(m_watchdogMin);
        m_slotState = why;
        setStatus(why);
        emit halted(why);
        emit slotChanged();
        return;
    }
    std::vector<float> wave;
    QString sent, why;
    if (!makeWave(text, wave, &sent, &why))
    {
        m_slotState = tr("Not sent: %1").arg(why);
        setStatus(m_slotState);
        emit slotChanged();
        return;
    }
    std::static_pointer_cast<FtTxSource>(txSource())
        ->setMessage(std::move(wave), kWaveRate, m_slot - m_shiftMs, ftx::info(m_mode).txDelaySec);
    startTx();
    if (!transmitting())
    {
        m_slotState = tr("Not sent: %1").arg(status());
        emit slotChanged();
        return;
    }
    finishTx(); // released when the message is out
    m_txSlot = m_slot;
    m_txN = n;
    m_txSent = sent;
    m_lastTx = sent;
    m_slotRx = false; // our own transmission: nothing to decode in this slot
    if (!m_qsoStart.isValid() && !m_qso.dxCall().empty())
        m_qsoStart = QDateTime::currentDateTimeUtc();
    m_slotState = tr("Transmitting Tx%1: %2").arg(n).arg(sent);
    setStatus(m_slotState);
    emit txStarted(m_slot, m_carrierHz, sent);
    emit logLine(tr("[%1] %2 Tx %3 Hz  %4\n")
                     .arg(QLatin1String(ftx::info(m_mode).name), utcHms(m_slot))
                     .arg(qRound(m_carrierHz))
                     .arg(sent));
    appendAllTxtTx(sent);
    // WSJT-X: the first 73 / RR73 of a QSO logs it, and with Auto Seq turns Enable Tx off
    // (this transmission still goes out) with CQ as the next message.
    if (m_qso.txStarting(n, sent.toStdString()) && m_qso.progress() != ftx::Calling)
    {
        requestLog();
        if (m_autoSeq)
        {
            setTxEnabled(false);
            m_qso.callCq();
        }
    }
    emit qsoChanged();
    emit slotChanged();
}

void FtEngine::swapIfStillStarting()
{
    // A new next message while our transmission is just starting (a late decode, a Now button):
    // send the new one instead, from where the clock is - as WSJT-X does.
    if (!transmitting() || m_txSlot != m_slot)
        return;
    const double into = secondsIntoSlot() - ftx::info(m_mode).txDelaySec;
    if (into > ftx::info(m_mode).swapSec)
        return;
    const int n = m_qso.nextTx();
    const QString text = txText(n);
    if (text.isEmpty() || n == m_txN)
        return;
    std::vector<float> wave;
    QString sent, why;
    if (!makeWave(text, wave, &sent, &why))
        return;
    std::static_pointer_cast<FtTxSource>(txSource())
        ->setMessage(std::move(wave), kWaveRate, m_slot - m_shiftMs, ftx::info(m_mode).txDelaySec);
    m_txN = n;
    m_txSent = sent;
    m_lastTx = sent;
    m_slotState = tr("Transmitting Tx%1: %2").arg(n).arg(sent);
    setStatus(m_slotState);
    emit txStarted(m_slot, m_carrierHz, sent);
    emit logLine(tr("[%1] %2 Tx %3 Hz  %4 (changed)\n")
                     .arg(QLatin1String(ftx::info(m_mode).name), utcHms(m_slot))
                     .arg(qRound(m_carrierHz))
                     .arg(sent));
    appendAllTxtTx(sent);
    if (m_qso.txStarting(n, sent.toStdString()) && m_qso.progress() != ftx::Calling)
    {
        requestLog();
        if (m_autoSeq)
        {
            setTxEnabled(false);
            m_qso.callCq();
        }
    }
    emit qsoChanged();
    emit slotChanged();
}

void FtEngine::onTransmitting(bool on)
{
    if (on)
        m_slotRx = false;
    emit slotChanged();
}

void FtEngine::requestLog()
{
    if (m_qso.dxCall().empty() || m_qso.loggedThisQso())
        return;
    m_qso.markLogged();
    if (m_logMode == 2)
        return;
    emitLogRequested(m_logMode == 0);
}

bool FtEngine::qsoDetails(const QString &call, QString &grid, QString &sent, QString &rcvd, QDateTime &start) const
{
    const std::string c = call.trimmed().toUpper().toStdString();
    const bool current = !c.empty() && ftx::sameCall(c, m_qso.dxCall());
    const ftx::Qso::Station *s = m_qso.station(c);
    if (!s || (!s->hasSent && s->rptRcvd.empty()))
        return false;
    grid = QString::fromStdString(current && !m_qso.dxGrid().empty() ? m_qso.dxGrid() : m_qso.knownGrid(c));
    // The report that was really sent, not one set afterwards.
    sent = s->hasSent || current
        ? QString::fromStdString(ftx::formatReport(s->hasSent ? s->rptSent : m_qso.reportSent()))
        : QString();
    rcvd = QString::fromStdString(s->rptRcvd);
    if (rcvd.startsWith(QLatin1Char('R')))
        rcvd.remove(0, 1);
    start = s->startMs > 0 ? QDateTime::fromMSecsSinceEpoch(s->startMs, QTimeZone::utc())
                           : QDateTime::currentDateTimeUtc();
    return true;
}

void FtEngine::emitLogRequested(bool prompt)
{
    const QString call = QString::fromStdString(m_qso.dxCall());
    QString grid = QString::fromStdString(m_qso.dxGrid());
    QString sent = QString::fromStdString(ftx::formatReport(m_qso.reportSent()));
    QString rcvd = QString::fromStdString(m_qso.reportRcvd());
    if (rcvd.startsWith(QLatin1Char('R')))
        rcvd.remove(0, 1);
    QDateTime start = m_qsoStart.isValid() ? m_qsoStart : QDateTime::currentDateTimeUtc();
    QString g, s, r;
    QDateTime t;
    if (qsoDetails(call, g, s, r, t))
    {
        if (grid.isEmpty())
            grid = g;
        if (!s.isEmpty())
            sent = s;
        start = t;
    }
    emit logRequested(call, grid, sent, rcvd, start, QString::fromLatin1(ftx::info(m_mode).name), prompt);
}

void FtEngine::logQsoNow()
{
    if (m_qso.dxCall().empty())
    {
        setStatus(tr("Enter the DX call first."));
        return;
    }
    m_qso.markLogged();
    emitLogRequested(true);
}

void FtEngine::loggedByHand(const QString &call)
{
    m_lastWorked = call;
    m_lastWorkedMs = QDateTime::currentMSecsSinceEpoch();
    if (ftx::sameCall(call.toStdString(), m_qso.dxCall()))
        m_qso.markLogged();
}

void FtEngine::qsoLogged(const QString &call, bool logged)
{
    if (logged)
    {
        m_lastWorked = call;
        m_lastWorkedMs = QDateTime::currentMSecsSinceEpoch();
    }
    if (!ftx::sameCall(call.toStdString(), m_qso.dxCall()) || !m_qso.loggedThisQso())
        return; // the next QSO has begun while the question was open: leave it alone
    if (m_clearDx)
        clearDx();
    m_qsoStart = QDateTime();
}

// ---- answering a decode -------------------------------------------------------

bool FtEngine::maybeAutoAnswer(const QVector<FtDecode> &fresh)
{
    m_qso.setMyCall(myCall().toStdString());
    if (m_qso.myCall().empty() || m_radioTx)
        return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const FtDecode *best = nullptr;
    for (const FtDecode &d : fresh)
    {
        const ftx::Message m = ftx::parse(d.msg.toStdString());
        if (!m.standard || m.cq || m.from.empty() || !ftx::sameCall(m.to, m_qso.myCall())
            || ftx::sameCall(m.from, m_qso.myCall()))
            continue;
        // A closing 73 starts nothing; and do not restart a QSO just logged (their 73 / repeats).
        if (m.s73 || m.rrr)
            continue;
        if (!m_lastWorked.isEmpty() && ftx::sameCall(m.from, m_lastWorked.toStdString())
            && now - m_lastWorkedMs < 5 * 60 * 1000)
            continue;
        // Most likely noise with our call filled in by the decoder: wait until the station calls again.
        if (d.doubtful)
        {
            setStatus(tr("Auto answer: waiting to hear %1 again (doubtful decode).").arg(QString::fromStdString(m.from)));
            continue;
        }
        if (!best || d.snr > best->snr)
            best = &d;
    }
    if (!best)
        return false;
    const FtDecode d = *best;
    const bool dclick = m_dclickTx;
    m_dclickTx = true; // auto answer always turns Enable Tx on
    const bool ok = answer(d, false);
    m_dclickTx = dclick;
    if (ok)
        setStatus(tr("Auto answer: %1 called you.").arg(QString::fromStdString(ftx::parse(d.msg.toStdString()).from)));
    return ok;
}

bool FtEngine::answer(const FtDecode &d, bool shift)
{
    m_qso.nowMs = QDateTime::currentMSecsSinceEpoch();
    m_qso.setMyCall(myCall().toStdString());
    if (m_qso.myCall().empty())
    {
        setStatus(tr("Enter your call (My call) first."));
        return false;
    }
    const ftx::Message m = ftx::parse(d.msg.toStdString());
    const std::string before = m_qso.dxCall();
    const ftx::Qso::Result r = m_qso.process(m, d.snr, true);
    if (!r.acted)
        return false;
    if (!ftx::sameCall(before, m_qso.dxCall()))
    {
        for (bool &c : m_custom)
            c = false;
        m_qsoStart = QDateTime::currentDateTimeUtc();
        setCall(QString::fromStdString(m_qso.dxCall()));
    }
    // Rx moves to the station; Tx too unless Hold Tx Freq (or it is calling us).
    setRxHz(d.freq);
    const bool toMe = ftx::sameCall(m.to, m_qso.myCall());
    if (!toMe && (!m_holdTx || shift))
        setTxHz(d.freq);
    // Transmit in the other slot from theirs.
    setTxFirst(!ftx::isFirstSlot(ftx::Mode(d.mode == 1 ? 1 : 0), d.slotMs));
    regenerate();
    m_watchStart = QDateTime::currentMSecsSinceEpoch();
    m_watchText.clear();
    if (m_dclickTx)
        setTxEnabled(true);
    swapIfStillStarting();
    emit qsoChanged();
    return true;
}

// ---- radio ------------------------------------------------------------------

void FtEngine::setRadio(qint64 dialHz, const QString &mode, bool transmitting)
{
    const bool moved = m_dial > 0 && dialHz != m_dial;
    m_dial = dialHz;
    m_radioMode = mode;
    m_radioTx = transmitting;
    if (moved && m_passesAsked == 0)
    {
        m_slotRx = false;
        m_slotState = tr("This slot is not decoded: the dial moved");
        emit slotChanged();
    }
    if (transmitting && !this->transmitting())
        m_slotRx = false;
}

void FtEngine::pushAudio(const QVector<float> &mono, float sampleRate)
{
    if (!decoding())
        return;
    QMetaObject::invokeMethod(m_worker,
                              "pushAudio",
                              Qt::QueuedConnection,
                              Q_ARG(QVector<float>, mono),
                              Q_ARG(float, sampleRate),
                              Q_ARG(double, double(QDateTime::currentMSecsSinceEpoch())));
}

// ---- slot clock -----------------------------------------------------------------

double FtEngine::secondsIntoSlot() const
{
    return double(nowMs() - m_slot) / 1000.0;
}

void FtEngine::beginSlot(qint64 slot)
{
    m_slot = slot;
    m_txThisSlot = false;
    m_passesAsked = 0;
    m_slotRx = decoding() && ready() && !transmitting() && !m_radioTx && RadioModes::carriesAudio(m_radioMode)
        && libraryReady();
    if (!libraryReady())
        m_slotState = tr("The decoder library is missing");
    else if (m_slotRx)
        m_slotState = tr("Receiving %1").arg(utcHms(slot));
    else if (!decoding())
        m_slotState = tr("Monitor is off");
    else if (!ready())
        m_slotState = tr("Not connected");
    else if (!RadioModes::carriesAudio(m_radioMode))
        m_slotState = tr("The radio is not in a USB / data mode");
    else
        m_slotState = tr("Not decoding this slot");
    // Drop what was seen in old slots.
    while (!m_seen.empty() && m_seen.begin()->first < slot - 4 * ftx::periodMs(m_mode))
        m_seen.erase(m_seen.begin());
    emit slotChanged();
}

void FtEngine::tick()
{
    watchPcClock();
    const qint64 pcNow = QDateTime::currentMSecsSinceEpoch();
    const qint64 now = pcNow + m_shiftMs;
    const qint64 slot = ftx::slotStart(m_mode, now);
    if (slot != m_slot)
        beginSlot(slot);
    const double sec = double(now - m_slot) / 1000.0;
    const ftx::ModeInfo &mi = ftx::info(m_mode);

    // Transmit in our slots while Enable Tx is on (also when turned on a little late).
    if (!m_txThisSlot && m_txEnabled && slotIsTx(m_slot) && !transmitting() && libraryReady())
    {
        if (sec < mi.lateStartSec)
            startSlotTx();
    }

    // Decode passes.
    if (m_slotRx && decoding())
    {
        const PassAt *passes = m_mode == ftx::Mode::FT4 ? &kFt4Pass : kFt8Passes;
        const int count = m_mode == ftx::Mode::FT4 ? 1 : 3;
        while (m_passesAsked < count && sec >= passes[m_passesAsked].audioSec + kLatencySec)
        {
            FtJob job;
            job.slotMs = m_slot;
            job.mode = m_mode == ftx::Mode::FT4 ? 1 : 0;
            job.nzhsym = passes[m_passesAsked].nzhsym;
            job.nfqso = qRound(m_rxHz);
            job.nftx = qRound(m_carrierHz);
            job.depth = m_depth;
            job.qsoProgress = int(m_qso.progress());
            job.ap = m_ap;
            job.myCall = myCall().toUpper().toLatin1();
            job.hisCall = QString::fromStdString(m_qso.dxCall()).toLatin1();
            job.hisGrid = QString::fromStdString(m_qso.dxGrid()).toLatin1();
            job.shiftMs = m_shiftMs;
            job.deadlineMs = pcNow + qint64(kWaitForAudioSec * 1000.0);
            ++m_passesAsked;
            QMetaObject::invokeMethod(m_worker, "decode", Qt::QueuedConnection, Q_ARG(FtJob, job));
        }
    }
    else if (m_passesAsked == 0 && sec > 1.0)
        m_passesAsked = 99; // not recorded: no passes for this slot
}

// ---- results -------------------------------------------------------------------

void FtEngine::onPassDone(FtPass p)
{
    if (!p.ok)
    {
        if (!p.error.isEmpty())
        {
            m_slotState = p.error;
            setStatus(p.error.section(QLatin1Char('\n'), 0, 0));
            emit slotChanged();
        }
        return;
    }
    m_qso.nowMs = QDateTime::currentMSecsSinceEpoch();
    QSet<QString> &seen = m_seen[p.slotMs];
    if (!m_batch.isEmpty() && (m_batchSlot != p.slotMs || m_batchMode != p.mode))
        flushBatch();
    m_batchSlot = p.slotMs;
    m_batchMode = p.mode;
    for (FtDecode &d : p.decodes)
    {
        if (seen.contains(d.msg))
            continue;
        seen.insert(d.msg);
        const ftx::Message parsed = ftx::parse(d.msg.toStdString());
        d.doubtful = m_callers.doubtful(parsed, d.ap, d.qual, d.slotMs);
        if (parsed.standard && !d.doubtful && d.qual >= ftx::kLowQuality)
            m_qso.learnGrid(parsed.from, parsed.grid);
        m_batch.push_back(d);
        if (m_live && p.mode == (m_mode == ftx::Mode::FT4 ? 1 : 0))
        {
            const std::string from = ftx::parse(d.msg.toStdString()).from;
            if (from.find('.') == std::string::npos) // "<...>": a call not known yet
                m_dtAverage.add(from, QDateTime::currentMSecsSinceEpoch(), d.pcDt());
        }
    }
    if (p.final)
    {
        m_lastPassInfo
            = tr("%1: %n decode(s), %2 s", "", int(seen.size())).arg(utcHms(p.slotMs)).arg(p.decodeSec, 0, 'f', 1);
        if (p.missingSec > 0.5)
            m_lastPassInfo += tr(", %1 s of audio missing").arg(p.missingSec, 0, 'f', 1);
        emit slotChanged();
    }
    // Decodes stream in one by one; they go out together a moment later (one table update,
    // one file write), and at once at the end of a pass.
    if (p.final)
        flushBatch();
    else if (!m_batch.isEmpty() && !m_batchTimer.isActive())
        m_batchTimer.start();
}

void FtEngine::flushBatch()
{
    m_batchTimer.stop();
    if (m_batch.isEmpty())
        return;
    const QVector<FtDecode> fresh = m_batch;
    m_batch.clear();
    FtPass p;
    p.slotMs = m_batchSlot;
    p.mode = m_batchMode;
    appendAllTxt(fresh);
    emit decoded(p.slotMs, p.mode, fresh);

    // Auto answer: Enable Tx is off and someone calls us -> answer as a double-click would.
    if (!m_txEnabled && m_autoAnswer && p.mode == (m_mode == ftx::Mode::FT4 ? 1 : 0) && maybeAutoAnswer(fresh))
        return;

    // Auto-sequencing.
    if (!m_txEnabled || !m_autoSeq || p.mode != (m_mode == ftx::Mode::FT4 ? 1 : 0))
        return;
    m_qso.setMyCall(myCall().toStdString());
    bool changed = false;
    for (const FtDecode &d : fresh)
    {
        const ftx::Message m = ftx::parse(d.msg.toStdString());
        if (m_qso.shouldHaltFor(m) && std::fabs(d.freq - m_carrierHz) <= kQrmHz)
        {
            const QString why = tr("%1 is working %2 near your TX frequency: Tx halted.")
                                    .arg(QString::fromStdString(m.from), QString::fromStdString(m.to));
            haltTx();
            setStatus(why);
            emit halted(why);
            return;
        }
        if (!m_qso.wantsAuto(m, m_qso.sentFirst73()))
            continue;
        const std::string before = m_qso.dxCall();
        const ftx::Qso::Result r = m_qso.process(m, d.snr, false);
        if (!r.acted)
            continue;
        changed = true;
        if (!ftx::sameCall(before, m_qso.dxCall()))
        {
            for (bool &c : m_custom)
                c = false;
            m_qsoStart = QDateTime::currentDateTimeUtc();
            setCall(QString::fromStdString(m_qso.dxCall()));
        }
        setRxHz(d.freq);
        regenerate();
        if (r.logNow)
            requestLog();
        if (r.stopTx)
        {
            setTxEnabled(false);
            m_qso.callCq();
        }
    }
    if (changed)
    {
        swapIfStillStarting();
        emit qsoChanged();
    }
}

// ---- time -----------------------------------------------------------------------

FtEngine::ClockCheck FtEngine::clockCheck()
{
    ClockCheck c;
    c.dt = m_dtAverage.result(QDateTime::currentMSecsSinceEpoch());
    c.errorSec = c.dt.average - ftx::nominalDt(m_mode) - m_audioDelayMs / 1000.0;
    return c;
}

void FtEngine::setAudioDelayMs(double ms)
{
    if (std::fabs(ms - m_audioDelayMs) < 0.05)
        return;
    m_audioDelayMs = ms;
    emit timeChanged();
}

void FtEngine::setLive(bool live)
{
    if (live == m_live)
        return;
    m_live = live;
    m_dtAverage.clear(); // a recording's DTs say nothing about the PC clock
}

bool FtEngine::applyShift(double ms, const QString &call)
{
    if (transmitting())
    {
        setStatus(tr("The time cannot be changed while transmitting."));
        return false;
    }
    const int shift = int(std::lround(std::clamp(ms, -double(kMaxShiftMs), double(kMaxShiftMs))));
    if (shift != m_shiftMs && m_passesAsked > 0)
    {
        // The early pass of this period ran with the old timing: the later ones build on it.
        m_slotRx = false;
        m_passesAsked = 99;
    }
    m_shiftMs = shift;
    m_shiftCall = call;
    emit timeChanged();
    emit slotChanged();
    return true;
}

QString FtEngine::delayNote() const
{
    return m_audioDelayMs == 0.0
        ? QLatin1Char(' ') + tr("It includes the audio delay (not measured), so you transmit late by that much.")
        : QString();
}

bool FtEngine::matchStation(const FtDecode &d)
{
    const ftx::Mode m = d.mode == 1 ? ftx::Mode::FT4 : ftx::Mode::FT8;
    const QString call = QString::fromStdString(ftx::parse(d.msg.toStdString()).from);
    const double lateSec = d.pcDt() - ftx::nominalDt(m) - m_audioDelayMs / 1000.0;
    if (!applyShift(-lateSec * 1000.0, call.isEmpty() ? d.msg : call))
        return false;
    setStatus(tr("This tab's time now matches %1 (%2 s). The PC clock is not changed.")
                  .arg(m_shiftCall)
                  .arg(m_shiftMs / 1000.0, 0, 'f', 2)
              + delayNote());
    emit logLine(QStringLiteral("[%1] %2\n").arg(QLatin1String(ftx::info(m_mode).name), status()));
    return true;
}

bool FtEngine::shiftByAverage()
{
    const ClockCheck c = clockCheck();
    if (!c.dt.enough() || !applyShift(-c.errorSec * 1000.0, QString()))
        return false;
    setStatus(tr("This tab's time moved %1 s onto the average. The PC clock is not changed.")
                  .arg(m_shiftMs / 1000.0, 0, 'f', 2)
              + delayNote());
    emit logLine(QStringLiteral("[%1] %2\n").arg(QLatin1String(ftx::info(m_mode).name), status()));
    return true;
}

void FtEngine::clearTimeShift()
{
    if (m_shiftMs != 0 && applyShift(0.0, QString()))
        setStatus(tr("This tab is back on the PC clock's time."));
}

bool FtEngine::setPcClockFromAverage()
{
    const ClockCheck c = clockCheck();
    if (!c.dt.enough())
        return false;
    if (transmitting())
    {
        setStatus(tr("The time cannot be changed while transmitting."));
        return false;
    }
    const qint64 ms = -qint64(std::llround(c.errorSec * 1000.0));
    QString err;
    if (!(clockSetter ? clockSetter(ms, &err) : ClockSet::requestAdjust(ms, &err)))
    {
        setStatus(tr("PC clock not changed: %1").arg(err));
        return false;
    }
    m_shiftMs = 0;
    m_shiftCall.clear();
    clockStepped();
    setStatus(tr("PC clock moved %1 s. The average starts again now.").arg(ms / 1000.0, 0, 'f', 2));
    emit logLine(QStringLiteral("[%1] %2\n").arg(QLatin1String(ftx::info(m_mode).name), status()));
    emit timeChanged();
    return true;
}

bool FtEngine::measureAudioDelay()
{
    const ClockCheck c = clockCheck();
    if (!c.dt.enough())
        return false;
    const double ms = std::max(0.0, (c.dt.average - ftx::nominalDt(m_mode)) * 1000.0);
    setAudioDelayMs(ms);
    emit audioDelayMeasured(ms); // kept with the WWV Time tab's, for each radio
    setStatus(tr("Audio delay set to %1 ms (taking the PC clock as right).").arg(ms, 0, 'f', 0));
    return true;
}

void FtEngine::clockStepped()
{
    // Audio and DTs timed by the old clock are of no use.
    m_dtAverage.clear();
    m_slotRx = false;
    m_passesAsked = 99;
    m_wallLast = 0;
    QMetaObject::invokeMethod(m_worker, "reset", Qt::QueuedConnection);
}

void FtEngine::watchPcClock()
{
    // Someone else (Windows' time service, the WWV Time tab, the user) may set the PC clock.
    if (!m_mono.isValid())
        m_mono.start();
    const qint64 mono = m_mono.elapsed();
    const qint64 wall = QDateTime::currentMSecsSinceEpoch();
    const qint64 step = m_wallLast ? (wall - m_wallLast) - (mono - m_monoLast) : 0;
    m_monoLast = mono;
    m_wallLast = wall;
    if (qAbs(step) < 100)
        return;
    clockStepped();
    if (m_shiftMs != 0)
    {
        // Stay on the time the tab was matched to.
        const qint64 shift = m_shiftMs - step;
        m_shiftMs = qAbs(shift) <= kMaxShiftMs ? int(shift) : 0;
        if (m_shiftMs == 0)
            m_shiftCall.clear();
        emit timeChanged();
    }
}

// ---- ALL.TXT-style log --------------------------------------------------------------

void FtEngine::writeAllTxt(const QString &lines)
{
    if (lines.isEmpty())
        return;
    QString text = lines;
#ifdef Q_OS_WIN
    text.replace(QLatin1Char('\n'), QStringLiteral("\r\n")); // as WSJT-X writes it there
#endif
    const QByteArray bytes = text.toUtf8();
    // On a background thread: a big ALL.TXT and a virus scanner must not hold up the window.
    AsyncAppend::append(allTxtPath(), bytes);
    if (!m_wsjtxAllTxt.isEmpty())
        AsyncAppend::append(m_wsjtxAllTxt, bytes);
}

void FtEngine::setWsjtxAllTxt(const QString &path)
{
    m_wsjtxAllTxt = path;
}

void FtEngine::appendAllTxt(const QVector<FtDecode> &decodes)
{
    // The layout of WSJT-X's ALL.TXT.
    QString lines;
    for (const FtDecode &d : decodes)
        lines += QDateTime::fromMSecsSinceEpoch(d.slotMs, QTimeZone::utc()).toString(QStringLiteral("yyMMdd_HHmmss"))
            + QStringLiteral(" %1 Rx %2 %3 %4 %5 %6\n")
                  .arg(double(m_dial) / 1e6, 10, 'f', 3)
                  .arg(d.mode == 1 ? QStringLiteral("FT4   ") : QStringLiteral("FT8   "))
                  .arg(d.snr, 6)
                  .arg(d.dt, 4, 'f', 1)
                  .arg(qRound(d.freq), 4)
                  .arg(d.msg);
    writeAllTxt(lines);
}

void FtEngine::appendAllTxtTx(const QString &text)
{
    writeAllTxt(QDateTime::fromMSecsSinceEpoch(m_slot, QTimeZone::utc()).toString(QStringLiteral("yyMMdd_HHmmss"))
                + QStringLiteral(" %1 Tx %2 %3 %4 %5 %6\n")
                      .arg(double(m_dial) / 1e6, 10, 'f', 3)
                      .arg(QString::fromLatin1(ftx::info(m_mode).name).leftJustified(6, QLatin1Char(' ')))
                      .arg(0, 6)
                      .arg(0.0, 4, 'f', 1)
                      .arg(qRound(m_carrierHz), 4)
                      .arg(text));
}
