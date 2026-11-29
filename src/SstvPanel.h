#pragma once

// SSTV tab.
//   receive: Decode, auto slant / trim, Start now (no VIS) and Stop, the
//   picture as it comes in, a strip of received pictures, a small waterfall
//   transmit: open or paste a picture, mode, picture text (a choice of CQ /
//   Answer / Report / Thanks / 73 / Test / Custom, each editable; {MYCALL}
//   {CALL} {RST} {GRID} {DATE} {TIME}), optional timestamp, preview,
//   Send / Abort, level and progress
//   0.9.23: after Start now the audio is kept: picking another mode decodes it again in that
//   mode, and Try all modes decodes it in every mode (results best first, click one to use it)
//   Custom 1 / Custom 2 boxes (0.9.19): text (same placeholders) or a picture, anywhere on the
//   picture; dragged and resized on the preview, one remembered layout (SSTV/Box1/*, SSTV/Box2/*)
//   0.9.23: a picture box can take the received picture shown on the left (Use shown); a text
//   box's Edit... opens a pop-up with the whole text

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QWidget>

class ImageView;
class QButtonGroup;
class QDateTime;
class QDialog;
struct SstvTryResult;
class QTimer;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPainter;
class QPushButton;
class QToolButton;
class QGroupBox;
class QSettings;
class QSlider;
class TxLevelSlider;
class QSpinBox;
class SstvEngine;
class TxToolButtons;
class WaterfallWidget;

class SstvPanel : public QWidget
{
    Q_OBJECT

public:
    SstvPanel(SstvEngine *engine, QSettings *settings, QWidget *parent = nullptr);
    void saveState();
    WaterfallWidget *waterfall() const
    {
        return m_wf;
    }

public slots:
    void setRadioState(bool ready, bool canTransmit, const QString &mode);
    // RST sent from the QSO log (measured RSV or typed there): goes in the picture RST box
    // while Auto is ticked and the box holds what the app put there.
    void setLogRst(const QString &rst);
    void addSpectrumLine(const QVector<float> &db, double hzPerBin);

private:
    QWidget *buildRx();
    QWidget *buildTx();
    void sync();
    void syncTx(bool on);
    void updateTrimTxNote();
    void loadTxImage(const QImage &img);
    void updatePreview();
    QImage composeTx() const;
    void showMsgChoice(int id);
    QString fillText(QString text, const QDateTime &utc) const;
    void addThumb(const QString &path, const QImage &img);
    void showTryResults(const QVector<SstvTryResult> &results, double keptSec);
    void updateMarkers();
    // Custom boxes
    QWidget *buildBoxes();
    void loadBoxImage(int i);
    void useShownInBox(int i);
    void editBoxText(int i);
    void syncBoxUi(int i);
    void saveBox(int i);
    void pushEditBoxes();
    void drawBox(QPainter &p, const QImage &out, int i, const QDateTime &utc) const;

    SstvEngine *m_sstv;
    QSettings *m_settings;
    bool m_ready = false, m_canTx = false;

    QPushButton *m_decode = nullptr;
    QCheckBox *m_autoSlant = nullptr;
    QSpinBox *m_trim = nullptr;
    QCheckBox *m_trimTx = nullptr;
    QLabel *m_trimTxNote = nullptr;
    QComboBox *m_manualMode = nullptr;
    QCheckBox *m_autoStart = nullptr;
    QSpinBox *m_offset = nullptr;
    QCheckBox *m_autoOffset = nullptr;
    QLabel *m_offsetInfo = nullptr;
    QPushButton *m_startNow = nullptr;
    QPushButton *m_stop = nullptr;
    QPushButton *m_tryAll = nullptr;
    QDialog *m_tryDlg = nullptr;
    QListWidget *m_tryList = nullptr;
    QLabel *m_tryInfo = nullptr;
    QPushButton *m_save = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_level = nullptr;
    ImageView *m_view = nullptr;
    QListWidget *m_gallery = nullptr;
    WaterfallWidget *m_wf = nullptr;

    QImage m_txSource;
    QComboBox *m_txMode = nullptr;
    QCheckBox *m_txFollow = nullptr;
    QButtonGroup *m_msgGroup = nullptr;
    QLineEdit *m_overlay = nullptr;
    QLineEdit *m_rst = nullptr;
    QCheckBox *m_autoRst = nullptr;
    bool m_rstTyped = false; // typed into the RST box: Auto leaves it alone
    QString m_logRst; // last RST sent the QSO log had
    QCheckBox *m_stamp = nullptr;
    QComboBox *m_stampZone = nullptr;
    QComboBox *m_stampPos = nullptr;
    QTimer *m_stampTimer = nullptr;
    QLineEdit *m_call = nullptr;
    ImageView *m_preview = nullptr;
    QPushButton *m_send = nullptr;
    QPushButton *m_abort = nullptr;
    TxLevelSlider *m_txLevel = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_txWarn = nullptr;
    QCheckBox *m_cwIdAfter = nullptr;
    TxToolButtons *m_tools = nullptr;

    static constexpr int kBoxCount = 2;
    struct TxBox
    {
        bool on = false;
        bool picture = false;
        QString text;
        QString imagePath;
        QImage image; // loaded picture (null: none or not found)
        QColor colour = Qt::white;
        bool background = true;
        QRectF geom; // fractions of the picture
        QCheckBox *onBox = nullptr;
        QComboBox *kind = nullptr;
        QLineEdit *edit = nullptr;
        QPushButton *pick = nullptr;
        QPushButton *useShown = nullptr;
        QToolButton *colourBtn = nullptr;
        QCheckBox *bg = nullptr;
        QLabel *note = nullptr;
    };
    TxBox m_boxes[kBoxCount];
    QGroupBox *m_boxGroup = nullptr;
};
