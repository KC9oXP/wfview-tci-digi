#pragma once

// FT8 and FT4, as in WSJT-X, over the one TCI link.
//
//   AudioHub::audio --pushAudio [queued, with its arrival time]--> FtWorker
//       (own QThread: resample to 12 kHz, keep the last 60 s)
//   slot clock (GUI thread, PC time, 50 ms tick): the decode passes are asked for at
//       WSJT-X's times (FT8 11.8 / 13.5 / 14.4 s, FT4 6.05 s, plus a little latency);
//       the worker waits for the audio to arrive, then runs WSJT-X's decoder
//       (FtxLibrary) --passDone [queued]--> FtEngine
//   decodes --> the tab (Band Activity / Rx Frequency), PSK Reporter, GridTracker,
//       ALL.TXT-style log, and auto-sequencing (engine/ftxqso.h)
//
// Transmit goes through ModemEngine (PTT, watchdogs): at the start of each of
// our slots (Tx even/1st) with Enable Tx on, the next message (Tx1..Tx6) is
// encoded and its waveform made by the library, and FtTxSource plays it in step
// with the clock. WSJT-X's rules: double-click a decode to answer it, Auto Seq
// moves through the exchange, the first 73/RR73 logs the QSO and turns Enable Tx
// off, Halt Tx stops at once, and a Tx watchdog stops a robot that runs too long.

#include "ModemEngine.h"
#include "audioresampler.h"
#include "ftxclock.h"
#include "ftxqso.h"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMetaType>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <deque>
#include <functional>
#include <map>
#include <vector>

class QThread;

struct FtDecode
{
    qint64 slotMs = 0; // UTC start of the slot it was heard in
    int mode = 0; // 0 FT8, 1 FT4
    int snr = 0;
    double dt = 0.0;
    double freq = 0.0; // audio Hz
    QString msg;
    int ap = 0; // WSJT-X a-priori type (0 none)
    double qual = 1.0;
    bool doubtful = false; // our call was filled in by the decoder and the caller is not confirmed yet
    int shiftMs = 0; // the tab's time shift when it was decoded (see FtEngine::timeShiftMs)
    // DT by the PC clock, whatever the tab's shift was.
    double pcDt() const
    {
        return dt - shiftMs / 1000.0;
    }
};
Q_DECLARE_METATYPE(FtDecode)

struct FtJob
{
    qint64 slotMs = 0;
    int mode = 0;
    int nzhsym = 50; // FT8 pass (41, 47, 50); FT4: one pass
    int nfqso = 1500;
    int nftx = 1500;
    int depth = 3;
    int qsoProgress = 0;
    bool ap = true;
    QByteArray myCall, hisCall, hisGrid;
    int shiftMs = 0; // slot times are PC time + this
    qint64 deadlineMs = 0; // give up waiting for audio after this (PC clock, ms)
};
Q_DECLARE_METATYPE(FtJob)

struct FtPass
{
    qint64 slotMs = 0;
    int mode = 0;
    int nzhsym = 50;
    bool final = true; // the last pass of the slot
    QVector<FtDecode> decodes;
    double decodeSec = 0.0;
    double missingSec = 0.0;
    bool ok = false;
    bool skipped = false; // started too late to be of use
    QString error;
};
Q_DECLARE_METATYPE(FtPass)

class FtWorker : public QObject
{
    Q_OBJECT

public slots:
    void pushAudio(QVector<float> mono, float sampleRate, double arrivalEpochMs);
    void decode(FtJob job);
    void reset();
    // Loads the two library copies here, off the GUI thread (a virus scanner can take seconds
    // over a new DLL), then says how it went.
    void loadLibrary();

signals:
    void passDone(FtPass p);
    void libraryLoaded(bool ok, int ms);

private:
    double newestMs() const; // UTC ms of the newest 12 kHz sample, 0 if none

    AudioResampler m_rs;
    double m_fs = 0.0;
    std::vector<float> m_ring; // 12 kHz, the last kHistorySec
    qint64 m_count = 0;
    std::deque<std::pair<double, double>> m_t0; // (arrival ms, epoch ms of sample 0)
    double m_lastArrival = 0.0;
    static constexpr double kRate = 12000.0;
    static constexpr double kHistorySec = 60.0;
};

class FtEngine : public ModemEngine
{
    Q_OBJECT

public:
    explicit FtEngine(QObject *parent = nullptr);
    // FT8/FT4 audio range (WSJT-X allows up to 5000 Hz; past 3000 Hz needs a wide receive filter).
    static constexpr double kFtMinHz = 200.0;
    static constexpr double kFtMaxHz = 5000.0;
    ~FtEngine() override;

    void loadSettings(QSettings *settings) override;

    // The decoder library: loaded in the background at start-up; the tab shows why if it is missing.
    bool libraryReady() const;
    bool libraryChecked() const
    {
        return m_libChecked;
    }
    QString libraryError() const;

    ftx::Mode mode() const
    {
        return m_mode;
    }
    const ftx::ModeInfo &modeInfo() const
    {
        return ftx::info(m_mode);
    }
    double rxHz() const
    {
        return m_rxHz;
    }
    double txHz() const
    {
        return m_carrierHz;
    }
    qint64 dialHz() const
    {
        return m_dial;
    }
    // Warn when the radio is not in USB or a data mode while decoding here (default on; setting FT/SetDataMode).
    bool setDataMode() const
    {
        return m_setDataMode;
    }
    void setSetDataMode(bool on);
    bool autoAnswer() const
    {
        return m_autoAnswer;
    }
    bool holdTxFreq() const
    {
        return m_holdTx;
    }
    bool txFirst() const
    {
        return m_txFirst;
    }
    bool autoSeq() const
    {
        return m_autoSeq;
    }
    int depth() const
    {
        return m_depth;
    }
    bool apDecoding() const
    {
        return m_ap;
    }
    int watchdogMinutes() const
    {
        return m_watchdogMin;
    }
    // 0: ask before logging (WSJT-X "Prompt me to log QSO"), 1: log automatically, 2: don't log.
    int logMode() const
    {
        return m_logMode;
    }
    bool clearDxAfterLog() const
    {
        return m_clearDx;
    }
    bool doubleClickEnablesTx() const
    {
        return m_dclickTx;
    }
    const ftx::QsoOptions &qsoOptions() const
    {
        return m_qso.opt;
    }

    // WSJT-X "Enable Tx": transmit in our slots. Off at start-up.
    bool txEnabled() const
    {
        return m_txEnabled;
    }
    QString grid() const
    {
        return m_grid;
    }
    QString dxCall() const
    {
        return QString::fromStdString(m_qso.dxCall());
    }
    QString dxGrid() const
    {
        return QString::fromStdString(m_qso.dxGrid());
    }
    int reportSent() const
    {
        return m_qso.reportSent();
    }
    QString reportRcvd() const
    {
        return QString::fromStdString(m_qso.reportRcvd());
    }
    int nextTx() const
    {
        return m_qso.nextTx();
    }
    ftx::Progress progress() const
    {
        return m_qso.progress();
    }
    QString txText(int n) const; // Tx1..Tx6 as they stand (typed or generated)
    bool txCustom(int n) const;
    QString lastTxText() const
    {
        return m_lastTx;
    }

    // Slot clock.
    qint64 currentSlot() const
    {
        return m_slot;
    }
    double secondsIntoSlot() const;
    bool slotIsTx(qint64 slotMs) const
    {
        return ftx::isFirstSlot(m_mode, slotMs) == m_txFirst;
    }
    QString slotState() const
    {
        return m_slotState;
    }
    double txProgress() const;

    // ---- time: what the received DTs say about the PC clock (engine/ftxclock.h)
    struct ClockCheck
    {
        ftx::DtAverage::Result dt; // average DT by the PC clock, audio delay still in it
        double errorSec = 0.0; // PC clock error with the audio delay taken off, + = fast
    };
    ClockCheck clockCheck();
    // The time the audio takes to get here, as measured on the WWV Time tab (0: not measured).
    double audioDelayMs() const
    {
        return m_audioDelayMs;
    }
    // This tab's time is the PC clock plus this (ms): receive periods and transmissions move with
    // it, the PC clock does not. 0 at start-up; the call is the station matched ("" = the average).
    int timeShiftMs() const
    {
        return m_shiftMs;
    }
    QString timeShiftCall() const
    {
        return m_shiftCall;
    }
    qint64 nowMs() const
    {
        return QDateTime::currentMSecsSinceEpoch() + m_shiftMs;
    }
    static constexpr int kMaxShiftMs = 3500;
    // Sets the PC clock (tests put their own here).
    std::function<bool(qint64 ms, QString *error)> clockSetter;
    QString lastDecodeInfo() const
    {
        return m_lastPassInfo;
    }

    // Encodes a message as it would be sent ("" and why, if it cannot be).
    QString checkMessage(const QString &text, QString *why = nullptr) const;

public slots:
    void pushAudio(const QVector<float> &mono, float sampleRate) override;
    void setMode(ftx::Mode m);
    void setRxHz(double hz);
    void setTxHz(double hz);
    void setHoldTxFreq(bool on);
    void setAutoAnswer(bool on);
    // Also append decodes and transmissions to this file (WSJT-X's ALL.TXT); empty = off.
    void setWsjtxAllTxt(const QString &path);
    void setTxFirst(bool on);
    void setAutoSeq(bool on);
    void setDepth(int depth);
    void setApDecoding(bool on);
    void setWatchdogMinutes(int min);
    void setLogMode(int mode);
    void setClearDxAfterLog(bool on);
    void setDoubleClickEnablesTx(bool on);
    void setRr73(bool on);
    void setSkipTx1(bool on);
    void setGrid(const QString &grid);

    // What is known of a QSO with this station in the last half hour (false: nothing).
    bool qsoDetails(const QString &call, QString &grid, QString &sent, QString &rcvd, QDateTime &start) const;

    void setTxEnabled(bool on);
    void haltTx(); // WSJT-X "Halt Tx": stop now, Enable Tx off
    void setDx(const QString &call, const QString &grid);
    void setReportSent(int snr);
    void setNextTx(int n); // the radio buttons
    void sendNow(int n); // the Now buttons: this message, from this slot if still possible
    void setTxText(int n, const QString &text); // typed by the user
    void generateStdMessages();
    void callCq(); // Tx6 next (the CQ button)
    void clearDx();
    // Move this tab's time onto one station (far off the others), or onto the average.
    bool matchStation(const FtDecode &d);
    bool shiftByAverage();
    void clearTimeShift();
    // Move the PC clock by the average (asks Windows for administrator rights).
    bool setPcClockFromAverage();
    // The PC clock is known to be right: what is left of the average is the audio delay.
    bool measureAudioDelay();
    void setAudioDelayMs(double ms);
    void setLive(bool live); // false while a WAV is played into the decoders
    // Double-click on a decode. shift: also move the TX frequency (as WSJT-X with Hold Tx Freq).
    bool answer(const FtDecode &d, bool shift);
    // From the TCI client.
    void setRadio(qint64 dialHz, const QString &mode, bool transmitting);
    // The Log QSO button: log what is in the boxes now (always asks first).
    void logQsoNow();
    // The QSO log wrote the QSO with this station (or the user declined): it is done with. Another
    // one may be under way by now.
    void qsoLogged(const QString &call, bool logged);
    // Logged by hand in the QSO log: not offered again.
    void loggedByHand(const QString &call);

signals:
    void decoded(qint64 slotMs, int mode, QVector<FtDecode> decodes); // new ones of a pass
    void txStarted(qint64 slotMs, double audioHz, QString text);
    void slotChanged();
    void timeChanged(); // the time shift or the audio delay
    void audioDelayMeasured(double ms);
    void qsoChanged(); // DX call / grid / reports / next message / Tx texts
    void txEnabledChanged(bool on);
    // The QSO is ready to log (first 73 / RR73 sent, or 73 received after our RR73).
    void logRequested(
        QString call, QString grid, QString rstSent, QString rstRcvd, QDateTime start, QString mode, bool prompt);
    void logLine(QString text); // for the session log
    void halted(QString why); // TX stopped on its own (watchdog, QRM rule)
    void libraryStateChanged(bool ok, int loadMs);

protected:
    void applyConfig() override;
    void resetReceiver() override { }
    void onDecodingChanged(bool on) override;
    double prerollSeconds() const override
    {
        return 0.0;
    }
    double tailSeconds() const override
    {
        return 0.05;
    }
    QString levelKey() const override
    {
        return QString::fromLatin1(ftx::info(m_mode).name);
    }

private slots:
    void tick();
    void onPassDone(FtPass p);
    void onTransmitting(bool on);

private:
    void beginSlot(qint64 slot);
    void startSlotTx();
    bool makeWave(const QString &text, std::vector<float> &wave, QString *sent, QString *why) const;
    void regenerate();
    void requestLog();
    void emitLogRequested(bool prompt);
    void swapIfStillStarting();
    void saveFreqs();
    void appendAllTxt(const QVector<FtDecode> &decodes);
    void writeAllTxt(const QString &lines);
    QString m_wsjtxAllTxt;
    // decodes streamed from the decoder, sent on together
    QVector<FtDecode> m_batch;
    qint64 m_batchSlot = 0;
    int m_batchMode = 0;
    QTimer m_batchTimer;
    void flushBatch();
    void appendAllTxtTx(const QString &text);

    QThread *m_thread = nullptr;
    FtWorker *m_worker = nullptr;
    QTimer m_tick;
    bool m_libChecked = false;
    bool m_libOk = false;

    ftx::Mode m_mode = ftx::Mode::FT8;
    double m_rxHz = 1500.0;
    bool m_holdTx = false;
    bool m_autoAnswer = false;
    bool m_setDataMode = true;
    QString m_lastWorked; // call of the last QSO logged, and when
    qint64 m_lastWorkedMs = 0;
    bool maybeAutoAnswer(const QVector<FtDecode> &fresh);
    bool m_txFirst = false;
    bool m_autoSeq = true;
    int m_depth = 3;
    bool m_ap = true;
    int m_watchdogMin = 6;
    int m_logMode = 0;
    bool m_clearDx = false;
    bool m_dclickTx = true;
    QString m_grid;

    ftx::Qso m_qso;
    QString m_txTexts[6];
    bool m_custom[6] = {false, false, false, false, false, false};
    bool m_txEnabled = false;
    QString m_lastTx;
    QDateTime m_qsoStart;

    qint64 m_slot = 0;
    bool m_slotRx = false;
    bool m_txThisSlot = false;
    int m_passesAsked = 0;
    QString m_slotState;
    qint64 m_txSlot = 0; // slot of the transmission going out
    int m_txN = 0; // its message number
    QString m_txSent; // its text as sent

    QString m_watchText;
    qint64 m_watchStart = 0;

    qint64 m_dial = 0;
    QString m_radioMode;
    bool m_radioTx = false;

    ftx::CallerCheck m_callers;
    std::map<qint64, QSet<QString>> m_seen; // per slot: messages already shown
    ftx::DtAverage m_dtAverage;
    double m_audioDelayMs = 0.0;
    bool m_live = true;
    int m_shiftMs = 0;
    QString m_shiftCall;
    bool applyShift(double ms, const QString &call);
    QString delayNote() const;
    void clockStepped();
    void watchPcClock();
    QElapsedTimer m_mono; // the PC clock is watched against this one for jumps
    qint64 m_monoLast = 0;
    qint64 m_wallLast = 0;
    QString m_lastPassInfo;
};
