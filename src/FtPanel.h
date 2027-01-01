#pragma once

// FT8 / FT4 tab, laid out like WSJT-X: Band Activity and Rx Frequency side by
// side, the waterfall, the controls (Monitor, Erase, Enable Tx, Halt Tx, Log
// QSO, Tx even/1st, Hold Tx Freq, Auto Seq), DX call / grid / report and the
// six messages with their Next buttons and Now buttons. The mode (FT8 or FT4)
// is picked at the top.

#include "FtEngine.h"

#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSettings;
class QSpinBox;
class QTableWidget;
class TxLevelSlider;
class TxToolButtons;
class WaterfallWidget;
class WsjtxFiles;

class FtPanel : public QWidget
{
    Q_OBJECT

public:
    FtPanel(FtEngine *engine, QSettings *settings, QWidget *parent = nullptr);
    void saveState();
    WaterfallWidget *waterfall() const
    {
        return m_wf;
    }
    // Rows in the two panes (for tests).
    int bandActivityRows() const;
    int rxFrequencyRows() const;

public slots:
    void setRadioState(bool ready, bool canTransmit, const QString &mode);
    void addSpectrumLine(const QVector<float> &db, double hzPerBin);
    // The radio's receive filter (TCI rx_filter_band): the waterfall can follow its width.
    void setFilterHz(int lowHz, int highHz);
    // Worked before, decode colours and WSJT-X's files (none: the tab's own colours).
    void setWsjtx(WsjtxFiles *files);
    // Red bar: the radio is in a mode FT8 / FT4 cannot use ("" hides it).
    void setModeWarning(const QString &text);

private slots:
    void syncSettings();
    void syncQso();
    void syncSlot();
    void addDecodes(qint64 slotMs, int mode, const QVector<FtDecode> &decodes);
    void addTx(qint64 slotMs, double hz, const QString &text);
    void rowActivated(QTableWidget *table, int row);
    void editOptions();
    void syncTime();
    void fillTimeMenu();
    void rowMenu(QTableWidget *table, const QPoint &pos);

private:
    QWidget *buildTop();
    QWidget *buildBottom();
    // kind: what the row is, for the Band Activity filter (kCq, kToMe, kSeparator ...).
    void addRow(QTableWidget *t,
                const QStringList &cells,
                const QColor &bg,
                const QVariant &data,
                int kind,
                const QColor &fg = QColor());
    bool passesFilter(int row) const;
    void applyFilter();
    void addSeparator(QTableWidget *t, qint64 slotMs, int mode);
    void syncMarkers();
    void syncRange();
    QComboBox *m_wfWidth = nullptr;
    QCheckBox *m_bins = nullptr;
    QCheckBox *m_autoLog = nullptr;
    int m_filterHigh = 0;

    FtEngine *m_e;
    QSettings *m_settings;

    QLabel *m_libBanner = nullptr;
    QLabel *m_modeBanner = nullptr;
    QComboBox *m_mode = nullptr;
    QPushButton *m_monitor = nullptr;
    QPushButton *m_erase = nullptr;
    QComboBox *m_depth = nullptr;
    QCheckBox *m_ap = nullptr;
    QPushButton *m_enableTx = nullptr;
    QPushButton *m_halt = nullptr;
    QPushButton *m_log = nullptr;
    QPushButton *m_options = nullptr;
    QLabel *m_clock = nullptr;
    QProgressBar *m_slotBar = nullptr;

    QTableWidget *m_band = nullptr;
    QComboBox *m_filter = nullptr;
    QLineEdit *m_find = nullptr;
    QTableWidget *m_rx = nullptr;
    WaterfallWidget *m_wf = nullptr;

    QLineEdit *m_myCall = nullptr;
    QLineEdit *m_myGrid = nullptr;
    QLineEdit *m_dxCall = nullptr;
    QLineEdit *m_dxGrid = nullptr;
    QSpinBox *m_rpt = nullptr;
    QLabel *m_rcvd = nullptr;
    QPushButton *m_gen = nullptr;
    QPushButton *m_cq = nullptr;
    QPushButton *m_clearDx = nullptr;
    QSpinBox *m_txHz = nullptr;
    QSpinBox *m_rxHz = nullptr;
    QPushButton *m_txFromRx = nullptr;
    QPushButton *m_rxFromTx = nullptr;
    QCheckBox *m_hold = nullptr;
    QCheckBox *m_autoAnswer = nullptr;
    WsjtxFiles *m_wsjtx = nullptr;
    QPushButton *m_colours = nullptr;
    QCheckBox *m_txFirst = nullptr;
    QCheckBox *m_autoSeq = nullptr;
    QRadioButton *m_next[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    QLineEdit *m_txEdit[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    QPushButton *m_now[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    TxLevelSlider *m_level = nullptr;
    TxToolButtons *m_tools = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_info = nullptr;
    QLabel *m_clockHint = nullptr;
    QPushButton *m_time = nullptr;
    QMenu *m_timeMenu = nullptr;
    int m_timeStyle = -1;
    // The decode in the selected row of either pane (false: none).
    bool decodeAt(QTableWidget *table, int row, FtDecode &d) const;
    void confirmSetPcClock();
    void confirmMeasureDelay();

    // Last looks applied, so the 4-a-second clock does not restyle widgets that did not change.
    int m_barState = -1;
    bool m_wfTx = false;
    QString m_txStyle[6];

    qint64 m_lastBandSlot = -1;
    qint64 m_lastRxSlot = -1;
    bool m_ready = false;
    bool m_canTx = false;
};
