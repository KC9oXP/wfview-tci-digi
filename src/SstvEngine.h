#pragma once

// SSTV receive and transmit.
//
//   AudioHub::audio --pushAudio [queued]--> SstvDecoderWorker (own QThread)
//       --imageStarted / imageUpdated / imageFinished [queued]--> SstvEngine
//
// Received pictures are saved as PNG in the sstv folder when they end.
// Transmit goes through ModemEngine (PTT, watchdogs): sendImage() keys up,
// the SstvTxSource sends the VIS header and the lines, and the radio is
// released when the picture is out.

#include "ModemEngine.h"
#include "sstvcore.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QImage>
#include <QVector>

#include <algorithm>

class QThread;

// One mode tried on the kept audio of a manual start (Try all modes, 0.9.23).
struct SstvTryResult
{
    int mode = -1;
    double score = 0.0; // share of lines whose sync sat at the locked line phase, 0..1
    double syncFraction = 0.0;
    int lines = 0; // image lines decoded
    int height = 0;
    int r = 0, v = 0; // RSV digits (0 = too short to say)
    bool best = false;
    QImage image;
};
Q_DECLARE_METATYPE(SstvTryResult)

class SstvDecoderWorker : public QObject
{
    Q_OBJECT

public slots:
    void pushAudio(QVector<float> mono, float sampleRate);
    void setParams(bool autoSlant, double slantPpm, double offsetHz, bool autoOffset, bool autoStart);
    void startManual(int mode);
    void stopImage();
    void resetDecoder();
    void clearAutoOffset();
    // 0.9.23: the audio kept since Start now, decoded again in another mode / in every mode.
    void redecode(int mode);
    void tryAll();

signals:
    void imageStarted(int mode, bool noVis);
    void imageUpdated(QImage img, int linesDone, double slant);
    // stopped: ended by Stop. r / v: RSV digits measured on this picture (0 = too short to say).
    void imageFinished(QImage img, int mode, int linesDone, bool stopped, int r, int v, double syncFraction,
                       double pixelNoise);
    // keptSec: audio kept since Start now (for decoding it again), -1 = none.
    void statsUpdated(double levelDb, double hz, bool receiving, double offsetHz, double keptSec);
    // live: still receiving in the new mode; else it ended at once (complete, or at Stop).
    void redecoded(QImage img, int mode, int linesDone, bool live, bool complete, int r, int v, double syncFraction,
                   double pixelNoise, double lockedFraction, double keptSec);
    void tryAllDone(QVector<SstvTryResult> results, double keptSec);

private:
    QImage snapshot() const;
    void emitStats();
    SstvDecoder m_dec;
    int m_pendingManual = -1; // Start now before any audio: started when the sample rate is known
    QElapsedTimer m_updateTimer, m_statsTimer;
    bool m_pending = false;
};

class SstvEngine : public ModemEngine
{
    Q_OBJECT

public:
    explicit SstvEngine(QObject *parent = nullptr);
    ~SstvEngine() override;

    void loadSettings(QSettings *settings) override;

    bool autoSlant() const
    {
        return m_autoSlant;
    }
    double slantPpm() const
    {
        return m_slantPpm;
    }
    int txMode() const
    {
        return m_txMode;
    }
    bool receiving() const
    {
        return m_receiving;
    }
    int rxMode() const
    {
        return m_rxMode;
    }
    // Tuning: manual offset (Hz the signal is above nominal) plus, when
    // autoOffset is on, what the decoder measured on the VIS leader / syncs.
    double offsetHz() const
    {
        return m_offsetHz;
    }
    bool autoOffset() const
    {
        return m_autoOffset;
    }
    double totalOffsetHz() const
    {
        return m_totalOffset;
    }
    bool autoStart() const
    {
        return m_autoStart;
    }
    bool cwIdAfter() const
    {
        return m_cwIdAfterPicture;
    }
    // Apply the Trim (slantPpm) to sent pictures as well.
    bool trimOnTx() const
    {
        return m_trimOnTx;
    }
    QImage lastImage() const
    {
        return m_img;
    }
    double levelDb() const
    {
        return m_levelDb;
    }
    double toneHz() const
    {
        return m_hz;
    }
    double txProgress() const;
    double txSeconds() const;
    int txLine() const; // image line on the air, -1 in the VIS header
    int txLines() const; // lines in the picture being sent

    // The last received picture's signal report digits (RSV without S, which the radio's
    // S-meter gives): R from the syncs found, V from the pixel noise measured on them.
    struct RxReport
    {
        bool valid = false;
        int mode = -1;
        int lines = 0;
        int r = 0, v = 0;
        double syncFraction = 0.0; // 0..1
        double pixelNoise = 0.0; // grey levels rms
        QDateTime at; // UTC, when the picture ended
    };
    RxReport lastReport() const
    {
        return m_report;
    }
    // 0.9.23: after Start now the audio is kept (also after the picture ends or Stop) so it can
    // be decoded again in another mode, or in every mode, until Reset, the next Start now, a
    // picture started by VIS or sync timing, or 10 minutes.
    bool canRedecode() const
    {
        return m_keptSec >= 0.0;
    }
    double keptSeconds() const
    {
        return std::max(0.0, m_keptSec);
    }
    bool tryingAll() const
    {
        return m_tryingAll;
    }

    // Scales img to the mode's size (filling it, cropped to fit).
    static QImage fitToMode(const QImage &img, int mode);

public slots:
    void pushAudio(const QVector<float> &mono, float sampleRate) override;
    void setAutoSlant(bool on);
    void setSlantPpm(double ppm);
    void setTxMode(int mode);
    void setOffsetHz(double hz);
    void setAutoOffset(bool on);
    void setAutoStart(bool on);
    void setCwIdAfter(bool on);
    void setTrimOnTx(bool on);
    void startManual(int mode);
    void stopImage();
    // Decode the kept audio again in this mode (from where Start now was pressed). Still coming
    // in: it carries on live in the new mode; ended or stopped: shown at once, Save keeps it.
    void redecode(int mode);
    // Decode the kept audio in every mode; tryAllDone() has them best first, and the best is
    // then decoded as with redecode().
    void tryAllModes();
    // img must already be the mode's size (fitToMode, overlay drawn).
    void sendImage(const QImage &img);
    QString saveImage(const QImage &img, int mode, const QString &note = QString());

signals:
    void imageStarted(int mode, bool noVis);
    void imageUpdated(QImage img, int linesDone);
    void imageSaved(QString path, QImage img);
    // For the sound alerts: a picture began by itself (not Start now), or came in to its end (not Stop).
    void pictureStarting();
    void pictureReceived();
    void reportReady(); // lastReport() has a new picture's report
    void redecoded(int mode); // the picture shown was decoded again in this mode
    void tryAllDone(QVector<SstvTryResult> results, double keptSec);
    void logLine(QString text); // for the session log

protected:
    void applyConfig() override;
    void resetReceiver() override;
    double prerollSeconds() const override
    {
        return 0.0;
    }
    double tailSeconds() const override
    {
        return 0.2;
    }

private:
    QThread *m_thread = nullptr;
    SstvDecoderWorker *m_worker = nullptr;
    bool m_autoSlant = true;
    double m_slantPpm = 0.0;
    double m_offsetHz = 0.0;
    bool m_autoOffset = true;
    double m_totalOffset = 0.0;
    bool m_autoStart = true;
    bool m_cwIdAfterPicture = false;
    bool m_trimOnTx = false;
    int m_txMode = sstv::Martin1;
    bool m_receiving = false;
    bool m_manualStart = false; // the next imageStarted is Start now's own
    int m_rxMode = -1;
    QImage m_img;
    double m_levelDb = -120.0;
    double m_hz = 0.0;
    RxReport m_report;
    double m_keptSec = -1.0;
    bool m_tryingAll = false;
};
