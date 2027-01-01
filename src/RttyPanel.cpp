#include "RttyPanel.h"

#include "AutoLogBox.h"
#include "RadioModes.h"
#include "RttyEngine.h"
#include "RxText.h"
#include "ScopeWidget.h"
#include "SquelchControl.h"
#include "TxLevelSlider.h"
#include "TxTools.h"
#include "UiStyle.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleValidator>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QTextDocument>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QColor>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int maxRxChars = 1000000;

QFont monoFont()
{
    QFont f(QStringLiteral("Consolas"));
    f.setStyleHint(QFont::Monospace);
    f.setPointSizeF(f.pointSizeF() * 1.15);
    return f;
}

QProgressBar *makeBar()
{
    auto *b = new QProgressBar();
    b->setRange(0, 100);
    b->setTextVisible(false);
    b->setMaximumHeight(12);
    b->setMinimumWidth(60);
    return b;
}
} // namespace

namespace
{
// Preset box rows 1..: baud, shift, stop bits, ITA2 figures.
struct RttyPreset
{
    double baud;
    int shift;
    double stop;
    bool ita2;
};
const RttyPreset kRttyPresets[] = {{45.45, 170, 1.5, false},
                                   {50.0, 170, 1.5, false},
                                   {75.0, 170, 1.5, false},
                                   {50.0, 450, 1.5, true},
                                   {100.0, 850, 1.5, true},
                                   {75.0, 850, 1.5, true}};
constexpr int kRttyPresetCount = int(sizeof(kRttyPresets) / sizeof(kRttyPresets[0]));
} // namespace

RttyPanel::RttyPanel(RttyEngine *engine, QSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_rtty(engine)
    , m_settings(settings)
{
    auto *root = new QVBoxLayout(this);
    m_split = new QSplitter(Qt::Vertical);
    m_split->setChildrenCollapsible(false);

    m_split->addWidget(buildTop());

    m_rx = new QPlainTextEdit();
    RxScrollback::attach(m_rx, QStringLiteral("RTTY"));
    m_rx->setReadOnly(true);
    m_rx->setFont(monoFont());
    m_rx->setMinimumHeight(60);
    m_rx->setToolTip(tr("Double-click a call sign to copy it to the Call field."));
    m_rx->viewport()->installEventFilter(this);
    m_split->addWidget(m_rx);

    m_split->addWidget(buildTx());
    m_split->setStretchFactor(0, 0);
    m_split->setStretchFactor(1, 1);
    m_split->setStretchFactor(2, 0);
    root->addWidget(m_split);

    connect(m_rtty, &RttyEngine::settingsChanged, this, &RttyPanel::syncSettings);
    connect(m_rtty, &RttyEngine::macrosChanged, this, &RttyPanel::syncMacros);
    connect(m_rtty, &RttyEngine::statsChanged, this, &RttyPanel::syncStats);
    connect(m_rtty, &RttyEngine::statusChanged, m_status, &QLabel::setText);
    connect(m_rtty, &RttyEngine::transmittingChanged, this, &RttyPanel::syncTransmitting);
    connect(m_rtty, &RttyEngine::textAppended, this, &RttyPanel::appendText);
    connect(m_rtty,
            &RttyEngine::easterEggText,
            this,
            [this](const QString &t) { RxText::appendStyled(m_rx, t, QColor(0x50, 0xd0, 0x70), maxRxChars); });
    connect(m_rtty, &RttyEngine::scopePoints, m_scope, &ScopeWidget::addPoints);

    // F1-F10 send macros, Esc aborts, while this tab is showing.
    for (int i = 0; i < RttyEngine::kMacroCount; ++i)
    {
        auto *sc = new QShortcut(QKeySequence(Qt::Key_F1 + i), this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, [this, i]() { m_rtty->sendMacro(i); });
    }
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, m_rtty, &RttyEngine::abortTx);

    // Default proportions: settings/scope at their natural height, the transmit
    // area about five lines of text, and the receive pane gets the rest.
    const QByteArray saved = m_settings ? m_settings->value(QStringLiteral("RTTY/Split")).toByteArray() : QByteArray();
    if (saved.isEmpty() || !m_split->restoreState(saved))
    {
        const int line = QFontMetrics(monoFont()).lineSpacing();
        const int top = m_split->widget(0)->sizeHint().height();
        const int txArea = m_split->widget(2)->minimumSizeHint().height() + 3 * line;
        m_split->setSizes({top, 30 * line, txArea});
    }

    syncSettings();
    syncMacros();
    syncStats();
    syncTransmitting(false);
    m_status->setText(m_rtty->status());
}

QWidget *RttyPanel::buildTop()
{
    auto *top = new QWidget();
    auto *h = new QHBoxLayout(top);
    h->setContentsMargins(0, 0, 0, 0);

    auto *left = new QVBoxLayout();

    // row: decode controls
    auto *r1 = new QHBoxLayout();
    m_decode = new UiStyle::DecodeButton();
    UiStyle::decodeButton(m_decode);
    r1->addWidget(m_decode);
    {
        SquelchControl::Scale q, db;
        q.max = 0.95;
        q.tip = tr("Tone-contrast squelch. Noise reads up to about 0.44, a usable signal above 0.5. Default 0.50.");
        db.max = 30.0;
        db.step = 0.5;
        db.decimals = 1;
        db.unit = tr(" dB");
        db.tip = tr("S/N squelch: the tone over the noise in the mark/space filters (noise alone reads up to "
                    "about 7 dB, a clean signal 14-20 dB). Default 8 dB.");
        m_squelch = new SquelchControl(q, db, false);
        r1->addWidget(m_squelch, 1);
    }
    auto *tune = new QPushButton(tr("Auto-tune"));
    tune->setToolTip(tr("Find the mark/space pair in the last few seconds of audio and set Mark to it."));
    r1->addWidget(tune);
    auto *resync = new QPushButton(tr("Re-sync"));
    r1->addWidget(resync);
    auto *clear = new QPushButton(tr("Clear"));
    r1->addWidget(clear);
    m_reverse = new QPushButton(tr("Reverse"));
    m_reverse->setCheckable(true);
    m_reverse->setToolTip(tr("Swap mark and space (for stations sending inverted)."));
    r1->addWidget(m_reverse);
    left->addLayout(r1);
    left->addWidget(new AutoLogBox(m_rtty));

    // grid: modem settings (two label/field pairs per row; columns stretch evenly)
    auto *g = new QGridLayout();
    int row = 0;
    m_baud = new QComboBox();
    m_baud->setEditable(true);
    m_baud->addItems({QStringLiteral("45.45"), QStringLiteral("50"), QStringLiteral("75"), QStringLiteral("100")});
    m_baud->lineEdit()->setValidator(new QDoubleValidator(20.0, 300.0, 2, m_baud));
    m_shift = new QComboBox();
    m_shift->setEditable(true);
    m_shift->addItems({QStringLiteral("170"), QStringLiteral("200"), QStringLiteral("425"), QStringLiteral("850")});
    m_shift->lineEdit()->setValidator(new QIntValidator(20, 1000, m_shift));
    g->addWidget(new QLabel(tr("Baud")), row, 0);
    g->addWidget(m_baud, row, 1);
    g->addWidget(new QLabel(tr("Shift")), row, 2);
    g->addWidget(m_shift, row, 3);
    ++row;
    m_mark = new QSpinBox();
    m_mark->setRange(200, 3500);
    m_mark->setSuffix(tr(" Hz"));
    m_space = new QLabel();
    g->addWidget(new QLabel(tr("Mark")), row, 0);
    g->addWidget(m_mark, row, 1);
    g->addWidget(new QLabel(tr("Space")), row, 2);
    g->addWidget(m_space, row, 3);
    ++row;
    m_sideband = new QComboBox();
    m_sideband->addItem(tr("Auto"), RttyEngine::SidebandAuto);
    m_sideband->addItem(tr("USB"), RttyEngine::SidebandUsb);
    m_sideband->addItem(tr("LSB"), RttyEngine::SidebandLsb);
    m_sideband->setToolTip(
        tr("Auto follows the radio's mode: USB/DIGU puts mark on the higher tone, LSB/DIGL on the lower."));
    m_stopBits = new QComboBox();
    m_stopBits->addItem(QStringLiteral("1"), 1.0);
    m_stopBits->addItem(QStringLiteral("1.5"), 1.5);
    m_stopBits->addItem(QStringLiteral("2"), 2.0);
    g->addWidget(new QLabel(tr("Sideband")), row, 0);
    g->addWidget(m_sideband, row, 1);
    g->addWidget(new QLabel(tr("Stop bits")), row, 2);
    g->addWidget(m_stopBits, row, 3);
    ++row;
    m_usos = new QCheckBox(tr("USOS"));
    m_usos->setToolTip(tr("Unshift on space: return to letters after a space (RX and TX)."));
    m_figures = new QComboBox();
    m_figures->addItem(tr("US TTY"), false);
    m_figures->addItem(tr("ITA2"), true);
    g->addWidget(m_usos, row, 0, 1, 2);
    g->addWidget(new QLabel(tr("Figures")), row, 2);
    g->addWidget(m_figures, row, 3);
    ++row;
    m_tones = new QComboBox();
    m_tones->addItem(tr("High: 2125 / 2295 Hz"), 2210.0);
    m_tones->addItem(tr("Centred on 1500 Hz (fldigi)"), 1500.0);
    m_tones->addItem(tr("Custom (Mark above)"), 0.0);
    m_tones->setToolTip(tr("Where the mark/space pair sits in the audio. The high tones are the classic AFSK pair; "
                           "centred on 1500 Hz (1415 / 1585 at 170 Hz shift) keeps RTTY in the middle of a narrow "
                           "data passband, as fldigi does. Both stations only need to be on the same RF "
                           "frequencies; the receiving end tunes to you."));
    g->addWidget(new QLabel(tr("Tones")), row, 0);
    g->addWidget(m_tones, row, 1, 1, 3);
    connect(m_tones,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                const double centre = m_tones->itemData(i).toDouble();
                if (centre <= 0.0)
                    return;
                // Keep mark on the side it is on now (USB: mark above space).
                const bool markHigh = m_rtty->spaceHz() < m_rtty->markHz();
                const double half = m_rtty->shift() / 2.0;
                m_rtty->setMarkHz(int(std::lround(centre + (markHigh ? half : -half))));
            });
    ++row;
    {
        // Common settings in one pick; each field can still be changed after.
        auto *preset = new QComboBox();
        m_preset = preset;
        preset->addItem(tr("Choose..."));
        preset->addItem(tr("Amateur 45.45 baud / 170 Hz"));
        preset->addItem(tr("Amateur 50 baud / 170 Hz"));
        preset->addItem(tr("Amateur 75 baud / 170 Hz"));
        preset->addItem(tr("DWD weather 50 baud / 450 Hz (ITA2)"));
        preset->addItem(tr("100 baud / 850 Hz (ITA2)"));
        preset->addItem(tr("Military 75 baud / 850 Hz (STANAG 4481)"));
        preset->setToolTip(tr("Fill in baud, shift, stop bits and figures for a common RTTY service.\n"
                              "DWD (German weather service): 4583, 7646, 10100.8 kHz; tune so the pair sits "
                              "on your mark/space tones, Reverse if needed.\n"
                              "STANAG 4481: NATO naval shore-to-ship broadcasts, synchronous and encrypted, so "
                              "the decode is random characters."));
        g->addWidget(new QLabel(tr("Preset")), row, 0);
        g->addWidget(preset, row, 1, 1, 2);
        auto *standard = new QPushButton(tr("Standard"));
        standard->setToolTip(tr("Back to the amateur standard: 45.45 baud, 170 Hz shift, 2125 / 2295 Hz tones "
                                "(mark on the higher tone in USB, the lower in LSB), Sideband Auto, Reverse off, "
                                "1.5 stop bits, USOS on, US TTY figures, squelch 0.50.\n"
                                "Your call, macros, TX level, Hold TX and Diddle are not changed."));
        g->addWidget(standard, row, 3);
        connect(standard, &QPushButton::clicked, m_rtty, &RttyEngine::setStandard);
        connect(preset,
                &QComboBox::activated,
                this,
                [this](int i)
                {
                    if (i < 1 || i > kRttyPresetCount)
                        return;
                    const RttyPreset &p = kRttyPresets[i - 1];
                    m_rtty->setBaud(p.baud);
                    m_rtty->setShift(p.shift);
                    m_rtty->setStopBits(p.stop);
                    m_rtty->setIta2(p.ita2);
                    syncSettings(); // the box now shows this preset
                });
        ++row;
    }
    m_myCall = new QLineEdit();
    m_myCall->setPlaceholderText(tr("your call"));
    m_myCall->setToolTip(tr("Your own call sign, used by {MYCALL} in the macros."));
    g->addWidget(new QLabel(tr("My call")), row, 0);
    g->addWidget(m_myCall, row, 1, 1, 3);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(3, 1);
    left->addLayout(g);

    // level bars
    auto *bars = new QGridLayout();
    m_markBar = makeBar();
    m_spaceBar = makeBar();
    m_qualityBar = makeBar();
    bars->addWidget(new QLabel(tr("Mark")), 0, 0);
    bars->addWidget(m_markBar, 0, 1);
    bars->addWidget(new QLabel(tr("Space")), 1, 0);
    bars->addWidget(m_spaceBar, 1, 1);
    bars->addWidget(new QLabel(tr("Quality")), 2, 0);
    bars->addWidget(m_qualityBar, 2, 1);
    bars->setColumnStretch(1, 1);
    left->addLayout(bars);

    m_modeWarning = new QLabel();
    m_modeWarning->setWordWrap(true);
    m_modeWarning->setStyleSheet(QStringLiteral("color: #e0a030;"));
    m_modeWarning->setVisible(false);
    left->addWidget(m_modeWarning);

    m_status = new QLabel();
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    left->addWidget(m_status);
    left->addStretch(1);

    h->addLayout(left, 3);
    m_scope = new ScopeWidget();
    m_scope->setToolTip(
        tr("Tuning scope (crossed ellipses): mark draws the horizontal line, space the vertical one.\n"
           "A clean \"+\" means mark and space are on frequency; tilted or smeared lines mean mistuned.\n"
           "While transmitting (TX in the corner) it shows your own tones: the perfect \"+\" to tune others to."));
    h->addWidget(m_scope, 2);

    // wiring
    connect(m_decode, &QPushButton::toggled, m_rtty, &RttyEngine::setDecoding);
    connect(m_decode, &QPushButton::toggled, this, &RttyPanel::updateScopeIdle);
    connect(m_squelch, &SquelchControl::valueChanged, m_rtty, &RttyEngine::setSquelch);
    connect(m_squelch, &SquelchControl::inDbToggled, m_rtty, &RttyEngine::setSquelchInDb);
    connect(tune, &QPushButton::clicked, m_rtty, &RttyEngine::autoTune);
    connect(resync, &QPushButton::clicked, m_rtty, &RttyEngine::resync);
    connect(clear, &QPushButton::clicked, this, [this]() { m_rx->clear(); });
    connect(m_reverse, &QPushButton::toggled, m_rtty, &RttyEngine::setReverse);
    connect(m_baud->lineEdit(),
            &QLineEdit::editingFinished,
            this,
            [this]() { m_rtty->setBaud(m_baud->currentText().toDouble()); });
    connect(m_baud, &QComboBox::activated, this, [this](int) { m_rtty->setBaud(m_baud->currentText().toDouble()); });
    connect(m_shift->lineEdit(),
            &QLineEdit::editingFinished,
            this,
            [this]() { m_rtty->setShift(m_shift->currentText().toInt()); });
    connect(m_shift, &QComboBox::activated, this, [this](int) { m_rtty->setShift(m_shift->currentText().toInt()); });
    connect(m_mark, &QSpinBox::valueChanged, m_rtty, &RttyEngine::setMarkHz);
    connect(m_sideband,
            &QComboBox::activated,
            this,
            [this](int i) { m_rtty->setSideband(m_sideband->itemData(i).toInt()); });
    connect(m_stopBits,
            &QComboBox::activated,
            this,
            [this](int i) { m_rtty->setStopBits(m_stopBits->itemData(i).toDouble()); });
    connect(m_usos, &QCheckBox::toggled, m_rtty, &RttyEngine::setUsos);
    connect(
        m_figures, &QComboBox::activated, this, [this](int i) { m_rtty->setIta2(m_figures->itemData(i).toBool()); });
    connect(m_myCall, &QLineEdit::editingFinished, this, [this]() { m_rtty->setMyCall(m_myCall->text()); });
    return top;
}

QWidget *RttyPanel::buildTx()
{
    auto *w = new QWidget();
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);

    // Call + macro buttons. The buttons sit in a 4-column grid so they wrap
    // into two rows instead of forcing a minimum window width.
    auto *macroRow = new QHBoxLayout();
    auto *callBox = new QVBoxLayout();
    callBox->addWidget(new QLabel(tr("Call")));
    m_call = new QLineEdit();
    m_call->setPlaceholderText(tr("their call"));
    m_call->setToolTip(
        tr("The other station's call, used by {CALL}. Double-click a call in the receive pane to fill it in."));
    m_call->setMaximumWidth(160);
    callBox->addWidget(m_call);
    callBox->addStretch(1);
    macroRow->addLayout(callBox);

    auto *grid = new QGridLayout();
    for (int i = 0; i < RttyEngine::kMacroCount; ++i)
    {
        auto *b = new QPushButton();
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QPushButton::clicked, this, [this, i]() { m_rtty->sendMacro(i); });
        grid->addWidget(b, i / 5, i % 5); // two rows: F1-F5, F6-F10
        m_macroButtons << b;
    }
    macroRow->addLayout(grid, 1);
    auto *edit = new QPushButton(tr("Edit..."));
    edit->setToolTip(tr("Edit the macro names and texts. {MYCALL}, {CALL} and {RST} are filled in when sent."));
    macroRow->addWidget(edit, 0, Qt::AlignTop);
    v->addLayout(macroRow);

    m_txText = new QPlainTextEdit();
    m_txText->setObjectName(QStringLiteral("rttyTxText"));
    m_txText->setFont(monoFont());
    m_txText->setPlaceholderText(
        tr("Type here, then Send (Ctrl+Enter). While transmitting (TX, Hold TX), what you type goes out as you "
           "type it."));
    m_txText->setMinimumHeight(QFontMetrics(monoFont()).lineSpacing() * 2 + 12);
    m_txText->installEventFilter(this);
    v->addWidget(m_txText, 1);

    auto *btns = new QHBoxLayout();
    m_send = new QPushButton(tr("Send"));
    m_send->setToolTip(tr("Send the typed text (keys up first if needed, releases when done unless Hold TX)."));
    m_txBtn = new QPushButton(tr("TX"));
    m_txBtn->setToolTip(tr("Key up and send mark (or diddle) until RX. While keyed, typing in the box below "
                                "sends each key as you type it."));
    m_rxBtn = new QPushButton(tr("RX"));
    m_rxBtn->setToolTip(tr("Release after everything queued has been sent."));
    m_abort = new QPushButton(tr("Abort"));
    m_abort->setToolTip(tr("Stop transmitting now (Esc)."));
    m_hold = new QCheckBox(tr("Hold TX"));
    m_hold->setToolTip(tr("Stay keyed between sends until RX is pressed."));
    m_diddle = new QCheckBox(tr("Diddle"));
    m_diddle->setToolTip(tr("Send LTRS while waiting for text, instead of a steady mark."));
    btns->addWidget(m_send);
    btns->addWidget(m_txBtn);
    btns->addWidget(m_rxBtn);
    btns->addWidget(m_abort);
    btns->addWidget(m_hold);
    btns->addWidget(m_diddle);
    m_tools = new TxToolButtons([this]() { return m_rtty->txLevel(); },
                                [this](double level) { m_rtty->setTxLevel(level); },
                                [this]()
                                {
                                    // Mark and space alternating at the baud rate: RTTY's own signal.
                                    TxTools::TestSignal s;
                                    s.hz = m_rtty->markHz();
                                    s.hz2 = m_rtty->spaceHz();
                                    s.holdSec = 1.0 / std::max(10.0, m_rtty->baud());
                                    return s;
                                });
    btns->addWidget(m_tools);
    btns->addStretch(1);
    btns->addWidget(m_tools->autoLevelButton());
    btns->addWidget(new QLabel(tr("TX level")));
    m_txLevel = new TxLevelSlider();
    m_txLevel->setSliderToolTip(tr("AFSK tone level sent to wfview, in dB below full level (0.5 dB steps; "
                                   "Page Up/Down 3 dB). Set the radio's ALC/power with this and wfview's TX gain."));
    btns->addWidget(m_txLevel, 1);
    v->addLayout(btns);

    connect(m_call, &QLineEdit::textEdited, m_rtty, &RttyEngine::setCall);
    connect(edit, &QPushButton::clicked, this, &RttyPanel::editMacros);
    connect(m_send, &QPushButton::clicked, this, &RttyPanel::sendTyped);
    connect(m_txBtn, &QPushButton::clicked, m_rtty, &RttyEngine::startTx);
    connect(m_rxBtn, &QPushButton::clicked, m_rtty, &RttyEngine::finishTx);
    connect(m_abort, &QPushButton::clicked, m_rtty, &RttyEngine::abortTx);
    connect(m_hold, &QCheckBox::toggled, m_rtty, &RttyEngine::setHoldTx);
    connect(m_diddle, &QCheckBox::toggled, m_rtty, &RttyEngine::setDiddle);
    connect(m_txLevel, &TxLevelSlider::levelChanged, m_rtty, &RttyEngine::setTxLevel);
    return w;
}

void RttyPanel::saveState()
{
    if (m_settings)
        m_settings->setValue(QStringLiteral("RTTY/Split"), m_split->saveState());
}

void RttyPanel::setRadioState(bool ready, bool canTransmit, const QString &mode)
{
    m_ready = ready;
    m_canTx = ready && canTransmit;
    m_mode = mode;
    syncTransmitting(m_rtty->transmitting());
    updateModeWarning();
}

void RttyPanel::updateModeWarning()
{
    QString warn;
    QString style = QStringLiteral("color: #e0a030;");
    if (m_ready)
    {
        switch (RadioModes::kind(m_mode))
        {
        case RadioModes::Kind::Unknown:
        case RadioModes::Kind::Data:
            break;
        case RadioModes::Kind::Voice:
            warn = tr("Radio is in %1 (not a data mode). AFSK works if the radio takes the TCI audio in %1; "
                      "if nothing goes out, use its data mode (on an IC-7610 over LAN: Data 2).")
                       .arg(m_mode);
            style = QStringLiteral("color: #9a9a9a;");
            break;
        default:
            warn = tr("Radio is in %1. RTTY here is AFSK (audio): it needs a data mode (DIGU/DIGL, DATA-U/DATA-L, "
                      "USB-D/LSB-D) or USB/LSB.")
                       .arg(m_mode);
            break;
        }
    }
    m_modeWarning->setStyleSheet(style);
    m_modeWarning->setText(warn);
    m_modeWarning->setVisible(!warn.isEmpty());
}

void RttyPanel::syncSettings()
{
    const QSignalBlocker b1(m_decode), b3(m_reverse), b4(m_baud), b5(m_shift), b6(m_mark),
        b7(m_sideband), b8(m_stopBits), b9(m_usos), b10(m_figures), b11(m_hold), b12(m_diddle);
    m_decode->setChecked(m_rtty->decoding());
    m_squelch->setSetting(m_rtty->squelch(), m_rtty->squelchInDb());
    m_reverse->setChecked(m_rtty->reverse());
    if (!m_baud->lineEdit()->hasFocus())
        m_baud->setCurrentText(QString::number(m_rtty->baud(), 'g', 5));
    if (!m_shift->lineEdit()->hasFocus())
        m_shift->setCurrentText(QString::number(m_rtty->shift()));
    m_mark->setValue(m_rtty->markHz());
    const QString sb = m_rtty->sideband() == RttyEngine::SidebandAuto
        ? (m_rtty->usbEffective() ? tr("  (USB)") : tr("  (LSB)"))
        : QString();
    m_space->setText(tr("%1 Hz%2").arg(m_rtty->spaceHz()).arg(sb));
    m_sideband->setCurrentIndex(m_sideband->findData(m_rtty->sideband()));
    m_stopBits->setCurrentIndex(m_stopBits->findData(m_rtty->stopBits()));
    m_usos->setChecked(m_rtty->usos());
    m_figures->setCurrentIndex(m_rtty->ita2() ? 1 : 0);
    if (m_preset)
    { // the preset the settings match, else "Choose..."
        int match = 0;
        for (int k = 0; k < kRttyPresetCount; ++k)
        {
            const RttyPreset &p = kRttyPresets[k];
            if (std::fabs(m_rtty->baud() - p.baud) < 0.01 && m_rtty->shift() == p.shift
                && std::fabs(m_rtty->stopBits() - p.stop) < 0.01 && m_rtty->ita2() == p.ita2)
                match = k + 1;
        }
        const QSignalBlocker bp(m_preset);
        m_preset->setCurrentIndex(match);
    }
    {
        const QSignalBlocker bt(m_tones);
        const double centre = (m_rtty->markHz() + m_rtty->spaceHz()) / 2.0;
        m_tones->setCurrentIndex(std::fabs(centre - 2210.0) < 1.0 ? 0 : std::fabs(centre - 1500.0) < 1.0 ? 1 : 2);
    }
    if (!m_myCall->hasFocus())
        m_myCall->setText(m_rtty->myCall());
    if (!m_call->hasFocus())
        m_call->setText(m_rtty->call());
    m_hold->setChecked(m_rtty->holdTx());
    m_diddle->setChecked(m_rtty->diddle());
    m_txLevel->setLevel(m_rtty->txLevel());
    updateScopeIdle();
}

void RttyPanel::syncMacros()
{
    const QStringList names = m_rtty->macroNames();
    const QStringList texts = m_rtty->macroTexts();
    for (int i = 0; i < m_macroButtons.size() && i < names.size(); ++i)
    {
        m_macroButtons[i]->setText(QStringLiteral("F%1 %2").arg(i + 1).arg(names[i]));
        m_macroButtons[i]->setToolTip(texts.value(i).trimmed());
    }
}

void RttyPanel::syncStats()
{
    // 0..40 dB over noise fills the level bars.
    const auto pct = [](double db) { return std::clamp(int(std::lround(db * 2.5)), 0, 100); };
    m_markBar->setValue(pct(m_rtty->markDb()));
    m_spaceBar->setValue(pct(m_rtty->spaceDb()));
    m_qualityBar->setValue(std::clamp(int(std::lround(m_rtty->quality() * 100)), 0, 100));
    m_qualityBar->setToolTip(tr("Quality %1 (squelch %2)")
                                 .arg(m_rtty->quality(), 0, 'f', 2)
                                 .arg(m_rtty->squelchOpen() ? tr("open") : tr("closed")));
    m_squelch->setReading(m_rtty->squelchLevel(), m_rtty->squelchOpen(), m_rtty->decoding());
}

void RttyPanel::syncTransmitting(bool on)
{
    if (!m_rtty->transmitting())
        endLive(); // the live-typed text went out: not left in the box to be sent again
    m_send->setEnabled(m_canTx);
    m_txBtn->setEnabled(m_canTx && !on);
    m_rxBtn->setEnabled(on);
    m_abort->setEnabled(on);
    for (QPushButton *b : m_macroButtons)
        b->setEnabled(m_canTx);
    m_tools->setTransmitAllowed(m_canTx);
    m_txBtn->setStyleSheet(on ? QStringLiteral("background-color: #a02020; color: white;") : QString());
    updateScopeIdle();
}

void RttyPanel::updateScopeIdle()
{
    // While transmitting the scope shows our own tones (a reference "+").
    const bool tx = m_rtty->transmitting();
    m_scope->setTag(tx ? tr("TX") : QString());
    if (!tx && !m_rtty->decoding())
        m_scope->setIdleText(tr("Decode off"));
    else
        m_scope->setIdleText(QString());
}

void RttyPanel::appendText(const QString &text)
{
    RxText::append(m_rx, text, maxRxChars);
}

void RttyPanel::addNote(const QString &text)
{
    RxText::appendNote(m_rx, text);
}

void RttyPanel::sendTyped()
{
    // Only what was not already sent live (typed before it, or before keying up).
    QString t = m_txText->toPlainText();
    if (m_liveStart >= 0)
        t = t.left(m_liveStart);
    if (t.trimmed().isEmpty())
        return;
    m_rtty->send(t.endsWith(QLatin1Char('\n')) ? t : t + QLatin1Char(' '));
    if (m_rtty->transmitting())
    {
        m_txText->clear();
        m_liveStart = -1;
        m_txText->setCurrentCharFormat(QTextCharFormat());
    }
}

bool RttyPanel::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_txText && event->type() == QEvent::KeyPress)
    {
        auto *ke = static_cast<QKeyEvent *>(event);
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) && (ke->modifiers() & Qt::ControlModifier))
        {
            sendTyped();
            return true;
        }
        // While transmitting, each key goes out as it is typed (like fldigi); Ctrl+Enter still
        // sends what is in the box. Backspace only edits the box: sent text cannot be taken back.
        if (m_rtty->transmitting() && !(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier)))
        {
            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
            {
                liveType(QStringLiteral("\n"));
                return true;
            }
            // Text already sent cannot be taken back: no Backspace / Delete into it.
            const int pos = m_txText->textCursor().position();
            if (m_liveStart >= 0
                && ((ke->key() == Qt::Key_Backspace && pos > m_liveStart)
                    || (ke->key() == Qt::Key_Delete && pos >= m_liveStart)))
                return true;
            const QString t = ke->text();
            if (t.size() == 1 && t.at(0).isPrint())
            {
                liveType(t);
                return true;
            }
        }
    }
    if (obj == m_rx->viewport() && event->type() == QEvent::MouseButtonDblClick)
    {
        // Let the text edit select the word first, then pick it up.
        const bool handled = QWidget::eventFilter(obj, event);
        QMetaObject::invokeMethod(
            this,
            [this]()
            {
                const QString word = m_rx->textCursor().selectedText().trimmed().toUpper();
                static const QRegularExpression callRe(QStringLiteral("^[A-Z0-9/]{3,12}$"));
                if (callRe.match(word).hasMatch() && word.contains(QRegularExpression(QStringLiteral("[0-9]")))
                    && word.contains(QRegularExpression(QStringLiteral("[A-Z]"))))
                {
                    m_rtty->setCall(word);
                    m_call->setText(word);
                }
            },
            Qt::QueuedConnection);
        return handled;
    }
    return QWidget::eventFilter(obj, event);
}

void RttyPanel::editMacros()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("RTTY macros"));
    auto *outer = new QVBoxLayout(&dlg);
    auto *help = new QLabel(tr("{MYCALL} and {CALL} are replaced when the macro is sent; {RST} by the QSO log's "
                               "RST sent (599 if it is empty). End a macro with a new "
                               "line to start the next one on a fresh line. {CWID} sends your CW ID after the "
                               "transmission."));
    help->setWordWrap(true);
    outer->addWidget(help);
    auto *scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    auto *inner = new QWidget();
    auto *form = new QGridLayout(inner);
    QList<QLineEdit *> names;
    QList<QPlainTextEdit *> texts;
    const QStringList n = m_rtty->macroNames();
    const QStringList t = m_rtty->macroTexts();
    for (int i = 0; i < RttyEngine::kMacroCount; ++i)
    {
        auto *name = new QLineEdit(n.value(i));
        name->setMaximumWidth(120);
        auto *text = new QPlainTextEdit(t.value(i));
        text->setFont(monoFont());
        text->setFixedHeight(QFontMetrics(monoFont()).lineSpacing() * 3 + 12);
        form->addWidget(new QLabel(QStringLiteral("F%1").arg(i + 1)), i, 0, Qt::AlignTop);
        form->addWidget(name, i, 1, Qt::AlignTop);
        form->addWidget(text, i, 2);
        names << name;
        texts << text;
    }
    form->setColumnStretch(2, 1);
    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    outer->addWidget(bb);
    dlg.resize(640, 520);
    if (dlg.exec() != QDialog::Accepted)
        return;
    for (int i = 0; i < RttyEngine::kMacroCount; ++i)
        m_rtty->setMacro(i, names[i]->text(), texts[i]->toPlainText());
}

void RttyPanel::liveType(const QString &s)
{
    m_rtty->send(s);
    QTextCursor c(m_txText->document());
    c.movePosition(QTextCursor::End);
    if (m_liveStart < 0)
        m_liveStart = c.position();
    QTextCharFormat sent;
    sent.setForeground(QColor(230, 90, 90)); // sent, as fldigi shows it
    c.insertText(s, sent);
    m_txText->setTextCursor(c);
    m_txText->ensureCursorVisible();
}

void RttyPanel::endLive()
{
    if (m_liveStart < 0)
        return;
    QTextCursor c(m_txText->document());
    c.setPosition(std::min(m_liveStart, m_txText->document()->characterCount() - 1));
    c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    m_liveStart = -1;
    m_txText->setCurrentCharFormat(QTextCharFormat());
}
