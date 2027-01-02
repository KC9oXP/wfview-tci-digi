#pragma once

// QSO log: a dock with Call / RST / Name / QTH / Grid / Comment, frequency,
// mode and times filled in from the radio and the current tab; "Log QSO"
// appends an ADIF record to logs/wfview-tci-digi.adi (for QRZ, LoTW via
// TQSL, or any logger that imports ADIF).

#include <QDateTime>
#include <QDockWidget>
#include <QList>
#include <QString>
#include <functional>

class CallLookup;
class QCheckBox;
class QComboBox;
class QTimer;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QTableWidget;

struct Qso
{
    QDateTime on, off; // UTC
    QString call, mode, submode, rstSent, rstRcvd, name, qth, grid, comment;
    QString txPwr; // watts (ADIF TX_PWR), "" if not known
    qint64 freqHz = 0;
    QString myCall, myGrid;
    bool autoLogged = false; // by Auto log, without asking (not in the ADIF file)
};

namespace Adif
{
QString band(qint64 hz); // "20m", "" if outside the amateur bands
QString record(const Qso &q);
QString header();
// Parses the records of an ADIF file (the fields this app writes).
QList<Qso> parse(const QString &text);
} // namespace Adif

class QsoLogDock : public QDockWidget
{
    Q_OBJECT

public:
    QsoLogDock(QSettings *settings, QWidget *parent = nullptr);

    QString logPath() const;

public slots:
    void setRadio(qint64 hz, const QString &modulation);
    // ADIF MODE / SUBMODE of the tab in use, and how it is shown.
    void setMode(const QString &mode, const QString &submode, const QString &shown);
    void setCall(const QString &call);
    void setMyCall(const QString &call);
    void setMyGrid(const QString &grid);
    // Text received on the tab in use (not our own transmission): the report the other
    // station sends us ("UR RST 579", "5NN") goes in "RST rcvd".
    void receivedText(const QString &text);
    // Transmit power for the log's Power box: the radio's output (wfview's tx_sensors) and
    // whether it is transmitting. In "Radio average" the box shows the time average while
    // transmitting since the last QSO was logged (or Clear).
    void setTxPower(double watts);
    void setRadioTransmitting(bool on);
    // Auto log on the text modes: a macro with 73 is going out to this call (empty: the call in
    // the form). The QSO is taken down now, so the next call can be entered meanwhile, and
    // written when the transmission ends; not if it was aborted or cut off.
    void beginAutoLog(const QString &call);
    void endAutoLog(bool complete);

public:
    // Name / QTH / Grid filled from QRZ or HamQTH when a call is entered (blank fields only).
    void setLookup(CallLookup *lookup);
    // "SNR 18 dB, S7" for the signal being received now (empty if not known); added to the
    // comment when the QSO is logged, if "Add signal report" is ticked.
    void setSignalNote(std::function<QString()> note)
    {
        m_signalNote = std::move(note);
    }

    // What the tab in use knows of its QSO with this call (FT8 / FT4: reports, grid, frequency, start):
    // used by Log QSO instead of the form's defaults. false: nothing known.
    void setQsoDetails(std::function<bool(const QString &call, Qso &q)> f)
    {
        m_details = std::move(f);
    }

    // A signal report measured from the signal (SSTV RSV, PSK RSQ) for "RST sent".
    struct Measured
    {
        QString rst; // "595"; empty: nothing measured (yet) on this tab
        QString how; // how it was measured, for the tooltip
        QString comment; // extra for the comment with "Add signal report" (e.g. "IMD -27 dB")
    };
    void setMeasuredReport(std::function<Measured()> f)
    {
        m_measured = std::move(f);
    }
    // Modes the measured report exists for (the checkbox is hidden on the others).
    // A QSO made by another part of the app (FT8 / FT4): written as given, after asking
    // first if prompt is set. Name / QTH come from the form when it holds the same call.
    // Returns true if it was written.
    bool logExternal(Qso q, bool prompt, QWidget *parent = nullptr);

    static bool measurable(const QString &mode)
    {
        return mode == QLatin1String("SSTV") || mode == QLatin1String("PSK");
    }

signals:
    void logged(const QString &line); // for the TCI log / status bar
    void qsoLogged(const Qso &q); // the record just written (PSK Reporter)
    void myGridChanged(const QString &grid);
    // RST sent as it stands now (measured, typed or the default) and the log's mode: the
    // tabs use it for {RST} and the SSTV picture RST.
    void rstSentChanged(const QString &rst, const QString &mode);
    // A call typed into the log's Call box (Enter or leaving the box): every tab's Call box.
    void callEntered(const QString &call);

private slots:
    void logQso();
    void clearForm();

private:
    void addRow(const Qso &q, bool top);
    bool writeQso(const Qso &q);
    Qso formQso(); // the QSO as the form has it now
    bool loggedRecently(const Qso &q) const; // same call, band and mode, minutes ago
    Qso m_autoQso; // waiting for its 73 to go out (no call: none)
    QList<Qso> m_recent; // logged since the program started, the last few minutes
    QString defaultRst() const;
    void startLookup();
    void updateMeasured();
    void setRstSent(const QString &text); // what we put there (not the user)
    void setRstRcvd(const QString &text); // the same for RST rcvd
    void updateRcvd();
    bool rcvdFromText() const; // the box is ticked and this mode has text reports

    QSettings *m_settings;
    std::function<bool(const QString &call, Qso &q)> m_details;
    qint64 m_hz = 0;
    QString m_mode, m_submode;
    QString m_myCall;
    QDateTime m_start;
    // What the last lookup put in Name / QTH / Grid, and for which call: those boxes are
    // replaced (or cleared) when the call changes, unless you edited them.
    QString m_filledCall, m_filledName, m_filledQth, m_filledGrid;
    void newCall(const QString &call);

    QLineEdit *m_call = nullptr;
    QLineEdit *m_rstS = nullptr;
    QLineEdit *m_rstR = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_qth = nullptr;
    QLineEdit *m_grid = nullptr;
    QLineEdit *m_comment = nullptr;
    QLineEdit *m_myGrid = nullptr;
    QLineEdit *m_power = nullptr;
    QComboBox *m_powerMode = nullptr;
    QTimer *m_powerTimer = nullptr;
    double m_txPowerNow = 0.0, m_powerSum = 0.0;
    qint64 m_powerSamples = 0;
    bool m_radioTx = false;
    QString m_powerAuto; // what the app last put in the box (anything else was typed)
    void samplePower();
    void resetPowerAverage();
    void showPower();
    QString powerText() const; // for the log
    QLabel *m_info = nullptr;
    QPushButton *m_log = nullptr;
    QTableWidget *m_table = nullptr;
    QCheckBox *m_addSignal = nullptr;
    QCheckBox *m_measuredBox = nullptr;
    QCheckBox *m_rcvdBox = nullptr;
    CallLookup *m_lookup = nullptr;
    std::function<QString()> m_signalNote;
    std::function<Measured()> m_measured;
    QString m_rstSAuto; // last text the app put in RST sent: anything else was typed
    QString m_measuredComment;
    QString m_rstRAuto; // last text the app put in RST rcvd
    QString m_rxText; // received text since Clear / the last Log QSO (tail kept)
};
