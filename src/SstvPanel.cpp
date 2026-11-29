#include "SstvPanel.h"

#include "AppPaths.h"
#include "ImageView.h"
#include "RadioModes.h"
#include "SstvEngine.h"
#include "TxLevelSlider.h"
#include "TxTools.h"
#include "UiStyle.h"
#include "WaterfallWidget.h"
#include "sstvboxes.h"
#include "sstvcore.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace
{
// Picture text choices: label, tooltip, default text. The text of each choice
// can be edited and is kept per choice (SSTV/MsgText<n>).
struct MsgChoice
{
    const char *label;
    const char *tip;
    const char *text;
};
const MsgChoice kMsgChoices[] = {
    {QT_TRANSLATE_NOOP("SstvPanel", "None"), QT_TRANSLATE_NOOP("SstvPanel", "No text on the picture."), ""},
    {QT_TRANSLATE_NOOP("SstvPanel", "CQ"), QT_TRANSLATE_NOOP("SstvPanel", "Calling CQ."), "CQ SSTV de {MYCALL} {GRID}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "Answer"),
     QT_TRANSLATE_NOOP("SstvPanel", "Answering a station (fill in Call)."),
     "{CALL} de {MYCALL}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "Report"),
     QT_TRANSLATE_NOOP("SstvPanel", "Answer with a signal report (RST box)."),
     "{CALL} de {MYCALL} UR {RST}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "Thanks"),
     QT_TRANSLATE_NOOP("SstvPanel", "Thank the other station for the picture / report."),
     "{CALL} TNX PIC + RPT de {MYCALL}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "73"),
     QT_TRANSLATE_NOOP("SstvPanel", "The goodbye at the end of the contact."),
     "{CALL} TNX QSO 73 de {MYCALL}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "Test"),
     QT_TRANSLATE_NOOP("SstvPanel", "A test picture (no one called)."),
     "TEST de {MYCALL}"},
    {QT_TRANSLATE_NOOP("SstvPanel", "Custom"), QT_TRANSLATE_NOOP("SstvPanel", "Your own text."), ""},
};
constexpr int kMsgCount = int(sizeof(kMsgChoices) / sizeof(kMsgChoices[0]));
constexpr int kMsgNone = 0, kMsgAnswer = 2, kMsgCustom = kMsgCount - 1;

// Custom 1 / Custom 2: settings keys and default places (side by side, a third of the way down: clear of
// the timestamp at the top and the picture text at the bottom).
QString boxKey(int i, const char *name)
{
    return QStringLiteral("SSTV/Box%1/%2").arg(i + 1).arg(QLatin1String(name));
}
const sstvbox::Frac kBoxDefault[] = {{0.04, 0.30, 0.42, 0.22}, {0.54, 0.30, 0.42, 0.22}};
const char *const kBoxDefaultText[] = {"{MYCALL}", "{GRID}"};
// Big pictures are kept at most this wide/high (an SSTV picture is 640 x 496 at the most).
constexpr int kBoxImageMax = 1280;

QIcon colourIcon(const QColor &c)
{
    QPixmap px(16, 16);
    px.fill(c);
    QPainter p(&px);
    p.setPen(QColor(90, 90, 90));
    p.drawRect(0, 0, 15, 15);
    return QIcon(px);
}

QString msgKey(int i)
{
    return QStringLiteral("SSTV/MsgText%1").arg(i);
}

// Largest bold font (from maxPx down) that fits text into width.
QFont fitFont(const QString &text, int width, int maxPx)
{
    QFont f(QStringLiteral("Arial"));
    f.setBold(true);
    for (int px = maxPx; px >= 8; --px)
    {
        f.setPixelSize(px);
        if (QFontMetrics(f).horizontalAdvance(text) <= width)
            break;
    }
    return f;
}
// Splits text into lines no wider than width: at spaces where possible, inside a word only when the
// word alone is wider than the picture.
QStringList wrapLines(const QString &text, const QFont &font, int width)
{
    QTextLayout layout(text, font);
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(opt);
    QStringList out;
    layout.beginLayout();
    for (;;)
    {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(width);
        out << text.mid(line.textStart(), line.textLength()).trimmed();
    }
    layout.endLayout();
    if (out.isEmpty())
        out << text;
    return out;
}
} // namespace

SstvPanel::SstvPanel(SstvEngine *engine, QSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_sstv(engine)
    , m_settings(settings)
{
    auto *root = new QHBoxLayout(this);
    auto *split = new QSplitter(Qt::Horizontal);
    split->addWidget(buildRx());
    split->addWidget(buildTx());
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    root->addWidget(split);

    connect(m_sstv, &ModemEngine::settingsChanged, this, &SstvPanel::sync);
    connect(m_sstv, &ModemEngine::statusChanged, m_status, &QLabel::setText);
    connect(m_sstv, &ModemEngine::transmittingChanged, this, &SstvPanel::syncTx);
    connect(m_sstv, &SstvEngine::imageUpdated, this, [this](const QImage &img, int) { m_view->setImage(img); });
    connect(m_sstv, &SstvEngine::imageSaved, this, &SstvPanel::addThumb);
    connect(m_sstv,
            &ModemEngine::statsChanged,
            this,
            [this]()
            {
                m_level->setText(m_sstv->decoding()
                                     ? tr("%1 Hz").arg(qRound(m_sstv->toneHz())) // input level: dBFS meter in the top bar
                                     : QString());
                m_stop->setEnabled(m_sstv->receiving());
                m_tryAll->setEnabled(m_sstv->canRedecode() && !m_sstv->tryingAll());
                updateMarkers();
            });
    // The mode list follows whatever was decoded (VIS or sync timing).
    connect(m_sstv,
            &SstvEngine::imageStarted,
            this,
            [this](int mode, bool noVis)
            {
                const int i = m_manualMode->findData(mode);
                if (i >= 0)
                    m_manualMode->setCurrentIndex(i);
                // Answer in the mode the other station used: only on a real VIS header (sync timing alone can
                // mistake one mode family member for another), never mid-transmission.
                if (!noVis && m_txFollow && m_txFollow->isChecked() && !m_sstv->transmitting()
                    && mode != m_sstv->txMode())
                {
                    m_sstv->setTxMode(mode);
                    m_status->setText(tr("Send mode set to %1 (received).").arg(QLatin1String(sstv::info(mode).name)));
                }
            });

    // previously received pictures
    QDir dir(AppPaths::sstv());
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.png")}, QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = std::min(int(files.size()), 40) - 1; i >= 0; --i)
        addThumb(files.at(i).absoluteFilePath(), QImage(files.at(i).absoluteFilePath()));

    const QString last = m_settings->value(QStringLiteral("SSTV/TxImage")).toString();
    if (!last.isEmpty() && QFileInfo::exists(last))
        loadTxImage(QImage(last));
    else
        loadTxImage(QImage());

    auto *poll = new QTimer(this);
    poll->setInterval(100); // the TX line marker moves smoothly
    connect(poll,
            &QTimer::timeout,
            this,
            [this]()
            {
                if (m_sstv->transmitting())
                {
                    const double total = m_sstv->txSeconds();
                    const double pr = m_sstv->txProgress();
                    const int line = m_sstv->txLine();
                    const int lines = m_sstv->txLines();
                    m_progress->setValue(int(pr * 1000));
                    const QString left = tr("%1 s left").arg(qRound(total * (1.0 - pr)));
                    if (lines > 0 && line < 0)
                        m_progress->setFormat(tr("VIS header   %1").arg(left));
                    else if (lines > 0)
                        m_progress->setFormat(
                            tr("line %1 / %2   %3").arg(std::min(line + 1, lines)).arg(lines).arg(left));
                    else
                        m_progress->setFormat(left);
                    // Bright line on the picture at the line on the air.
                    m_preview->setMarkerLine(lines > 0 ? std::max(0, line) / double(lines) : 0.0);
                }
            });
    poll->start();
    sync();
    syncTx(false);
}

QWidget *SstvPanel::buildRx()
{
    auto *w = new QWidget();
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);

    auto *r1 = new QHBoxLayout();
    m_decode = new UiStyle::DecodeButton();
    UiStyle::decodeButton(m_decode);
    m_decode->setToolTip(tr("Listen for SSTV: pictures start by themselves on their VIS header."));
    r1->addWidget(m_decode);
    m_autoSlant = new QCheckBox(tr("Auto slant"));
    m_autoSlant->setToolTip(tr("Straighten the picture from its sync pulses as it comes in."));
    r1->addWidget(m_autoSlant);
    r1->addWidget(new QLabel(tr("Trim")));
    m_trim = new QSpinBox();
    m_trim->setRange(-5000, 5000);
    m_trim->setSingleStep(50);
    m_trim->setSuffix(tr(" ppm"));
    m_trim->setToolTip(tr("Fixed correction of the line timing (a sound card clock error), applied before the "
                          "auto slant. Positive = lines longer."));
    r1->addWidget(m_trim);
    m_trimTx = new QCheckBox(tr("Use when sending"));
    m_trimTx->setToolTip(
        tr("Also apply the Trim to pictures you send, so a sound card clock that is off does not make them "
           "lean at the other station.\nOnly worth it when the clock error is large (tens of ppm or more): "
           "a few ppm moves a whole picture by less than one pixel. The WWV tab measures the error.\n"
           "This assumes sending and receiving use the same audio clock (the radio's USB sound card, or "
           "a LAN radio)."));
    r1->addWidget(m_trimTx);
    m_trimTxNote = new QLabel();
    m_trimTxNote->setEnabled(false);
    r1->addWidget(m_trimTxNote);
    r1->addStretch(1);
    m_level = new QLabel();
    r1->addWidget(m_level);
    v->addLayout(r1);
    r1 = new QHBoxLayout();
    auto *modeLabel = new QLabel(tr("Mode if VIS missed"));
    r1->addWidget(modeLabel);
    m_manualMode = new QComboBox();
    for (int i = 0; i < sstv::ModeCount; ++i)
        m_manualMode->addItem(QLatin1String(sstv::info(i).name), i);
    m_manualMode->setToolTip(tr("Mode for Start now, when the VIS header was missed. It changes by itself to the "
                                "mode of each picture received.\nAfter Start now the audio is kept: picking another "
                                "mode here decodes it again in that mode, from where Start now was pressed (still "
                                "coming in: it carries on live; ended or stopped: shown at once, Save keeps it)."));
    r1->addWidget(m_manualMode);
    m_startNow = new QPushButton(tr("Start now"));
    m_startNow->setToolTip(tr("Start a picture now in the chosen mode, without waiting for a VIS header."));
    r1->addWidget(m_startNow);
    m_stop = new QPushButton(tr("Stop"));
    m_stop->setToolTip(tr("End the picture being received (it is saved as it is). After Start now the audio "
                          "up to here stays kept for another mode or Try all modes."));
    r1->addWidget(m_stop);
    m_tryAll = new QPushButton(tr("Try all modes"));
    m_tryAll->setObjectName(QStringLiteral("sstvTryAll"));
    m_tryAll->setEnabled(false);
    m_tryAll->setToolTip(tr("Not sure of the mode (weak station, no VIS)? Decodes the audio kept since Start now "
                            "in every mode and lists them best first, by how many lines had their sync at a "
                            "steady timing. The best is used; click another in the list to use that one."));
    r1->addWidget(m_tryAll);
    m_save = new QPushButton(tr("Save"));
    m_save->setToolTip(tr("Save the picture shown now."));
    r1->addWidget(m_save);
    m_autoStart = new QCheckBox(tr("Start without VIS"));
    m_autoStart->setToolTip(tr("Start a picture by itself when its sync pulses repeat at one mode's line timing "
                               "(you joined after the VIS header), as MMSSTV does. The picture starts at the line "
                               "where it was found."));
    r1->addWidget(m_autoStart);
    r1->addStretch(1);
    v->addLayout(r1);

    r1 = new QHBoxLayout();
    r1->addWidget(new QLabel(tr("Offset")));
    m_offset = new QSpinBox();
    m_offset->setRange(-300, 300);
    m_offset->setSuffix(tr(" Hz"));
    m_offset->setToolTip(tr("How far the received tones are above (+) or below (-) where they should be (sync "
                            "1200, black 1500, white 2300 Hz). Click the small waterfall at the middle of the "
                            "signal (1900 Hz) or use the mouse wheel there for small steps."));
    r1->addWidget(m_offset);
    m_autoOffset = new QCheckBox(tr("Auto"));
    m_autoOffset->setToolTip(tr("Correct the offset by itself from the 1900 Hz VIS leader and the 1200 Hz sync "
                                "pulses (added to the offset set here)."));
    r1->addWidget(m_autoOffset);
    m_offsetInfo = new QLabel();
    m_offsetInfo->setToolTip(tr("Offset in use: the one set here plus the automatic correction."));
    r1->addWidget(m_offsetInfo);
    r1->addStretch(1);
    v->addLayout(r1);

    auto *mid = new QSplitter(Qt::Horizontal);
    m_view = new ImageView(ImageView::Fit::Window);
    m_view->setObjectName(QStringLiteral("sstvRxView"));
    m_view->setPlaceholder(tr("Received SSTV pictures appear here.\nCommon frequencies: 14.230, 14.233, 21.340, "
                              "28.680, 7.171 (LSB in some regions), 3.845 MHz; ISS events on 145.800 MHz FM."));
    mid->addWidget(m_view);
    m_gallery = new QListWidget();
    m_gallery->setViewMode(QListView::IconMode);
    m_gallery->setIconSize(QSize(120, 90));
    m_gallery->setResizeMode(QListView::Adjust);
    m_gallery->setMovement(QListView::Static);
    m_gallery->setMinimumWidth(100);
    m_gallery->setToolTip(tr("Received pictures. Click to show, double-click to open the file, "
                             "right-click... use the folder button to see them all."));
    mid->addWidget(m_gallery);
    mid->setStretchFactor(0, 4);
    mid->setStretchFactor(1, 1);
    v->addWidget(mid, 1);

    m_wf = new WaterfallWidget();
    m_wf->setMaximumHeight(110);
    m_wf->setToolTip(tr("Lines: sync 1200, black 1500, centre 1900, white 2300 Hz, moved by the offset. Click or "
                        "drag to put the centre on the middle of the signal; mouse wheel = 1 Hz steps. With Auto "
                        "on, the next VIS header or sync pulses refine it from where you put it."));
    v->addWidget(m_wf);
    auto *r3 = new QHBoxLayout();
    m_status = new QLabel();
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    r3->addWidget(m_status, 1);
    auto *folder = new QPushButton(tr("Folder"));
    folder->setToolTip(tr("Open the folder with the received pictures."));
    r3->addWidget(folder);
    v->addLayout(r3);

    connect(m_decode, &QPushButton::toggled, m_sstv, &ModemEngine::setDecoding);
    connect(m_autoSlant, &QCheckBox::toggled, m_sstv, &SstvEngine::setAutoSlant);
    connect(m_trimTx, &QCheckBox::toggled, m_sstv, &SstvEngine::setTrimOnTx);
    connect(m_autoStart, &QCheckBox::toggled, m_sstv, &SstvEngine::setAutoStart);
    connect(m_autoOffset, &QCheckBox::toggled, m_sstv, &SstvEngine::setAutoOffset);
    connect(m_offset, &QSpinBox::valueChanged, m_sstv, [this](int v) { m_sstv->setOffsetHz(v); });
    // Clicking / wheeling the waterfall: that is where the middle (1900 Hz) of the signal is.
    const auto tuneTo = [this](double hz) { m_sstv->setOffsetHz(hz - 1900.0); };
    connect(m_wf, &WaterfallWidget::clicked, this, tuneTo);
    connect(m_wf, &WaterfallWidget::nudged, this, tuneTo);
    connect(m_trim, &QSpinBox::valueChanged, m_sstv, [this](int v) { m_sstv->setSlantPpm(v); });
    connect(m_startNow,
            &QPushButton::clicked,
            this,
            [this]() { m_sstv->startManual(m_manualMode->currentData().toInt()); });
    connect(m_stop, &QPushButton::clicked, m_sstv, &SstvEngine::stopImage);
    // Picked by hand (not when it follows a received picture): decode the kept audio again.
    connect(m_manualMode,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                if (m_sstv->canRedecode())
                    m_sstv->redecode(m_manualMode->itemData(i).toInt());
            });
    connect(m_tryAll,
            &QPushButton::clicked,
            this,
            [this]()
            {
                m_sstv->tryAllModes();
                m_tryAll->setEnabled(false);
            });
    connect(m_sstv, &SstvEngine::tryAllDone, this, &SstvPanel::showTryResults);
    connect(m_sstv,
            &SstvEngine::redecoded,
            this,
            [this](int mode)
            {
                const int i = m_manualMode->findData(mode);
                if (i >= 0)
                    m_manualMode->setCurrentIndex(i);
                for (int k = 0; m_tryList && k < m_tryList->count(); ++k)
                {
                    QListWidgetItem *it = m_tryList->item(k);
                    it->setSelected(it->data(Qt::UserRole).toInt() == mode);
                }
            });
    connect(m_save,
            &QPushButton::clicked,
            this,
            [this]()
            {
                const QImage img = m_view->image();
                const int mode = m_sstv->rxMode() >= 0 ? m_sstv->rxMode() : 0;
                const QString p = m_sstv->saveImage(img, mode, QStringLiteral("saved"));
                m_status->setText(p.isEmpty() ? tr("Nothing to save.")
                                              : tr("Saved %1").arg(QDir::toNativeSeparators(p)));
            });
    connect(folder,
            &QPushButton::clicked,
            this,
            []() { QDesktopServices::openUrl(QUrl::fromLocalFile(AppPaths::sstv())); });
    connect(m_gallery,
            &QListWidget::itemClicked,
            this,
            [this](QListWidgetItem *it) { m_view->setImage(QImage(it->data(Qt::UserRole).toString())); });
    connect(m_gallery,
            &QListWidget::itemDoubleClicked,
            this,
            [](QListWidgetItem *it)
            { QDesktopServices::openUrl(QUrl::fromLocalFile(it->data(Qt::UserRole).toString())); });
    return w;
}

QWidget *SstvPanel::buildTx()
{
    auto *box = new QGroupBox(tr("Transmit"));
    auto *v = new QVBoxLayout(box);
    m_txWarn = new QLabel();
    m_txWarn->setWordWrap(true);
    m_txWarn->setStyleSheet(QStringLiteral("color: #ffb060;"));
    v->addWidget(m_txWarn);

    auto *r1 = new QHBoxLayout();
    auto *open = new QPushButton(tr("Open..."));
    auto *paste = new QPushButton(tr("Paste"));
    paste->setToolTip(tr("Use the picture on the clipboard."));
    auto *useRx = new QPushButton(tr("Use shown"));
    useRx->setToolTip(tr("Send back the picture shown on the left (e.g. a reply with your overlay)."));
    r1->addWidget(open);
    r1->addWidget(paste);
    r1->addWidget(useRx);
    v->addLayout(r1);

    auto *r2 = new QHBoxLayout();
    r2->addWidget(new QLabel(tr("Mode")));
    m_txMode = new QComboBox();
    for (int i = 0; i < sstv::ModeCount; ++i)
        m_txMode->addItem(QStringLiteral("%1  (%2 s)")
                              .arg(QLatin1String(sstv::info(i).name))
                              .arg(qRound(sstv::imageSeconds(i) + 0.9)),
                          i);
    r2->addWidget(m_txMode, 1);
    m_txFollow = new QCheckBox(tr("Follow received"));
    m_txFollow->setToolTip(tr("When a picture comes in with a VIS header (Robot 36, Scottie 1, ...), the send mode "
                              "changes to that mode, so you answer in the mode the other station used."));
    m_txFollow->setChecked(m_settings->value(QStringLiteral("SSTV/TxFollowRx"), true).toBool());
    connect(m_txFollow,
            &QCheckBox::toggled,
            this,
            [this](bool on) { m_settings->setValue(QStringLiteral("SSTV/TxFollowRx"), on); });
    r2->addWidget(m_txFollow);
    v->addLayout(r2);

    // Picture text: a choice of the usual SSTV exchanges, each one editable.
    auto *msgBox = new QGroupBox(tr("Picture text"));
    auto *mv = new QVBoxLayout(msgBox);
    auto *mg = new QGridLayout();
    m_msgGroup = new QButtonGroup(this);
    for (int i = 0; i < kMsgCount; ++i)
    {
        auto *rb = new QRadioButton(tr(kMsgChoices[i].label));
        rb->setToolTip(tr(kMsgChoices[i].tip));
        rb->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed); // never squashed
        m_msgGroup->addButton(rb, i);
        mg->addWidget(rb, i / 4, i % 4);
    }
    mv->addLayout(mg);
    auto *r3 = new QHBoxLayout();
    m_overlay = new QLineEdit();
    m_overlay->setToolTip(tr("Drawn along the bottom of the picture. Edit it to change this choice's text "
                             "(kept for next time).\n{MYCALL} {CALL} {RST} {GRID} {DATE} {TIME} are filled in "
                             "(date and time in UTC)."));
    r3->addWidget(m_overlay, 1);
    auto *dflt = new QToolButton();
    dflt->setText(tr("Default"));
    dflt->setToolTip(tr("Put this choice's text back to the original."));
    r3->addWidget(dflt);
    mv->addLayout(r3);
    auto *r4 = new QHBoxLayout();
    r4->addWidget(new QLabel(tr("Call")));
    m_call = new QLineEdit();
    m_call->setPlaceholderText(tr("other station"));
    r4->addWidget(m_call, 2);
    r4->addWidget(new QLabel(tr("RST")));
    m_rst = new QLineEdit(m_settings->value(QStringLiteral("SSTV/Rst"), QStringLiteral("595")).toString());
    m_rst->setObjectName(QStringLiteral("sstvRst"));
    m_rst->setMaxLength(5);
    m_rst->setMaximumWidth(60);
    m_rst->setToolTip(tr("Report sent as {RST} (SSTV: readability, strength, picture quality; 595 = perfect)."));
    r4->addWidget(m_rst);
    m_autoRst = new QCheckBox(tr("Auto"));
    m_autoRst->setObjectName(QStringLiteral("sstvAutoRst"));
    m_autoRst->setToolTip(tr("Fill RST from the QSO log's RST sent (the measured report, or what you typed "
                             "there). Typing in this box keeps your value until you tick Auto again."));
    m_autoRst->setChecked(m_settings->value(QStringLiteral("SSTV/AutoRst"), true).toBool());
    r4->addWidget(m_autoRst);
    mv->addLayout(r4);
    auto *r4b = new QHBoxLayout();
    m_stamp = new QCheckBox(tr("Timestamp"));
    m_stamp->setToolTip(tr("Put the date and time on the picture (taken when Send is pressed)."));
    m_stamp->setChecked(m_settings->value(QStringLiteral("SSTV/Stamp"), false).toBool());
    r4b->addWidget(m_stamp);
    m_stampZone = new QComboBox();
    m_stampZone->addItem(tr("UTC"), 0);
    m_stampZone->addItem(tr("Local time"), 1);
    m_stampZone->setCurrentIndex(m_settings->value(QStringLiteral("SSTV/StampLocal"), false).toBool() ? 1 : 0);
    r4b->addWidget(m_stampZone);
    m_stampPos = new QComboBox();
    m_stampPos->addItem(tr("Top right"), int(Qt::AlignRight));
    m_stampPos->addItem(tr("Top left"), int(Qt::AlignLeft));
    m_stampPos->addItem(tr("Top centre"), int(Qt::AlignHCenter));
    m_stampPos->setCurrentIndex(
        std::clamp(m_settings->value(QStringLiteral("SSTV/StampPos"), 0).toInt(), 0, m_stampPos->count() - 1));
    r4b->addWidget(m_stampPos);
    r4b->addStretch(1);
    mv->addLayout(r4b);
    // Keeps its full height in a short window; the preview below gives way instead.
    msgBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    v->addWidget(msgBox);
    v->addWidget(buildBoxes());

    // Which choice: saved, or worked out from the single text line of 0.5.0 and older.
    int choice = m_settings->value(QStringLiteral("SSTV/MsgChoice"), -1).toInt();
    if (choice < 0 || choice >= kMsgCount)
    {
        const QString old
            = m_settings->value(QStringLiteral("SSTV/Overlay"), QLatin1String(kMsgChoices[kMsgAnswer].text)).toString();
        if (old.trimmed().isEmpty())
            choice = kMsgNone;
        else if (old == QLatin1String(kMsgChoices[kMsgAnswer].text))
            choice = kMsgAnswer;
        else
        {
            choice = kMsgCustom;
            if (!m_settings->contains(msgKey(kMsgCustom)))
                m_settings->setValue(msgKey(kMsgCustom), old);
        }
    }
    m_msgGroup->button(choice)->setChecked(true);
    showMsgChoice(choice);

    // Preview the timestamp minute by minute.
    m_stampTimer = new QTimer(this);
    m_stampTimer->setInterval(15000);
    connect(m_stampTimer, &QTimer::timeout, this, [this]() { updatePreview(); });
    if (m_stamp->isChecked())
        m_stampTimer->start();
    m_stampZone->setEnabled(m_stamp->isChecked());
    m_stampPos->setEnabled(m_stamp->isChecked());

    connect(m_msgGroup,
            &QButtonGroup::idClicked,
            this,
            [this](int id)
            {
                m_settings->setValue(QStringLiteral("SSTV/MsgChoice"), id);
                showMsgChoice(id);
                updatePreview();
            });
    connect(dflt,
            &QToolButton::clicked,
            this,
            [this]()
            {
                const int id = m_msgGroup->checkedId();
                if (id < 0)
                    return;
                m_settings->remove(msgKey(id));
                showMsgChoice(id);
                updatePreview();
            });
    connect(m_rst,
            &QLineEdit::textEdited,
            this,
            [this](const QString &t)
            {
                // an emptied box goes back to Auto
                m_rstTyped = !t.trimmed().isEmpty();
                if (!m_rstTyped)
                    setLogRst(m_logRst);
            });
    connect(m_autoRst,
            &QCheckBox::toggled,
            this,
            [this](bool on)
            {
                m_settings->setValue(QStringLiteral("SSTV/AutoRst"), on);
                if (on)
                {
                    m_rstTyped = false;
                    setLogRst(m_logRst);
                }
            });
    connect(m_rst,
            &QLineEdit::textChanged,
            this,
            [this](const QString &t)
            {
                m_settings->setValue(QStringLiteral("SSTV/Rst"), t.trimmed());
                updatePreview();
            });
    connect(m_stamp,
            &QCheckBox::toggled,
            this,
            [this](bool on)
            {
                m_settings->setValue(QStringLiteral("SSTV/Stamp"), on);
                m_stampZone->setEnabled(on);
                m_stampPos->setEnabled(on);
                if (on)
                    m_stampTimer->start();
                else
                    m_stampTimer->stop();
                updatePreview();
            });
    connect(m_stampZone,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                m_settings->setValue(QStringLiteral("SSTV/StampLocal"), i == 1);
                updatePreview();
            });
    connect(m_stampPos,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                m_settings->setValue(QStringLiteral("SSTV/StampPos"), i);
                updatePreview();
            });

    m_preview = new ImageView(ImageView::Fit::Window);
    m_preview->setMinimumSize(160, 90);
    m_preview->setObjectName(QStringLiteral("sstvTxPreview"));
    m_preview->setToolTip(tr("What will be sent (shown at 4:3 like the receiving end). Drag a Custom box to move "
                             "it, drag one of its corners to resize it."));
    v->addWidget(m_preview, 1);
    m_preview->setBoxesEditable(true);
    pushEditBoxes();
    connect(m_preview,
            &ImageView::boxMoved,
            this,
            [this](int i, const QRectF &r)
            {
                if (i < 0 || i >= kBoxCount)
                    return;
                m_boxes[i].geom = r;
                updatePreview();
            });
    connect(m_preview, &ImageView::boxReleased, this, [this](int i) { saveBox(i); });

    auto *r5 = new QHBoxLayout();
    m_send = new QPushButton(tr("Send"));
    m_send->setStyleSheet(QStringLiteral("font-weight: bold;"));
    m_abort = new QPushButton(tr("Abort"));
    r5->addWidget(m_send);
    r5->addWidget(m_abort);
    v->addLayout(r5);
    m_progress = new QProgressBar();
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(true);
    v->addWidget(m_progress);
    auto *r6 = new QHBoxLayout();
    r6->addWidget(new QLabel(tr("TX level")));
    m_txLevel = new TxLevelSlider();
    m_txLevel->setSliderToolTip(tr("Picture audio level sent to wfview, in dB below full level (0.5 dB steps; "
                                   "Page Up/Down 3 dB)."));
    r6->addWidget(m_txLevel, 1);
    v->addLayout(r6);
    auto *r7 = new QHBoxLayout();
    m_tools = new TxToolButtons([this]() { return m_sstv->txLevel(); },
                                [this](double level) { m_sstv->setTxLevel(level); },
                                []()
                                {
                                    TxTools::TestSignal s;
                                    s.hz = 1900.0; // middle of the 1500-2300 Hz picture tones
                                    return s;
                                },
                                true);
    r7->addWidget(m_tools);
    r6->insertWidget(0, m_tools->autoLevelButton()); // left of the TX level slider
    m_cwIdAfter = new QCheckBox(tr("CW ID after picture"));
    m_cwIdAfter->setToolTip(tr("Send your CW ID right after each picture, without dropping PTT (like MMSSTV). "
                               "Text, speed and pitch: Options > Tune tone, CW ID and Auto TX level."));
    r7->addWidget(m_cwIdAfter);
    r7->addStretch(1);
    v->addLayout(r7);
    auto *note = new QLabel(tr("A picture keeps the transmitter on for up to several minutes: "
                               "consider lower power for the long modes. Tune sends a steady 1750 Hz tone "
                               "to set the level."));
    note->setWordWrap(true);
    note->setEnabled(false);
    v->addWidget(note);

    connect(open,
            &QPushButton::clicked,
            this,
            [this]()
            {
                const QString start = m_settings->value(QStringLiteral("SSTV/TxDir"), QDir::homePath()).toString();
                const QString p = QFileDialog::getOpenFileName(
                    this, tr("Picture to send"), start, tr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"));
                if (p.isEmpty())
                    return;
                m_settings->setValue(QStringLiteral("SSTV/TxDir"), QFileInfo(p).absolutePath());
                m_settings->setValue(QStringLiteral("SSTV/TxImage"), p);
                loadTxImage(QImage(p));
            });
    connect(paste,
            &QPushButton::clicked,
            this,
            [this]()
            {
                const QImage img = QApplication::clipboard()->image();
                if (!img.isNull())
                    loadTxImage(img);
            });
    connect(useRx, &QPushButton::clicked, this, [this]() { loadTxImage(m_view->image()); });
    connect(m_txMode,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                m_sstv->setTxMode(m_txMode->itemData(i).toInt());
                updatePreview();
            });
    connect(m_overlay,
            &QLineEdit::textChanged,
            this,
            [this](const QString &t)
            {
                const int id = m_msgGroup->checkedId();
                if (id > kMsgNone)
                {
                    if (t == QLatin1String(kMsgChoices[id].text))
                        m_settings->remove(msgKey(id));
                    else
                        m_settings->setValue(msgKey(id), t);
                }
                updatePreview();
            });
    connect(m_call,
            &QLineEdit::textChanged,
            this,
            [this](const QString &t)
            {
                m_sstv->setCall(t.trimmed().toUpper());
                updatePreview();
            });
    connect(m_send, &QPushButton::clicked, this, [this]() { m_sstv->sendImage(composeTx()); });
    connect(m_abort, &QPushButton::clicked, m_sstv, &ModemEngine::abortTx);
    connect(m_txLevel, &TxLevelSlider::levelChanged, this, [this](double level) { m_sstv->setTxLevel(level); });
    connect(m_txLevel, &TxLevelSlider::levelChanged, m_tools, &TxToolButtons::levelChanged);
    connect(m_cwIdAfter, &QCheckBox::toggled, m_sstv, &SstvEngine::setCwIdAfter);
    return box;
}

void SstvPanel::loadTxImage(const QImage &img)
{
    if (img.isNull())
    {
        // A plain test card until a picture is chosen.
        QImage card(320, 240, QImage::Format_RGB32);
        QPainter p(&card);
        static const QColor bars[]
            = {Qt::white, Qt::yellow, Qt::cyan, Qt::green, Qt::magenta, Qt::red, Qt::blue, Qt::black};
        for (int i = 0; i < 8; ++i)
            p.fillRect(i * 40, 0, 40, 160, bars[i]);
        QLinearGradient g(0, 0, 320, 0);
        g.setColorAt(0, Qt::black);
        g.setColorAt(1, Qt::white);
        p.fillRect(0, 160, 320, 80, g);
        p.end();
        m_txSource = card;
    }
    else
        m_txSource = img;
    updatePreview();
}

void SstvPanel::showMsgChoice(int id)
{
    const QSignalBlocker b(m_overlay);
    if (id <= kMsgNone)
    {
        m_overlay->clear();
        m_overlay->setEnabled(false);
        m_overlay->setPlaceholderText(tr("no text"));
        return;
    }
    m_overlay->setEnabled(true);
    m_overlay->setPlaceholderText(id == kMsgCustom ? tr("your text, e.g. {CALL} de {MYCALL} {GRID}") : QString());
    m_overlay->setText(m_settings->value(msgKey(id), QLatin1String(kMsgChoices[id].text)).toString());
}

QString SstvPanel::fillText(QString text, const QDateTime &utc) const
{
    const QString grid = m_settings->value(QStringLiteral("Station/MyGrid")).toString().trimmed().toUpper();
    text.replace(QStringLiteral("{MYCALL}"), m_sstv->myCall(), Qt::CaseInsensitive);
    text.replace(QStringLiteral("{CALL}"), m_sstv->call(), Qt::CaseInsensitive);
    text.replace(QStringLiteral("{RST}"), m_rst->text().trimmed(), Qt::CaseInsensitive);
    text.replace(QStringLiteral("{GRID}"), grid, Qt::CaseInsensitive);
    text.replace(QStringLiteral("{DATE}"), utc.toString(QStringLiteral("yyyy-MM-dd")), Qt::CaseInsensitive);
    text.replace(QStringLiteral("{TIME}"), utc.toString(QStringLiteral("HHmm'z'")), Qt::CaseInsensitive);
    // A placeholder left empty (no call yet, no grid) must not leave double spaces.
    return text.simplified();
}

QImage SstvPanel::composeTx() const
{
    QImage out = SstvEngine::fitToMode(m_txSource, m_sstv->txMode());
    const QDateTime utc = QDateTime::currentDateTimeUtc();
    const QString text = m_msgGroup->checkedId() > kMsgNone ? fillText(m_overlay->text(), utc) : QString();
    const bool stamp = m_stamp->isChecked();
    bool anyBox = false;
    for (const TxBox &b : m_boxes)
        anyBox = anyBox || b.on;
    if (text.isEmpty() && !stamp && !anyBox)
        return out;
    QPainter p(&out);
    p.setRenderHint(QPainter::TextAntialiasing);
    if (!text.isEmpty())
    {
        // Big and bold along the bottom, always at the normal size: a long message wraps onto more
        // lines and the band grows upward. Only past half the picture does the size step down a little
        // (never below 75%), and anything still left over is cut with "...".
        const int normalPx = std::max(10, out.height() / 11);
        const int textW = out.width() - 8;
        const int maxBand = out.height() / 2;
        QFont f(QStringLiteral("Arial"));
        f.setBold(true);
        QStringList lines;
        int lineH = 1;
        for (int px = normalPx; px >= normalPx * 3 / 4; --px)
        {
            f.setPixelSize(px);
            lines = wrapLines(text, f, textW);
            lineH = QFontMetrics(f).lineSpacing();
            if (int(lines.size()) * lineH + 6 <= maxBand)
                break;
        }
        const int maxLines = std::max(1, (maxBand - 6) / lineH);
        if (int(lines.size()) > maxLines)
        {
            // Still too long: keep what fits and end the last line with "...".
            const QFontMetrics fm(f);
            lines = lines.mid(0, maxLines);
            lines.last() = fm.elidedText(lines.last() + QStringLiteral(" ..."), Qt::ElideRight, textW);
        }
        p.setFont(f);
        const int band = int(lines.size()) * lineH + 6;
        p.fillRect(0, out.height() - band, out.width(), band, QColor(0, 0, 0, 170));
        p.setPen(Qt::white);
        int y = out.height() - band + 3;
        for (const QString &l : lines)
        {
            p.drawText(QRect(4, y, textW, lineH), Qt::AlignHCenter | Qt::AlignVCenter, l);
            y += lineH;
        }
    }
    // Custom 1 then Custom 2 (on top), over the picture text; the timestamp stays on top of all.
    for (int i = 0; i < kBoxCount; ++i)
        drawBox(p, out, i, utc);
    if (stamp)
    {
        const bool local = m_stampZone->currentData().toInt() == 1;
        const QString when = local ? QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                                   : utc.toString(QStringLiteral("yyyy-MM-dd HH:mm 'UTC'"));
        const QFont f = fitFont(when, out.width() - 8, std::max(9, out.height() / 18));
        p.setFont(f);
        const QFontMetrics fm(f);
        const int w = fm.horizontalAdvance(when) + 10, h = fm.height() + 4;
        const int align = m_stampPos->currentData().toInt();
        const int x = align == Qt::AlignLeft ? 0 : align == Qt::AlignRight ? out.width() - w : (out.width() - w) / 2;
        const QRect r(x, 0, w, h);
        p.fillRect(r, QColor(0, 0, 0, 150));
        p.setPen(QColor(255, 235, 120));
        p.drawText(r, Qt::AlignCenter, when);
    }
    return out;
}

void SstvPanel::updatePreview()
{
    m_preview->setImage(composeTx());
}

void SstvPanel::addThumb(const QString &path, const QImage &img)
{
    if (img.isNull())
        return;
    auto *it = new QListWidgetItem(
        QIcon(QPixmap::fromImage(img.scaled(120, 90, Qt::IgnoreAspectRatio, Qt::SmoothTransformation))),
        QFileInfo(path).completeBaseName().left(15));
    it->setData(Qt::UserRole, path);
    it->setToolTip(QDir::toNativeSeparators(path));
    m_gallery->insertItem(0, it);
    while (m_gallery->count() > 60)
        delete m_gallery->takeItem(m_gallery->count() - 1);
}

void SstvPanel::updateMarkers()
{
    const double off = m_sstv->autoOffset() ? m_sstv->totalOffsetHz() : m_sstv->offsetHz();
    m_wf->setMarker(1900.0 + off, 800.0);
    m_wf->setGuides({1200.0 + off, 1500.0 + off, 2300.0 + off}, {tr("sync"), tr("black"), tr("white")});
    if (m_sstv->autoOffset())
        m_offsetInfo->setText(tr("in use %1%2 Hz").arg(off >= 0 ? QStringLiteral("+") : QString()).arg(qRound(off)));
    else
        m_offsetInfo->clear();
}

void SstvPanel::showTryResults(const QVector<SstvTryResult> &results, double keptSec)
{
    m_tryAll->setEnabled(m_sstv->canRedecode());
    if (results.isEmpty())
        return;
    if (!m_tryDlg)
    {
        m_tryDlg = new QDialog(this);
        m_tryDlg->setObjectName(QStringLiteral("sstvTryDialog"));
        m_tryDlg->setWindowTitle(tr("SSTV: try all modes"));
        auto *v = new QVBoxLayout(m_tryDlg);
        m_tryInfo = new QLabel();
        m_tryInfo->setWordWrap(true);
        v->addWidget(m_tryInfo);
        m_tryList = new QListWidget();
        m_tryList->setObjectName(QStringLiteral("sstvTryList"));
        m_tryList->setViewMode(QListView::IconMode);
        m_tryList->setIconSize(QSize(160, 120));
        m_tryList->setGridSize(QSize(190, 175));
        m_tryList->setResizeMode(QListView::Adjust);
        m_tryList->setMovement(QListView::Static);
        m_tryList->setWordWrap(true);
        m_tryList->setSelectionMode(QAbstractItemView::SingleSelection);
        m_tryList->setToolTip(tr("Click a mode to decode the kept audio in it (shown on the left; Save keeps it)."));
        v->addWidget(m_tryList, 1);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
        v->addWidget(bb);
        connect(bb, &QDialogButtonBox::rejected, m_tryDlg, &QDialog::hide);
        connect(m_tryList,
                &QListWidget::itemClicked,
                this,
                [this](QListWidgetItem *it) { m_sstv->redecode(it->data(Qt::UserRole).toInt()); });
        m_tryDlg->resize(840, 620);
    }
    m_tryList->clear();
    QString bestName;
    for (const SstvTryResult &r : results)
    {
        const QString name = QLatin1String(sstv::info(r.mode).name);
        if (r.best)
            bestName = name;
        // Shown at 4:3, as received pictures are.
        QPixmap px;
        if (!r.image.isNull())
            px = QPixmap::fromImage(r.image.scaled(160, 120, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        QString text = tr("%1%2\n%3% steady syncs\n%4 of %5 lines")
                           .arg(r.best ? tr("Best: ") : QString(), name)
                           .arg(qRound(r.score * 100.0))
                           .arg(r.lines)
                           .arg(r.height);
        auto *it = new QListWidgetItem(QIcon(px), text);
        it->setData(Qt::UserRole, r.mode);
        it->setToolTip(tr("%1: %2% of the lines had their sync at the locked line timing (%3% found anywhere)%4")
                           .arg(name)
                           .arg(qRound(r.score * 100.0))
                           .arg(qRound(r.syncFraction * 100.0))
                           .arg(r.r > 0 ? tr(", RSV %1 %2 without S").arg(r.r).arg(r.v) : QString()));
        if (r.best)
        {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
        }
        m_tryList->addItem(it);
    }
    m_tryInfo->setText(
        bestName.isEmpty()
            ? tr("%1 s of kept audio tried in every mode: none had steady syncs (no SSTV picture, or too weak). "
                 "Click a mode to look at it anyway.")
                  .arg(qRound(keptSec))
            : tr("%1 s of kept audio tried in every mode, best first: <b>%2</b> is used. A mode whose line time is a "
                 "whole multiple of the real one (Robot 72 on a Robot 36 picture) can score almost as high; the "
                 "shorter one is picked. Click another to use it.")
                  .arg(qRound(keptSec))
                  .arg(bestName));
    m_tryDlg->show();
    m_tryDlg->raise();
}

void SstvPanel::sync()
{
    const QSignalBlocker b1(m_decode), b2(m_autoSlant), b3(m_trim), b4(m_txMode), b7(m_autoStart), b8(m_offset),
        b9(m_autoOffset), b10(m_cwIdAfter), b11(m_trimTx);
    m_decode->setChecked(m_sstv->decoding());
    m_autoSlant->setChecked(m_sstv->autoSlant());
    m_autoStart->setChecked(m_sstv->autoStart());
    m_autoOffset->setChecked(m_sstv->autoOffset());
    if (!m_offset->hasFocus())
        m_offset->setValue(qRound(m_sstv->offsetHz()));
    m_cwIdAfter->setChecked(m_sstv->cwIdAfter());
    updateMarkers();
    m_trim->setValue(qRound(m_sstv->slantPpm()));
    m_txMode->setCurrentIndex(m_txMode->findData(m_sstv->txMode()));
    m_trimTx->setChecked(m_sstv->trimOnTx());
    updateTrimTxNote();
    m_txLevel->setLevel(m_sstv->txLevel());
    if (!m_call->hasFocus() && m_call->text() != m_sstv->call())
    {
        const QSignalBlocker b6(m_call);
        m_call->setText(m_sstv->call());
    }
    updatePreview();
}

void SstvPanel::syncTx(bool on)
{
    m_send->setEnabled(!on && m_ready && m_canTx);
    m_tools->setTransmitAllowed(m_ready && m_canTx);
    m_abort->setEnabled(on);
    m_txMode->setEnabled(!on);
    if (!on)
    {
        m_progress->setValue(0);
        m_progress->setFormat(QString());
        m_preview->setMarkerLine(-1.0);
    }
    else
        m_preview->setMarkerLine(0.0);
    // The picture is composed when Send is pressed: no box editing while it goes out.
    m_preview->setBoxesEditable(!on);
    if (m_boxGroup)
        m_boxGroup->setEnabled(!on);
    m_wf->setTransmitting(on);
}

void SstvPanel::setRadioState(bool ready, bool canTransmit, const QString &mode)
{
    m_ready = ready;
    m_canTx = canTransmit;
    const bool audioMode = RadioModes::kind(mode) == RadioModes::Kind::Unknown || RadioModes::carriesAudio(mode)
        || mode.toUpper().contains(QLatin1String("FM"));
    if (!ready)
        m_txWarn->setText(tr("Not connected."));
    else if (!canTransmit)
        m_txWarn->setText(tr("The server reports this radio as receive only."));
    else if (!audioMode)
        m_txWarn->setText(
            tr("The radio is in %1: SSTV needs USB/LSB, a data mode (DIGU/DIGL, DATA-U/DATA-L) or FM.").arg(mode));
    else
        m_txWarn->clear();
    m_txWarn->setVisible(!m_txWarn->text().isEmpty());
    syncTx(m_sstv->transmitting());
}

void SstvPanel::addSpectrumLine(const QVector<float> &db, double hzPerBin)
{
    if (isVisible())
        m_wf->addLine(db, hzPerBin);
}

void SstvPanel::saveState() { }

void SstvPanel::updateTrimTxNote()
{
    if (!m_sstv->trimOnTx())
    {
        m_trimTxNote->clear();
        return;
    }
    const int mode = m_sstv->txMode();
    const int ppm = qRound(m_sstv->slantPpm());
    const double px = sstv::leanPixels(mode, ppm);
    const QString name = QString::fromLatin1(sstv::info(mode).name);
    if (ppm == 0)
        m_trimTxNote->setText(tr("(Trim is 0 ppm: nothing to correct)"));
    else if (px < 1.5)
        m_trimTxNote->setText(
            tr("(%1 ppm moves a %2 picture %3 px: too small to matter)").arg(ppm).arg(name).arg(px, 0, 'f', 1));
    else
        m_trimTxNote->setText(tr("(%1 ppm: corrects about %2 px of lean on %3)").arg(ppm).arg(qRound(px)).arg(name));
}

QWidget *SstvPanel::buildBoxes()
{
    m_boxGroup = new QGroupBox(tr("Custom boxes"));
    m_boxGroup->setToolTip(tr("Two more boxes on the picture, each with text or a picture (a logo, a photo, a "
                              "picture of text). Drag a box on the preview below to move it, a corner to "
                              "resize it. The layout is kept for the next picture and the next start."));
    auto *g = new QGridLayout(m_boxGroup);
    g->setColumnStretch(2, 1);
    for (int i = 0; i < kBoxCount; ++i)
    {
        TxBox &b = m_boxes[i];
        b.on = m_settings->value(boxKey(i, "On"), false).toBool();
        b.picture = m_settings->value(boxKey(i, "Kind"), QStringLiteral("text")).toString() == QLatin1String("picture");
        b.text = m_settings->value(boxKey(i, "Text"), QLatin1String(kBoxDefaultText[i])).toString();
        b.imagePath = m_settings->value(boxKey(i, "Image")).toString();
        const QColor c(m_settings->value(boxKey(i, "Colour"), QStringLiteral("#ffffff")).toString());
        b.colour = c.isValid() ? c : QColor(Qt::white);
        b.background = m_settings->value(boxKey(i, "Background"), true).toBool();
        bool ok[4] = {false, false, false, false};
        const sstvbox::Frac saved{m_settings->value(boxKey(i, "X")).toDouble(&ok[0]),
                                  m_settings->value(boxKey(i, "Y")).toDouble(&ok[1]),
                                  m_settings->value(boxKey(i, "W")).toDouble(&ok[2]),
                                  m_settings->value(boxKey(i, "H")).toDouble(&ok[3])};
        const sstvbox::Frac f
            = (ok[0] && ok[1] && ok[2] && ok[3]) ? sstvbox::clamp(saved, kBoxDefault[i]) : kBoxDefault[i];
        b.geom = QRectF(f.x, f.y, f.w, f.h);

        const QString n = QString::number(i + 1);
        b.onBox = new QCheckBox(tr("Custom %1").arg(i + 1));
        b.onBox->setObjectName(QStringLiteral("sstvBox%1On").arg(n));
        b.onBox->setChecked(b.on);
        b.onBox->setToolTip(tr("Put box %1 on the picture.").arg(i + 1));
        b.kind = new QComboBox();
        b.kind->setObjectName(QStringLiteral("sstvBox%1Kind").arg(n));
        b.kind->addItem(tr("Text"));
        b.kind->addItem(tr("Picture"));
        b.kind->setCurrentIndex(b.picture ? 1 : 0);
        b.edit = new QLineEdit();
        b.edit->setObjectName(QStringLiteral("sstvBox%1Text").arg(n));
        b.pick = new QPushButton(tr("Pick..."));
        b.pick->setObjectName(QStringLiteral("sstvBox%1Pick").arg(n));
        b.pick->setToolTip(tr("Choose the picture for this box (shown whole, the shape kept)."));
        b.useShown = new QPushButton(tr("Use shown"));
        b.useShown->setObjectName(QStringLiteral("sstvBox%1UseShown").arg(n));
        b.useShown->setToolTip(tr("Put the received picture shown on the left in this box (e.g. their picture "
                                  "in a corner of your reply). A copy is kept, so it stays after a restart."));
        b.colourBtn = new QToolButton();
        b.colourBtn->setObjectName(QStringLiteral("sstvBox%1Colour").arg(n));
        b.colourBtn->setToolTip(tr("Text colour"));
        b.bg = new QCheckBox(tr("Background"));
        b.bg->setObjectName(QStringLiteral("sstvBox%1Background").arg(n));
        b.bg->setToolTip(tr("A dark see-through background behind the box, so it reads on any picture."));
        b.bg->setChecked(b.background);
        b.note = new QLabel();
        b.note->setObjectName(QStringLiteral("sstvBox%1Note").arg(n));
        b.note->setStyleSheet(QStringLiteral("color: #ffb060;"));
        b.note->setWordWrap(true);
        g->addWidget(b.onBox, i * 2, 0);
        g->addWidget(b.kind, i * 2, 1);
        g->addWidget(b.edit, i * 2, 2);
        g->addWidget(b.pick, i * 2, 3);
        g->addWidget(b.useShown, i * 2, 4);
        g->addWidget(b.colourBtn, i * 2, 5);
        g->addWidget(b.bg, i * 2, 6);
        g->addWidget(b.note, i * 2 + 1, 0, 1, 7);
        if (b.picture)
            loadBoxImage(i);
        syncBoxUi(i);

        connect(b.onBox,
                &QCheckBox::toggled,
                this,
                [this, i](bool on)
                {
                    m_boxes[i].on = on;
                    saveBox(i);
                    syncBoxUi(i);
                    pushEditBoxes();
                    updatePreview();
                });
        connect(b.kind,
                &QComboBox::activated,
                this,
                [this, i](int k)
                {
                    m_boxes[i].picture = k == 1;
                    if (m_boxes[i].picture)
                        loadBoxImage(i);
                    saveBox(i);
                    syncBoxUi(i);
                    updatePreview();
                });
        connect(b.edit,
                &QLineEdit::textEdited,
                this,
                [this, i](const QString &t)
                {
                    if (m_boxes[i].picture)
                        return;
                    m_boxes[i].text = t;
                    saveBox(i);
                    updatePreview();
                });
        connect(b.pick,
                &QPushButton::clicked,
                this,
                [this, i]()
                {
                    if (!m_boxes[i].picture)
                    {
                        editBoxText(i);
                        return;
                    }
                    const QString start
                        = m_boxes[i].imagePath.isEmpty()
                              ? m_settings->value(QStringLiteral("SSTV/TxDir"), QDir::homePath()).toString()
                              : QFileInfo(m_boxes[i].imagePath).absolutePath();
                    const QString p = QFileDialog::getOpenFileName(this,
                                                                   tr("Picture for Custom %1").arg(i + 1),
                                                                   start,
                                                                   tr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"));
                    if (p.isEmpty())
                        return;
                    m_boxes[i].imagePath = p;
                    loadBoxImage(i);
                    saveBox(i);
                    syncBoxUi(i);
                    updatePreview();
                });
        connect(b.useShown, &QPushButton::clicked, this, [this, i]() { useShownInBox(i); });
        connect(b.colourBtn,
                &QToolButton::clicked,
                this,
                [this, i]()
                {
                    const QColor c = QColorDialog::getColor(m_boxes[i].colour, this, tr("Text colour, Custom %1").arg(i + 1));
                    if (!c.isValid())
                        return;
                    m_boxes[i].colour = c;
                    saveBox(i);
                    syncBoxUi(i);
                    updatePreview();
                });
        connect(b.bg,
                &QCheckBox::toggled,
                this,
                [this, i](bool on)
                {
                    m_boxes[i].background = on;
                    saveBox(i);
                    updatePreview();
                });
    }
    m_boxGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    return m_boxGroup;
}

void SstvPanel::loadBoxImage(int i)
{
    TxBox &b = m_boxes[i];
    b.image = QImage();
    if (b.imagePath.isEmpty())
        return;
    QImage img(b.imagePath);
    if (img.isNull())
        return;
    if (img.width() > kBoxImageMax || img.height() > kBoxImageMax)
        img = img.scaled(kBoxImageMax, kBoxImageMax, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    b.image = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

void SstvPanel::useShownInBox(int i)
{
    TxBox &b = m_boxes[i];
    const QImage img = m_view ? m_view->image() : QImage();
    if (img.isNull())
    {
        b.note->setText(tr("Custom %1: no received picture is shown on the left yet.").arg(i + 1));
        b.note->setVisible(true);
        return;
    }
    // Kept as a file (not in the received-pictures folder itself, so it is not in the strip):
    // the box keeps it after a restart, the same as a picked one.
    QDir dir(AppPaths::sstv());
    dir.mkpath(QStringLiteral("boxes"));
    const QString path = dir.filePath(QStringLiteral("boxes/Custom%1-shown.png").arg(i + 1));
    if (!img.save(path, "PNG"))
    {
        b.note->setText(tr("Custom %1: could not save a copy of the shown picture: %2")
                            .arg(i + 1)
                            .arg(QDir::toNativeSeparators(path)));
        b.note->setVisible(true);
        return;
    }
    b.picture = true;
    {
        const QSignalBlocker blk(b.kind);
        b.kind->setCurrentIndex(1);
    }
    b.imagePath = path;
    loadBoxImage(i);
    saveBox(i);
    syncBoxUi(i);
    updatePreview();
}

void SstvPanel::editBoxText(int i)
{
    auto *dlg = new QDialog(this);
    dlg->setObjectName(QStringLiteral("sstvBoxTextDlg"));
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(tr("Text, Custom %1").arg(i + 1));
    auto *v = new QVBoxLayout(dlg);
    auto *help = new QLabel(tr("{MYCALL} {CALL} {RST} {GRID} {DATE} {TIME} are filled in (date and time in UTC). "
                               "Line breaks become spaces; the text is wrapped to fit the box."));
    help->setWordWrap(true);
    v->addWidget(help);
    auto *ed = new QPlainTextEdit();
    ed->setObjectName(QStringLiteral("sstvBoxTextEdit"));
    ed->setPlainText(m_boxes[i].text);
    ed->setMinimumSize(420, 120);
    v->addWidget(ed);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
    connect(dlg,
            &QDialog::accepted,
            this,
            [this, i, ed]()
            {
                QString t = ed->toPlainText();
                t.replace(QLatin1Char('\n'), QLatin1Char(' '));
                m_boxes[i].text = t.trimmed();
                saveBox(i);
                syncBoxUi(i);
                updatePreview();
            });
    dlg->open();
}

void SstvPanel::syncBoxUi(int i)
{
    TxBox &b = m_boxes[i];
    const QSignalBlocker blk(b.edit);
    b.kind->setEnabled(b.on);
    b.edit->setEnabled(b.on);
    b.bg->setEnabled(b.on);
    b.pick->setEnabled(b.on);
    b.pick->setText(b.picture ? tr("Pick...") : tr("Edit..."));
    b.pick->setToolTip(b.picture ? tr("Choose the picture for this box (shown whole, the shape kept).")
                                 : tr("Open the text in a bigger box, to see and edit all of it."));
    b.useShown->setEnabled(b.on && b.picture);
    b.colourBtn->setEnabled(b.on && !b.picture);
    b.colourBtn->setIcon(colourIcon(b.colour));
    if (b.picture)
    {
        b.edit->setReadOnly(true);
        b.edit->setText(b.imagePath.isEmpty() ? QString() : QFileInfo(b.imagePath).fileName());
        b.edit->setPlaceholderText(tr("Pick... a picture, or Use shown"));
        b.edit->setToolTip(QDir::toNativeSeparators(b.imagePath));
    }
    else
    {
        b.edit->setReadOnly(false);
        b.edit->setText(b.text);
        b.edit->setPlaceholderText(tr("text, e.g. {MYCALL} {GRID}"));
        b.edit->setToolTip(tr("%1\n\n{MYCALL} {CALL} {RST} {GRID} {DATE} {TIME} are filled in (date and time in "
                              "UTC). The text is as big as the box allows. Edit... shows all of it.")
                               .arg(b.text));
    }
    QString note;
    if (b.on && b.picture && b.imagePath.isEmpty())
        note = tr("Custom %1: pick a picture or Use shown (left out until then).").arg(i + 1);
    else if (b.on && b.picture && b.image.isNull())
        note = tr("Custom %1: picture not found or not readable: %2 (box left out).")
                   .arg(i + 1)
                   .arg(QDir::toNativeSeparators(b.imagePath));
    b.note->setText(note);
    b.note->setVisible(!note.isEmpty());
}

void SstvPanel::saveBox(int i)
{
    const TxBox &b = m_boxes[i];
    m_settings->setValue(boxKey(i, "On"), b.on);
    m_settings->setValue(boxKey(i, "Kind"), b.picture ? QStringLiteral("picture") : QStringLiteral("text"));
    m_settings->setValue(boxKey(i, "Text"), b.text);
    m_settings->setValue(boxKey(i, "Image"), b.imagePath);
    m_settings->setValue(boxKey(i, "Colour"), b.colour.name());
    m_settings->setValue(boxKey(i, "Background"), b.background);
    m_settings->setValue(boxKey(i, "X"), b.geom.x());
    m_settings->setValue(boxKey(i, "Y"), b.geom.y());
    m_settings->setValue(boxKey(i, "W"), b.geom.width());
    m_settings->setValue(boxKey(i, "H"), b.geom.height());
}

void SstvPanel::pushEditBoxes()
{
    if (!m_preview)
        return;
    QVector<QRectF> v;
    for (const TxBox &b : m_boxes)
        v << (b.on ? b.geom : QRectF());
    m_preview->setEditBoxes(v);
}

void SstvPanel::drawBox(QPainter &p, const QImage &out, int i, const QDateTime &utc) const
{
    const TxBox &b = m_boxes[i];
    if (!b.on)
        return;
    const QString text = b.picture ? QString() : fillText(b.text, utc);
    if (b.picture ? b.image.isNull() : text.isEmpty())
        return;
    const sstvbox::PixRect pr
        = sstvbox::toPixels(sstvbox::Frac{b.geom.x(), b.geom.y(), b.geom.width(), b.geom.height()}, out.width(), out.height());
    const QRect r(pr.x, pr.y, pr.w, pr.h);
    p.save();
    p.setClipRect(r);
    if (b.background)
        p.fillRect(r, QColor(0, 0, 0, 150));
    if (b.picture)
    {
        const sstvbox::PixRect f = sstvbox::fitAspect(b.image.width(), b.image.height(), pr);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(QRect(f.x, f.y, f.w, f.h), b.image);
        p.restore();
        return;
    }
    // Text: the biggest size whose lines fit the box, words kept whole where they can be.
    const int pad = 3;
    const int availW = std::max(4, r.width() - 2 * pad), availH = std::max(4, r.height() - 2 * pad);
    QFont f(QStringLiteral("Arial"));
    f.setBold(true);
    QStringList lines;
    int lineH = 1;
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool fits = false;
    for (int px = std::clamp(availH, 6, 200); px >= 6; --px)
    {
        f.setPixelSize(px);
        const QFontMetrics fm(f);
        bool wordsFit = true;
        for (const QString &w : words)
            wordsFit = wordsFit && fm.horizontalAdvance(w) <= availW;
        if (!wordsFit && px > 8)
            continue;
        lines = wrapLines(text, f, availW);
        lineH = fm.lineSpacing();
        if (int(lines.size()) * lineH <= availH)
        {
            fits = true;
            break;
        }
    }
    if (!fits)
    {
        // Smallest size and still too long: keep what fits and end with "...".
        const QFontMetrics fm(f);
        const int maxLines = std::max(1, availH / std::max(1, lineH));
        if (int(lines.size()) > maxLines)
        {
            lines = lines.mid(0, maxLines);
            lines.last() = fm.elidedText(lines.last() + QStringLiteral(" ..."), Qt::ElideRight, availW);
        }
    }
    p.setFont(f);
    p.setPen(b.colour);
    int y = r.top() + (r.height() - int(lines.size()) * lineH) / 2;
    for (const QString &l : lines)
    {
        p.drawText(QRect(r.left() + pad, y, availW, lineH), Qt::AlignHCenter | Qt::AlignVCenter, l);
        y += lineH;
    }
    p.restore();
}

void SstvPanel::setLogRst(const QString &rst)
{
    m_logRst = rst.trimmed();
    if (!m_autoRst || !m_autoRst->isChecked() || m_rstTyped || m_logRst.isEmpty())
        return;
    if (m_rst->text() != m_logRst)
        m_rst->setText(m_logRst);
    m_rst->setToolTip(tr("From the QSO log's RST sent (Auto). Report sent as {RST} (SSTV: readability, strength, "
                         "picture quality; 595 = perfect)."));
}
