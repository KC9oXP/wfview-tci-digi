#include "FtPanel.h"

#include "ClockSet.h"
#include "TxLevelSlider.h"
#include "TxTools.h"
#include "UiStyle.h"
#include "WaterfallWidget.h"
#include "WsjtxColoursDialog.h"
#include "WsjtxFiles.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int kMaxRows = 3000;
constexpr int kRoleDecode = Qt::UserRole + 1;
constexpr int kRoleKind = Qt::UserRole + 2;
// Row kinds (bits) for the Band Activity filter.
constexpr int kOther = 0;
constexpr int kCq = 1;
constexpr int kToMe = 2;
constexpr int kSeparator = 4;
constexpr int kOurTx = 8;
// Filter choices.
enum Filter
{
    ShowAll = 0,
    ShowCq = 1,
    ShowCqAndMe = 2,
    ShowMe = 3
};

// Row colours on the dark theme, after WSJT-X's: CQ green, calling us red, our transmissions
// yellow, the station we work blue.
const QColor kCqColour(0x1f, 0x4d, 0x2a);
const QColor kToMeColour(0x6b, 0x22, 0x22);
const QColor kTxColour(0x5a, 0x50, 0x14);
const QColor kDx(0x1f, 0x35, 0x5c);
const QColor kSep(0x2a, 0x2e, 0x34);

// a colour faded towards the list's background
QColor faded(const QColor &c, const QColor &base, double keep)
{
    const auto mix = [keep](int a, int b) { return qRound(a * keep + b * (1.0 - keep)); };
    return QColor(mix(c.red(), base.red()), mix(c.green(), base.green()), mix(c.blue(), base.blue()));
}

QString hms(qint64 ms, bool ft4)
{
    // FT4 slots start on half seconds; WSJT-X shows whole seconds for both.
    Q_UNUSED(ft4);
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::utc()).toString(QStringLiteral("HHmmss"));
}
} // namespace

FtPanel::FtPanel(FtEngine *engine, QSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_e(engine)
    , m_settings(settings)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);

    m_libBanner = new QLabel();
    m_libBanner->setWordWrap(true);
    m_libBanner->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_libBanner->setStyleSheet(QStringLiteral("QLabel { background-color: #5a1e1e; color: #ffe0e0; padding: 6px; }"));
    v->addWidget(m_libBanner);
    m_modeBanner = new QLabel();
    m_modeBanner->setObjectName(QStringLiteral("ftModeBanner"));
    m_modeBanner->setWordWrap(true);
    m_modeBanner->setStyleSheet(
        QStringLiteral("QLabel { background-color: #8b1a1a; color: #ffffff; font-weight: bold; padding: 6px; }"));
    m_modeBanner->hide();
    v->addWidget(m_modeBanner);
    const auto showLibrary = [this]()
    {
        if (!m_e->libraryChecked())
        {
            m_libBanner->setText(tr("Loading the FT8/FT4 decoder..."));
            m_libBanner->setStyleSheet(
                QStringLiteral("QLabel { background-color: #3a3a20; color: #f0f0d0; padding: 6px; }"));
            m_libBanner->show();
            return;
        }
        if (m_e->libraryReady())
        {
            m_libBanner->hide();
            return;
        }
        m_libBanner->setStyleSheet(
            QStringLiteral("QLabel { background-color: #5a1e1e; color: #ffe0e0; padding: 6px; }"));
        m_libBanner->show();
        m_libBanner->setText(
            tr("<b>FT8/FT4 cannot run: the decoder library is missing.</b><br>%1<br>"
               "It is built from engine/wsjtx with build-ftx.sh (see the README).")
                .arg(m_e->libraryError().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    };
    showLibrary();
    connect(m_e, &FtEngine::libraryStateChanged, this, showLibrary);

    v->addWidget(buildTop());

    // Band Activity | Rx Frequency
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto makeTable = [&](const QString &name)
    {
        auto *t = new QTableWidget(0, 5);
        t->setObjectName(name);
        t->setHorizontalHeaderLabels({tr("UTC"), tr("dB"), tr("DT"), tr("Freq"), tr("Message")});
        t->verticalHeader()->hide();
        t->verticalHeader()->setDefaultSectionSize(QFontMetrics(mono).height() + 2);
        t->setFont(mono);
        t->setShowGrid(false);
        t->setWordWrap(false);
        t->setSelectionBehavior(QAbstractItemView::SelectRows);
        t->setSelectionMode(QAbstractItemView::SingleSelection);
        t->setEditTriggers(QAbstractItemView::NoEditTriggers);
        t->horizontalHeader()->setStretchLastSection(true);
        const int w = QFontMetrics(mono).horizontalAdvance(QLatin1Char('0'));
        t->setColumnWidth(0, w * 8);
        t->setColumnWidth(1, w * 5);
        t->setColumnWidth(2, w * 5);
        t->setColumnWidth(3, w * 6);
        t->setToolTip(tr("Double-click a message to answer it (WSJT-X style): a CQ is answered with Tx1 "
                         "(or Tx2 with Skip Tx1), a message to you moves the exchange on.\n"
                         "Shift+double-click also moves your TX frequency when Hold Tx Freq is on.")
                      + QLatin1Char('\n')
                      + tr("Right-click: match this tab's time to a station whose clock is far off."));
        connect(t, &QTableWidget::cellDoubleClicked, this, [this, t](int row, int) { rowActivated(t, row); });
        t->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(t, &QTableWidget::customContextMenuRequested, this, [this, t](const QPoint &p) { rowMenu(t, p); });
        return t;
    };
    m_band = makeTable(QStringLiteral("ftBandActivity"));
    m_rx = makeTable(QStringLiteral("ftRxFrequency"));
    auto *panes = new QSplitter(Qt::Horizontal);
    auto wrap = [](const QString &title, QWidget *w)
    {
        auto *box = new QWidget();
        auto *l = new QVBoxLayout(box);
        l->setContentsMargins(0, 0, 0, 0);
        auto *lab = new QLabel(QStringLiteral("<b>%1</b>").arg(title));
        l->addWidget(lab);
        l->addWidget(w, 1);
        return box;
    };
    {
        // Band Activity with its filter: what to show, and a text to find (call, prefix, grid ...).
        auto *box = new QWidget();
        auto *l = new QVBoxLayout(box);
        l->setContentsMargins(0, 0, 0, 0);
        auto *head = new QHBoxLayout();
        head->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Band Activity"))));
        head->addStretch(1);
        head->addWidget(new QLabel(tr("Show")));
        m_filter = new QComboBox();
        m_filter->setObjectName(QStringLiteral("ftFilter"));
        m_filter->addItem(tr("All"), ShowAll);
        m_filter->addItem(tr("CQ only"), ShowCq);
        m_filter->addItem(tr("CQ and calls to me"), ShowCqAndMe);
        m_filter->addItem(tr("Calls to me only"), ShowMe);
        m_filter->setToolTip(tr("Which decodes Band Activity shows. Rx Frequency always shows everything near "
                                "your Rx frequency and everything to or from you."));
        head->addWidget(m_filter);
        m_find = new QLineEdit();
        m_find->setObjectName(QStringLiteral("ftFind"));
        m_find->setPlaceholderText(tr("Find (call, prefix, grid, DX...)"));
        m_find->setClearButtonEnabled(true);
        m_find->setMaximumWidth(220);
        m_find->setToolTip(tr("Only lines containing this text (any case), e.g. a call, \"JA\", a grid or \"POTA\". "
                              "Several words separated by spaces: lines with any of them."));
        head->addWidget(m_find);
        l->addLayout(head);
        l->addWidget(m_band, 1);
        panes->addWidget(box);
        if (m_settings)
        {
            m_filter->setCurrentIndex(
                std::max(0, m_filter->findData(m_settings->value(QStringLiteral("FT/Filter"), 0).toInt())));
            m_find->setText(m_settings->value(QStringLiteral("FT/Find")).toString());
        }
        connect(m_filter,
                &QComboBox::currentIndexChanged,
                this,
                [this](int)
                {
                    if (m_settings)
                        m_settings->setValue(QStringLiteral("FT/Filter"), m_filter->currentData().toInt());
                    applyFilter();
                });
        connect(m_find,
                &QLineEdit::textChanged,
                this,
                [this](const QString &t)
                {
                    if (m_settings)
                        m_settings->setValue(QStringLiteral("FT/Find"), t);
                    applyFilter();
                });
    }
    panes->addWidget(wrap(tr("Rx Frequency"), m_rx));
    panes->setStretchFactor(0, 3);
    panes->setStretchFactor(1, 2);

    m_wf = new WaterfallWidget();
    m_wf->setToolTip(tr("Click: Rx frequency.  Right-click (or Shift+click): Tx frequency.  Ctrl+click: both.\n"
                        "Click a dot (Bins): Tx in the middle of that slot.\n"
                        "Ctrl+right-click: the waterfall menu (Live, Back 1 minute, Save picture)."));
    m_wf->setRightClickTunes(true);
    connect(m_wf, &WaterfallWidget::rightClicked, this, [this](double hz) { m_e->setTxHz(hz); });
    connect(m_wf,
            &WaterfallWidget::binClicked,
            this,
            [this](double centre) { m_e->setTxHz(centre - ftx::centreOffsetHz(m_e->mode())); });

    auto *split = new QSplitter(Qt::Vertical);
    split->addWidget(panes);
    split->addWidget(m_wf);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    v->addWidget(split, 1);
    v->addWidget(buildBottom());

    // ---- wiring
    connect(m_e, &ModemEngine::settingsChanged, this, &FtPanel::syncSettings);
    connect(m_e, &ModemEngine::statusChanged, m_status, &QLabel::setText);
    connect(m_e, &FtEngine::qsoChanged, this, &FtPanel::syncQso);
    connect(m_e, &FtEngine::slotChanged, this, &FtPanel::syncSlot);
    connect(m_e, &FtEngine::txEnabledChanged, this, &FtPanel::syncSlot);
    connect(m_e, &ModemEngine::transmittingChanged, this, &FtPanel::syncSlot);
    connect(m_e, &FtEngine::decoded, this, &FtPanel::addDecodes);
    connect(m_e, &FtEngine::txStarted, this, &FtPanel::addTx);
    connect(m_wf,
            &WaterfallWidget::clicked,
            this,
            [this](double hz)
            {
                const Qt::KeyboardModifiers mods = QApplication::keyboardModifiers();
                if (mods & Qt::ControlModifier)
                {
                    m_e->setRxHz(hz);
                    m_e->setTxHz(hz);
                }
                else if (mods & Qt::ShiftModifier)
                    m_e->setTxHz(hz);
                else
                    m_e->setRxHz(hz);
            });
    auto *clock = new QTimer(this);
    clock->setInterval(250);
    connect(clock, &QTimer::timeout, this, &FtPanel::syncSlot);
    clock->start();

    if (m_settings)
    {
        m_band->horizontalHeader()->restoreState(m_settings->value(QStringLiteral("FT/BandHeader")).toByteArray());
        m_rx->horizontalHeader()->restoreState(m_settings->value(QStringLiteral("FT/RxHeader")).toByteArray());
        split->restoreState(m_settings->value(QStringLiteral("FT/Split")).toByteArray());
        panes->restoreState(m_settings->value(QStringLiteral("FT/Panes")).toByteArray());
        split->setObjectName(QStringLiteral("ftSplit"));
        panes->setObjectName(QStringLiteral("ftPanes"));
    }
    syncSettings();
    syncQso();
    syncSlot();
}

QWidget *FtPanel::buildTop()
{
    auto *w = new QWidget();
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    m_mode = new QComboBox();
    m_mode->setObjectName(QStringLiteral("ftMode"));
    m_mode->addItem(QStringLiteral("FT8"), 0);
    m_mode->addItem(QStringLiteral("FT4"), 1);
    m_mode->setToolTip(tr("FT8: 15 s periods, about -21 dB.  FT4: 7.5 s periods for contests, about -17.5 dB."));
    h->addWidget(new QLabel(tr("Mode")));
    h->addWidget(m_mode);

    m_monitor = new UiStyle::DecodeButton();
    UiStyle::decodeButton(m_monitor);
    m_monitor->setObjectName(QStringLiteral("ftMonitor"));
    m_monitor->setToolTip(tr("Monitor: decode every period with WSJT-X's decoder (USB / data mode). "
                             "The PC clock must be right to well under a second."));
    h->addWidget(m_monitor);
    m_erase = new QPushButton(tr("Erase"));
    m_erase->setToolTip(tr("Clear both panes (Band Activity and Rx Frequency)."));
    h->addWidget(m_erase);
    h->addWidget(new QLabel(tr("Decode")));
    m_depth = new QComboBox();
    m_depth->addItem(tr("Fast"), 1);
    m_depth->addItem(tr("Normal"), 2);
    m_depth->addItem(tr("Deep"), 3);
    m_depth->setToolTip(tr("WSJT-X's decoding depth. Deep finds the most signals and takes the longest."));
    h->addWidget(m_depth);
    m_ap = new QCheckBox(tr("AP"));
    m_ap->setToolTip(tr("A-priori decoding (WSJT-X \"Enable AP\"): uses the calls of the QSO in progress to dig "
                        "out weaker replies. Marked a1..a7 after the message."));
    h->addWidget(m_ap);
    h->addSpacing(12);

    m_enableTx = new QPushButton(tr("Enable Tx"));
    m_enableTx->setObjectName(QStringLiteral("ftEnableTx"));
    UiStyle::greenWhenOn(m_enableTx);
    m_enableTx->setToolTip(tr("Transmit the next message in your periods (Tx even/1st). Off after the first 73 / "
                              "RR73 with Auto Seq, by the Tx watchdog, and always when the app starts."));
    h->addWidget(m_enableTx);
    m_halt = new QPushButton(tr("Halt Tx"));
    m_halt->setObjectName(QStringLiteral("ftHalt"));
    m_halt->setToolTip(tr("Stop transmitting now and turn Enable Tx off."));
    m_halt->setStyleSheet(QStringLiteral("QPushButton { background-color: #5a2020; color: #ffd8d8; }"));
    h->addWidget(m_halt);
    m_log = new QPushButton(tr("Log QSO"));
    m_log->setToolTip(tr("Log the QSO in the QSO log now (DX call, grid, reports, FT8/FT4)."));
    h->addWidget(m_log);
    m_options = new QPushButton(tr("Options..."));
    h->addWidget(m_options);
    m_colours = new QPushButton(tr("Colors..."));
    m_colours->setObjectName(QStringLiteral("ftColours"));
    m_colours->setToolTip(tr("Decode colours (new DXCC, grid, call, zone ..., as in WSJT-X) and WSJT-X's log files."));
    m_colours->setEnabled(false);
    h->addWidget(m_colours);
    h->addWidget(new QLabel(tr("Waterfall")));
    m_wfWidth = new QComboBox();
    m_wfWidth->setObjectName(QStringLiteral("ftWaterfallWidth"));
    m_wfWidth->addItem(tr("Filter width"), 0);
    for (int hz : {3000, 3500, 4000, 4500, 5000})
        m_wfWidth->addItem(tr("0-%1 Hz").arg(hz), hz);
    m_wfWidth->setToolTip(tr("How wide the waterfall is. Filter width: follows the radio's receive filter when "
                             "wfview reports it (else 3000 Hz). It always reaches your Rx and Tx frequencies."));
    if (m_settings)
        m_wfWidth->setCurrentIndex(
            std::max(0, m_wfWidth->findData(m_settings->value(QStringLiteral("FT/WaterfallWidth"), 0).toInt())));
    h->addWidget(m_wfWidth);
    connect(m_wfWidth,
            &QComboBox::currentIndexChanged,
            this,
            [this](int)
            {
                if (m_settings)
                    m_settings->setValue(QStringLiteral("FT/WaterfallWidth"), m_wfWidth->currentData().toInt());
                syncRange();
            });
    m_bins = new QCheckBox(tr("Bins"));
    m_bins->setObjectName(QStringLiteral("ftBins"));
    m_bins->setToolTip(tr("Outline side-by-side slots on the waterfall, each exactly as wide as a signal (FT8 50 Hz, "
                          "FT4 83.3 Hz): the closest stations can sit without overlapping. Click the dot in the "
                          "middle of a free one to put your Tx signal in the middle of it."));
    m_bins->setChecked(!m_settings || m_settings->value(QStringLiteral("FT/Bins"), true).toBool());
    h->addWidget(m_bins);
    connect(m_bins,
            &QCheckBox::toggled,
            this,
            [this](bool on)
            {
                if (m_settings)
                    m_settings->setValue(QStringLiteral("FT/Bins"), on);
                syncMarkers();
            });
    m_autoLog = new QCheckBox(tr("Auto log"));
    m_autoLog->setObjectName(QStringLiteral("ftAutoLog"));
    m_autoLog->setToolTip(tr("On: every finished QSO is logged by itself, without asking (when the first 73 or RR73 "
                             "goes out). Off: you are asked first.\nThe same setting as \"When a QSO ends\" in "
                             "Options, which can also turn logging off."));
    h->addWidget(m_autoLog);
    connect(m_autoLog, &QCheckBox::toggled, this, [this](bool on) { m_e->setLogMode(on ? 1 : 0); });
    h->addStretch(1);
    m_clock = new QLabel();
    m_clock->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    // Fixed width: a changing width would lay the whole tab out again every second.
    m_clock->setMinimumWidth(
        QFontMetrics(m_clock->font()).horizontalAdvance(QStringLiteral("00:00:00  Rx period 00/7.5 s ")));
    h->addWidget(m_clock);
    m_slotBar = new QProgressBar();
    m_slotBar->setTextVisible(false);
    m_slotBar->setMinimumWidth(30); // gives way first, so the row fits a smaller window
    m_slotBar->setMaximumWidth(160);
    m_slotBar->setMaximumHeight(14);
    m_slotBar->setRange(0, 1000);
    h->addWidget(m_slotBar);

    connect(m_mode,
            &QComboBox::currentIndexChanged,
            this,
            [this](int) { m_e->setMode(m_mode->currentData().toInt() == 1 ? ftx::Mode::FT4 : ftx::Mode::FT8); });
    connect(m_monitor, &QPushButton::toggled, m_e, &ModemEngine::setDecoding);
    connect(m_erase,
            &QPushButton::clicked,
            this,
            [this]()
            {
                m_band->setRowCount(0);
                m_rx->setRowCount(0);
                m_lastBandSlot = m_lastRxSlot = -1;
            });
    connect(
        m_depth, &QComboBox::currentIndexChanged, this, [this](int) { m_e->setDepth(m_depth->currentData().toInt()); });
    connect(m_ap, &QCheckBox::toggled, m_e, &FtEngine::setApDecoding);
    connect(m_enableTx, &QPushButton::toggled, m_e, &FtEngine::setTxEnabled);
    connect(m_halt, &QPushButton::clicked, m_e, &FtEngine::haltTx);
    connect(m_log, &QPushButton::clicked, m_e, &FtEngine::logQsoNow);
    connect(m_options, &QPushButton::clicked, this, &FtPanel::editOptions);
    connect(m_colours,
            &QPushButton::clicked,
            this,
            [this]()
            {
                if (!m_wsjtx)
                    return;
                WsjtxColoursDialog dlg(m_wsjtx, this);
                dlg.exec();
            });
    return w;
}

QWidget *FtPanel::buildBottom()
{
    auto *w = new QWidget();
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);

    // ---- left: station, DX, frequencies, switches
    auto *left = new QGridLayout();
    int r = 0;
    const auto callValidator
        = new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[A-Za-z0-9/]{0,13}")), this);
    m_myCall = new QLineEdit();
    m_myCall->setValidator(callValidator);
    m_myCall->setMaximumWidth(110);
    m_myCall->setToolTip(tr("Your call (shared with the other tabs)."));
    m_myGrid = new QLineEdit();
    m_myGrid->setMaximumWidth(80);
    m_myGrid->setToolTip(tr("Your grid locator (4 or 6 characters; 4 are sent). Shared with WSPR, PSK Reporter "
                            "and the QSO log."));
    left->addWidget(new QLabel(tr("My call")), r, 0);
    left->addWidget(m_myCall, r, 1);
    left->addWidget(new QLabel(tr("My grid")), r, 2);
    left->addWidget(m_myGrid, r, 3);
    ++r;
    m_dxCall = new QLineEdit();
    m_dxCall->setObjectName(QStringLiteral("ftDxCall"));
    m_dxCall->setValidator(callValidator);
    m_dxCall->setMaximumWidth(110);
    m_dxGrid = new QLineEdit();
    m_dxGrid->setMaximumWidth(80);
    left->addWidget(new QLabel(tr("Call")), r, 0);
    left->addWidget(m_dxCall, r, 1);
    left->addWidget(new QLabel(tr("Grid")), r, 2);
    left->addWidget(m_dxGrid, r, 3);
    ++r;
    m_rpt = new QSpinBox();
    m_rpt->setRange(-50, 49);
    m_rpt->setToolTip(tr("Report sent (set from the station's SNR when you answer or it calls you)."));
    m_rcvd = new QLabel();
    m_rcvd->setToolTip(tr("Report received from the DX station."));
    left->addWidget(new QLabel(tr("Rpt")), r, 0);
    left->addWidget(m_rpt, r, 1);
    left->addWidget(new QLabel(tr("Rcvd")), r, 2);
    left->addWidget(m_rcvd, r, 3);
    ++r;
    m_txHz = new QSpinBox();
    m_txHz->setObjectName(QStringLiteral("ftTxHz"));
    m_txHz->setRange(int(FtEngine::kFtMinHz), int(FtEngine::kFtMaxHz));
    m_txHz->setSuffix(tr(" Hz"));
    m_rxHz = new QSpinBox();
    m_rxHz->setObjectName(QStringLiteral("ftRxHz"));
    m_rxHz->setRange(int(FtEngine::kFtMinHz), int(FtEngine::kFtMaxHz));
    m_rxHz->setSuffix(tr(" Hz"));
    m_txFromRx = new QPushButton(tr("Tx \u2190 Rx"));
    m_txFromRx->setToolTip(tr("Set the Tx frequency to the Rx frequency."));
    m_rxFromTx = new QPushButton(tr("Rx \u2190 Tx"));
    m_rxFromTx->setToolTip(tr("Set the Rx frequency to the Tx frequency."));
    left->addWidget(new QLabel(tr("Tx")), r, 0);
    left->addWidget(m_txHz, r, 1);
    left->addWidget(m_txFromRx, r, 2, 1, 2);
    ++r;
    left->addWidget(new QLabel(tr("Rx")), r, 0);
    left->addWidget(m_rxHz, r, 1);
    left->addWidget(m_rxFromTx, r, 2, 1, 2);
    ++r;
    m_hold = new QCheckBox(tr("Hold Tx Freq"));
    m_hold->setToolTip(tr("Keep the Tx frequency when you double-click a station (call off its frequency)."));
    m_autoAnswer = new QCheckBox(tr("Auto answer"));
    m_autoAnswer->setObjectName(QStringLiteral("ftAutoAnswer"));
    m_autoAnswer->setToolTip(tr("When Enable Tx is off and a station calls you, answer it on its own (as if you "
                                "double-clicked its message) and turn Enable Tx on."));
    m_txFirst = new QCheckBox(tr("Tx even/1st"));
    m_txFirst->setObjectName(QStringLiteral("ftTxFirst"));
    m_txFirst->setToolTip(tr("Transmit in the first period of each pair (FT8 :00 and :30). Set for you when you "
                             "double-click a station."));
    m_autoSeq = new QCheckBox(tr("Auto Seq"));
    m_autoSeq->setToolTip(tr("Move through the exchange on its own as replies are decoded, as WSJT-X does."));
    auto *sw = new QHBoxLayout();
    sw->addWidget(m_hold);
    sw->addWidget(m_autoAnswer);
    sw->addWidget(m_txFirst);
    sw->addWidget(m_autoSeq);
    left->addLayout(sw, r, 0, 1, 4);
    ++r;
    auto *lvl = new QHBoxLayout();
    m_tools = new TxToolButtons([this]() { return m_e->txLevel(); },
                                [this](double level) { m_e->setTxLevel(level); },
                                [this]()
                                {
                                    // FT8 / FT4 are one constant tone at a time: one tone at the Tx frequency.
                                    TxTools::TestSignal s;
                                    s.hz = m_e->txHz();
                                    return s;
                                });
    lvl->addWidget(m_tools);
    lvl->addWidget(m_tools->autoLevelButton());
    lvl->addWidget(new QLabel(tr("TX level")));
    m_level = new TxLevelSlider();
    m_level->setSliderToolTip(tr("Audio level sent to wfview, in dB below full level. FT8/FT4 want little or no ALC."));
    lvl->addWidget(m_level, 1);
    left->addLayout(lvl, r, 0, 1, 4);
    ++r;
    h->addLayout(left);

    // ---- right: the six messages
    auto *box = new QGroupBox(tr("Messages"));
    auto *g = new QGridLayout(box);
    auto *group = new QButtonGroup(this);
    const QString tips[6] = {tr("Tx1: answer a CQ with your grid"),
                             tr("Tx2: the report"),
                             tr("Tx3: R and the report"),
                             tr("Tx4: RR73 (or RRR, see Options)"),
                             tr("Tx5: 73"),
                             tr("Tx6: CQ")};
    for (int i = 0; i < 6; ++i)
    {
        m_next[i] = new QRadioButton(tr("Tx%1").arg(i + 1));
        m_next[i]->setToolTip(tr("%1. Selected: the next message sent.").arg(tips[i]));
        group->addButton(m_next[i], i + 1);
        m_txEdit[i] = new QLineEdit();
        m_txEdit[i]->setObjectName(QStringLiteral("ftTx%1").arg(i + 1));
        m_txEdit[i]->setMaxLength(37);
        m_txEdit[i]->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_txEdit[i]->setToolTip(tr("%1. You can type your own (free text: up to 13 characters).").arg(tips[i]));
        m_now[i] = new QPushButton(tr("Now"));
        m_now[i]->setToolTip(tr("Send this message from this period (if it is still starting) or the next of yours, "
                                "and turn Enable Tx on."));
        m_now[i]->setMaximumWidth(m_now[i]->fontMetrics().horizontalAdvance(QStringLiteral("Now")) + 24);
        g->addWidget(m_next[i], i, 0);
        g->addWidget(m_txEdit[i], i, 1);
        g->addWidget(m_now[i], i, 2);
        const int n = i + 1;
        connect(m_now[i], &QPushButton::clicked, this, [this, n]() { m_e->sendNow(n); });
        connect(
            m_txEdit[i], &QLineEdit::editingFinished, this, [this, n, i]() { m_e->setTxText(n, m_txEdit[i]->text()); });
    }
    connect(group, &QButtonGroup::idClicked, m_e, &FtEngine::setNextTx);
    m_gen = new QPushButton(tr("Generate Std Msgs"));
    m_gen->setToolTip(tr("Make Tx1..Tx6 again from the calls, grids and report (drops your own edits)."));
    m_cq = new QPushButton(tr("CQ"));
    m_cq->setToolTip(tr("Call CQ: Tx6 next and Enable Tx on."));
    m_clearDx = new QPushButton(tr("Clear DX"));
    m_clearDx->setToolTip(tr("Clear the DX call, grid and reports."));
    auto *gb = new QHBoxLayout();
    gb->addWidget(m_gen);
    gb->addWidget(m_cq);
    gb->addWidget(m_clearDx);
    gb->addStretch(1);
    g->addLayout(gb, 6, 0, 1, 3);
    h->addWidget(box, 1);

    // ---- status
    auto *st = new QVBoxLayout();
    m_status = new QLabel();
    m_status->setWordWrap(true);
    m_info = new QLabel();
    m_info->setWordWrap(true);
    m_clockHint = new QLabel();
    m_clockHint->setWordWrap(true);
    st->addWidget(m_status);
    st->addWidget(m_info);
    st->addWidget(m_clockHint);
    m_time = new QPushButton(tr("Time"));
    m_time->setObjectName(QStringLiteral("ftTime"));
    m_time->setToolTip(
        tr("The average DT of the stations heard shows how far off your PC clock is (each station counts once, "
           "stations far from the rest are left out). Set the PC clock by it, or move only this tab's time: onto "
           "the average, or onto one station whose clock is far off."));
    m_timeMenu = new QMenu(m_time);
    m_timeMenu->setObjectName(QStringLiteral("ftTimeMenu"));
    m_timeMenu->setToolTipsVisible(true);
    m_time->setMenu(m_timeMenu);
    connect(m_timeMenu, &QMenu::aboutToShow, this, &FtPanel::fillTimeMenu);
    connect(m_e, &FtEngine::timeChanged, this, &FtPanel::syncTime);
    st->addWidget(m_time);
    st->addStretch(1);
    auto *stw = new QWidget();
    stw->setLayout(st);
    stw->setMinimumWidth(220);
    stw->setMaximumWidth(340);
    h->addWidget(stw);

    // ---- wiring
    connect(m_myCall, &QLineEdit::textEdited, this, [this](const QString &t) { m_e->setMyCall(t.toUpper()); });
    connect(m_myGrid, &QLineEdit::editingFinished, this, [this]() { m_e->setGrid(m_myGrid->text()); });
    connect(m_dxCall, &QLineEdit::editingFinished, this, [this]() { m_e->setDx(m_dxCall->text(), m_dxGrid->text()); });
    connect(m_dxGrid, &QLineEdit::editingFinished, this, [this]() { m_e->setDx(m_dxCall->text(), m_dxGrid->text()); });
    connect(m_rpt, &QSpinBox::valueChanged, this, [this](int v) { m_e->setReportSent(v); });
    connect(m_txHz, &QSpinBox::valueChanged, this, [this](int v) { m_e->setTxHz(v); });
    connect(m_rxHz, &QSpinBox::valueChanged, this, [this](int v) { m_e->setRxHz(v); });
    connect(m_txFromRx, &QPushButton::clicked, this, [this]() { m_e->setTxHz(m_e->rxHz()); });
    connect(m_rxFromTx, &QPushButton::clicked, this, [this]() { m_e->setRxHz(m_e->txHz()); });
    connect(m_hold, &QCheckBox::toggled, m_e, &FtEngine::setHoldTxFreq);
    connect(m_autoAnswer, &QCheckBox::toggled, m_e, &FtEngine::setAutoAnswer);
    connect(m_txFirst, &QCheckBox::toggled, m_e, &FtEngine::setTxFirst);
    connect(m_autoSeq, &QCheckBox::toggled, m_e, &FtEngine::setAutoSeq);
    connect(m_level,
            &TxLevelSlider::levelChanged,
            this,
            [this](double l)
            {
                m_e->setTxLevel(l);
                m_tools->levelChanged(l);
            });
    connect(m_gen, &QPushButton::clicked, m_e, &FtEngine::generateStdMessages);
    connect(m_cq,
            &QPushButton::clicked,
            this,
            [this]()
            {
                m_e->callCq();
                m_e->setTxEnabled(true);
            });
    connect(m_clearDx, &QPushButton::clicked, m_e, &FtEngine::clearDx);
    return w;
}

void FtPanel::saveState()
{
    if (!m_settings)
        return;
    m_settings->setValue(QStringLiteral("FT/BandHeader"), m_band->horizontalHeader()->saveState());
    m_settings->setValue(QStringLiteral("FT/RxHeader"), m_rx->horizontalHeader()->saveState());
    if (auto *s = findChild<QSplitter *>(QStringLiteral("ftSplit")))
        m_settings->setValue(QStringLiteral("FT/Split"), s->saveState());
    if (auto *s = findChild<QSplitter *>(QStringLiteral("ftPanes")))
        m_settings->setValue(QStringLiteral("FT/Panes"), s->saveState());
}

int FtPanel::bandActivityRows() const
{
    return m_band->rowCount();
}

int FtPanel::rxFrequencyRows() const
{
    return m_rx->rowCount();
}

void FtPanel::setRadioState(bool ready, bool canTransmit, const QString &mode)
{
    Q_UNUSED(mode);
    m_ready = ready;
    m_canTx = ready && canTransmit;
    m_tools->setTransmitAllowed(m_canTx);
    syncSlot();
}

void FtPanel::addSpectrumLine(const QVector<float> &db, double hzPerBin)
{
    if (isVisible())
        m_wf->addLine(db, hzPerBin);
}

void FtPanel::syncMarkers()
{
    const double width = m_e->modeInfo().widthHz;
    // Around what the signal really covers: half a tone below the lowest tone to half a tone above the highest.
    const double centre = ftx::centreOffsetHz(m_e->mode());
    m_wf->setMarker(m_e->rxHz() + centre, width);
    m_wf->setTxMarker(m_e->txHz() + centre, width); // red; Rx is the yellow one
    m_wf->setBins(FtEngine::kFtMinHz, m_bins && m_bins->isChecked() ? width : 0.0, FtEngine::kFtMaxHz);
}

void FtPanel::setFilterHz(int lowHz, int highHz)
{
    m_filterHigh = std::max(std::abs(lowHz), std::abs(highHz));
    syncRange();
}

void FtPanel::syncRange()
{
    // Waterfall width: the radio's receive filter (when the server reports it) or the chosen width.
    int top = m_wfWidth ? m_wfWidth->currentData().toInt() : 0;
    if (top <= 0)
        top = m_filterHigh > 0 ? std::clamp(m_filterHigh, 2500, 5000) : 3000;
    top = std::max(top, int(std::ceil((std::max(m_e->rxHz(), m_e->txHz()) + m_e->modeInfo().widthHz) / 100.0)) * 100);
    m_wf->setRange(0.0, double(std::min(top, 5000)));
}

void FtPanel::setModeWarning(const QString &text)
{
    if (m_modeBanner->text() != text)
        m_modeBanner->setText(text);
    m_modeBanner->setVisible(!text.isEmpty());
}

void FtPanel::setWsjtx(WsjtxFiles *files)
{
    m_wsjtx = files;
    m_colours->setEnabled(files != nullptr);
}

void FtPanel::syncSettings()
{
    const QSignalBlocker b1(m_mode), b2(m_monitor), b3(m_depth), b4(m_ap), b5(m_txHz), b6(m_rxHz), b7(m_hold),
        bAa(m_autoAnswer), b8(m_txFirst), b9(m_autoSeq), b10(m_myGrid),
        bAl(m_autoLog);
    m_mode->setCurrentIndex(m_e->mode() == ftx::Mode::FT4 ? 1 : 0);
    m_monitor->setChecked(m_e->decoding());
    m_depth->setCurrentIndex(std::max(0, m_depth->findData(m_e->depth())));
    m_ap->setChecked(m_e->apDecoding());
    m_txHz->setValue(qRound(m_e->txHz()));
    m_rxHz->setValue(qRound(m_e->rxHz()));
    m_hold->setChecked(m_e->holdTxFreq());
    m_autoAnswer->setChecked(m_e->autoAnswer());
    m_txFirst->setChecked(m_e->txFirst());
    m_autoSeq->setChecked(m_e->autoSeq());
    m_autoLog->setChecked(m_e->logMode() == 1);
    if (!m_myGrid->hasFocus())
        m_myGrid->setText(m_e->grid());
    if (!m_myCall->hasFocus())
        m_myCall->setText(m_e->myCall());
    m_level->setLevel(m_e->txLevel());
    syncMarkers();
    syncRange();
}

void FtPanel::syncQso()
{
    const QSignalBlocker b1(m_rpt);
    if (!m_dxCall->hasFocus())
        m_dxCall->setText(m_e->dxCall());
    if (!m_dxGrid->hasFocus())
        m_dxGrid->setText(m_e->dxGrid());
    m_rpt->setValue(m_e->reportSent());
    m_rcvd->setText(m_e->reportRcvd());
    for (int i = 0; i < 6; ++i)
    {
        if (!m_txEdit[i]->hasFocus())
            m_txEdit[i]->setText(m_e->txText(i + 1));
        const QString style = m_e->txCustom(i + 1) ? QStringLiteral("QLineEdit { color: #ffd070; }") : QString();
        if (style != m_txStyle[i])
        {
            m_txStyle[i] = style;
            m_txEdit[i]->setStyleSheet(style);
        }
        const QSignalBlocker b(m_next[i]);
        m_next[i]->setChecked(m_e->nextTx() == i + 1);
    }
    if (!m_myCall->hasFocus())
        m_myCall->setText(m_e->myCall());
}

void FtPanel::syncSlot()
{
    const QSignalBlocker b(m_enableTx);
    m_enableTx->setChecked(m_e->txEnabled());
    m_enableTx->setEnabled(m_canTx && m_e->libraryReady());
    m_halt->setEnabled(m_e->txEnabled() || m_e->transmitting());
    const double period = m_e->modeInfo().periodSec;
    const qint64 now = m_e->nowMs(); // the PC clock, or the time this tab was matched to
    const qint64 slot = ftx::slotStart(m_e->mode(), now);
    const double sec = double(now - slot) / 1000.0;
    const bool ours = m_e->slotIsTx(slot);
    m_clock->setText(
        QStringLiteral("%1  %2 %3/%4 s")
            .arg(QDateTime::fromMSecsSinceEpoch(now, QTimeZone::utc()).toString(QStringLiteral("HH:mm:ss")),
                 ours ? tr("Tx period") : tr("Rx period"))
            .arg(int(sec))
            .arg(period, 0, 'g', 3));
    m_slotBar->setValue(int(1000.0 * sec / period));
    // Restyled only when the state changes (a style sheet set 4 times a second makes the tab sluggish).
    const int bar = m_e->transmitting() ? 2 : (ours && m_e->txEnabled() ? 1 : 0);
    if (bar != m_barState)
    {
        m_barState = bar;
        static const char *chunk[] = {"#2f7a4c", "#a08020", "#c02020"};
        m_slotBar->setStyleSheet(
            QStringLiteral("QProgressBar::chunk { background-color: %1; }").arg(QLatin1String(chunk[bar])));
    }
    if (m_e->transmitting() != m_wfTx)
    {
        m_wfTx = m_e->transmitting();
        m_wf->setTransmitting(m_wfTx);
    }
    QString info = m_e->slotState();
    if (!m_e->lastDecodeInfo().isEmpty())
        info += QStringLiteral("\n") + tr("Last: %1").arg(m_e->lastDecodeInfo());
    m_info->setText(info);
    syncTime();
}

// ---- time ---------------------------------------------------------------------

namespace
{
QString signedSec(double s)
{
    return (s >= 0.0 ? QStringLiteral("+") : QString()) + QString::number(s, 'f', 2);
}
} // namespace

void FtPanel::syncTime()
{
    const FtEngine::ClockCheck c = m_e->clockCheck();
    QString text;
    bool bad = false;
    if (c.dt.used > 0)
    {
        text = tr("DT average %1 s (%n station(s))", "", c.dt.used).arg(signedSec(c.dt.average));
        if (c.dt.ignored > 0)
            text += tr(", %n far off left out", "", c.dt.ignored);
        if (!c.dt.enough())
            text += QStringLiteral("\n")
                + tr("Too few stations yet to judge the PC clock (%1 needed).").arg(ftx::DtAverage::kMinStations);
        else if (m_e->audioDelayMs() == 0.0)
        {
            bad = std::fabs(c.errorSec) > 0.5;
            text += QStringLiteral("\n")
                + tr("This is the PC clock's error and the audio delay (not measured) together.");
        }
        else
        {
            bad = std::fabs(c.errorSec) > 0.5;
            text += QStringLiteral("\n")
                + (std::fabs(c.errorSec) < 0.1
                       ? tr("PC clock: on time")
                       : (c.errorSec > 0 ? tr("PC clock: about %1 s fast") : tr("PC clock: about %1 s slow"))
                             .arg(std::fabs(c.errorSec), 0, 'f', 2))
                + tr(" (audio delay %1 s taken off)").arg(m_e->audioDelayMs() / 1000.0, 0, 'f', 2);
        }
    }
    if (m_clockHint->text() != text)
        m_clockHint->setText(text);

    const int shift = m_e->timeShiftMs();
    QString label = tr("Time");
    if (shift != 0)
        label = tr("Time shifted %1 s: %2")
                    .arg(signedSec(shift / 1000.0),
                         m_e->timeShiftCall().isEmpty() ? tr("average") : m_e->timeShiftCall());
    if (m_time->text() != label)
        m_time->setText(label);
    const int style = (bad ? 1 : 0) | (shift != 0 ? 2 : 0);
    if (style != m_timeStyle)
    {
        m_timeStyle = style;
        m_clockHint->setStyleSheet(bad ? QStringLiteral("QLabel { color: #ffb050; }") : QString());
        m_time->setStyleSheet(shift != 0 ? QStringLiteral("QPushButton { background-color: #a08020; color: #000000; }")
                                         : QString());
        m_clock->setStyleSheet(shift != 0 ? QStringLiteral("QLabel { color: #ffb050; }") : QString());
    }
}

bool FtPanel::decodeAt(QTableWidget *table, int row, FtDecode &d) const
{
    const QTableWidgetItem *it = row >= 0 ? table->item(row, 0) : nullptr;
    const QVariant v = it ? it->data(kRoleDecode) : QVariant();
    if (!v.canConvert<FtDecode>())
        return false;
    d = v.value<FtDecode>();
    return true;
}

static QString decodeName(const FtDecode &d)
{
    const QString call = QString::fromStdString(ftx::parse(d.msg.toStdString()).from);
    return call.isEmpty() ? d.msg : call;
}

void FtPanel::rowMenu(QTableWidget *table, const QPoint &pos)
{
    FtDecode d;
    if (!decodeAt(table, table->rowAt(pos.y()), d))
        return;
    QMenu menu(this);
    QAction *match = menu.addAction(tr("Match this tab's time to %1 (DT %2 s)").arg(decodeName(d), signedSec(d.dt)));
    match->setEnabled(!m_e->transmitting());
    QAction *back = menu.addAction(tr("Back to the PC clock's time"));
    back->setEnabled(m_e->timeShiftMs() != 0 && !m_e->transmitting());
    QAction *chosen = menu.exec(table->viewport()->mapToGlobal(pos));
    if (chosen == match)
        m_e->matchStation(d);
    else if (chosen == back)
        m_e->clearTimeShift();
}

void FtPanel::fillTimeMenu()
{
    m_timeMenu->clear();
    const bool idle = !m_e->transmitting();
    const FtEngine::ClockCheck c = m_e->clockCheck();
    const bool good = c.dt.enough() && idle;

    QAction *a = m_timeMenu->addAction(tr("Set the PC clock by the average..."), this, &FtPanel::confirmSetPcClock);
    a->setObjectName(QStringLiteral("ftSetPcClock"));
    a->setEnabled(good && ClockSet::supported());
    if (!ClockSet::supported())
        a->setToolTip(tr("Setting the clock from here is only available on Windows."));
    a = m_timeMenu->addAction(tr("Move only this tab's time onto the average"), m_e, &FtEngine::shiftByAverage);
    a->setObjectName(QStringLiteral("ftShiftAverage"));
    a->setEnabled(good);

    m_timeMenu->addSeparator();
    FtDecode d;
    bool have = false;
    for (QTableWidget *t : {m_rx->hasFocus() ? m_rx : m_band, m_rx->hasFocus() ? m_band : m_rx})
        if (!have && t->selectionModel()->hasSelection())
            have = decodeAt(t, t->currentRow(), d);
    a = m_timeMenu->addAction(have ? tr("Match this tab's time to %1 (DT %2 s)").arg(decodeName(d), signedSec(d.dt))
                                   : tr("Match this tab's time to a station (select its line first)"),
                              this,
                              [this, d]() { m_e->matchStation(d); });
    a->setObjectName(QStringLiteral("ftMatchStation"));
    a->setEnabled(have && idle);
    a = m_timeMenu->addAction(tr("Back to the PC clock's time"), m_e, &FtEngine::clearTimeShift);
    a->setObjectName(QStringLiteral("ftTimeBack"));
    a->setEnabled(m_e->timeShiftMs() != 0 && idle);

    m_timeMenu->addSeparator();
    a = m_timeMenu->addAction(
        tr("The PC clock is right: measure the audio delay..."), this, &FtPanel::confirmMeasureDelay);
    a->setObjectName(QStringLiteral("ftMeasureDelay"));
    a->setEnabled(good);
}

void FtPanel::confirmSetPcClock()
{
    const FtEngine::ClockCheck c = m_e->clockCheck();
    if (!c.dt.enough())
        return;
    QString text = (c.errorSec > 0 ? tr("Move the PC clock back by %1 s?") : tr("Move the PC clock forward by %1 s?"))
                       .arg(std::fabs(c.errorSec), 0, 'f', 2);
    text += QStringLiteral("\n\n")
        + tr("From the average DT of %n station(s), good to about 0.1 s. Windows asks for administrator rights. "
             "Windows' own time service may set the clock again later.",
             "",
             c.dt.used);
    const bool unmeasured = m_e->audioDelayMs() == 0.0;
    if (unmeasured)
        text += QStringLiteral("\n\n")
            + tr("The audio delay (radio to this program, often 0.1 to 0.5 s) is not measured, so it would go into "
                 "the clock and you would transmit late by that much. Better: synchronise the PC clock over the "
                 "internet once, then use Time > The PC clock is right: measure the audio delay.");
    QMessageBox box(unmeasured ? QMessageBox::Warning : QMessageBox::Question,
                    tr("Set the PC clock"),
                    text,
                    QMessageBox::NoButton,
                    this);
    QPushButton *yes = box.addButton(unmeasured ? tr("Set it anyway") : tr("Set the clock"), QMessageBox::AcceptRole);
    QPushButton *no = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(unmeasured ? no : yes);
    box.exec();
    if (box.clickedButton() == yes)
        m_e->setPcClockFromAverage();
}

void FtPanel::confirmMeasureDelay()
{
    const FtEngine::ClockCheck c = m_e->clockCheck();
    if (!c.dt.enough())
        return;
    const double ms = std::max(0.0, (c.dt.average - ftx::nominalDt(m_e->mode())) * 1000.0);
    const QString text
        = tr("Set the audio delay to %1 ms (now %2 ms)?").arg(ms, 0, 'f', 0).arg(m_e->audioDelayMs(), 0, 'f', 0)
        + QStringLiteral("\n\n")
        + tr("Only do this when the PC clock has just been synchronised over the internet. The WWV Time tab uses the "
             "same value and measures it more exactly (Calibrate delay). It is kept for this radio.");
    if (QMessageBox::question(this, tr("Audio delay"), text) == QMessageBox::Yes)
        m_e->measureAudioDelay();
}

void FtPanel::addRow(
    QTableWidget *t, const QStringList &cells, const QColor &bg, const QVariant &data, int kind, const QColor &fg)
{
    while (t->rowCount() >= kMaxRows)
        t->removeRow(0);
    const int row = t->rowCount();
    t->insertRow(row);
    const bool separator = kind & kSeparator;
    // No row spans: Qt gets slow with thousands of them. A separator's text is in the Message column.
    for (int c = 0; c < 5; ++c)
    {
        auto *it = new QTableWidgetItem(cells.value(c));
        if (separator)
        {
            it->setForeground(QColor(0x8a, 0x94, 0xa0));
            it->setBackground(kSep);
            it->setFlags(Qt::ItemIsEnabled);
        }
        else
        {
            if (c >= 1 && c <= 3)
                it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (bg.isValid())
                it->setBackground(bg);
            if (fg.isValid())
                it->setForeground(fg);
        }
        if (c == 0)
        {
            it->setData(kRoleDecode, data);
            it->setData(kRoleKind, kind);
        }
        t->setItem(row, c, it);
    }
    if (t == m_band && !passesFilter(row))
        t->setRowHidden(row, true);
}

bool FtPanel::passesFilter(int row) const
{
    const QTableWidgetItem *first = m_band->item(row, 0);
    const int kind = first ? first->data(kRoleKind).toInt() : kOther;
    if (kind & kSeparator)
        return true;
    switch (m_filter ? m_filter->currentData().toInt() : int(ShowAll))
    {
    case ShowCq:
        if (!(kind & kCq))
            return false;
        break;
    case ShowCqAndMe:
        if (!(kind & (kCq | kToMe)))
            return false;
        break;
    case ShowMe:
        if (!(kind & kToMe))
            return false;
        break;
    default:
        break;
    }
    const QString find = m_find ? m_find->text().trimmed() : QString();
    if (find.isEmpty())
        return true;
    const QTableWidgetItem *msg = m_band->item(row, 4);
    const QString text = msg ? msg->text() : QString();
    const QStringList words = find.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &w : words)
        if (text.contains(w, Qt::CaseInsensitive))
            return true;
    return false;
}

void FtPanel::applyFilter()
{
    m_band->setUpdatesEnabled(false);
    for (int r = 0; r < m_band->rowCount(); ++r)
        m_band->setRowHidden(r, !passesFilter(r));
    m_band->setUpdatesEnabled(true);
    m_band->scrollToBottom();
}

void FtPanel::addSeparator(QTableWidget *t, qint64 slotMs, int mode)
{
    const QString when = QDateTime::fromMSecsSinceEpoch(slotMs, QTimeZone::utc()).toString(QStringLiteral("HH:mm:ss"));
    addRow(t,
           {QString(),
            QString(),
            QString(),
            QString(),
            QStringLiteral("------------  %1  %2  ------------")
                .arg(when, mode == 1 ? QStringLiteral("FT4") : QStringLiteral("FT8"))},
           QColor(),
           QVariant(),
           kSeparator);
}

void FtPanel::addDecodes(qint64 slotMs, int mode, const QVector<FtDecode> &decodes)
{
    if (slotMs != m_lastBandSlot)
    {
        addSeparator(m_band, slotMs, mode);
        m_lastBandSlot = slotMs;
    }
    const std::string me = m_e->myCall().toUpper().toStdString();
    const std::string dx = m_e->dxCall().toStdString();
    const double tol = mode == 1 ? 20.0 : 10.0;
    for (const FtDecode &d : decodes)
    {
        const ftx::Message m = ftx::parse(d.msg.toStdString());
        const bool toMe = !me.empty() && ftx::sameCall(m.to, me);
        const bool fromDx = !dx.empty() && ftx::sameCall(m.from, dx);
        QColor bg, fg;
        QString append;
        if (m_wsjtx)
        {
            // WSJT-X's highlighting: worked before for CQs, my call, in the order and colours set.
            const WsjtxFiles::Info info = m_wsjtx->classify(QString::fromStdString(m.from),
                                                            QString::fromStdString(m.grid),
                                                            m.cq,
                                                            toMe,
                                                            m_e->dialHz(),
                                                            mode == 1 ? QStringLiteral("FT4") : QStringLiteral("FT8"));
            if (info.colours.bg != wb::kNone)
                bg = QColor(QRgb(info.colours.bg));
            else if (fromDx)
                bg = kDx;
            fg = info.colours.fg != wb::kNone ? QColor(QRgb(info.colours.fg))
                                              : (bg.isValid() ? wbTextOn(bg, QColor()) : QColor());
            append = info.append;
        }
        else if (toMe)
            bg = kToMeColour;
        else if (m.cq)
            bg = kCqColour;
        else if (fromDx)
            bg = kDx;
        if (d.doubtful)
        {
            const QColor base = m_band->palette().color(QPalette::Base);
            if (bg.isValid())
                bg = faded(bg, base, 0.25);
            fg = faded(m_band->palette().color(QPalette::Text), base, 0.6);
        }
        const int kind = (m.cq ? kCq : kOther) | (toMe ? kToMe : kOther);
        QString text = d.msg;
        if (d.ap > 0)
            text += QStringLiteral("   a%1").arg(d.ap);
        if (d.qual < ftx::kLowQuality)
            text += QStringLiteral(" ?");
        if (!append.isEmpty())
            text = text.leftJustified(24, QLatin1Char(' ')) + QLatin1Char(' ') + append; // WSJT-X: at a fixed column
        const QStringList cells = {hms(d.slotMs, mode == 1),
                                   QString::number(d.snr),
                                   QString::number(d.dt, 'f', 1),
                                   QString::number(qRound(d.freq)),
                                   QStringLiteral("~  ") + text};
        const QVariant data = QVariant::fromValue(d);
        const QString tip = d.doubtful
            ? tr("Doubtful: the decoder filled in your call itself (AP), so this may be noise. It counts as a "
                 "real call when the station is heard again.")
            : QString();
        const auto add = [&](QTableWidget *t)
        {
            addRow(t, cells, bg, data, kind, fg);
            if (!tip.isEmpty())
                for (int c = 0; c < 5; ++c)
                    t->item(t->rowCount() - 1, c)->setToolTip(tip);
        };
        add(m_band);
        if (toMe || fromDx || std::fabs(d.freq - m_e->rxHz()) <= tol)
        {
            if (slotMs != m_lastRxSlot)
                m_lastRxSlot = slotMs;
            add(m_rx);
        }
    }
    // New decodes always bring both lists back to the newest line, as in WSJT-X.
    m_band->scrollToBottom();
    m_rx->scrollToBottom();
}

void FtPanel::addTx(qint64 slotMs, double hz, const QString &text)
{
    QColor txBg = kTxColour, txFg;
    if (m_wsjtx)
    {
        const wb::Colours c = m_wsjtx->txColours();
        txBg = c.bg != wb::kNone ? QColor(QRgb(c.bg)) : QColor();
        txFg = c.fg != wb::kNone ? QColor(QRgb(c.fg)) : wbTextOn(txBg, QColor());
    }
    addRow(m_rx,
           {hms(slotMs, m_e->mode() == ftx::Mode::FT4),
            tr("Tx"),
            QString(),
            QString::number(qRound(hz)),
            QStringLiteral("~  ") + text},
           txBg,
           QVariant(),
           kOurTx,
           txFg);
    m_rx->scrollToBottom();
}

void FtPanel::rowActivated(QTableWidget *table, int row)
{
    QTableWidgetItem *it = table->item(row, 0);
    if (!it)
        return;
    const QVariant v = it->data(kRoleDecode);
    if (!v.canConvert<FtDecode>())
        return;
    const FtDecode d = v.value<FtDecode>();
    const bool shift = QApplication::keyboardModifiers() & Qt::ShiftModifier;
    if (!m_e->answer(d, shift))
        m_status->setText(tr("Nothing to answer in \"%1\".").arg(d.msg));
}

void FtPanel::editOptions()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("FT8 / FT4 options"));
    auto *f = new QFormLayout(&dlg);
    auto *rr73 = new QCheckBox(tr("Send RR73 (not RRR) in Tx4"));
    rr73->setChecked(m_e->qsoOptions().rr73);
    auto *skip = new QCheckBox(tr("Skip Tx1: answer a CQ with the report (Tx2)"));
    skip->setChecked(m_e->qsoOptions().skipTx1);
    auto *dclick = new QCheckBox(tr("Double-click on a call turns Enable Tx on"));
    dclick->setChecked(m_e->doubleClickEnablesTx());
    auto *watch = new QSpinBox();
    watch->setRange(1, 99);
    watch->setSuffix(tr(" min"));
    watch->setValue(m_e->watchdogMinutes());
    watch->setToolTip(tr("Enable Tx goes off when the same message has been sent this long (WSJT-X's Tx watchdog)."));
    auto *logMode = new QComboBox();
    logMode->addItem(tr("Ask before logging (Prompt me to log QSO)"), 0);
    logMode->addItem(tr("Log automatically"), 1);
    logMode->addItem(tr("Don't log (I log by hand)"), 2);
    logMode->setCurrentIndex(std::max(0, logMode->findData(m_e->logMode())));
    auto *clear = new QCheckBox(tr("Clear DX call and grid after logging"));
    clear->setChecked(m_e->clearDxAfterLog());
    auto *dataMode = new QCheckBox(tr("Warn when the radio is not in USB or a data mode"));
    dataMode->setObjectName(QStringLiteral("ftSetDataMode"));
    dataMode->setToolTip(tr("If the radio is in AM, FM, CW, LSB ... while Monitor is on here, a red bar and a "
                            "pop-up say so. The mode is not changed for you: set it in wfview (on many radios "
                            "the data mode, Data 1/2/3, decides where the transmit audio comes from)."));
    dataMode->setChecked(m_e->setDataMode());
    f->addRow(rr73);
    f->addRow(skip);
    f->addRow(dclick);
    f->addRow(tr("Tx watchdog"), watch);
    f->addRow(tr("When a QSO ends"), logMode);
    f->addRow(clear);
    f->addRow(dataMode);
    auto *note = new QLabel(tr("Decodes are also written to logs/ft-all.txt (like WSJT-X's ALL.TXT)."));
    note->setWordWrap(true);
    f->addRow(note);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_e->setRr73(rr73->isChecked());
    m_e->setSkipTx1(skip->isChecked());
    m_e->setDoubleClickEnablesTx(dclick->isChecked());
    m_e->setWatchdogMinutes(watch->value());
    m_e->setLogMode(logMode->currentData().toInt());
    m_e->setClearDxAfterLog(clear->isChecked());
    m_e->setSetDataMode(dataMode->isChecked());
}
