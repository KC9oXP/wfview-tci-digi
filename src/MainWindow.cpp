#include "MainWindow.h"

#include "AboutDialog.h"
#include "AmtorEngine.h"
#include "AmtorPanel.h"
#include "AppPaths.h"
#include "AudioHub.h"
#include "CallLookup.h"
#include "CwDecoder.h"
#include "CwPanel.h"
#include "CwTxEngine.h"
#include "FreqEdit.h"
#include "FtEngine.h"
#include "FtPanel.h"
#include "GridTrackerLink.h"
#include "HellEngine.h"
#include "HellPanel.h"
#include "InputLevelMeter.h"
#include "LogUploader.h"
#include "MemoriesDialog.h"
#include "Mt63Engine.h"
#include "Mt63Panel.h"
#include "NavtexEngine.h"
#include "NavtexPanel.h"
#include "OliviaEngine.h"
#include "OliviaPanel.h"
#include "PskEngine.h"
#include "PskPanel.h"
#include "PskReporter.h"
#include "QsoLog.h"
#include "RadioModes.h"
#include "RsidEngine.h"
#include "RttyEngine.h"
#include "RttyPanel.h"
#include "RxText.h"
#include "SecretStore.h"
#include "SessionLog.h"
#include "SoundAlerts.h"
#include "SpectrumEngine.h"
#include "SquelchMeter.h"
#include "SstvEngine.h"
#include "SstvPanel.h"
#include "TxPowerWatch.h"
#include "TxTools.h"
#include "UiLanguage.h"
#include "UiStyle.h"
#include "UpdateCheck.h"
#include "WaterfallWidget.h"
#include "WefaxEngine.h"
#include "WefaxPanel.h"
#include "WsjtxColoursDialog.h"
#include "WsjtxFiles.h"
#include "WsprEngine.h"
#include "WsprNet.h"
#include "WsprPanel.h"
#include "WwvEngine.h"
#include "WwvPanel.h"
#include "modemtxsource.h"
#include "rsidcore.h"
#include "rttytxsource.h"
#include "sidebandfix.h"
#include "signalreport.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyleFactory>
#include <QTabBar>
#include <QTabWidget>
#include <QTimeZone>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <utility>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace
{
constexpr int reconnectMs = 5000;

QString formatFreq(qint64 hz)
{
    // 14074000 -> "14.074.000"
    QString s = QString::number(hz);
    for (int i = s.size() - 3; i > 0; i -= 3)
        s.insert(i, QLatin1Char('.'));
    return s;
}

qint64 parseFreq(const QString &text)
{
    // Accepts "14.074.000", "14074000", "14.074" (MHz), "14074 k".
    QString t = text.trimmed().toLower().remove(QLatin1Char(' ')).remove(QLatin1Char(','));
    double mult = 1.0;
    if (t.endsWith(QLatin1String("mhz")) || t.endsWith(QLatin1Char('m')))
    {
        mult = 1e6;
        t.remove(QRegularExpression(QStringLiteral("m(hz)?$")));
    }
    else if (t.endsWith(QLatin1String("khz")) || t.endsWith(QLatin1Char('k')))
    {
        mult = 1e3;
        t.remove(QRegularExpression(QStringLiteral("k(hz)?$")));
    }
    if (t.count(QLatin1Char('.')) > 1)
        return t.remove(QLatin1Char('.')).toLongLong();
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (!ok || v <= 0)
        return 0;
    if (mult == 1.0 && v < 1000.0)
        mult = 1e6; // a bare "14.074" means MHz
    return qRound64(v * mult);
}
} // namespace

namespace
{
// Calls fn when the mouse button is released over the watched widget.
class ReleaseWatcher : public QObject
{
public:
    ReleaseWatcher(std::function<void()> fn, QObject *parent)
        : QObject(parent)
        , m_fn(std::move(fn))
    {
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() == QEvent::MouseButtonRelease)
            m_fn();
        return QObject::eventFilter(obj, ev);
    }

private:
    std::function<void()> m_fn;
};
} // namespace

MainWindow::MainWindow(QSettings *settings, QWidget *parent)
    : QMainWindow(parent)
    , m_settings(settings)
{
    AppPaths::init(m_settings);
    setWindowTitle(tr("wfview TCI Digi %1").arg(QStringLiteral(APP_VERSION)));
    QElapsedTimer startClock; // how long the window takes to build (logged at the end)
    startClock.start();

    m_client = new TciClient(this);
    m_cw = new CwDecoder(this);
    m_rtty = new RttyEngine(this);
    m_rtty->loadSettings(m_settings);
    m_psk = new PskEngine(this);
    m_psk->loadSettings(m_settings);
    m_hell = new HellEngine(this);
    m_hell->loadSettings(m_settings);
    m_cwTx = new CwTxEngine(this);
    m_cwTx->loadSettings(m_settings);
    m_olivia = new OliviaEngine(this);
    m_olivia->loadSettings(m_settings);
    m_mt63 = new Mt63Engine(this);
    m_mt63->loadSettings(m_settings);
    m_sstv = new SstvEngine(this);
    m_sstv->loadSettings(m_settings);
    m_navtex = new NavtexEngine(m_settings, this);
    m_wefax = new WefaxEngine(m_settings, this);
    m_wwv = new WwvEngine(m_settings, this);
    m_spectrum = new SpectrumEngine(this);
    m_rsid = new RsidEngine(m_settings, this);
    m_audio = new AudioHub(this);
    m_audio->setRingSeconds(m_settings->value(QStringLiteral("Audio/RingSeconds"), 120).toInt());
    m_session = new SessionLog(m_settings, this);
    m_amtor = new AmtorEngine(this);
    m_amtor->loadSettings(m_settings);
    m_wspr = new WsprEngine(this);
    m_wspr->loadSettings(m_settings);
    m_ft = new FtEngine(this);
    m_ft->loadSettings(m_settings);
    m_wsprNet = new WsprNet(m_settings, this);
    m_modems = {m_psk, m_hell, m_cwTx, m_olivia, m_mt63, m_sstv, m_amtor, m_ft, m_wspr};
    // Tune tone and CW ID: created before the tabs, which put their buttons in.
    m_tools = new TxTools(m_settings, this);
    m_txEngines = m_modems;
    m_txEngines << m_tools->tuneEngine() << m_tools->cwIdEngine();
    m_txLimitMin = std::clamp(m_settings->value(QStringLiteral("Tx/LimitMinutes"), 5).toInt(), 0, 60);
    m_powerWatch = new TxPowerWatch(this);
    m_powerWatch->setAlcLimit(m_settings->value(QStringLiteral("Tx/AlcWarn"), 1.0).toDouble());
    loadPowerAlarm();
    loadSwrLimits();

    // TX audio comes from whichever mode is transmitting (only one can: see
    // onTransmitRequested). RTTY renders silence when idle.
    std::shared_ptr<RttyTxSource> rttyTx = m_rtty->txSource();
    std::vector<std::shared_ptr<ModemTxSource>> modemTx;
    for (ModemEngine *e : m_txEngines)
        modemTx.push_back(e->txSource());
    m_client->setTxRender(
        [rttyTx, modemTx](float *out, size_t frames, int channels, float rate)
        {
            for (const std::shared_ptr<ModemTxSource> &t : modemTx)
                if (t->active())
                {
                    t->render(out, frames, channels, rate);
                    return;
                }
            rttyTx->render(out, frames, channels, rate);
        });

    auto *central = new QWidget();
    auto *v = new QVBoxLayout(central);
    v->addWidget(buildConnectionBar());

    // Transmit-capable modes on the left, then a "Read only" divider and the
    // receive-only modes, so it is clear which tabs can transmit.
    m_tabs = new QTabWidget();
    m_cwPanel = new CwPanel(m_cw, m_cwTx, m_settings);
    m_rttyPanel = new RttyPanel(m_rtty, m_settings);
    m_pskPanel = new PskPanel(m_psk, m_settings);
    m_hellPanel = new HellPanel(m_hell, m_settings);
    m_oliviaPanel = new OliviaPanel(m_olivia, m_settings);
    m_mt63Panel = new Mt63Panel(m_mt63, m_settings);
    m_sstvPanel = new SstvPanel(m_sstv, m_settings);
    m_amtorPanel = new AmtorPanel(m_amtor, m_settings);
    m_ftPanel = new FtPanel(m_ft, m_settings);
    m_wsprPanel = new WsprPanel(m_wspr, m_wsprNet, m_settings);
    m_navtexPanel = new NavtexPanel(m_navtex);
    m_wefaxPanel = new WefaxPanel(m_wefax);
    m_tabs->addTab(m_cwPanel, tr("CW"));
    m_tabs->addTab(m_rttyPanel, tr("RTTY"));
    m_tabs->addTab(m_pskPanel, tr("PSK"));
    m_tabs->addTab(m_hellPanel, tr("Hell"));
    m_tabs->addTab(m_oliviaPanel, tr("Olivia"));
    m_tabs->addTab(m_mt63Panel, tr("MT63"));
    m_tabs->addTab(m_sstvPanel, tr("SSTV"));
    m_tabs->addTab(m_amtorPanel, tr("AMTOR"));
    m_tabs->addTab(m_ftPanel, QStringLiteral("FT8/FT4"));
    m_tabs->addTab(m_wsprPanel, tr("WSPR"));
    {
        auto *divider = new QLabel(tr("NAVTEX, WEFAX and WWV Time (to the right) only receive."));
        divider->setAlignment(Qt::AlignCenter);
        const int i = m_tabs->addTab(divider, QStringLiteral("    %1 \u25B8").arg(tr("Read only")));
        m_tabs->setTabEnabled(i, false);
        m_tabs->setTabToolTip(i,
                              tr("The tabs to the right of here only receive.\nDrag tabs to put them in your own "
                                 "order (transmit tabs stay left of here, receive-only tabs right); "
                                 "View > Reset tab order puts them back."));
        m_tabDivider = divider;
    }
    m_tabs->addTab(m_navtexPanel, tr("NAVTEX"));
    m_tabs->addTab(m_wefaxPanel, tr("WEFAX"));
    m_wwvPanel = new WwvPanel(m_wwv);
    m_tabs->addTab(m_wwvPanel, tr("WWV Time"));
    {
        // Stable keys for the saved order (tab texts are translated); tx = can transmit.
        const struct
        {
            QWidget *w;
            const char *key;
            bool tx;
        } keys[] = {{m_cwPanel, "CW", true},
                    {m_rttyPanel, "RTTY", true},
                    {m_pskPanel, "PSK", true},
                    {m_hellPanel, "Hell", true},
                    {m_oliviaPanel, "Olivia", true},
                    {m_mt63Panel, "MT63", true},
                    {m_sstvPanel, "SSTV", true},
                    {m_amtorPanel, "AMTOR", true},
                    {m_ftPanel, "FT", true},
                    {m_wsprPanel, "WSPR", true},
                    {m_tabDivider, "ReadOnly", false},
                    {m_navtexPanel, "NAVTEX", false},
                    {m_wefaxPanel, "WEFAX", false},
                    {m_wwvPanel, "WWV", false}};
        for (const auto &k : keys)
        {
            k.w->setProperty("tabKey", QString::fromLatin1(k.key));
            k.w->setProperty("tabTx", k.tx);
        }
    }
    m_tabs->setMovable(true);
    arrangeTabs(m_settings->value(QStringLiteral("Window/TabOrder")).toStringList());
    connect(m_tabs->tabBar(),
            &QTabBar::tabMoved,
            this,
            [this](int, int)
            {
                if (!m_arrangingTabs)
                    m_tabsDragged = true;
            });
    // After the drop (not during the drag): put each tab back on its side of "Read only", save.
    m_tabs->tabBar()->installEventFilter(new ReleaseWatcher(
        [this]()
        {
            if (!m_tabsDragged)
                return;
            m_tabsDragged = false;
            QTimer::singleShot(0, this, &MainWindow::tabsMoved);
        },
        this));
    v->addWidget(m_tabs, 1);
    setCentralWidget(central);

    m_diag = new QLabel(tr("Not connected"));
    m_diag->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusBar()->addWidget(m_diag, 1);
    m_audioState = new QLabel();
    statusBar()->addPermanentWidget(m_audioState);
    m_pskr = new PskReporter(m_settings, this);
    m_pskrBtn = new QPushButton(tr("PSKR"));
    m_pskrBtn->setFlat(true);
    m_pskrBtn->setFocusPolicy(Qt::NoFocus);
    m_pskrBtn->setCursor(Qt::PointingHandCursor);
    statusBar()->addPermanentWidget(m_pskrBtn);
    m_uploader = new LogUploader(m_settings, this);
    m_gridTracker = new GridTrackerLink(m_settings, this);
    m_gridTracker->setObjectName(QStringLiteral("gridTracker"));
    connect(m_gridTracker, &GridTrackerLink::message, this, &MainWindow::log);
    m_qrzBtn = new QPushButton(tr("QRZ"));
    m_lotwBtn = new QPushButton(tr("LoTW"));
    for (QPushButton *b : {m_qrzBtn, m_lotwBtn})
    {
        b->setFlat(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        statusBar()->addPermanentWidget(b);
        connect(b, &QPushButton::clicked, this, [this]() { m_uploader->editSettings(this); });
    }
    connect(m_uploader, &LogUploader::statusChanged, this, &MainWindow::updateUploadButtons);
    connect(m_uploader, &LogUploader::message, this, &MainWindow::log);
    connect(m_pskrBtn, &QPushButton::clicked, this, &MainWindow::togglePskReporter);
    m_pskrBtn->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_pskrBtn, &QWidget::customContextMenuRequested, this, [this](const QPoint &) { editPskReporter(); });

    buildLogDock();
    m_update = new UpdateCheck(m_settings, this);
    connect(m_update, &UpdateCheck::logLine, this, &MainWindow::log);
    connect(m_update,
            &UpdateCheck::noticeShown,
            this,
            [this](const QString &v)
            {
                statusBar()->showMessage(
                    tr("Version %1 is available: click the amber Update badge (bottom right).").arg(v), 20000);
            });
    m_qso = new QsoLogDock(m_settings, this);
    m_lookup = new CallLookup(m_settings, this);
    m_qso->setLookup(m_lookup);
    m_qso->setSignalNote([this]() { return signalNote(); });
    m_qso->setMeasuredReport([this]() { return measuredReport(); });
    // WSJT-X's files: worked before, decode colours, and its log / ALL.TXT kept up to date.
    m_wsjtx = new WsjtxFiles(m_settings, this);
    m_wsjtx->setOwnLogPath(m_qso->logPath());
    m_ftPanel->setWsjtx(m_wsjtx);
    connect(m_wsjtx, &WsjtxFiles::logLine, this, [this](const QString &l) { log(l); });
    connect(m_wsjtx, &WsjtxFiles::changed, this, [this]() { m_ft->setWsjtxAllTxt(m_wsjtx->allTxtPath()); });
    connect(m_qso, &QsoLogDock::qsoLogged, m_wsjtx, &WsjtxFiles::qsoLogged);
    m_ft->setWsjtxAllTxt(m_wsjtx->allTxtPath());
    QTimer::singleShot(0, m_wsjtx, &WsjtxFiles::reload);
    // FT8 / FT4 needs USB audio: while the tab decodes, a radio in AM, FM, CW, LSB ... is warned
    // about (checked each period, on the tab, Monitor and mode changes).
    connect(m_ft, &FtEngine::slotChanged, this, [this]() { ensureFtDataMode(); });
    connect(m_client,
            &TciClient::modulationChanged,
            this,
            [this]() { QTimer::singleShot(1000, this, [this]() { ensureFtDataMode(); }); });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this]() { ensureFtDataMode(); });
    // Once, at the first start: found WSJT-X's files (use them?) or not (choose the folder?).
    if (!m_settings->value(QStringLiteral("WSJTX/FirstRunDone"), false).toBool()
        && !qApp->property("noFirstRunQuestions").toBool()) // set by the end-to-end test
        QTimer::singleShot(1500,
                           this,
                           [this]()
                           {
                               auto *dlg = new WsjtxFirstRunDialog(m_wsjtx, this);
                               dlg->setAttribute(Qt::WA_DeleteOnClose);
                               connect(dlg,
                                       &QDialog::finished,
                                       this,
                                       [this]() { m_settings->setValue(QStringLiteral("WSJTX/FirstRunDone"), true); });
                               dlg->setModal(false); // nothing waits on it; the window stays usable
                               dlg->show();
                               dlg->raise();
                           });
    // The S of an SSTV report is the signal when the picture ended.
    connect(m_sstv,
            &SstvEngine::reportReady,
            this,
            [this]()
            {
                m_sstvReportDbm = m_client ? m_client->sMeterDbm() : std::nan("");
                // The SNR is of the tab in use: only an SSTV one counts.
                m_sstvReportSnr
                    = (m_tabs->currentWidget() == m_sstvPanel && m_snrAge.isValid() && m_snrAge.elapsed() < 10000)
                    ? m_snr
                    : std::nan("");
            });
    addDockWidget(Qt::RightDockWidgetArea, m_qso);
    m_qso->hide();
    m_alerts = new SoundAlerts(m_settings, this);
    wireAlerts();
    buildFileMenu();
    buildMenus();

    // ---- wiring
    connect(m_client, &TciClient::stateChanged, this, &MainWindow::onStateChanged);
    connect(m_client, &TciClient::radioInfoChanged, this, &MainWindow::onRadioInfo);
    connect(m_client, &TciClient::frequencyChanged, this, &MainWindow::onFrequency);
    connect(m_client, &TciClient::modulationChanged, this, &MainWindow::onModulation);
    connect(m_client, &TciClient::radioTransmitChanged, this, &MainWindow::onRadioTransmit);
    // Receive audio goes through the hub (ring buffer, recording, WAV playback).
    connect(m_client, &TciClient::rxAudio, m_audio, &AudioHub::fromRadio);
    connect(m_client,
            &TciClient::rxAudio,
            this,
            [this](const QVector<float> &mono, float) { m_inMeter.add(mono.constData(), size_t(mono.size())); });
    connect(m_audio, &AudioHub::audio, m_cw, &CwDecoder::pushAudio);
    connect(m_audio, &AudioHub::audio, m_rtty, &RttyEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_psk, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_hell, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_olivia, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_mt63, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_sstv, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_wspr, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_ft, &ModemEngine::pushAudio);
    // The audio delay of this radio, measured on the WWV Time tab or here, serves both.
    m_ft->setAudioDelayMs(m_wwv->audioDelayMs());
    connect(m_wwv, &WwvEngine::settingsChanged, m_ft, [this]() { m_ft->setAudioDelayMs(m_wwv->audioDelayMs()); });
    connect(m_ft, &FtEngine::audioDelayMeasured, m_wwv, &WwvEngine::setAudioDelayMs);
    connect(m_audio, &AudioHub::audio, m_amtor, &ModemEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_navtex, &NavtexEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_wefax, &WefaxEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_wwv, &WwvEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_spectrum, &SpectrumEngine::pushAudio);
    connect(m_audio, &AudioHub::audio, m_rsid, &RsidEngine::pushAudio);
    connect(m_rsid, &RsidEngine::detected, this, &MainWindow::onRsid);
    m_rsidReturn = new QTimer(this);
    m_rsidReturn->setInterval(1000);
    connect(m_rsidReturn, &QTimer::timeout, this, &MainWindow::checkRsidReturn);
    connect(m_spectrum, &SpectrumEngine::line, this, &MainWindow::trackSnr);
    m_snrShow.setInterval(300);
    connect(&m_snrShow, &QTimer::timeout, this, &MainWindow::updateSnrLabel);
    connect(&m_snrShow, &QTimer::timeout, this, &MainWindow::updateInputLevel);
    connect(&m_snrShow, &QTimer::timeout, this, &MainWindow::updateGridTracker);
    m_snrShow.start();
    connect(m_audio,
            &AudioHub::playbackChanged,
            this,
            [this](bool playing, double)
            {
                m_wwv->setLive(!playing); // a recording says nothing about the PC clock
                m_ft->setLive(!playing);
                updateAudioStatus();
            });
    connect(m_audio, &AudioHub::recordingChanged, this, [this](bool, double) { updateAudioStatus(); });
    connect(m_spectrum, &SpectrumEngine::line, m_pskPanel, &ModemPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_hellPanel, &ModemPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_oliviaPanel, &ModemPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_mt63Panel, &ModemPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_amtorPanel, &ModemPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_ftPanel, &FtPanel::addSpectrumLine);
    connect(m_client, &TciClient::filterChanged, m_ftPanel, &FtPanel::setFilterHz);
    connect(m_spectrum, &SpectrumEngine::line, m_navtexPanel, &NavtexPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_sstvPanel, &SstvPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_wefaxPanel, &WefaxPanel::addSpectrumLine);
    connect(m_spectrum, &SpectrumEngine::line, m_wwvPanel, &WwvPanel::addSpectrumLine);
    // WWV Time: the audio clock error goes to the SSTV and WEFAX trims; a carrier
    // measurement borrows the radio for a few seconds.
    connect(m_wwvPanel,
            &WwvPanel::trimPpmChosen,
            this,
            [this](double ppm)
            {
                m_sstv->setSlantPpm(std::round(ppm));
                m_wefax->setSlantPpm(std::round(ppm));
                statusBar()->showMessage(tr("SSTV and WEFAX trim set to %1 ppm.").arg(qRound(ppm)), 6000);
            });
    m_wwvPanel->setTrimSource(
        [this](int &sstv, int &wefax)
        {
            sstv = qRound(m_sstv->slantPpm());
            wefax = qRound(m_wefax->slantPpm());
        });
    connect(m_wwv,
            &WwvEngine::tuneForCarrier,
            this,
            [this](qint64 dialHz, bool lsb)
            {
                // plain USB / LSB (not DIGU / DIGL: wfview would change the radio's data mode)
                QString ssb = lsb ? QStringLiteral("lsb") : QStringLiteral("usb");
                for (const QString &m : m_client->modulations())
                    if (RadioModes::kind(m) == RadioModes::Kind::Voice && RadioModes::isLsb(m) == lsb)
                    {
                        ssb = m;
                        break;
                    }
                if (RadioModes::normalised(m_client->modulation()) != RadioModes::normalised(ssb))
                    m_client->setModulation(ssb);
                m_client->setFrequency(dialHz);
                log(tr("WWV carrier measurement: %1 Hz %2").arg(formatFreq(dialHz), ssb.toUpper()));
            });
    connect(m_wwvPanel,
            &WwvPanel::tuneRequested,
            this,
            [this](qint64 hz)
            {
                QString am = QStringLiteral("am");
                for (const QString &m : m_client->modulations())
                    if (RadioModes::normalised(m) == QLatin1String("AM"))
                    {
                        am = m;
                        break;
                    }
                emit m_wwv->restoreRadio(hz, am);
            });
    connect(
        m_wwv,
        &WwvEngine::restoreRadio,
        this,
        [this](qint64 hz, const QString &mode)
        {
            // Mode first, then the frequency: on the FT-991A a mode change after the
            // frequency moved the dial (it came back 700 Hz low). Then check what the
            // radio reports and send the frequency again if it is not there.
            if (!mode.isEmpty() && RadioModes::normalised(m_client->modulation()) != RadioModes::normalised(mode))
                m_client->setModulation(mode);
            m_client->setFrequency(hz);
            log(tr("WWV: radio to %1 Hz %2").arg(formatFreq(hz), mode));
            auto check = [this, hz, mode](int tries, auto &&self) -> void
            {
                QTimer::singleShot(
                    1500,
                    this,
                    [this, hz, mode, tries, self]()
                    {
                        if (!m_client->isReady())
                            return;
                        const bool modeOk = mode.isEmpty()
                            || RadioModes::normalised(m_client->modulation()) == RadioModes::normalised(mode);
                        if (m_client->frequencyHz() == hz && modeOk)
                            return;
                        if (tries <= 0)
                        {
                            log(tr("WWV: the radio did not go back to %1 Hz %2 (it reports %3 Hz %4).")
                                    .arg(formatFreq(hz),
                                         mode,
                                         formatFreq(m_client->frequencyHz()),
                                         m_client->modulation()));
                            return;
                        }
                        log(tr("WWV: radio reports %1 Hz %2, sending %3 Hz %4 again.")
                                .arg(
                                    formatFreq(m_client->frequencyHz()), m_client->modulation(), formatFreq(hz), mode));
                        if (!modeOk)
                            m_client->setModulation(mode);
                        m_client->setFrequency(hz);
                        self(tries - 1, self);
                    });
            };
            check(2, check);
        });
    for (WaterfallWidget *wf : findChildren<WaterfallWidget *>())
        connect(wf, &WaterfallWidget::saveRequested, this, [this, wf]() { saveWaterfallShot(wf); });
    connect(m_client, &TciClient::diagnostics, m_diag, &QLabel::setText);
    connect(m_client, &TciClient::txSensors, m_powerWatch, &TxPowerWatch::onSensors);
    connect(m_client, &TciClient::txSensors, m_tools, &TxTools::onTxSensors);
    connect(m_client,
            &TciClient::txSensors,
            this,
            [this](double, double power, double)
            {
                if (m_client->radioTransmitting())
                    m_wspr->addTxPower(power);
                m_qso->setTxPower(power);
            });
    connect(m_client, &TciClient::radioTransmitChanged, m_qso, &QsoLogDock::setRadioTransmitting);
    connect(m_client, &TciClient::radioTransmitChanged, m_tools, &TxTools::setRadioTransmitting);
    connect(m_client, &TciClient::radioTransmitChanged, m_powerWatch, &TxPowerWatch::setRadioTransmitting);
    connect(m_powerWatch, &TxPowerWatch::readout, m_txMeter, &QLabel::setText);
    connect(m_powerWatch, &TxPowerWatch::noPower, this, &MainWindow::onNoPower);
    connect(m_powerWatch,
            &TxPowerWatch::alcHigh,
            this,
            [this](double alc)
            {
                const QString t = tr("ALC is high (%1): lower the TX level of this mode (or wfview's TX gain). "
                                     "Data modes want little or no ALC.")
                                      .arg(alc, 0, 'f', 1);
                log(t);
                statusBar()->showMessage(t, 10000);
                if (!m_tools->autoLeveling()) // Auto TX level goes through high ALC on purpose
                    m_alerts->trigger(alerts::HighAlc);
            });
    connect(m_powerWatch,
            &TxPowerWatch::alcChanged,
            this,
            [this](bool high)
            {
                m_alcHot = high;
                showMeterState();
            });
    connect(m_powerWatch,
            &TxPowerWatch::swrChanged,
            this,
            [this](int level)
            {
                m_swrShown = level;
                showMeterState();
            });
    connect(m_powerWatch, &TxPowerWatch::swrLevel, this, &MainWindow::onSwrLevel);
    connect(m_powerWatch,
            &TxPowerWatch::swrMissing,
            this,
            [this]()
            {
                const QString t = tr("The SWR limits may not be working: wfview reports SWR 1.0 all the time. It only reads the "
                                     "SWR while one of its own meters shows it: set Meter 2 or Meter 3 in wfview to SWR.");
                log(t);
                statusBar()->showMessage(t, 30000);
            });
    connect(m_client, &TciClient::logLine, this, &MainWindow::log);
    connect(m_rtty, &RttyEngine::transmitRequested, this, [this](bool on) { onTransmitRequested(m_rtty, on); });
    for (ModemEngine *e : m_txEngines)
        connect(e, &ModemEngine::transmitRequested, this, [this, e](bool on) { onTransmitRequested(e, on); });
    // CW ID after a transmission ({CWID}, SSTV picture): direct connection, so
    // it keys up before the mode lets go of PTT.
    connect(m_rtty, &RttyEngine::cwIdRequested, m_tools, &TxTools::sendCwId);
    for (ModemEngine *e : m_modems)
        connect(e, &ModemEngine::cwIdRequested, m_tools, &TxTools::sendCwId);
    connect(m_tools, &TxTools::message, this, [this](const QString &t) { statusBar()->showMessage(t, 8000); });
    connect(m_tools, &TxTools::message, this, &MainWindow::log);
    connect(m_tools,
            &TxTools::autoLevelProblem,
            this,
            [this](const QString &t)
            {
                // Not modal: the result stays on screen until read, nothing waits on it.
                auto *box = new QMessageBox(QMessageBox::Warning, tr("Auto TX level"), t, QMessageBox::Ok, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            });

    // Transmit time limit: everything stops after this long keyed.
    m_txLimit.setSingleShot(true);
    connect(&m_txLimit,
            &QTimer::timeout,
            this,
            [this]()
            {
                if (!anyTransmitting())
                    return;
                const QString t = tr("Transmit time limit (%1 min) reached: transmitter released. "
                                     "Options > TX time limit.")
                                      .arg(m_txLimitMin);
                abortAllTx(t);
                log(t);
                statusBar()->showMessage(t, 15000);
            });

    // One "My call" for every mode.
    const auto shareCall = [this](const QString &c)
    {
        m_rtty->setMyCall(c);
        for (ModemEngine *e : m_modems)
            e->setMyCall(c);
        m_tools->cwIdEngine()->setMyCall(c);
    };
    // Start from the shared value (the new modes read Station/MyCall, falling back to 0.1.0's RTTY/MyCall).
    shareCall(m_psk->myCall().isEmpty() ? m_rtty->myCall() : m_psk->myCall());
    connect(m_rtty, &RttyEngine::settingsChanged, this, [this, shareCall]() { shareCall(m_rtty->myCall()); });
    for (ModemEngine *e : m_modems)
        connect(e, &ModemEngine::settingsChanged, this, [e, shareCall]() { shareCall(e->myCall()); });

    wireLogs();

    m_reconnect.setInterval(reconnectMs);
    m_reconnect.setSingleShot(true);
    connect(&m_reconnect,
            &QTimer::timeout,
            this,
            [this]()
            {
                if (m_wantConnected && m_client->state() == TciClient::State::Disconnected)
                    m_client->connectToServer(m_host->text(), quint16(m_port->value()));
            });

    // ---- restore
    m_settings->beginGroup(QStringLiteral("Window"));
    if (!restoreGeometry(m_settings->value(QStringLiteral("Geometry")).toByteArray()))
    {
        // First start: big enough for the tallest tab (SSTV), within the screen.
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 900);
        resize(std::min(1280, avail.width() * 9 / 10), std::min(900, avail.height() * 9 / 10));
    }
    restoreState(m_settings->value(QStringLiteral("State")).toByteArray());
    {
        // A window saved shorter than its contents need (older versions) grows to fit,
        // so no tab gets squashed; never past the screen.
        const int need = minimumSizeHint().height();
        const int room = screen() ? screen()->availableGeometry().height() : need;
        if (!isMaximized() && height() < need)
            resize(width(), std::min(need, room));
    }
    {
        // Saved by tab name since 0.4.1 (the order changed).
        const QString name = m_settings->value(QStringLiteral("TabName")).toString();
        int idx = 0;
        for (int i = 0; i < m_tabs->count(); ++i)
            if (m_tabs->isTabEnabled(i) && m_tabs->tabText(i) == name)
                idx = i;
        m_tabs->setCurrentIndex(idx);
    }
    m_settings->endGroup();
    connect(m_tabs,
            &QTabWidget::currentChanged,
            this,
            [this](int i)
            {
                m_wspr->setActive(m_tabs->currentWidget() == m_wsprPanel);
                updateQsoMode();
                fillPresetBox();
                if (m_memories)
                    m_memories->setCurrentTab(currentTabKey());
                // Seen: the activity dot goes.
                if (i >= 0 && !m_tabs->tabIcon(i).isNull())
                {
                    m_tabs->setTabIcon(i, QIcon());
                    m_tabs->setTabToolTip(i, QString());
                }
            });
    // Activity dots: decoded text on a tab that is not showing.
    connect(m_cw, &CwDecoder::textAppended, this, [this]() { markActivity(m_cwPanel); });
    connect(m_rtty, &RttyEngine::textAppended, this, [this]() { markActivity(m_rttyPanel); });
    connect(m_psk, &ModemEngine::textAppended, this, [this]() { markActivity(m_pskPanel); });
    connect(m_olivia, &ModemEngine::textAppended, this, [this]() { markActivity(m_oliviaPanel); });
    connect(m_mt63, &ModemEngine::textAppended, this, [this]() { markActivity(m_mt63Panel); });
    connect(m_amtor, &ModemEngine::textAppended, this, [this]() { markActivity(m_amtorPanel); });
    connect(m_ft, &FtEngine::decoded, this, [this]() { markActivity(m_ftPanel); });
    connect(m_navtex, &NavtexEngine::textAppended, this, [this]() { markActivity(m_navtexPanel); });
    updateQsoMode();
    fillPresetBox();
    if (m_settings->value(QStringLiteral("TCI/ConnectOnStart"), false).toBool())
        QTimer::singleShot(0, this, &MainWindow::toggleConnection);

    updateRadioState();
    m_update->startAutomatic();
    // Start-up time in the log (built, then on screen), to find what makes it slow.
    const qint64 built = startClock.elapsed();
    QTimer::singleShot(0,
                       this,
                       [this, built, startClock]() {
                           log(tr("Window built in %1 ms, on screen after %2 ms").arg(built).arg(startClock.elapsed()));
                       });
    // Stall watch: if the window is held up (nothing should do that), say so in the log, with
    // what the FT8/FT4 tab was doing, to find the cause.
    m_stallClock.start();
    m_stallTimer.setInterval(100);
    connect(&m_stallTimer,
            &QTimer::timeout,
            this,
            [this]()
            {
                const qint64 late = m_stallClock.restart() - 100;
                if (late < 400 || (m_stallLogged.isValid() && m_stallLogged.elapsed() < 10000))
                    return;
                m_stallLogged.start();
                log(tr("The window was held up for %1 ms (FT8/FT4: %2, %3 s into the period)")
                        .arg(late)
                        .arg(m_ft->slotState())
                        .arg(m_ft->secondsIntoSlot(), 0, 'f', 1));
            });
    m_stallTimer.start();
}

MainWindow::~MainWindow() = default;

QWidget *MainWindow::buildConnectionBar()
{
    auto *bar = new QWidget();
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(0, 0, 0, 0);

    h->addWidget(new QLabel(tr("wfview TCI")));
    m_host = new QLineEdit(m_settings->value(QStringLiteral("TCI/Host"), QStringLiteral("127.0.0.1")).toString());
    m_host->setToolTip(tr("Computer running wfview (127.0.0.1 = this computer)."));
    m_host->setMaximumWidth(180);
    h->addWidget(m_host);
    m_port = new QSpinBox();
    m_port->setObjectName(QStringLiteral("tciPort"));
    m_port->setRange(1, 65535);
    m_port->setValue(m_settings->value(QStringLiteral("TCI/Port"), 50001).toInt());
    m_port->setToolTip(tr("wfview's TCI server port (Settings > External Control > TCI Server Port, default 50001)."));
    h->addWidget(m_port);
    m_connect = new QPushButton(tr("Connect"));
    UiStyle::connectButton(m_connect, UiStyle::Link::Off);
    {
        // wide enough for "Disconnect" in bold, so the row does not shift
        QFont f = m_connect->font();
        f.setBold(true);
        m_connect->setMinimumWidth(QFontMetrics(f).horizontalAdvance(tr("Disconnect")) + 30);
    }
    h->addWidget(m_connect);
    m_autoReconnect = new QCheckBox(tr("Reconnect"));
    m_autoReconnect->setToolTip(tr("Reconnect automatically if the connection drops."));
    m_autoReconnect->setChecked(m_settings->value(QStringLiteral("TCI/AutoReconnect"), true).toBool());
    h->addWidget(m_autoReconnect);
    m_connState = new QLabel();
    m_connState->setMinimumWidth(40);
    // Long messages are clipped rather than widening the window; the tooltip has them in full.
    m_connState->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    h->addWidget(m_connState, 1);

    m_logBtn = new QPushButton(tr("Log"));
    UiStyle::greenWhenOn(m_logBtn);
    m_logBtn->setToolTip(tr("Session log on (green) / off: what every mode decodes and sends goes to a text file "
                            "per mode per day in the logs folder. One setting for all modes, kept across "
                            "restarts."));
    h->addWidget(m_logBtn);
    m_presetBox = new QComboBox();
    m_presetBox->setToolTip(tr("Frequency presets for this tab: sets the dial (and USB/LSB) over TCI."));
    m_presetBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_presetBox->setMinimumContentsLength(8);
    h->addWidget(m_presetBox);
    connect(m_presetBox,
            &QComboBox::activated,
            this,
            [this](int i)
            {
                const QVariant d = m_presetBox->itemData(i);
                const QString kind = d.toString();
                const int index = m_presetBox->itemData(i, Qt::UserRole + 1).toInt();
                syncPresetBox(); // back to "Presets" until the dial is on a preset
                if (kind == QLatin1String("add"))
                    addCurrentPreset();
                else if (kind == QLatin1String("edit"))
                    editPresets();
                else if (kind == QLatin1String("preset"))
                {
                    const QList<Preset> list = presets(currentTabKey());
                    if (index >= 0 && index < list.size())
                        applyPreset(list.at(index));
                }
            });

    m_memBtn = new QPushButton(tr("Memories"));
    m_memBtn->setToolTip(tr("Memories (Ctrl+M): your list of frequencies with tab, sub-mode, sideband, license "
                            "classes and comments. Click one to go there. Kept in memories.csv in the data folder, "
                            "so it can be edited in Excel too."));
    h->addWidget(m_memBtn);
    connect(m_memBtn, &QPushButton::clicked, this, &MainWindow::showMemories);
    {
        auto *sc = new QShortcut(QKeySequence(tr("Ctrl+M")), this);
        connect(sc, &QShortcut::activated, this, &MainWindow::showMemories);
    }

    m_freq = new FreqEdit();
    m_freq->setToolTip(tr("Receiver frequency in Hz (all 9 digits, so you can step from 1.8 to 10 MHz in one "
                          "turn). Over a digit: mouse wheel steps it, click the top half to step up, the bottom "
                          "half to step down.\nTo type one (e.g. 14.080 or 14080k): right-click > Type a "
                          "frequency..., type and press Enter (Esc cancels)."));
    QFont ff = m_freq->font();
    ff.setPointSizeF(ff.pointSizeF() * 1.3);
    ff.setBold(true);
    m_freq->setFont(ff);
    m_freq->setMinimumWidth(QFontMetrics(ff).horizontalAdvance(QStringLiteral("888.888.888")) + 16);
    m_freq->setMaximumWidth(QFontMetrics(ff).horizontalAdvance(QStringLiteral("888.888.888")) + 24);
    h->addWidget(m_freq);
    m_mode = new QComboBox();
    m_mode->setToolTip(
        tr("Radio mode. Every transmit mode here sends audio, so it needs a data mode (DIGU/DIGL) "
           "or USB/LSB.\nNote: choosing DIGU/DIGL here makes wfview use Data 1. If your radio's "
           "Data 1 input is not the one wfview feeds (LAN or USB), set the data mode in wfview instead."));
    m_mode->setMinimumContentsLength(5);
    h->addWidget(m_mode);
    m_snrLabel = new QLabel();
    m_snrLabel->setAlignment(Qt::AlignCenter);
    m_snrLabel->setMinimumWidth(QFontMetrics(font()).horizontalAdvance(QStringLiteral("SNR -88 dB")) + 12);
    h->addWidget(m_snrLabel);
    m_inLevel = new InputLevelMeter();
    h->addWidget(m_inLevel);
    m_txLamp = new QLabel(tr(" RX "));
    m_txLamp->setAlignment(Qt::AlignCenter);
    m_txLamp->setMinimumWidth(QFontMetrics(font()).horizontalAdvance(QStringLiteral("  TX  ")) + 8);
    h->addWidget(m_txLamp);
    m_txMeter = new QLabel();
    m_txMeter->setToolTip(tr("Output power, ALC and SWR as wfview reports them while transmitting."));
    h->addWidget(m_txMeter);

    connect(m_connect, &QPushButton::clicked, this, &MainWindow::toggleConnection);
    connect(m_freq,
            &QLineEdit::returnPressed,
            this,
            [this]()
            {
                const qint64 hz = parseFreq(m_freq->text());
                if (hz > 0)
                    m_client->setFrequency(hz);
                m_freq->clearFocus();
                if (hz > 0)
                    m_freq->setText(FreqEdit::format(hz)); // until the radio reports it
            });
    connect(m_freq, &FreqEdit::tuneRequested, m_client, &TciClient::setFrequency);
    connect(m_mode, &QComboBox::activated, this, [this](int) { m_client->setModulation(m_mode->currentText()); });
    return bar;
}

void MainWindow::buildLogDock()
{
    m_logDock = new QDockWidget(tr("TCI log"), this);
    m_logDock->setObjectName(QStringLiteral("tciLog"));
    auto *w = new QWidget();
    auto *v = new QVBoxLayout(w);
    m_log = new QPlainTextEdit();
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    v->addWidget(m_log, 1);
    auto *row = new QHBoxLayout();
    auto *cmd = new QLineEdit();
    cmd->setPlaceholderText(tr("Raw TCI command, e.g. vfo:0,0;  or  modulation:0,digu;"));
    auto *send = new QPushButton(tr("Send"));
    row->addWidget(cmd, 1);
    row->addWidget(send);
    v->addLayout(row);
    m_logDock->setWidget(w);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
    m_logDock->hide();

    const auto sendCmd = [this, cmd]()
    {
        QString t = cmd->text().trimmed();
        if (t.isEmpty())
            return;
        if (!t.endsWith(QLatin1Char(';')))
            t += QLatin1Char(';');
        m_client->sendText(t);
        log(QStringLiteral("> ") + t);
        cmd->clear();
    };
    connect(send, &QPushButton::clicked, this, sendCmd);
    connect(cmd, &QLineEdit::returnPressed, this, sendCmd);
}

void MainWindow::buildMenus()
{
    QMenu *view = menuBar()->addMenu(tr("&View"));
    view->addAction(m_logDock->toggleViewAction());
    QAction *qsoAct = m_qso->toggleViewAction();
    qsoAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Q));
    view->addAction(qsoAct);
    QAction *dark = view->addAction(tr("Dark theme"));
    dark->setCheckable(true);
    dark->setChecked(m_settings->value(QStringLiteral("Window/Dark"), true).toBool());
    connect(dark,
            &QAction::toggled,
            this,
            [this](bool on)
            {
                m_settings->setValue(QStringLiteral("Window/Dark"), on);
                applyTheme(on);
            });
    applyTheme(dark->isChecked());
    view->addAction(tr("Reset tab order"),
                    this,
                    [this]()
                    {
                        m_settings->remove(QStringLiteral("Window/TabOrder"));
                        arrangeTabs({});
                    });

    QMenu *opts = menuBar()->addMenu(tr("&Options"));
    opts->setToolTipsVisible(true);

    // Language changes are saved immediately and applied on the next launch.
    // This avoids partially re-translating a complex UI while modem/TCI objects
    // and active receive/transmit sessions are running.
    QMenu *languageMenu = opts->addMenu(tr("Language"));
    auto *languageGroup = new QActionGroup(languageMenu);
    languageGroup->setExclusive(true);

    const QString selectedLanguage
        = m_settings->value(QStringLiteral("UI/Language"), QStringLiteral("system")).toString();

    auto addLanguageAction = [languageMenu, languageGroup, selectedLanguage](const QString &code, const QString &label)
    {
        QAction *action = languageMenu->addAction(label);
        action->setCheckable(true);
        action->setData(code);
        action->setChecked(selectedLanguage == code);
        languageGroup->addAction(action);
    };

    addLanguageAction(QStringLiteral("system"), UiLanguage::displayName(QStringLiteral("system")));
    addLanguageAction(QStringLiteral("en"), UiLanguage::displayName(QStringLiteral("en")));
    for (const UiLanguage::Entry &e : UiLanguage::available())
        addLanguageAction(e.code, e.label);

    connect(languageGroup,
            &QActionGroup::triggered,
            this,
            [this, languageGroup](QAction *action)
            {
                const QString newLanguage = action->data().toString();
                const QString oldLanguage
                    = m_settings->value(QStringLiteral("UI/Language"), QStringLiteral("system")).toString();
                if (newLanguage == oldLanguage)
                    return;

                const QString description = newLanguage == QStringLiteral("system")
                    ? tr("the operating-system language")
                    : UiLanguage::displayName(newLanguage);

                const auto answer = QMessageBox::question(
                    this,
                    tr("Change language"),
                    tr("Change the interface language to %1?\n\n"
                       "The setting will be saved now and will take effect the next time you start wfview TCI Digi.")
                        .arg(description),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::Yes);

                if (answer != QMessageBox::Yes)
                {
                    for (QAction *item : languageGroup->actions())
                        item->setChecked(item->data().toString() == oldLanguage);
                    return;
                }

                m_settings->setValue(QStringLiteral("UI/Language"), newLanguage);
                m_settings->sync();
                QMessageBox::information(
                    this, tr("Language"), tr("Language setting saved. Restart wfview TCI Digi to apply it."));
            });

    QAction *onStart = opts->addAction(tr("Connect on start"));
    onStart->setCheckable(true);
    onStart->setChecked(m_settings->value(QStringLiteral("TCI/ConnectOnStart"), false).toBool());
    connect(onStart,
            &QAction::toggled,
            this,
            [this](bool on) { m_settings->setValue(QStringLiteral("TCI/ConnectOnStart"), on); });
    QAction *sess = opts->addAction(tr("Session log (decoded text to a daily file per mode)"));
    sess->setCheckable(true);
    sess->setChecked(m_session->enabled());
    m_sessionAct = sess;
    m_logBtn->setChecked(m_session->enabled());
    // The Log button and this menu item are the same setting.
    connect(sess,
            &QAction::toggled,
            this,
            [this](bool on)
            {
                m_session->setEnabled(on);
                const QSignalBlocker b(m_logBtn);
                m_logBtn->setChecked(on);
            });
    connect(m_logBtn,
            &QPushButton::toggled,
            this,
            [this](bool on)
            {
                m_session->setEnabled(on);
                const QSignalBlocker b(m_sessionAct);
                m_sessionAct->setChecked(on);
                statusBar()->showMessage(
                    on ? tr("Session log on: %1").arg(QDir::toNativeSeparators(m_session->folder()))
                       : tr("Session log off."),
                    5000);
            });
    opts->addSeparator();
    QMenu *limit = opts->addMenu(tr("TX time limit"));
    limit->setToolTipsVisible(true);
    for (int min : {0, 1, 2, 3, 5, 10})
    {
        QAction *a = limit->addAction(min == 0 ? tr("Off") : tr("%n minute(s)", nullptr, min));
        a->setCheckable(true);
        a->setChecked(m_txLimitMin == min);
        a->setToolTip(tr("Release the transmitter after this long keyed (any mode, Tune too). The longest SSTV "
                         "modes (PD240, Scottie DX) take about 4.5 minutes."));
        connect(a,
                &QAction::triggered,
                this,
                [this, limit, a, min]()
                {
                    for (QAction *o : limit->actions())
                        o->setChecked(o == a);
                    m_txLimitMin = min;
                    m_settings->setValue(QStringLiteral("Tx/LimitMinutes"), min);
                    if (m_txLimitMin == 0)
                        m_txLimit.stop();
                });
    }
    opts->addAction(tr("Memories..."), this, &MainWindow::showMemories);
    opts->addAction(
        tr("GridTracker (live frequency and heard calls)..."), this, [this]() { m_gridTracker->editSettings(this); });
    opts->addAction(
        tr("Logging and uploads (GridTracker, QRZ, LoTW)..."), this, [this]() { m_uploader->editSettings(this); });
    opts->addAction(tr("Callsign lookup (QRZ / HamQTH)..."), this, &MainWindow::editCallLookup);
    opts->addAction(tr("ALC warning..."), this, &MainWindow::editAlcLimit);
    opts->addAction(tr("TX output alarm..."), this, &MainWindow::editPowerAlarm);
    opts->addAction(tr("SWR limits..."), this, &MainWindow::editSwrLimits);
    opts->addAction(tr("Sound alerts..."), this, [this]() { m_alerts->editSettings(this); });
    opts->addAction(tr("Tune tone, CW ID and Auto TX level..."), this, [this]() { m_tools->editSettings(this); });
    opts->addAction(tr("PSK Reporter..."), this, &MainWindow::editPskReporter);
    opts->addSeparator();
    opts->addAction(tr("Data folder..."),
                    this,
                    [this]()
                    {
                        const QString d = QFileDialog::getExistingDirectory(
                            this, tr("Folder for logs, pictures, screenshots and recordings"), AppPaths::base());
                        if (!d.isEmpty())
                        {
                            AppPaths::setBase(d);
                            log(tr("Data folder: %1").arg(QDir::toNativeSeparators(AppPaths::base())));
                        }
                    });
    QMenu *ring = opts->addMenu(tr("Audio kept for \"Save last...\""));
    for (int sec : {60, 120, 300, 600})
    {
        QAction *a = ring->addAction(tr("%1 minutes").arg(sec / 60.0, 0, 'g', 2));
        a->setCheckable(true);
        a->setChecked(m_audio->ringSeconds() == sec);
        connect(a,
                &QAction::triggered,
                this,
                [this, ring, a, sec]()
                {
                    for (QAction *o : ring->actions())
                        o->setChecked(o == a);
                    m_audio->setRingSeconds(sec);
                    m_settings->setValue(QStringLiteral("Audio/RingSeconds"), sec);
                });
    }
    QAction *autoUpdate = opts->addAction(tr("Check for updates at start-up"));
    autoUpdate->setCheckable(true);
    autoUpdate->setChecked(m_update->automatic());
    connect(autoUpdate, &QAction::toggled, m_update, &UpdateCheck::setAutomatic);
    QMenu *rsidMenu = opts->addMenu(tr("RSID (mode ID bursts)"));
    rsidMenu->setToolTipsVisible(true);
    QAction *rsidOn = rsidMenu->addAction(tr("Listen for RSID"));
    rsidOn->setCheckable(true);
    rsidOn->setChecked(m_rsid->enabled());
    rsidOn->setToolTip(tr("Watch the receive audio, on every tab, for the short ID burst fldigi and other programs "
                          "can send before a transmission. It names the mode and marks its frequency."));
    connect(rsidOn, &QAction::toggled, m_rsid, &RsidEngine::setEnabled);
    QAction *rsidSwitch = rsidMenu->addAction(tr("Switch to the mode it names"));
    rsidSwitch->setCheckable(true);
    rsidSwitch->setChecked(m_rsid->autoSwitch());
    rsidSwitch->setToolTip(tr("When an ID for PSK, RTTY, Olivia/Contestia, MT63, Feld Hell or CW is heard: show that "
                              "tab, set the mode and the frequency, and turn Decode on. Off: only a notice."));
    connect(rsidSwitch, &QAction::toggled, m_rsid, &RsidEngine::setAutoSwitch);
    QAction *rsidBack = rsidMenu->addAction(tr("Go back to the previous tab when the signal ends"));
    rsidBack->setCheckable(true);
    rsidBack->setChecked(m_rsid->goBack());
    rsidBack->setToolTip(tr("After switching tabs for an ID: once that signal has ended (no new text for 10 s, "
                            "20 s on MT63, or none at all for a minute), show the tab you were on again, e.g. "
                            "back to the Contestia net after MT63 traffic. Not while you transmit, and not if you "
                            "changed tabs yourself. Every tab keeps decoding meanwhile; a dot on a tab means it has "
                            "new text."));
    connect(rsidBack, &QAction::toggled, m_rsid, &RsidEngine::setGoBack);
    QAction *rsidFix = rsidMenu->addAction(tr("Fix an inverted sideband (switch to DIGU and retune)"));
    rsidFix->setCheckable(true);
    rsidFix->setChecked(m_rsid->fixSideband());
    rsidFix->setToolTip(tr("Olivia, Contestia and MT63 are sent on upper sideband. When their ID is heard mirrored "
                           "because the radio is on LSB (e.g. DIGL on 80 m), switch the radio to the USB data mode "
                           "and move the dial so the signal stays on the same audio frequency. The radio stays there "
                           "afterwards. Off: only a note."));
    connect(rsidFix, &QAction::toggled, m_rsid, &RsidEngine::setFixSideband);
    connect(rsidOn, &QAction::toggled, rsidSwitch, &QAction::setEnabled);
    connect(rsidOn, &QAction::toggled, rsidBack, &QAction::setEnabled);
    connect(rsidOn, &QAction::toggled, rsidFix, &QAction::setEnabled);
    rsidSwitch->setEnabled(m_rsid->enabled());
    rsidBack->setEnabled(m_rsid->enabled());
    rsidFix->setEnabled(m_rsid->enabled());
    // Squelch meter look on the CW, RTTY, PSK, Olivia and MT63 tabs.
    {
        QMenu *meterMenu = opts->addMenu(tr("Squelch meter"));
        meterMenu->setToolTipsVisible(true);
        auto *group = new QActionGroup(meterMenu);
        group->setExclusive(true);
        SquelchMeter::setStyleAll(SquelchMeter::styleFromString(
            m_settings->value(QStringLiteral("UI/SquelchMeter"), QStringLiteral("bar")).toString()));
        const auto add = [&](SquelchMeter::Style s, const QString &label, const QString &tip)
        {
            QAction *a = meterMenu->addAction(label);
            a->setCheckable(true);
            a->setChecked(SquelchMeter::style() == s);
            a->setToolTip(tip);
            a->setData(SquelchMeter::styleToString(s));
            group->addAction(a);
        };
        add(SquelchMeter::Style::Bar,
            tr("Bar"),
            tr("A light green bar for the level the decoder measures (bright green while the squelch is open), "
               "with a white tick at the squelch setting."));
        add(SquelchMeter::Style::Eye,
            tr("Magic eye"),
            tr("A tuning eye: the dark wedge closes as the level rises; the white ticks on the rim show where "
               "its edges must reach to open the squelch. It glows brighter while open."));
        connect(group,
                &QActionGroup::triggered,
                this,
                [this](QAction *a)
                {
                    m_settings->setValue(QStringLiteral("UI/SquelchMeter"), a->data().toString());
                    SquelchMeter::setStyleAll(SquelchMeter::styleFromString(a->data().toString()));
                });
    }
    QAction *egg = opts->addAction(tr("STANAG 4481 Easteregg"));
    egg->setCheckable(true);
    egg->setChecked(m_rtty->easterEgg());
    egg->setToolTip(tr("RTTY tab: when a 75 baud / 850 Hz signal looks like an encrypted STANAG 4481 broadcast "
                       "(locked for 10 s, stop bits right only about half the time), print one line in its "
                       "honour, then carry on decoding."));
    connect(egg, &QAction::toggled, m_rtty, &RttyEngine::setEasterEgg);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("Check for updates..."), m_update, &UpdateCheck::checkNow);
    help->addAction(tr("Setup checklist..."),
                    this,
                    [this]()
                    {
                        QMessageBox::information(
                            this,
                            tr("Setup checklist"),
                            tr("<b>Before transmitting</b><ol>"
                               "<li>wfview: <i>Settings &gt; External Control &gt; TCI Server Port</i> set (50001), "
                               "and <i>Settings &gt; User Interface &gt; Enable PTT Controls</i> ticked.</li>"
                               "<li><b>Set wfview's TX codec to LPCM 16-bit; 8-bit adds spurs about 30-40 dB "
                               "down.</b> Over LAN: <i>Settings &gt; Radio Connection &gt; TX codec</i> = "
                               "LPCM 1ch 16bit. (This program cannot see wfview's codec.)</li>"
                               "<li>The radio in the data mode whose modulation input matches how wfview "
                               "connects (LAN or USB). IC-7610 over LAN: Data 2 = LAN, or let wfview set the "
                               "inputs on connect.</li>"
                               "<li>Start with a low TX level and keep ALC at or near zero.</li>"
                               "</ol>More in the README: Quick start, Troubleshooting and "
                               "<a href=\"https://github.com/KC9oXP/wfview-tci-digi/blob/main/docs/ON-AIR-TEST.md\">"
                               "the on-air test sheet</a>."));
                    });
    help->addAction(tr("About"),
                    this,
                    [this]()
                    {
                        AboutDialog dlg(
                            tr("About wfview TCI Digi"),
                            tr("<b>wfview TCI Digi %1</b><br><br>"
                               "Digital modes for wfview (or any TCI server) over TCI: receive audio, transmit "
                               "audio, PTT, frequency and mode.<br><br>"
                               "CW: ggmorse (MIT) and a hand-key decoder; transmit as keyed audio.<br>"
                               "RTTY: mark/space filter demodulator with W7AY optimal ATC.<br>"
                               "PSK: BPSK31/63/125, matched-filter receiver with AFC.<br>"
                               "Hell: Feld Hell (Hellschreiber) send and painted receive.<br>"
                               "Olivia / Contestia: Pawel Jalocha's MFSK library, as in fldigi.<br>"
                               "MT63: Pawel Jalocha's MT63 code, as in fldigi.<br>"
                               "NAVTEX / SITOR-B: receive (decoder after fldigi's).<br>"
                               "RSID: mode ID bursts (after fldigi's, W1HKJ, M0GLD, VK2ETA).<br>"
                               "SSTV: Martin, Scottie, Robot, PD modes, VIS, auto slant; send pictures.<br>"
                               "WEFAX: HF weather fax receive with APT start/stop and phasing.<br>"
                               "AMTOR: FEC (mode B) send and receive (receiver as NAVTEX).<br>"
                               "FT8 / FT4: WSJT-X 3.0.2's own decoders and encoders (Joe Taylor K1JT, Steve "
                               "Franke K9AN, Bill Somerville G4WJS and the WSJT Development Team), GPLv3; "
                               "QSO sequencing after WSJT-X.<br>"
                               "WSPR: WSJT-X's wsprd decoder (K1JT, K9AN; Fano decoder KA9Q) via rtlsdr-wsprd "
                               "(VA2GKA); beacon, band hopping, WSPRnet.<br>"
                               "WWV Time: time code, clock comparison, audio clock and carrier calibration.<br><br>"
                               "Japanese translation: JG3HLX.<br><br>"
                               "License: GPLv3.<br><br>"
                               "Problems and feature requests: "
                               "<a href=\"https://github.com/KC9oXP/wfview-tci-digi/issues\">"
                               "github.com/KC9oXP/wfview-tci-digi/issues</a>, or look the call sign up on QRZ.<br><br>"
                               "Michael Rippey, KC9oXP")
                                .arg(QStringLiteral(APP_VERSION)),
                            this);
                        dlg.exec();
                    });
}

void MainWindow::applyTheme(bool dark)
{
    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    if (!dark)
    {
        qApp->setPalette(qApp->style()->standardPalette());
        return;
    }
    QPalette p;
    p.setColor(QPalette::Window, QColor(37, 40, 44));
    p.setColor(QPalette::WindowText, QColor(220, 220, 220));
    p.setColor(QPalette::Base, QColor(24, 26, 29));
    p.setColor(QPalette::AlternateBase, QColor(44, 47, 52));
    p.setColor(QPalette::ToolTipBase, QColor(50, 50, 50));
    p.setColor(QPalette::ToolTipText, QColor(230, 230, 230));
    p.setColor(QPalette::Text, QColor(225, 225, 225));
    p.setColor(QPalette::Button, QColor(50, 54, 59));
    p.setColor(QPalette::ButtonText, QColor(225, 225, 225));
    p.setColor(QPalette::BrightText, Qt::red);
    p.setColor(QPalette::Highlight, QColor(42, 110, 180));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor(90, 160, 230));
    p.setColor(QPalette::PlaceholderText, QColor(130, 130, 130));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 120, 120));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 120, 120));
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(120, 120, 120));
    qApp->setPalette(p);
}

void MainWindow::toggleConnection()
{
    if (m_client->state() != TciClient::State::Disconnected)
    {
        m_wantConnected = false;
        m_reconnect.stop();
        m_client->disconnectFromServer();
        return;
    }
    m_wantConnected = true;
    m_settings->setValue(QStringLiteral("TCI/Host"), m_host->text().trimmed());
    m_settings->setValue(QStringLiteral("TCI/Port"), m_port->value());
    m_client->connectToServer(m_host->text(), quint16(m_port->value()));
}

void MainWindow::onStateChanged(TciClient::State state, const QString &message)
{
    if (!message.isEmpty())
        log(message);
    switch (state)
    {
    case TciClient::State::Disconnected:
        // Not after Disconnect or while closing, and once, not at every failed try to reconnect.
        if (std::exchange(m_wasReady, false) && m_wantConnected)
            m_alerts->trigger(alerts::LinkLost);
        m_powerWatch->resetSensorsSeen(); // the next server may not send tx_sensors
        m_connect->setText(tr("Connect"));
        UiStyle::connectButton(m_connect, UiStyle::Link::Off);
        m_connState->setText(message.isEmpty() ? tr("Not connected") : message);
        m_diag->setText(tr("Not connected"));
        m_freq->clear();
        if (m_wantConnected && m_autoReconnect->isChecked())
        {
            m_connState->setText(m_connState->text() + tr(" - retrying in %1 s").arg(reconnectMs / 1000));
            m_reconnect.start();
        }
        break;
    case TciClient::State::Connecting:
        m_connect->setText(tr("Cancel"));
        UiStyle::connectButton(m_connect, UiStyle::Link::Trying);
        m_connState->setText(tr("Connecting..."));
        break;
    case TciClient::State::Connected:
        m_connect->setText(tr("Disconnect"));
        UiStyle::connectButton(m_connect, UiStyle::Link::On);
        m_connState->setText(tr("Connected, waiting for the radio..."));
        break;
    case TciClient::State::Ready:
        m_wasReady = true;
        m_connect->setText(tr("Disconnect"));
        UiStyle::connectButton(m_connect, UiStyle::Link::On);
        m_connState->setText(tr("%1  (%2)").arg(m_client->device(), m_client->protocol()));
        m_freq->showHz(m_client->frequencyHz());
        break;
    }
    m_connState->setToolTip(m_connState->text());
    m_host->setEnabled(state == TciClient::State::Disconnected);
    m_port->setEnabled(state == TciClient::State::Disconnected);
    updateRadioState();
}

// The ALC reading's scale differs from radio to radio (and by how the server
// reports it), so the warning limit is kept per radio (TCI device name).
QString MainWindow::alcKey() const
{
    const QString dev = AppPaths::safe(m_client->device().trimmed());
    return dev.isEmpty() ? QStringLiteral("Tx/AlcWarn") : QStringLiteral("Tx/AlcWarn-") + dev;
}

void MainWindow::loadAlcLimit()
{
    const double fallback = m_settings->value(QStringLiteral("Tx/AlcWarn"), 1.0).toDouble();
    m_powerWatch->setAlcLimit(m_settings->value(alcKey(), fallback).toDouble());
}

void MainWindow::editAlcLimit()
{
    const QString dev = m_client->device().trimmed();
    bool ok = false;
    const double v = QInputDialog::getDouble(
        this,
        tr("ALC warning"),
        tr("Warn when the ALC reading stays above this value while transmitting (0 = no warning).\n\n"
           "The ALC scale differs between radios, so the limit is kept for each radio%1.\n"
           "Highest ALC in the last transmission: %2\n"
           "Tip: Tune or send at a level you know is clean, look at that number, and set the limit a "
           "little above it.\n\n"
           "wfview only reads the ALC while one of its own meters shows it: set Meter 2 or Meter 3 in wfview to ALC.")
            .arg(dev.isEmpty() ? QString() : tr(" (now: %1)").arg(dev))
            .arg(m_powerWatch->lastPeakAlc(), 0, 'f', 1),
        m_powerWatch->alcLimit(),
        0.0,
        100000.0,
        1,
        &ok,
        Qt::WindowFlags(),
        0.1); // the arrows and the wheel go by 0.1
    if (!ok)
        return;
    m_powerWatch->setAlcLimit(v);
    m_settings->setValue(alcKey(), v);
    statusBar()->showMessage(
        v > 0.0 ? tr("ALC warning above %1%2").arg(v, 0, 'f', 1).arg(dev.isEmpty() ? QString() : tr(" for %1").arg(dev))
                : tr("ALC warning off."),
        6000);
}

void MainWindow::loadPowerAlarm()
{
    m_powerWatch->setEnabled(m_settings->value(QStringLiteral("Tx/PowerAlarm"), true).toBool());
    m_powerWatch->setThreshold(
        m_settings->value(QStringLiteral("Tx/PowerAlarmWatts"), TxPowerWatch::kNoPower).toDouble());
    m_powerAlarmStop = m_settings->value(QStringLiteral("Tx/PowerAlarmStop"), true).toBool();
}

void MainWindow::editPowerAlarm()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("TX output alarm"));
    auto *v = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(
        tr("If the radio keys up for this program but puts out (almost) no power, the transmit audio is "
           "usually going to an input the radio is not using: its data mode (Data 1/2/3) takes another "
           "DATA MOD input (LAN or USB) than the one wfview feeds. The check is made 2.5 s after the radio "
           "keys, from the output power wfview reports."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto *enable = new QCheckBox(tr("Watch the transmit output"));
    enable->setChecked(m_powerWatch->enabled());
    v->addWidget(enable);
    auto *box = new QWidget();
    auto *f = new QFormLayout(box);
    f->setContentsMargins(20, 0, 0, 0);
    auto *watts = new QDoubleSpinBox();
    watts->setRange(0.1, 2000.0);
    watts->setDecimals(1);
    watts->setSingleStep(0.5);
    watts->setSuffix(tr(" W"));
    watts->setValue(m_powerWatch->threshold());
    watts->setToolTip(tr("Set it below the lowest power you transmit with (WSPR at 1 W: set 0.5 W)."));
    f->addRow(tr("Alarm below"), watts);
    auto *stop = new QRadioButton(tr("Stop transmitting, then tell me"));
    auto *warn = new QRadioButton(tr("Keep transmitting and ask me whether to stop"));
    (m_powerAlarmStop ? stop : warn)->setChecked(true);
    f->addRow(tr("When it trips"), stop);
    f->addRow(QString(), warn);
    const double last = m_powerWatch->lastMaxPower();
    auto *lastLbl = new QLabel(m_powerWatch->sensorsSeen()
                                   ? tr("Highest output in your last transmission: %1 W").arg(last, 0, 'f', 1)
                                   : tr("wfview has not reported any output power yet (it does while "
                                        "transmitting). Without reports there is no alarm."));
    lastLbl->setWordWrap(true);
    f->addRow(QString(), lastLbl);
    v->addWidget(box);
    box->setEnabled(enable->isChecked());
    connect(enable, &QCheckBox::toggled, box, &QWidget::setEnabled);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.resize(480, dlg.sizeHint().height());
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_settings->setValue(QStringLiteral("Tx/PowerAlarm"), enable->isChecked());
    m_settings->setValue(QStringLiteral("Tx/PowerAlarmWatts"), watts->value());
    m_settings->setValue(QStringLiteral("Tx/PowerAlarmStop"), stop->isChecked());
    loadPowerAlarm();
    statusBar()->showMessage(enable->isChecked() ? tr("TX output alarm below %1 W: %2.")
                                                       .arg(watts->value(), 0, 'f', 1)
                                                       .arg(stop->isChecked() ? tr("stops transmitting") : tr("warns"))
                                                 : tr("TX output alarm off."),
                             6000);
}

// What sets off the sound alerts, except the decoded text and the FT8 / FT4 decodes (feedSpotters,
// ftDecoded), no output power (onNoPower) and a lost connection (onStateChanged).
void MainWindow::wireAlerts()
{
    m_alerts->setTransmittingCheck([this]() { return anyTransmitting() || m_client->radioTransmitting(); });
    connect(m_alerts, &SoundAlerts::message, this, &MainWindow::log);
    m_alerts->setMyCall(m_psk->myCall().isEmpty() ? m_rtty->myCall() : m_psk->myCall());
    connect(m_rtty, &RttyEngine::settingsChanged, this, [this]() { m_alerts->setMyCall(m_rtty->myCall()); });
    for (ModemEngine *e : m_modems)
        connect(e, &ModemEngine::settingsChanged, this, [this, e]() { m_alerts->setMyCall(e->myCall()); });
    connect(m_sstv, &SstvEngine::pictureStarting, this, [this]() { m_alerts->trigger(alerts::PictureStart); });
    connect(m_sstv, &SstvEngine::pictureReceived, this, [this]() { m_alerts->trigger(alerts::PictureDone); });
    connect(m_qso,
            &QsoLogDock::qsoLogged,
            this,
            [this](const Qso &q) { m_alerts->trigger(q.autoLogged ? alerts::AutoLogged : alerts::Logged); });
    connect(m_ft, &FtEngine::halted, this, [this](const QString &) { m_alerts->trigger(alerts::TxStopped); });
}

void MainWindow::onNoPower(double maxW)
{
    if (m_tools->autoLeveling())
    {
        // Auto TX level may start very low on purpose; it reports its own problems.
        log(tr("TX output %1 W during Auto TX level (no alarm).").arg(maxW, 0, 'f', 1));
        return;
    }
    m_powerAlarmMaxW = maxW;
    m_alerts->trigger(alerts::NoPower);
    const bool stop = m_powerAlarmStop && anyTransmitting();
    log(tr("TX output alarm: the radio put out %1 W (alarm below %2 W)%3. Check its data mode and DATA MOD "
           "input (LAN/USB).")
            .arg(maxW, 0, 'f', 1)
            .arg(m_powerWatch->threshold(), 0, 'f', 1)
            .arg(stop ? tr(", transmitting stopped") : QString()));
    if (stop)
        stopTransmitting(tr("no output power"));
    showPowerAlarm(stop || !anyTransmitting() ? (stop ? PowerAlarmState::Stopped : PowerAlarmState::Ended)
                                              : PowerAlarmState::Running);
}

void MainWindow::showPowerAlarm(PowerAlarmState state)
{
    m_powerAlarmState = state;
    if (!m_powerAlarmBox)
    {
        m_powerAlarmBox = new QMessageBox(this);
        m_powerAlarmBox->setAttribute(Qt::WA_DeleteOnClose);
        m_powerAlarmBox->setIcon(QMessageBox::Warning);
        m_powerAlarmBox->setWindowTitle(tr("No transmit output"));
        m_powerAlarmBox->setWindowModality(Qt::NonModal);
    }
    QMessageBox *mb = m_powerAlarmBox;
    for (QAbstractButton *b : mb->buttons())
    {
        mb->removeButton(b);
        b->deleteLater();
    }
    const QString what = tr("The radio keyed up but put out only <b>%1 W</b> (alarm below %2 W).")
                             .arg(m_powerAlarmMaxW, 0, 'f', 1)
                             .arg(m_powerWatch->threshold(), 0, 'f', 1);
    QString now;
    switch (state)
    {
    case PowerAlarmState::Stopped:
        now = tr("Transmitting was stopped.");
        break;
    case PowerAlarmState::Running:
        now = tr("<b>It is still transmitting.</b> Stop now?");
        break;
    case PowerAlarmState::Ended:
        now = tr("The transmission has ended.");
        break;
    }
    mb->setText(what + QStringLiteral("<br>") + now);
    mb->setInformativeText(
        tr("Check that the radio's <b>data mode</b> (Data 1/2/3 in wfview) takes the <b>DATA MOD input</b> "
           "wfview feeds, LAN or USB (IC-7610 with DATA1 = USB and DATA2 = LAN: use Data 2 over LAN), "
           "that the radio is in a data or SSB mode, and the TX level. If you really transmit with less "
           "power than the alarm level, lower it in Options > TX output alarm."));
    QPushButton *stopBtn = nullptr;
    if (state == PowerAlarmState::Running)
    {
        stopBtn = mb->addButton(tr("Stop transmitting"), QMessageBox::AcceptRole);
        mb->addButton(tr("Keep transmitting"), QMessageBox::RejectRole);
        mb->setDefaultButton(stopBtn);
    }
    else
    {
        mb->setDefaultButton(mb->addButton(QMessageBox::Ok));
    }
    QPushButton *settingsBtn = mb->addButton(tr("Alarm settings..."), QMessageBox::ActionRole);
    mb->disconnect(this);
    connect(mb,
            &QMessageBox::buttonClicked,
            this,
            [this, stopBtn, settingsBtn](QAbstractButton *b)
            {
                if (stopBtn && b == stopBtn && anyTransmitting())
                {
                    m_powerAlarmState = PowerAlarmState::Stopped; // the box is closing: don't rebuild it
                    log(tr("TX output alarm: stopped by the user."));
                    stopTransmitting(tr("no output power"));
                }
                if (b == settingsBtn)
                    QTimer::singleShot(0, this, &MainWindow::editPowerAlarm);
            });
    mb->show();
    mb->raise();
    mb->activateWindow();
}

void MainWindow::stopTransmitting(const QString &why)
{
    // First what would key the radio again in the next period.
    m_ft->haltTx();
    m_wspr->setTxEnabled(false);
    abortAllTx(why);
}

void MainWindow::showMeterState()
{
    // Red: SWR level 2 or ALC. Amber: SWR level 1.
    const char *bg = m_swrShown == 2 || m_alcHot ? "#b03a10" : m_swrShown == 1 ? "#9a6a00" : nullptr;
    m_txMeter->setStyleSheet(
        bg ? QStringLiteral("background-color: %1; color: white; font-weight: bold; padding: 0 4px;").arg(QLatin1String(bg))
           : QString());
    m_txMeter->setToolTip(m_swrShown == 2       ? tr("SWR high: check the antenna and the tuner.")
                              : m_alcHot        ? tr("ALC high: lower the TX level.")
                              : m_swrShown == 1 ? tr("SWR caution: check the antenna and the tuner.")
                                                : tr("Output power, ALC and SWR as wfview reports them while "
                                                     "transmitting."));
}

MainWindow::SwrSettings MainWindow::swrSettings() const
{
    const auto num = [this](const char *key, double fallback)
    { return std::clamp(m_settings->value(QLatin1String(key), fallback).toDouble(), 1.1, 10.0); };
    const auto flag = [this](const char *key, bool fallback)
    { return m_settings->value(QLatin1String(key), fallback).toBool(); };
    SwrSettings s;
    s.cautionOn = flag("Tx/SwrWarnOn", true);
    s.caution = num("Tx/SwrWarn", 2.0);
    s.highOn = flag("Tx/SwrHighOn", true);
    // The first 1.0.3 test builds had one stop limit instead of level 2.
    s.high = num("Tx/SwrHigh", num("Tx/SwrStop", 3.0));
    s.stop = flag("Tx/SwrHighStop", flag("Tx/SwrStopOn", false));
    return s;
}

void MainWindow::loadSwrLimits()
{
    const SwrSettings s = swrSettings();
    m_powerWatch->setSwrLimits(s.cautionOn ? s.caution : 0.0, s.highOn ? s.high : 0.0);
    m_swrStop = s.highOn && s.stop;
}

void MainWindow::editSwrLimits()
{
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("swrLimitsDialog"));
    dlg.setWindowTitle(tr("SWR limits"));
    auto *v = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(tr("Watches the SWR wfview reports while this program transmits. A level counts when the SWR "
                                "stays above it for about half a second."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    const SwrSettings s = swrSettings();
    auto *f = new QFormLayout();
    const auto row = [&](const QString &text, const char *name, bool on, double value)
    {
        auto *b = new QCheckBox(text);
        b->setObjectName(QLatin1String(name) + QStringLiteral("On"));
        b->setChecked(on);
        auto *n = new QDoubleSpinBox();
        n->setObjectName(QLatin1String(name));
        n->setRange(1.1, 10.0);
        n->setDecimals(1);
        n->setSingleStep(0.1);
        n->setValue(value);
        n->setEnabled(on);
        connect(b, &QCheckBox::toggled, n, &QWidget::setEnabled);
        f->addRow(b, n);
        return std::make_pair(b, n);
    };
    const auto caution = row(tr("Level 1, caution: above"), "swrCaution", s.cautionOn, s.caution);
    const auto high = row(tr("Level 2, high SWR: above"), "swrHigh", s.highOn, s.high);
    auto *stop = new QCheckBox(tr("Stop transmitting at level 2"));
    stop->setObjectName(QStringLiteral("swrStop"));
    stop->setChecked(s.stop);
    stop->setEnabled(s.highOn);
    connect(high.first, &QCheckBox::toggled, stop, &QWidget::setEnabled);
    f->addRow(QString(), stop);
    v->addLayout(f);
    // Level 2 is always the higher one.
    const auto order = [caution, high]()
    { high.second->setMinimum(caution.first->isChecked() ? std::min(10.0, caution.second->value() + 0.1) : 1.1); };
    connect(caution.second, &QDoubleSpinBox::valueChanged, &dlg, order);
    connect(caution.first, &QCheckBox::toggled, &dlg, order);
    order();
    auto *what = new QLabel(tr("Level 1 turns the meter in the top bar amber, level 2 red, and each shows a message in the "
                               "status bar. The stop also turns off Enable Tx in the FT8/FT4 tab and the WSPR beacon, so "
                               "nothing keys the radio again by itself. Options > Sound alerts has a sound for each "
                               "level. This does not replace the radio's own protection: the SWR arrives a moment late "
                               "over the network, and how exact it is depends on the radio."));
    what->setWordWrap(true);
    v->addWidget(what);
    const double last = m_powerWatch->lastPeakSwr();
    auto *lastLbl = new QLabel(last > 0.0 ? tr("Highest SWR in your last transmission: %1").arg(last, 0, 'f', 1)
                                          : tr("No SWR reading yet (wfview sends it while transmitting)."));
    lastLbl->setWordWrap(true);
    v->addWidget(lastLbl);
    auto *meter = new QLabel(tr("<b>In wfview, set Meter 2 or Meter 3 to SWR.</b> wfview only reads the SWR from the radio while one "
                                "of its own meters shows it; otherwise it reports 1.0 all the time and these limits cannot work."));
    meter->setObjectName(QStringLiteral("swrMeterNote"));
    meter->setWordWrap(true);
    if (m_powerWatch->swrNotRead())
        meter->setStyleSheet(QStringLiteral("color: #e0a030;"));
    v->addWidget(meter);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    // Tall enough for the wrapped texts at this width.
    dlg.setMinimumSize(500, v->totalHeightForWidth(500));
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_settings->setValue(QStringLiteral("Tx/SwrWarnOn"), caution.first->isChecked());
    m_settings->setValue(QStringLiteral("Tx/SwrWarn"), caution.second->value());
    m_settings->setValue(QStringLiteral("Tx/SwrHighOn"), high.first->isChecked());
    m_settings->setValue(QStringLiteral("Tx/SwrHigh"), high.second->value());
    m_settings->setValue(QStringLiteral("Tx/SwrHighStop"), stop->isChecked());
    loadSwrLimits();
}

void MainWindow::onSwrLevel(double swr, int level)
{
    m_alerts->trigger(level == 2 ? alerts::HighSwr : alerts::CautionSwr);
    if (level < 2 || !m_swrStop)
    {
        const QString t = level == 2 ? tr("SWR is high: %1 (level 2, above %2). Stop and check the antenna and the tuner.")
                                           .arg(swr, 0, 'f', 1)
                                           .arg(m_powerWatch->swrHighLimit(), 0, 'f', 1)
                                     : tr("SWR caution: %1 (level 1, above %2). Check the antenna and the tuner.")
                                           .arg(swr, 0, 'f', 1)
                                           .arg(m_powerWatch->swrCaution(), 0, 'f', 1);
        log(t);
        statusBar()->showMessage(t, 15000);
        return;
    }
    stopTransmitting(tr("high SWR"));
    const QString t = tr("SWR %1 is above your level 2 limit of %2: transmitting was stopped.")
                          .arg(swr, 0, 'f', 1)
                          .arg(m_powerWatch->swrHighLimit(), 0, 'f', 1);
    log(t);
    statusBar()->showMessage(t, 15000);
    if (!m_swrBox)
    {
        m_swrBox = new QMessageBox(this);
        m_swrBox->setObjectName(QStringLiteral("swrStopBox"));
        m_swrBox->setAttribute(Qt::WA_DeleteOnClose);
        m_swrBox->setIcon(QMessageBox::Warning);
        m_swrBox->setWindowTitle(tr("High SWR"));
        m_swrBox->setWindowModality(Qt::NonModal);
        m_swrBox->setInformativeText(tr("Check the antenna, the feed line and the tuner before you transmit again. "
                                        "FT8/FT4 Enable Tx and the WSPR beacon were turned off."));
        m_swrBox->setDefaultButton(m_swrBox->addButton(QMessageBox::Ok));
        QPushButton *limits = m_swrBox->addButton(tr("SWR limits..."), QMessageBox::ActionRole);
        connect(limits, &QPushButton::clicked, this, [this]() { QTimer::singleShot(0, this, &MainWindow::editSwrLimits); });
    }
    m_swrBox->setText(t);
    m_swrBox->show();
    m_swrBox->raise();
}

void MainWindow::onRadioInfo()
{
    loadAlcLimit();
    const QSignalBlocker b(m_mode);
    const QString cur = m_client->modulation();
    m_mode->clear();
    m_mode->addItems(m_client->modulations());
    if (!cur.isEmpty() && m_mode->findText(cur) < 0)
        m_mode->addItem(cur);
    m_mode->setCurrentText(cur);
    if (m_client->state() == TciClient::State::Ready)
        m_connState->setText(tr("%1  (%2)").arg(m_client->device(), m_client->protocol()));
    updateRadioState();
}

void MainWindow::updateWwvRadio()
{
    m_wwv->setRadio(m_client->isReady(), m_client->frequencyHz(), m_client->modulation(), m_client->device());
    m_wspr->setRadio(
        m_client->isReady() ? m_client->frequencyHz() : 0, m_client->modulation(), m_client->radioTransmitting());
    m_ft->setRadio(
        m_client->isReady() ? m_client->frequencyHz() : 0, m_client->modulation(), m_client->radioTransmitting());
}

void MainWindow::onFrequency(qint64 hz)
{
    updateWwvRadio();
    m_freq->showHz(hz);
    m_session->setRadio(hz, m_client->modulation());
    m_qso->setRadio(hz, m_client->modulation());
    syncPresetBox();
}

void MainWindow::onModulation(const QString &mode)
{
    const QSignalBlocker b(m_mode);
    if (m_mode->findText(mode) < 0)
        m_mode->addItem(mode);
    m_mode->setCurrentText(mode);
    m_rtty->setRadioMode(mode);
    m_session->setRadio(m_client->frequencyHz(), mode);
    m_qso->setRadio(m_client->frequencyHz(), mode);
    updateRadioState();
}

void MainWindow::onRadioTransmit(bool on)
{
    m_rtty->setRadioTransmitting(on);
    for (ModemEngine *e : m_txEngines)
        e->setRadioTransmitting(on);
    m_cw->setPaused(on); // do not decode our own sidetone / monitor
    updateWwvRadio(); // WSPR: a slot with any transmission in it is not decoded
    m_rsid->setTransmitting(on || anyTransmitting());
    m_txLamp->setText(on ? tr(" TX ") : tr(" RX "));
    m_txLamp->setStyleSheet(on ? QStringLiteral("background-color: #c02020; color: white; font-weight: bold;")
                               : QString());
}

void MainWindow::onRsid(int code, double centreHz, bool mirrored, int errors)
{
    const rsid::Mode *m = rsid::modeFor(code);
    if (!m)
        return;
    const QString name = QString::fromStdString(rsid::displayName(*m));
    const int hz = qRound(centreHz);
    log(tr("RSID: %1 at %2 Hz%3%4")
            .arg(name)
            .arg(hz)
            .arg(mirrored ? tr(", heard mirrored (other sideband)") : QString())
            .arg(errors ? tr(", 1 tone wrong") : QString()));
    if (m->target == rsid::Target::Eot)
    {
        statusBar()->showMessage(tr("RSID: end of transmission at %1 Hz").arg(hz), 8000);
        return;
    }
    if (m->target == rsid::Target::None)
    {
        statusBar()->showMessage(tr("RSID: %1 at %2 Hz - not a mode this program decodes.").arg(name).arg(hz), 15000);
        return;
    }
    const QString note = tr("RSID: %1 at %2 Hz").arg(name).arg(hz);
    if (!m_rsid->autoSwitch() || anyTransmitting())
    {
        statusBar()->showMessage(
            note + (anyTransmitting() ? tr(" (not switched while transmitting)") : tr(" (switching is off)")), 15000);
        return;
    }
    if (centreHz < ModemEngine::kMinHz || centreHz > ModemEngine::kMaxHz)
    {
        statusBar()->showMessage(note
                                     + tr(" - outside %1-%2 Hz, not switched")
                                           .arg(qRound(ModemEngine::kMinHz))
                                           .arg(qRound(ModemEngine::kMaxHz)),
                                 15000);
        return;
    }
    QString note2 = note;
    if (mirrored && sidebandfix::sidebandMatters(*m))
    {
        const QString cur = m_client->modulation();
        const qint64 dial = m_client->frequencyHz();
        if (!RadioModes::isLsb(cur))
        {
            // Radio on USB: the other station is sending inverted.
            note2 += tr(" - sent on the inverted sideband; it will not decode here");
        }
        else if (!m_rsid->fixSideband() || dial <= 0)
        {
            note2 += tr(" - the radio is on %1: switch to the USB data mode to copy it").arg(cur.toUpper());
        }
        else
        {
            std::vector<std::string> avail;
            for (const QString &s : m_client->modulations())
                avail.push_back(s.toStdString());
            const QString usb = QString::fromStdString(sidebandfix::usbModeFor(cur.toStdString(), avail));
            if (usb.isEmpty())
            {
                note2 += tr(" - the radio is on %1 and lists no USB data mode: switch by hand").arg(cur.toUpper());
            }
            else
            {
                const qint64 newDial = sidebandfix::usbDialForLsbSignal(dial, centreHz);
                tuneRadio(newDial, usb, tr("RSID inverted sideband"));
                note2 += tr(" - heard on %1 (inverted): radio set to %2 %3")
                             .arg(cur.toUpper(), usb.toUpper(), formatFreq(newDial));
            }
        }
    }
    // Remember where we were, to go back when the signal has ended (Options >
    // RSID > Go back ...). A second ID while still away keeps the first tab.
    auto show = [this](QWidget *panel)
    {
        QWidget *cur = m_tabs->currentWidget();
        if (cur != panel)
        {
            if (!m_rsidTo || cur != m_rsidTo)
                m_rsidFrom = cur;
            m_rsidTo = panel;
            m_rsidJumpMs = QDateTime::currentMSecsSinceEpoch();
            m_rsidTextMs = 0;
            if (m_rsidReturn)
                m_rsidReturn->start();
        }
        const int i = m_tabs->indexOf(panel);
        if (i >= 0)
            m_tabs->setCurrentIndex(i);
    };
    switch (m->target)
    {
    case rsid::Target::Psk:
        show(m_pskPanel);
        m_psk->setSpeed(m->pskSpeed);
        m_psk->setCarrierHz(centreHz);
        m_psk->setDecoding(true);
        m_pskPanel->addNote(note);
        break;
    case rsid::Target::Olivia:
        show(m_oliviaPanel);
        m_olivia->setMode(m->contestia, m->tones, m->bandwidth);
        m_olivia->setCarrierHz(centreHz);
        m_olivia->setDecoding(true);
        m_oliviaPanel->addNote(note2);
        break;
    case rsid::Target::Mt63:
        show(m_mt63Panel);
        m_mt63->setMode(m->bandwidth, m->longInterleave);
        m_mt63->setCarrierHz(centreHz);
        m_mt63->setDecoding(true);
        m_mt63Panel->addNote(note2);
        break;
    case rsid::Target::Rtty:
    {
        show(m_rttyPanel);
        m_rtty->setBaud(m->rttyBaud);
        m_rtty->setShift(m->rttyShift);
        // The ID marks the middle of mark and space.
        m_rtty->setMarkHz(hz);
        const double half = (m_rtty->spaceHz() - m_rtty->markHz()) / 2.0;
        m_rtty->setMarkHz(qRound(centreHz - half));
        m_rtty->setDecoding(true);
        m_rttyPanel->addNote(note);
        break;
    }
    case rsid::Target::Hell:
        show(m_hellPanel);
        m_hell->setCarrierHz(centreHz);
        m_hell->setDecoding(true);
        break;
    case rsid::Target::Cw:
        show(m_cwPanel);
        break;
    default:
        break;
    }
    statusBar()->showMessage(note2, 15000);
}

// After an RSID jump: back to the tab we came from once the signal has ended
// (no text for a while after some arrived, or none at all for a minute), as
// long as the user is still looking at the tab it jumped to.
void MainWindow::checkRsidReturn()
{
    if (!m_rsidTo || !m_rsidFrom)
    {
        m_rsidReturn->stop();
        return;
    }
    if (m_tabs->currentWidget() != m_rsidTo || !m_rsid->goBack())
    {
        // The user went elsewhere (or turned it off): forget the jump.
        m_rsidFrom = m_rsidTo = nullptr;
        m_rsidReturn->stop();
        return;
    }
    if (anyTransmitting())
        return; // a reply on the new mode: stay
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // MT63 prints nothing for up to one interleave (up to 13 s) at the end.
    const qint64 quietMs = m_rsidTo == m_mt63Panel ? 20000 : 10000;
    const bool ended = m_rsidTextMs > 0 ? now - m_rsidTextMs > quietMs : now - m_rsidJumpMs > 60000;
    if (!ended)
        return;
    QWidget *back = m_rsidFrom;
    m_rsidFrom = m_rsidTo = nullptr;
    m_rsidReturn->stop();
    const int i = m_tabs->indexOf(back);
    if (i < 0)
        return;
    m_tabs->setCurrentIndex(i);
    statusBar()->showMessage(tr("RSID: signal ended, back to %1.").arg(m_tabs->tabText(i)), 10000);
}

void MainWindow::ensureFtDataMode()
{
    // Warn (red bar on the tab, one pop-up, a log line) when FT8 / FT4 decodes with the radio in
    // a mode it cannot use. The mode is not changed here: DIGU / DIGL make wfview pick Data 1,
    // and which data mode carries the transmit audio is radio-specific.
    QString warn;
    const QString now = m_client->isReady() ? m_client->modulation() : QString();
    if (m_ft && m_ft->setDataMode() && m_ft->decoding() && !now.isEmpty()
        && (!RadioModes::carriesAudio(now) || RadioModes::isLsb(now)))
        warn = tr("The radio is in %1: FT8 / FT4 needs USB or a USB data mode. Change it in wfview (or on the "
                  "radio); this program does not change it for you.")
                   .arg(now.toUpper());
    m_ftPanel->setModeWarning(warn);
    if (warn.isEmpty())
    {
        m_ftModeWarned.clear();
        if (m_ftModeBox)
            m_ftModeBox->close();
        return;
    }
    if (m_ftModeWarned == now || m_tabs->currentWidget() != m_ftPanel)
        return; // one pop-up per wrong mode
    m_ftModeWarned = now;
    log(tr("FT8/FT4: the radio is in %1, not USB or a data mode; nothing is decoded until it is changed.")
            .arg(now.toUpper()));
    if (m_ftModeBox)
        m_ftModeBox->close();
    auto *box = new QMessageBox(QMessageBox::Warning, tr("FT8 / FT4: wrong radio mode"), warn, QMessageBox::Ok, this);
    box->setObjectName(QStringLiteral("ftModeBox"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(false); // nothing waits on it; it closes itself once the mode is right
    m_ftModeBox = box;
    box->show();
}

void MainWindow::tuneRadio(qint64 hz, const QString &mode, const QString &why)
{
    if (!m_client->isReady() || hz <= 0)
        return;
    // Mode first, then the frequency (on the FT-991A a mode change after the
    // frequency moved the dial).
    if (!mode.isEmpty() && RadioModes::normalised(m_client->modulation()) != RadioModes::normalised(mode))
        m_client->setModulation(mode);
    m_client->setFrequency(hz);
    log(tr("%1: radio to %2 Hz %3").arg(why, formatFreq(hz), mode));
    QTimer::singleShot(
        1500,
        this,
        [this, hz, mode, why]()
        {
            if (!m_client->isReady())
                return;
            const bool modeOk
                = mode.isEmpty() || RadioModes::normalised(m_client->modulation()) == RadioModes::normalised(mode);
            if (m_client->frequencyHz() == hz && modeOk)
                return;
            log(tr("%1: radio reports %2 Hz %3, sending %4 Hz %5 again.")
                    .arg(why, formatFreq(m_client->frequencyHz()), m_client->modulation(), formatFreq(hz), mode));
            if (!modeOk)
                m_client->setModulation(mode);
            m_client->setFrequency(hz);
        });
}

void MainWindow::markActivity(QWidget *panel)
{
    if (panel == m_rsidTo)
        m_rsidTextMs = QDateTime::currentMSecsSinceEpoch();
    if (!panel || m_tabs->currentWidget() == panel)
        return;
    const int i = m_tabs->indexOf(panel);
    if (i < 0 || !m_tabs->tabIcon(i).isNull())
        return;
    static const QIcon dot = []()
    {
        QPixmap px(10, 10);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xe8, 0xb0, 0x40));
        p.drawEllipse(1, 1, 8, 8);
        return QIcon(px);
    }();
    m_tabs->setTabIcon(i, dot);
    m_tabs->setTabToolTip(i, tr("New text since you last looked."));
}

void MainWindow::onTransmitRequested(QObject *who, bool on)
{
    if (on)
    {
        // Only one mode may transmit: stop any other first.
        if (who != m_rtty && m_rtty->transmitting())
            m_rtty->abortTx();
        for (ModemEngine *e : m_txEngines)
            if (who != e && e->transmitting())
                e->abortTx();
        if (m_txLimitMin > 0)
            m_txLimit.start(m_txLimitMin * 60 * 1000); // (re)started by each mode keying
        m_rsid->setTransmitting(true);
    }
    else if (anyTransmitting())
    {
        return; // another mode has taken over; keep PTT
    }
    else
    {
        m_txLimit.stop();
    }
    m_client->setTransmit(on);
    m_powerWatch->setOurTransmit(on);
    if (on && m_powerAlarmBox && m_powerAlarmState != PowerAlarmState::Running)
        m_powerAlarmBox->close(); // an old alarm: this is a new transmission
    else if (!on && m_powerAlarmBox && m_powerAlarmState == PowerAlarmState::Running)
        showPowerAlarm(PowerAlarmState::Ended);
    log(on ? tr("TX requested (trx:0,true)") : tr("TX released (trx:0,false)"));
}

bool MainWindow::anyTransmitting() const
{
    if (m_rtty->transmitting())
        return true;
    for (ModemEngine *e : m_txEngines)
        if (e->transmitting())
            return true;
    return false;
}

void MainWindow::abortAllTx(const QString &why)
{
    Q_UNUSED(why);
    if (m_rtty->transmitting())
        m_rtty->abortTx();
    for (ModemEngine *e : m_txEngines)
        if (e->transmitting())
            e->abortTx();
}

void MainWindow::updateRadioState()
{
    const bool ready = m_client->isReady();
    const bool canTx = ready && !m_client->receiveOnly();
    m_rtty->setConnected(ready, canTx);
    m_rttyPanel->setRadioState(ready, canTx, m_client->modulation());
    for (ModemEngine *e : m_txEngines)
        e->setConnected(ready, canTx);
    m_cwPanel->setRadioState(ready, canTx, m_client->modulation());
    m_pskPanel->setRadioState(ready, canTx, m_client->modulation());
    m_hellPanel->setRadioState(ready, canTx, m_client->modulation());
    m_oliviaPanel->setRadioState(ready, canTx, m_client->modulation());
    m_mt63Panel->setRadioState(ready, canTx, m_client->modulation());
    m_sstvPanel->setRadioState(ready, canTx, m_client->modulation());
    m_amtorPanel->setRadioState(ready, canTx, m_client->modulation());
    m_wsprPanel->setRadioState(ready, canTx, m_client->modulation());
    m_ftPanel->setRadioState(ready, canTx, m_client->modulation());
    updateWwvRadio();
    m_freq->setEnabled(ready);
    m_mode->setEnabled(ready);
}

void MainWindow::log(const QString &line)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz  ")) + line);
}

void MainWindow::saveAll()
{
    m_cwPanel->saveState();
    m_rttyPanel->saveState();
    m_pskPanel->saveState();
    m_hellPanel->saveState();
    m_oliviaPanel->saveState();
    m_mt63Panel->saveState();
    m_sstvPanel->saveState();
    m_amtorPanel->saveState();
    m_wsprPanel->saveState();
    m_ftPanel->saveState();
    m_settings->beginGroup(QStringLiteral("Window"));
    m_settings->setValue(QStringLiteral("Geometry"), saveGeometry());
    m_settings->setValue(QStringLiteral("State"), saveState());
    m_settings->setValue(QStringLiteral("TabName"), m_tabs->tabText(m_tabs->currentIndex()));
    m_settings->endGroup();
    m_settings->setValue(QStringLiteral("TCI/AutoReconnect"), m_autoReconnect->isChecked());
    m_settings->sync();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    abortAllTx(QString());
    m_wwv->cancelCarrier(); // puts the radio back if a measurement was running
    m_wantConnected = false;
    m_audio->stopRecording();
    m_audio->stopPlayback();
    m_client->disconnectFromServer();
    saveAll();
    QMainWindow::closeEvent(event);
}

// ---------------------------------------------------------------------------
// Files: screenshots, audio, logs
// ---------------------------------------------------------------------------

void MainWindow::buildFileMenu()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    QAction *shot = file->addAction(tr("Save window screenshot"), this, &MainWindow::saveWindowShot);
    shot->setShortcut(QKeySequence(Qt::Key_F12));
    QAction *wf = file->addAction(tr("Save waterfall picture"), this, [this]() { saveWaterfallShot(); });
    wf->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    file->addSeparator();
    QAction *last = file->addAction(
        tr("Save the last 2 minutes of receive audio"),
        this,
        [this]()
        {
            QString err;
            const QString p = m_audio->saveLast(m_audio->ringSeconds(), &err);
            const int sec = qRound(std::min<double>(m_audio->bufferedSeconds(), m_audio->ringSeconds()));
            log(p.isEmpty() ? tr("Audio not saved: %1").arg(err)
                            : tr("Saved %1 s of receive audio to %2").arg(sec).arg(QDir::toNativeSeparators(p)));
            statusBar()->showMessage(p.isEmpty() ? err : QDir::toNativeSeparators(p), 8000);
            // A clear confirmation (the status bar alone was easy to miss).
            auto *box = new QMessageBox(
                p.isEmpty() ? QMessageBox::Warning : QMessageBox::Information,
                tr("Receive audio"),
                p.isEmpty() ? tr("The receive audio was not saved:\n%1").arg(err)
                            : tr("Saved the last %1 s of receive audio:\n%2").arg(sec).arg(QDir::toNativeSeparators(p)),
                QMessageBox::Ok,
                this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setModal(false);
            if (!p.isEmpty())
            {
                QPushButton *open = box->addButton(tr("Open folder"), QMessageBox::ActionRole);
                connect(open,
                        &QPushButton::clicked,
                        this,
                        [p]() { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(p).absolutePath())); });
            }
            box->show();
        });
    last->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
    connect(file,
            &QMenu::aboutToShow,
            this,
            [this, last]()
            {
                last->setText(tr("Save the last %1 of receive audio")
                                  .arg(m_audio->ringSeconds() >= 120 ? tr("%1 minutes").arg(m_audio->ringSeconds() / 60)
                                                                     : tr("%1 seconds").arg(m_audio->ringSeconds())));
            });
    m_recordAct = file->addAction(tr("Record receive audio"));
    m_recordAct->setCheckable(true);
    connect(m_recordAct,
            &QAction::toggled,
            this,
            [this](bool on)
            {
                if (on == m_audio->recording())
                    return;
                if (on)
                {
                    QString err;
                    if (!m_audio->startRecording(&err))
                    {
                        const QSignalBlocker b(m_recordAct);
                        m_recordAct->setChecked(false);
                        statusBar()->showMessage(err, 8000);
                        return;
                    }
                    log(tr("Recording to %1").arg(QDir::toNativeSeparators(m_audio->recordingPath())));
                }
                else
                {
                    m_audio->stopRecording();
                    log(tr("Recording saved: %1").arg(QDir::toNativeSeparators(m_audio->recordingPath())));
                }
            });
    file->addAction(tr("Play a WAV file into the decoders..."), this, [this]() { playWav(1.0); });
    file->addAction(tr("Play a WAV file, 4x speed..."), this, [this]() { playWav(4.0); });
    m_stopPlayAct = file->addAction(tr("Stop playback"), m_audio, &AudioHub::stopPlayback);
    m_stopPlayAct->setEnabled(false);
    file->addSeparator();
    file->addAction(
        tr("Open data folder"), this, []() { QDesktopServices::openUrl(QUrl::fromLocalFile(AppPaths::base())); });
    file->addAction(tr("Open the logs folder"),
                    this,
                    [this]() { QDesktopServices::openUrl(QUrl::fromLocalFile(m_session->folder())); });
    file->addSeparator();
    file->addAction(tr("Quit"), this, &QWidget::close);
}

void MainWindow::playWav(double speed)
{
    const QString start = m_settings->value(QStringLiteral("Audio/PlayDir"), AppPaths::recordings()).toString();
    const QString path = QFileDialog::getOpenFileName(this, tr("Play a recording"), start, tr("WAV audio (*.wav)"));
    if (path.isEmpty())
        return;
    m_settings->setValue(QStringLiteral("Audio/PlayDir"), QFileInfo(path).absolutePath());
    QString err;
    if (!m_audio->play(path, speed, &err))
    {
        QMessageBox::warning(this, tr("Playback"), tr("Cannot play %1:\n%2").arg(path, err));
        return;
    }
    log(tr("Playing %1 at %2x (radio audio held off until it ends)").arg(QDir::toNativeSeparators(path)).arg(speed));
}

void MainWindow::updateAudioStatus()
{
    QStringList parts;
    if (m_audio->playing())
        parts << tr("<b>Playing</b> %1").arg(QFileInfo(m_audio->playbackFile()).fileName());
    if (m_audio->recording())
        parts << tr("<span style='color:#ff6060'><b>REC</b></span>");
    m_audioState->setText(parts.join(QStringLiteral("  ")));
    if (m_stopPlayAct)
        m_stopPlayAct->setEnabled(m_audio->playing());
    if (m_recordAct && m_recordAct->isChecked() != m_audio->recording())
    {
        const QSignalBlocker b(m_recordAct);
        m_recordAct->setChecked(m_audio->recording());
    }
}

QString MainWindow::stampText() const
{
    const QString call = m_psk->myCall();
    const QString when = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss'Z'"));
    const QString freq
        = m_client->frequencyHz() > 0 ? formatFreq(m_client->frequencyHz()) + QStringLiteral(" Hz") : QString();
    QStringList parts;
    if (!call.isEmpty())
        parts << call;
    parts << when;
    if (!freq.isEmpty())
        parts << freq + QLatin1Char(' ') + m_client->modulation();
    parts << m_tabs->tabText(m_tabs->currentIndex());
    return parts.join(QStringLiteral("   "));
}

void MainWindow::saveWindowShot()
{
    const QPixmap px = grab();
    const QString path
        = QDir(AppPaths::screenshots())
              .filePath(QStringLiteral("window-%1-%2.png")
                            .arg(AppPaths::stamp(), AppPaths::safe(m_tabs->tabText(m_tabs->currentIndex()))));
    if (px.save(path))
    {
        log(tr("Screenshot saved: %1").arg(QDir::toNativeSeparators(path)));
        statusBar()->showMessage(tr("Screenshot saved: %1").arg(QDir::toNativeSeparators(path)), 8000);
    }
}

void MainWindow::saveWaterfallShot(WaterfallWidget *wf)
{
    if (!wf)
        wf = m_tabs->currentWidget() ? m_tabs->currentWidget()->findChild<WaterfallWidget *>() : nullptr;
    if (!wf)
    {
        statusBar()->showMessage(tr("This tab has no waterfall."), 5000);
        return;
    }
    // The waterfall as shown, with a line saying who, when and where.
    const QPixmap px = wf->grab();
    const int bar = fontMetrics().height() + 8;
    QImage out(px.width(), px.height() + bar, QImage::Format_RGB32);
    out.fill(QColor(20, 22, 26));
    QPainter p(&out);
    p.drawPixmap(0, 0, px);
    p.setPen(QColor(230, 230, 230));
    p.drawText(QRect(6, px.height(), out.width() - 12, bar), Qt::AlignVCenter | Qt::AlignLeft, stampText());
    p.end();
    const QString path
        = QDir(AppPaths::screenshots())
              .filePath(QStringLiteral("waterfall-%1-%2.png")
                            .arg(AppPaths::stamp(), AppPaths::safe(m_tabs->tabText(m_tabs->currentIndex()))));
    if (out.save(path))
    {
        log(tr("Waterfall saved: %1").arg(QDir::toNativeSeparators(path)));
        statusBar()->showMessage(tr("Waterfall saved: %1").arg(QDir::toNativeSeparators(path)), 8000);
    }
}

void MainWindow::wireLogs()
{
    // Session log: what each mode decodes (and sends), labelled with the mode.
    connect(m_cw,
            &CwDecoder::textAppended,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("CW"), tr("CW"), t); });
    connect(m_cwTx,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("CW"), tr("CW"), t); });
    connect(m_rtty,
            &RttyEngine::textAppended,
            this,
            [this](const QString &t)
            {
                m_session->add(QStringLiteral("RTTY"),
                               tr("RTTY %1 Bd / %2 Hz").arg(m_rtty->baud(), 0, 'g', 4).arg(m_rtty->shift()),
                               t);
            });
    connect(m_psk,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t)
            {
                m_session->add(QStringLiteral("PSK"),
                               tr("PSK %1 @ %2 Hz")
                                   .arg(QString::fromLatin1(psk::speedName(m_psk->speed())))
                                   .arg(qRound(m_psk->carrierHz())),
                               t);
            });
    connect(m_hell,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("Hell"), tr("Feld Hell (sent)"), t); });
    connect(m_olivia,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t)
            {
                m_session->add(QStringLiteral("Olivia"),
                               tr("%1 @ %2 Hz").arg(m_olivia->modeName()).arg(qRound(m_olivia->carrierHz())),
                               t);
            });
    connect(m_mt63,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t)
            {
                m_session->add(QStringLiteral("MT63"),
                               tr("%1 @ %2 Hz").arg(m_mt63->modeName()).arg(qRound(m_mt63->carrierHz())),
                               t);
            });
    connect(m_amtor,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t)
            { m_session->add(QStringLiteral("AMTOR"), tr("AMTOR FEC @ %1 Hz").arg(qRound(m_amtor->carrierHz())), t); });
    connect(m_navtex,
            &NavtexEngine::textAppended,
            this,
            [this](const QString &t)
            { m_session->add(QStringLiteral("NAVTEX"), tr("NAVTEX @ %1 Hz").arg(qRound(m_navtex->centreHz())), t); });
    connect(m_sstv,
            &SstvEngine::logLine,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("SSTV"), tr("SSTV"), t); });
    connect(m_wspr,
            &WsprEngine::logLine,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("WSPR"), tr("WSPR"), t); });
    connect(m_ft,
            &FtEngine::logLine,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("FT"), QStringLiteral("FT8/FT4"), t); });
    connect(m_wefax,
            &WefaxEngine::logLine,
            this,
            [this](const QString &t) { m_session->add(QStringLiteral("WEFAX"), tr("WEFAX"), t); });

    // QSO log: the other station's call follows whichever mode set it last.
    const auto followCall = [this](const QString &c) { m_qso->setCall(c); };
    connect(m_rtty, &RttyEngine::settingsChanged, this, [this, followCall]() { followCall(m_rtty->call()); });
    for (ModemEngine *e : m_modems)
        connect(e,
                &ModemEngine::settingsChanged,
                this,
                [this, e, followCall]()
                {
                    followCall(e->call());
                    m_qso->setMyCall(e->myCall());
                });
    m_qso->setMyCall(m_psk->myCall());
    // A call typed into the QSO log goes to every tab's Call box ({CALL} in the macros).
    // The tabs then tell the log, which already has it: no loop.
    connect(m_qso,
            &QsoLogDock::callEntered,
            this,
            [this](const QString &call)
            {
                m_rtty->setCall(call);
                for (ModemEngine *e : m_modems)
                    e->setCall(call);
            });
    // The log's RST sent: {RST} in every tab's macros, and the SSTV picture RST (Auto).
    connect(m_qso,
            &QsoLogDock::rstSentChanged,
            this,
            [this](const QString &rst, const QString &mode)
            {
                m_rtty->setReport(rst);
                for (ModemEngine *e : m_modems)
                    e->setReport(rst);
                if (mode == QLatin1String("SSTV"))
                    m_sstvPanel->setLogRst(rst);
            });
    connect(m_qso,
            &QsoLogDock::logged,
            this,
            [this](const QString &line)
            {
                log(line);
                statusBar()->showMessage(line, 6000);
            });
    // Auto log: a macro with 73 logs the QSO when its transmission ends. Only the tabs with the
    // check box (AutoLogBox) can turn it on.
    connect(m_rtty, &RttyEngine::signoffSent, m_qso, &QsoLogDock::beginAutoLog);
    connect(m_rtty, &RttyEngine::transmissionEnded, m_qso, &QsoLogDock::endAutoLog);
    for (ModemEngine *e : {static_cast<ModemEngine *>(m_cwTx), static_cast<ModemEngine *>(m_psk),
                           static_cast<ModemEngine *>(m_olivia), static_cast<ModemEngine *>(m_mt63)})
    {
        connect(e, &ModemEngine::signoffSent, m_qso, &QsoLogDock::beginAutoLog);
        connect(e, &ModemEngine::transmissionEnded, m_qso, &QsoLogDock::endAutoLog);
    }
    connect(m_psk, &ModemEngine::settingsChanged, this, &MainWindow::updateQsoMode);
    connect(m_olivia, &ModemEngine::settingsChanged, this, &MainWindow::updateQsoMode);
    connect(m_mt63, &ModemEngine::settingsChanged, this, &MainWindow::updateQsoMode);
    connect(m_ft, &ModemEngine::settingsChanged, this, &MainWindow::updateQsoMode);

    // A callsign double-clicked (or "Log <call>") in any receive pane goes to the QSO log.
    connect(RxCalls::instance(),
            &RxCalls::callPicked,
            this,
            [this](const QString &call, const QString &)
            {
                m_qso->setCall(call);
                m_qso->show();
                m_qso->raise();
                // You picked it from what you received: you heard it, so report it.
                QString note;
                const QString mode = PskReporter::modeFor(currentTabKey(), currentSubMode());
                if (m_pskr->enabled() && !mode.isEmpty())
                {
                    const int before = m_pskr->waiting();
                    m_pskr->addSpot(call, currentSignalHz(), mode);
                    note = m_pskr->waiting() > before ? tr(" Queued for PSK Reporter.")
                                                      : tr(" (Already reported to PSK Reporter recently.)");
                }
                statusBar()->showMessage(
                    tr("%1 in the QSO log: Log QSO (Ctrl+L) writes it to the ADIF file.%2").arg(call, note), 8000);
            });
    wirePskReporter();
    // Each logged QSO: to another program, QRZ and/or LoTW as set in Logging and uploads.
    connect(m_qso, &QsoLogDock::qsoLogged, m_uploader, &LogUploader::qsoLogged);
    updateUploadButtons();
}

void MainWindow::updateQsoMode()
{
    if (!m_qso)
        return;
    QWidget *w = m_tabs->currentWidget();
    QString mode, sub;
    if (w == m_cwPanel)
        mode = QStringLiteral("CW");
    else if (w == m_rttyPanel)
        mode = QStringLiteral("RTTY");
    else if (w == m_pskPanel)
    {
        mode = QStringLiteral("PSK");
        sub = QStringList {QStringLiteral("PSK31"), QStringLiteral("PSK63"), QStringLiteral("PSK125")}.value(
            m_psk->speed());
    }
    else if (w == m_hellPanel)
    {
        mode = QStringLiteral("HELL");
        sub = QStringLiteral("FMHELL");
    }
    else if (w == m_oliviaPanel)
    {
        if (m_olivia->contestia())
            mode = QStringLiteral("CONTESTI");
        else
        {
            mode = QStringLiteral("OLIVIA");
            sub = QStringLiteral("OLIVIA %1/%2").arg(m_olivia->tones()).arg(m_olivia->bandwidth());
        }
    }
    else if (w == m_mt63Panel)
        mode = QStringLiteral("MT63");
    else if (w == m_sstvPanel)
        mode = QStringLiteral("SSTV");
    else if (w == m_wsprPanel)
        mode = QStringLiteral("WSPR");
    else if (w == m_ftPanel)
    {
        // ADIF: FT8 is its own mode; FT4 is MFSK with SUBMODE FT4.
        if (m_ft->mode() == ftx::Mode::FT4)
        {
            mode = QStringLiteral("MFSK");
            sub = QStringLiteral("FT4");
        }
        else
            mode = QStringLiteral("FT8");
    }
    else if (w == m_amtorPanel)
    {
        mode = QStringLiteral("TOR");
        sub = QStringLiteral("AMTORFEC");
    }
    // NAVTEX and WEFAX are receive-only: no QSO mode.
    m_qso->setMode(mode, sub, m_tabs->tabText(m_tabs->currentIndex()));
}

// ---------------------------------------------------------------------------
// Frequency presets (per tab)
// ---------------------------------------------------------------------------

QString MainWindow::currentTabKey() const
{
    return m_tabs ? m_tabs->tabText(m_tabs->currentIndex()) : QString();
}

QList<MainWindow::Preset> MainWindow::presets(const QString &tabKey) const
{
    QList<Preset> out;
    const QString key = QStringLiteral("Presets/") + AppPaths::safe(tabKey);
    QStringList lines;
    if (m_settings->contains(key))
        lines = m_settings->value(key).toStringList();
    else
    {
        // Defaults: dial frequency (Hz) and sideband.
        static const QMap<QString, QStringList> defaults = {
            {QStringLiteral("CW"),
             {QStringLiteral("80 m|3550000|USB"),
              QStringLiteral("40 m|7030000|USB"),
              QStringLiteral("30 m|10120000|USB"),
              QStringLiteral("20 m|14050000|USB")}},
            {QStringLiteral("RTTY"),
             {QStringLiteral("80 m|3580000|USB"),
              QStringLiteral("40 m|7080000|USB"),
              QStringLiteral("20 m|14080000|USB"),
              QStringLiteral("15 m|21080000|USB")}},
            {QStringLiteral("PSK"),
             {QStringLiteral("80 m|3580000|USB"),
              QStringLiteral("40 m|7070000|USB"),
              QStringLiteral("30 m|10142000|USB"),
              QStringLiteral("20 m|14070000|USB"),
              QStringLiteral("15 m|21070000|USB"),
              QStringLiteral("10 m|28120000|USB")}},
            {QStringLiteral("Olivia"),
             {QStringLiteral("80 m|3583000|USB"),
              QStringLiteral("40 m|7072000|USB"),
              QStringLiteral("20 m|14072000|USB")}},
            {QStringLiteral("SSTV"),
             {QStringLiteral("80 m 3.845 LSB|3845000|LSB"),
              QStringLiteral("40 m 7.171 LSB|7171000|LSB"),
              QStringLiteral("20 m 14.230|14230000|USB"),
              QStringLiteral("20 m 14.233|14233000|USB"),
              QStringLiteral("15 m 21.340|21340000|USB"),
              QStringLiteral("10 m 28.680|28680000|USB")}},
            {QStringLiteral("FT8/FT4"),
             {QStringLiteral("160 m FT8 1.840|1840000|USB"),
              QStringLiteral("80 m FT8 3.573|3573000|USB"),
              QStringLiteral("80 m FT4 3.575|3575000|USB"),
              QStringLiteral("60 m FT8 5.357|5357000|USB"),
              QStringLiteral("40 m FT8 7.074|7074000|USB"),
              QStringLiteral("40 m FT4 7.0475|7047500|USB"),
              QStringLiteral("30 m FT8 10.136|10136000|USB"),
              QStringLiteral("30 m FT4 10.140|10140000|USB"),
              QStringLiteral("20 m FT8 14.074|14074000|USB"),
              QStringLiteral("20 m FT4 14.080|14080000|USB"),
              QStringLiteral("17 m FT8 18.100|18100000|USB"),
              QStringLiteral("17 m FT4 18.104|18104000|USB"),
              QStringLiteral("15 m FT8 21.074|21074000|USB"),
              QStringLiteral("15 m FT4 21.140|21140000|USB"),
              QStringLiteral("12 m FT8 24.915|24915000|USB"),
              QStringLiteral("12 m FT4 24.919|24919000|USB"),
              QStringLiteral("10 m FT8 28.074|28074000|USB"),
              QStringLiteral("10 m FT4 28.180|28180000|USB"),
              QStringLiteral("6 m FT8 50.313|50313000|USB")}},
            {QStringLiteral("WSPR"),
             {QStringLiteral("80 m 3.5686|3568600|USB"),
              QStringLiteral("40 m 7.0386|7038600|USB"),
              QStringLiteral("30 m 10.1387|10138700|USB"),
              QStringLiteral("20 m 14.0956|14095600|USB"),
              QStringLiteral("17 m 18.1046|18104600|USB"),
              QStringLiteral("15 m 21.0946|21094600|USB"),
              QStringLiteral("10 m 28.1246|28124600|USB")}},
            {QStringLiteral("NAVTEX"),
             {QStringLiteral("518 kHz (dial 517.0)|517000|USB"),
              QStringLiteral("490 kHz (dial 489.0)|489000|USB"),
              QStringLiteral("4209.5 kHz (dial 4208.5)|4208500|USB")}},
            {QStringLiteral("WEFAX"),
             {QStringLiteral("NMF Boston 4235|4233100|USB"),
              QStringLiteral("NMF Boston 6340.5|6338600|USB"),
              QStringLiteral("NMF Boston 9110|9108100|USB"),
              QStringLiteral("NMF Boston 12750|12748100|USB"),
              QStringLiteral("NMG New Orleans 4317.9|4316000|USB"),
              QStringLiteral("NMG New Orleans 8503.9|8502000|USB"),
              QStringLiteral("NMG New Orleans 12789.9|12788000|USB")}},
            {QStringLiteral("WWV Time"),
             {QStringLiteral("2.5 MHz|2500000|AM"),
              QStringLiteral("5 MHz|5000000|AM"),
              QStringLiteral("10 MHz|10000000|AM"),
              QStringLiteral("15 MHz|15000000|AM"),
              QStringLiteral("20 MHz|20000000|AM"),
              QStringLiteral("25 MHz (WWV)|25000000|AM")}},
        };
        lines = defaults.value(tabKey);
    }
    for (const QString &l : lines)
    {
        const QStringList f = l.split(QLatin1Char('|'));
        Preset p;
        p.name = f.value(0).trimmed();
        p.hz = f.value(1).trimmed().toLongLong();
        p.sideband = f.value(2).trimmed().toUpper();
        if (p.sideband != QLatin1String("USB") && p.sideband != QLatin1String("LSB")
            && p.sideband != QLatin1String("AM"))
            p.sideband.clear();
        if (!p.name.isEmpty() && p.hz > 0)
            out << p;
    }
    return out;
}

void MainWindow::savePresets(const QString &tabKey, const QList<Preset> &list)
{
    QStringList lines;
    for (const Preset &p : list)
        lines << QStringLiteral("%1|%2|%3").arg(QString(p.name).remove(QLatin1Char('|'))).arg(p.hz).arg(p.sideband);
    m_settings->setValue(QStringLiteral("Presets/") + AppPaths::safe(tabKey), lines);
}

// "20 m FT4 14.080" -> "FT4"; empty if the name has neither mode in it.
static QString presetFtMode(const QString &name)
{
    const QString n = name.toUpper();
    const bool ft8 = n.contains(QLatin1String("FT8")), ft4 = n.contains(QLatin1String("FT4"));
    return ft8 == ft4 ? QString() : ft8 ? QStringLiteral("FT8") : QStringLiteral("FT4");
}

void MainWindow::fillPresetBox()
{
    if (!m_presetBox || !m_tabs)
        return;
    const QSignalBlocker b(m_presetBox);
    m_presetBox->clear();
    const QString key = currentTabKey();
    const QList<Preset> list = presets(key);
    const QString ftMode = QString::fromLatin1(ftx::info(m_ft->mode()).name);
    m_presetFtMode = int(m_ft->mode());
    m_presetBox->addItem(tr("Presets"), QString());
    for (int i = 0; i < list.size(); ++i)
    {
        const Preset &p = list.at(i);
        // FT8/FT4: only those of the mode in use (one that names neither is always there).
        if (key == QLatin1String("FT8/FT4") && !presetFtMode(p.name).isEmpty() && presetFtMode(p.name) != ftMode)
            continue;
        m_presetBox->addItem(QStringLiteral("%1   %2 %3").arg(p.name, formatFreq(p.hz), p.sideband),
                             QStringLiteral("preset"));
        m_presetBox->setItemData(m_presetBox->count() - 1, i, Qt::UserRole + 1);
    }
    m_presetBox->insertSeparator(m_presetBox->count());
    m_presetBox->addItem(tr("Add the current frequency..."), QStringLiteral("add"));
    m_presetBox->addItem(tr("Edit presets..."), QStringLiteral("edit"));
    m_presetBox->setCurrentIndex(0);
    m_presetBox->setToolTip(tr("Frequency presets for the %1 tab: set the dial (and USB/LSB) over TCI.").arg(key));
    syncPresetBox();
}

QStringList MainWindow::tabOrder() const
{
    QStringList keys;
    for (int i = 0; i < m_tabs->count(); ++i)
        keys << m_tabs->widget(i)->property("tabKey").toString();
    return keys;
}

void MainWindow::arrangeTabs(const QStringList &order)
{
    // Wanted order: the saved keys first (unknown ones skipped), then any tab not in it in its
    // built-in place; then transmit tabs, "Read only", receive-only tabs.
    QList<QWidget *> all;
    for (int i = 0; i < m_tabs->count(); ++i)
        all << m_tabs->widget(i);
    QList<QWidget *> wanted;
    for (const QString &k : order)
        for (QWidget *w : all)
            if (w->property("tabKey").toString() == k && !wanted.contains(w))
                wanted << w;
    if (order.isEmpty())
    {
        // built-in order
        wanted = {m_cwPanel,
                  m_rttyPanel,
                  m_pskPanel,
                  m_hellPanel,
                  m_oliviaPanel,
                  m_mt63Panel,
                  m_sstvPanel,
                  m_amtorPanel,
                  m_ftPanel,
                  m_wsprPanel,
                  m_tabDivider,
                  m_navtexPanel,
                  m_wefaxPanel,
                  m_wwvPanel};
    }
    for (QWidget *w : all)
        if (!wanted.contains(w))
            wanted << w;
    QList<QWidget *> tx, rx;
    for (QWidget *w : wanted)
    {
        if (w == m_tabDivider)
            continue;
        (w->property("tabTx").toBool() ? tx : rx) << w;
    }
    const QList<QWidget *> target = tx + QList<QWidget *> {m_tabDivider} + rx;

    QWidget *current = m_tabs->currentWidget();
    m_arrangingTabs = true;
    for (int t = 0; t < target.size(); ++t)
    {
        const int from = m_tabs->indexOf(target.at(t));
        if (from >= 0 && from != t)
            m_tabs->tabBar()->moveTab(from, t);
    }
    m_arrangingTabs = false;
    if (current)
        m_tabs->setCurrentWidget(current);
}

void MainWindow::tabsMoved()
{
    arrangeTabs(tabOrder());
    m_settings->setValue(QStringLiteral("Window/TabOrder"), tabOrder());
}

void MainWindow::syncPresetBox()
{
    if (!m_presetBox || !m_client)
        return;
    const qint64 hz = m_client->frequencyHz();
    const QString mode = m_client->modulation().toUpper();
    int match = 0;
    for (int i = 1; i < m_presetBox->count(); ++i)
    {
        if (m_presetBox->itemData(i).toString() != QLatin1String("preset"))
            continue;
        const QList<Preset> list = presets(currentTabKey());
        const int k = m_presetBox->itemData(i, Qt::UserRole + 1).toInt();
        if (k < 0 || k >= list.size())
            continue;
        const Preset &p = list.at(k);
        // same dial (10 Hz) and, if the preset sets one, the same sideband (USB also matches DIGU)
        const bool sbOk = p.sideband.isEmpty()
            || (p.sideband == QLatin1String("USB") ? !mode.startsWith(QLatin1String("L"))
                                                   : mode.startsWith(QLatin1String("L")));
        if (hz > 0 && std::llabs(hz - p.hz) <= 10 && sbOk)
        {
            match = i;
            break;
        }
    }
    if (m_presetBox->currentIndex() != match)
    {
        const QSignalBlocker b(m_presetBox);
        m_presetBox->setCurrentIndex(match);
    }
}

void MainWindow::applyPreset(const Preset &p, const QString &what)
{
    if (!m_client->isReady())
    {
        statusBar()->showMessage(tr("Connect to wfview first."), 5000);
        return;
    }
    m_client->setFrequency(p.hz);
    QString note;
    const QString cur = m_client->modulation();
    if (p.sideband == QLatin1String("AM"))
    {
        if (RadioModes::normalised(cur) != QLatin1String("AM"))
        {
            QString am = QStringLiteral("am");
            for (const QString &m : m_client->modulations())
                if (RadioModes::normalised(m) == QLatin1String("AM"))
                    am = m;
            m_client->setModulation(am);
            note = tr(", mode AM");
        }
    }
    else if (!p.sideband.isEmpty() && RadioModes::isLsb(cur) != (p.sideband == QLatin1String("LSB")))
    {
        // Change the sideband but stay a data mode if the radio is in one. The mode
        // is only sent when the sideband differs: wfview puts an Icom on Data 1
        // whenever DIGU/DIGL is set over TCI.
        const bool wantLsb = p.sideband == QLatin1String("LSB");
        QString pick;
        const QStringList mods = m_client->modulations();
        if (RadioModes::isData(cur))
            for (const QString &m : mods)
                if (RadioModes::isData(m) && RadioModes::isLsb(m) == wantLsb)
                {
                    pick = m;
                    break;
                }
        if (pick.isEmpty())
            for (const QString &m : mods)
                if (RadioModes::kind(m) == RadioModes::Kind::Voice && RadioModes::isLsb(m) == wantLsb)
                {
                    pick = m;
                    break;
                }
        if (pick.isEmpty())
            pick = wantLsb ? QStringLiteral("lsb") : QStringLiteral("usb");
        m_client->setModulation(pick);
        note = tr(", mode %1").arg(pick.toUpper());
        if (RadioModes::isData(pick))
            note += tr(" (check wfview's data mode: Data 1 is set this way)");
    }
    const QString t = tr("%1 %2: %3 Hz%4").arg(what.isEmpty() ? tr("Preset") : what, p.name, formatFreq(p.hz), note);
    log(t);
    statusBar()->showMessage(t, 6000);
}

void MainWindow::addCurrentPreset()
{
    const qint64 hz = m_client->frequencyHz();
    if (hz <= 0)
    {
        statusBar()->showMessage(tr("No frequency yet: connect to wfview first."), 5000);
        return;
    }
    bool ok = false;
    QString name = QInputDialog::getText(this,
                                               tr("Add preset"),
                                               tr("Name for %1 Hz on the %2 tab:").arg(formatFreq(hz), currentTabKey()),
                                               QLineEdit::Normal,
                                               QString(),
                                               &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    // On the FT8/FT4 tab a preset belongs to the mode in use.
    if (m_tabs->currentWidget() == m_ftPanel && !name.contains(QLatin1String("FT"), Qt::CaseInsensitive))
        name += QLatin1Char(' ') + QString::fromLatin1(ftx::info(m_ft->mode()).name);
    QList<Preset> list = presets(currentTabKey());
    Preset p;
    p.name = name;
    p.hz = hz;
    const QString mode = m_client->modulation();
    p.sideband = RadioModes::carriesAudio(mode)
        ? (RadioModes::isLsb(mode) ? QStringLiteral("LSB") : QStringLiteral("USB"))
        : QString();
    list << p;
    savePresets(currentTabKey(), list);
    fillPresetBox();
}

void MainWindow::editPresets()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("%1 presets").arg(currentTabKey()));
    auto *v = new QVBoxLayout(&dlg);
    auto *help = new QLabel(tr("One per line:  name | dial frequency in Hz | USB, LSB, AM or empty (keep the mode).\n"
                               "Delete everything to get the built-in list back."));
    help->setWordWrap(true);
    v->addWidget(help);
    auto *edit = new QPlainTextEdit();
    QStringList lines;
    for (const Preset &p : presets(currentTabKey()))
        lines << QStringLiteral("%1 | %2 | %3").arg(p.name).arg(p.hz).arg(p.sideband);
    edit->setPlainText(lines.join(QLatin1Char('\n')));
    v->addWidget(edit, 1);
    auto *row = new QHBoxLayout();
    auto *okBtn = new QPushButton(tr("OK"));
    auto *cancel = new QPushButton(tr("Cancel"));
    row->addStretch(1);
    row->addWidget(okBtn);
    row->addWidget(cancel);
    v->addLayout(row);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    dlg.resize(560, 360);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString text = edit->toPlainText().trimmed();
    if (text.isEmpty())
    {
        m_settings->remove(QStringLiteral("Presets/") + AppPaths::safe(currentTabKey()));
        fillPresetBox();
        return;
    }
    QList<Preset> list;
    for (const QString &l : text.split(QLatin1Char('\n')))
    {
        const QStringList f = l.split(QLatin1Char('|'));
        Preset p;
        p.name = f.value(0).trimmed();
        p.hz = parseFreq(f.value(1));
        p.sideband = f.value(2).trimmed().toUpper();
        if (p.sideband != QLatin1String("USB") && p.sideband != QLatin1String("LSB")
            && p.sideband != QLatin1String("AM"))
            p.sideband.clear();
        if (!p.name.isEmpty() && p.hz > 0)
            list << p;
    }
    savePresets(currentTabKey(), list);
    fillPresetBox();
}

// ---------------------------------------------------------------------------
// Software memories
// ---------------------------------------------------------------------------

void MainWindow::showMemories()
{
    if (!m_memories)
    {
        QStringList tabs;
        for (int i = 0; i < m_tabs->count(); ++i)
            if (m_tabs->isTabEnabled(i))
                tabs << m_tabs->tabText(i);
        m_memories = new MemoriesDialog(m_settings, tabs, this);
        m_memories->setCurrentProvider([this]() { return currentMemory(); });
        connect(m_memories, &MemoriesDialog::tuneRequested, this, &MainWindow::applyMemory);
    }
    m_memories->setCurrentTab(currentTabKey());
    m_memories->show();
    m_memories->raise();
    m_memories->activateWindow();
}

memories::Memory MainWindow::currentMemory() const
{
    memories::Memory m;
    m.tab = currentTabKey().toStdString();
    m.dialHz = m_client->frequencyHz();
    const QString mode = m_client->modulation();
    if (RadioModes::normalised(mode) == QLatin1String("AM"))
        m.sideband = "AM";
    else if (RadioModes::carriesAudio(mode))
        m.sideband = RadioModes::isLsb(mode) ? "LSB" : "USB";
    QWidget *w = m_tabs->currentWidget();
    if (w == m_pskPanel)
        m.subMode = psk::speedName(m_psk->speed());
    else if (w == m_oliviaPanel)
        m.subMode
            = OliviaEngine::presetName({m_olivia->contestia(), m_olivia->tones(), m_olivia->bandwidth()}).toStdString();
    else if (w == m_mt63Panel)
        m.subMode = m_mt63->modeName().toStdString();
    else if (w == m_rttyPanel)
        m.subMode = QStringLiteral("%1/%2").arg(m_rtty->baud(), 0, 'g', 4).arg(m_rtty->shift()).toStdString();
    else if (w == m_ftPanel)
        m.subMode = m_ft->modeInfo().name;
    return m;
}

// Sets the sub-mode of a tab from its text ("BPSK31", "Olivia 8/500", "45.45/170").
// Returns a note for the status bar when the text was not understood.
QString MainWindow::applySubMode(const QString &tab, const QString &subIn)
{
    const QString sub = subIn.trimmed();
    if (sub.isEmpty())
        return QString();
    QString norm = sub.toUpper();
    norm.remove(QLatin1Char(' '));
    if (tab.compare(QLatin1String("PSK"), Qt::CaseInsensitive) == 0)
    {
        for (int sp = psk::Bpsk31; sp <= psk::Bpsk125; ++sp)
        {
            const QString n = QString::fromLatin1(psk::speedName(sp));
            if (norm == n || QStringLiteral("B") + norm == n) // "PSK31" works too
            {
                m_psk->setSpeed(sp);
                return QString();
            }
        }
    }
    else if (tab.compare(QLatin1String("Olivia"), Qt::CaseInsensitive) == 0)
    {
        for (const OliviaEngine::Preset &p : OliviaEngine::presets())
        {
            QString n = OliviaEngine::presetName(p).toUpper();
            n.remove(QLatin1Char(' '));
            if (norm == n)
            {
                m_olivia->setMode(p.contestia, p.tones, p.bandwidth);
                return QString();
            }
        }
    }
    else if (tab.compare(QLatin1String("FT8/FT4"), Qt::CaseInsensitive) == 0)
    {
        if (norm == QLatin1String("FT8") || norm == QLatin1String("FT4"))
        {
            m_ft->setMode(norm == QLatin1String("FT4") ? ftx::Mode::FT4 : ftx::Mode::FT8);
            return QString();
        }
    }
    else if (tab.compare(QLatin1String("MT63"), Qt::CaseInsensitive) == 0)
    {
        // "MT63-1000L", "1000L", "MT63-500S"
        QString t = norm;
        t.remove(QStringLiteral("MT63"));
        t.remove(QLatin1Char('-'));
        const bool lg = !t.endsWith(QLatin1Char('S'));
        if (t.endsWith(QLatin1Char('S')) || t.endsWith(QLatin1Char('L')))
            t.chop(1);
        const int bw = t == QLatin1String("1K") ? 1000 : t == QLatin1String("2K") ? 2000 : t.toInt();
        if (bw == 500 || bw == 1000 || bw == 2000)
        {
            m_mt63->setMode(bw, lg);
            return QString();
        }
    }
    else if (tab.compare(QLatin1String("RTTY"), Qt::CaseInsensitive) == 0)
    {
        // "45.45/170" (baud / shift)
        const QStringList f = sub.split(QLatin1Char('/'));
        bool okB = false, okS = false;
        const double baud = f.value(0).trimmed().toDouble(&okB);
        const int shift = f.size() > 1 ? f.value(1).trimmed().toInt(&okS) : 0;
        if (okB && baud >= 20 && baud <= 300)
        {
            m_rtty->setBaud(baud);
            if (okS && shift >= 20 && shift <= 1000)
                m_rtty->setShift(shift);
            return QString();
        }
    }
    else
        return tr("(sub-mode \"%1\" is not used on the %2 tab)").arg(sub, tab);
    return tr("(sub-mode \"%1\" not known: left as it was)").arg(sub);
}

void MainWindow::applyMemory(const memories::Memory &m)
{
    if (anyTransmitting())
    {
        statusBar()->showMessage(tr("Not while transmitting."), 5000);
        return;
    }
    const QString tab = QString::fromStdString(m.tab);
    // Show the memory's tab (if there is one by that name).
    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->isTabEnabled(i) && m_tabs->tabText(i).compare(tab, Qt::CaseInsensitive) == 0)
        {
            m_tabs->setCurrentIndex(i);
            break;
        }
    const QString subNote = applySubMode(currentTabKey(), QString::fromStdString(m.subMode));
    if (!subNote.isEmpty())
        log(QStringLiteral("Memory %1 %2").arg(QString::fromStdString(m.name), subNote));
    Preset p;
    p.name = QString::fromStdString(m.name);
    p.hz = m.dialHz;
    p.sideband = QString::fromStdString(m.sideband);
    applyPreset(p, tr("Memory"));
}

// ---------------------------------------------------------------------------
// WSPR spots
// ---------------------------------------------------------------------------

void MainWindow::wsprSlotDecoded(const WsprSlot &s)
{
    if (!s.valid)
        return;
    m_wsprNet->submit(s.slotMs,
                      s.dialHz,
                      s.spots,
                      m_wspr->myCall(),
                      m_wspr->grid(),
                      m_wspr->txEnabled() ? m_wspr->txPercent() : 0,
                      m_wspr->dbm());
    if (s.spots.empty())
        return;
    QString text;
    const QString utc = QDateTime::fromMSecsSinceEpoch(s.slotMs, QTimeZone::utc()).toString(QStringLiteral("HH:mm"));
    for (const wspr::Spot &p : s.spots)
    {
        text += QStringLiteral("%1 %2 dB %3 s %4 MHz  %5\n")
                    .arg(utc)
                    .arg(qRound(p.snr), 3)
                    .arg(p.dt, 4, 'f', 1)
                    .arg(double(p.rfHz) / 1e6, 0, 'f', 6)
                    .arg(QString::fromStdString(p.message));
        const QString call = QString::fromStdString(p.call);
        if (call.isEmpty() || call.startsWith(QLatin1Char('<')))
            continue; // a Type 3 hash not known yet
        m_pskr->addSpot(call, p.rfHz, QStringLiteral("WSPR"));
        m_gridTracker->wsprSpot(s.slotMs,
                                qRound(p.snr),
                                p.dt,
                                p.rfHz,
                                int(std::lround(p.drift)),
                                call,
                                QString::fromStdString(p.grid),
                                p.dbm);
    }
    m_session->add(QStringLiteral("WSPR"), tr("WSPR"), text);
    markActivity(m_wsprPanel);
}

Qso MainWindow::ftQso(const QString &call,
                      const QString &grid,
                      const QString &sent,
                      const QString &rcvd,
                      const QDateTime &start,
                      const QString &mode) const
{
    Qso q;
    q.call = call;
    q.grid = ftx::isGrid(grid.toStdString()) ? grid : QString();
    q.rstSent = sent;
    q.rstRcvd = rcvd;
    q.on = start;
    q.off = QDateTime::currentDateTimeUtc();
    if (mode == QLatin1String("FT4"))
    {
        q.mode = QStringLiteral("MFSK");
        q.submode = QStringLiteral("FT4");
    }
    else
        q.mode = QStringLiteral("FT8");
    // As WSJT-X: the dial frequency plus the Tx audio frequency.
    q.freqHz = m_client->isReady() ? m_client->frequencyHz() + qRound64(m_ft->txHz()) : 0;
    // The comment WSJT-X writes, so QRZ / LoTW / other loggers show the same: "FT8 Sent: -15 Rcvd: -02".
    q.comment = mode;
    if (!sent.isEmpty())
        q.comment += QStringLiteral(" Sent: ") + sent;
    if (!rcvd.isEmpty())
        q.comment += QStringLiteral(" Rcvd: ") + rcvd;
    return q;
}

void MainWindow::ftDecoded(qint64 slotMs, int mode, const QVector<FtDecode> &decodes)
{
    const qint64 dial = m_client->isReady() ? m_client->frequencyHz() : 0;
    const QString name = mode == 1 ? QStringLiteral("FT4") : QStringLiteral("FT8");
    for (const FtDecode &d : decodes)
    {
        // Doubtful: most likely noise with our call filled in by the decoder. No sound until heard again.
        if (!d.doubtful)
            m_alerts->ftDecoded(d.msg);
        m_gridTracker->ftDecode(slotMs, d.snr, d.dt, d.freq, mode == 1, d.msg);
        if (dial <= 0 || !m_pskr->enabled())
            continue;
        // Nothing doubtful goes on the map: those, and what is marked "?".
        if (d.doubtful || d.qual < ftx::kLowQuality)
            continue;
        // The sender of each standard message (and every CQ), as WSJT-X reports them.
        const ftx::Message m = ftx::parse(d.msg.toStdString());
        if (!m.standard || !ftx::isCall(m.from) || d.msg.contains(QLatin1Char('<')))
            continue;
        m_pskr->addSpot(QString::fromStdString(m.from), dial + qint64(std::llround(d.freq)), name);
    }
}

// ---------------------------------------------------------------------------
// PSK Reporter
// ---------------------------------------------------------------------------

qint64 MainWindow::rfHz(double audioHz) const
{
    const qint64 dial = m_client->frequencyHz();
    if (dial <= 0)
        return 0;
    const qint64 a = qRound64(audioHz);
    return RadioModes::isLsb(m_client->modulation()) ? dial - a : dial + a;
}

void MainWindow::feedPskr(const QString &tab, const QString &subMode, const QString &text, double audioHz)
{
    // The QSO log's RST rcvd: text received on the tab in use (not our own).
    const QWidget *panel = tab == QLatin1String("CW") ? static_cast<QWidget *>(m_cwPanel)
        : tab == QLatin1String("RTTY")                ? static_cast<QWidget *>(m_rttyPanel)
        : tab == QLatin1String("PSK")                 ? static_cast<QWidget *>(m_pskPanel)
        : tab == QLatin1String("Olivia")              ? static_cast<QWidget *>(m_oliviaPanel)
        : tab == QLatin1String("MT63")                ? static_cast<QWidget *>(m_mt63Panel)
        : tab == QLatin1String("AMTOR")               ? static_cast<QWidget *>(m_amtorPanel)
                                                      : nullptr;
    if (panel && m_tabs && m_tabs->currentWidget() == panel && !anyTransmitting() && !m_client->radioTransmitting()
        && !text.contains(QLatin1String("[TX]")))
        m_qso->receivedText(text);
    feedSpotters(tab, PskReporter::modeFor(tab, subMode), text, audioHz);
}

// stream: what keeps one signal's text apart for the call spotters (the tab, or
// "CW#3" for a multi-signal CW channel).
void MainWindow::feedSpotters(const QString &stream, const QString &mode, const QString &text, double audioHz)
{
    const bool pskr = m_pskr->enabled() && m_pskr->autoDetect();
    const bool gt = m_gridTracker->enabled();
    // Only what was received: our own sent text (and anything while keyed) is skipped.
    if (anyTransmitting() || m_client->radioTransmitting() || text.contains(QLatin1String("[TX]")))
        return;
    m_alerts->receivedText(stream, text);
    if (!pskr && !gt)
        return;
    const qint64 rf = rfHz(audioHz);
    if (pskr)
        m_pskr->feedText(stream, mode, text, rf);
    if (gt)
    {
        // The live SNR only if it was measured recently on this signal.
        const bool snrOk = !std::isnan(m_snr) && m_snrAge.isValid() && m_snrAge.elapsed() < 10000
            && std::abs(m_snrHz - audioHz) < 200;
        m_gridTracker->feedText(stream, mode, text, audioHz, rf, snrOk ? m_snr : std::nan(""));
    }
}

void MainWindow::updateGridTracker()
{
    if (!m_gridTracker->enabled())
        return;
    m_gridTracker->setDial(m_client->frequencyHz());
    const QString tab = currentTabKey();
    QString mode = PskReporter::modeFor(tab, currentSubMode());
    if (mode.isEmpty())
        mode = QString(tab).remove(QLatin1Char('&')).toUpper(); // SSTV, HELL ... (no PSK Reporter name)
    m_gridTracker->setMode(mode);
    m_gridTracker->setTransmitting(anyTransmitting() || m_client->radioTransmitting());
    if (m_tabs->currentWidget() == m_ftPanel)
        m_gridTracker->setFt(m_ft->rxHz(),
                             m_ft->txHz(),
                             m_ft->txEnabled(),
                             m_ft->dxCall(),
                             m_ft->dxGrid(),
                             qRound(m_ft->modeInfo().periodSec),
                             m_ft->transmitting() ? m_ft->lastTxText() : QString());
    else
    {
        m_gridTracker->clearFt();
        m_gridTracker->setRxDf(currentAudioHz());
    }
}

void MainWindow::wirePskReporter()
{
    connect(m_cw,
            &CwDecoder::textAppended,
            this,
            [this](const QString &t) { feedPskr(QStringLiteral("CW"), QString(), t, m_cw->currentPitchHz()); });
    // Every station in the CW multi-signal list, each on its own.
    connect(m_cw,
            &CwDecoder::channelText,
            this,
            [this](int id, double pitchHz, const QString &t)
            { feedSpotters(QStringLiteral("CW#%1").arg(id), QStringLiteral("CW"), t, pitchHz); });
    connect(m_rtty,
            &RttyEngine::textAppended,
            this,
            [this](const QString &t)
            { feedPskr(QStringLiteral("RTTY"), QString(), t, m_rtty->markHz() - m_rtty->shift() / 2.0); });
    connect(m_psk,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t) {
                feedPskr(
                    QStringLiteral("PSK"), QString::fromLatin1(psk::speedName(m_psk->speed())), t, m_psk->carrierHz());
            });
    // Every station in the PSK multi-signal list, each on its own.
    connect(m_psk,
            &PskEngine::channelText,
            this,
            [this](int id, double hz, const QString &t)
            {
                const QString speed = QString::fromLatin1(psk::speedName(m_psk->speed()));
                feedSpotters(
                    QStringLiteral("PSK#%1").arg(id), PskReporter::modeFor(QStringLiteral("PSK"), speed), t, hz);
            });
    connect(m_olivia,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t)
            { feedPskr(QStringLiteral("Olivia"), m_olivia->modeName(), t, m_olivia->carrierHz()); });
    connect(m_mt63,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t) { feedPskr(QStringLiteral("MT63"), m_mt63->modeName(), t, m_mt63->carrierHz()); });
    connect(m_amtor,
            &ModemEngine::textAppended,
            this,
            [this](const QString &t) { feedPskr(QStringLiteral("AMTOR"), QString(), t, m_amtor->carrierHz()); });

    // Every logged QSO is reported (when PSK Reporter is on).
    connect(m_qso,
            &QsoLogDock::qsoLogged,
            this,
            [this](const Qso &q)
            {
                QString mode = q.mode;
                if (q.mode == QLatin1String("PSK") && !q.submode.isEmpty())
                    mode = q.submode; // PSK31 / PSK63 / PSK125
                else if (q.mode == QLatin1String("TOR"))
                    mode = QStringLiteral("AMTORFEC");
                // The RF frequency of the signal on the tab in use, else the dial.
                const qint64 hz = currentSignalHz();
                m_pskr->addSpot(q.call, hz > 0 ? hz : q.freqHz, mode);
            });

    // Station: the call from the tabs' My call boxes, the grid from the QSO log.
    m_pskr->setMyCall(m_psk->myCall().isEmpty() ? m_rtty->myCall() : m_psk->myCall());
    connect(m_rtty, &RttyEngine::settingsChanged, this, [this]() { m_pskr->setMyCall(m_rtty->myCall()); });
    for (ModemEngine *e : m_modems)
        connect(e, &ModemEngine::settingsChanged, this, [this, e]() { m_pskr->setMyCall(e->myCall()); });
    connect(m_qso, &QsoLogDock::myGridChanged, m_pskr, &PskReporter::setMyGrid);
    // WSPR's grid is the same station grid (Station/MyGrid).
    connect(m_qso, &QsoLogDock::myGridChanged, m_wspr, &WsprEngine::setGrid);
    connect(m_pskr, &PskReporter::statusChanged, this, [this]() { m_wspr->setGrid(m_pskr->myGrid()); });
    connect(m_wspr,
            &ModemEngine::settingsChanged,
            this,
            [this]()
            {
                const QString g = m_wspr->grid();
                if (g.isEmpty() || !PskReporter::validGrid(g))
                    return;
                m_pskr->setMyGrid(g);
                m_qso->setMyGrid(g);
            });
    if (m_wspr->grid().isEmpty())
        m_wspr->setGrid(m_pskr->myGrid());
    // FT8 / FT4: the same station grid.
    connect(m_qso, &QsoLogDock::myGridChanged, m_ft, &FtEngine::setGrid);
    connect(m_pskr, &PskReporter::statusChanged, this, [this]() { m_ft->setGrid(m_pskr->myGrid()); });
    connect(m_ft,
            &ModemEngine::settingsChanged,
            this,
            [this]()
            {
                const QString g = m_ft->grid();
                if (g.isEmpty() || !PskReporter::validGrid(g))
                    return;
                m_pskr->setMyGrid(g);
                m_qso->setMyGrid(g);
                m_wspr->setGrid(g);
            });
    if (m_ft->grid().isEmpty())
        m_ft->setGrid(m_pskr->myGrid());

    // WSPR: band hops and the tab's Go button tune the radio (USB, or the USB data mode if in one);
    // every decoded slot goes to WSPRnet, PSK Reporter and GridTracker (each only if turned on).
    const auto wsprTune = [this](qint64 hz, const QString &why)
    {
        if (anyTransmitting())
            return;
        Preset p;
        p.name = why;
        p.hz = hz;
        p.sideband = QStringLiteral("USB");
        applyPreset(p, why);
    };
    connect(m_wspr, &WsprEngine::tuneRequested, this, wsprTune);
    connect(m_wsprPanel, &WsprPanel::bandRequested, this, wsprTune);
    connect(m_wspr, &WsprEngine::slotDecoded, this, &MainWindow::wsprSlotDecoded);
    // FT8 / FT4: every decode to PSK Reporter and GridTracker (each only if turned on); a finished
    // QSO to the QSO log (asking first, or not, as set in the tab's Options).
    connect(m_ft, &FtEngine::decoded, this, &MainWindow::ftDecoded);
    connect(m_ft,
            &FtEngine::logRequested,
            this,
            [this](const QString &call,
                   const QString &grid,
                   const QString &sent,
                   const QString &rcvd,
                   const QDateTime &start,
                   const QString &mode,
                   bool prompt)
            {
                const Qso q = ftQso(call, grid, sent, rcvd, start, mode);
                // Asked while the transmission goes on (the dialog does not stop the slot clock).
                const bool done = m_qso->logExternal(q, prompt, this);
                m_ft->qsoLogged(call, done);
            },
            // Queued: the engine finishes what it was doing (Enable Tx off, back to CQ) before the question.
            Qt::QueuedConnection);
    // Log QSO in the QSO log on this tab: with the reports, grid and frequency of the FT8 / FT4 QSO.
    m_qso->setQsoDetails(
        [this](const QString &call, Qso &q)
        {
            QString grid, sent, rcvd;
            QDateTime start;
            if (m_tabs->currentWidget() != m_ftPanel || !m_ft->qsoDetails(call, grid, sent, rcvd, start))
                return false;
            q = ftQso(call, grid, sent, rcvd, start, QString::fromLatin1(ftx::info(m_ft->mode()).name));
            return true;
        });
    connect(m_qso,
            &QsoLogDock::qsoLogged,
            m_ft,
            [this](const Qso &q)
            {
                if (q.mode == QLatin1String("FT8") || q.submode == QLatin1String("FT4"))
                    m_ft->loggedByHand(q.call);
            });
    // The Presets box lists the mode in use only.
    connect(m_ft,
            &ModemEngine::settingsChanged,
            this,
            [this]()
            {
                if (m_presetFtMode != int(m_ft->mode()) && m_tabs->currentWidget() == m_ftPanel)
                    fillPresetBox();
            });
    connect(m_ft,
            &FtEngine::libraryStateChanged,
            this,
            [this](bool ok, int ms)
            {
                log(ok ? tr("FT8/FT4 decoder library loaded in %1 ms").arg(ms)
                       : tr("FT8/FT4 decoder library not loaded (%1 ms): %2").arg(ms).arg(m_ft->libraryError()));
            });
    connect(m_ft,
            &FtEngine::halted,
            this,
            [this](const QString &why)
            {
                log(why);
                statusBar()->showMessage(why, 10000);
            });
    connect(m_wsprNet, &WsprNet::message, this, &MainWindow::log);
    m_wspr->setActive(m_tabs->currentWidget() == m_wsprPanel);

    // GridTracker gets the same call and grid.
    m_gridTracker->setMyCall(m_pskr->myCall());
    m_gridTracker->setMyGrid(m_pskr->myGrid());
    connect(m_pskr,
            &PskReporter::statusChanged,
            this,
            [this]()
            {
                m_gridTracker->setMyCall(m_pskr->myCall());
                m_gridTracker->setMyGrid(m_pskr->myGrid());
            });

    connect(m_pskr, &PskReporter::statusChanged, this, &MainWindow::updatePskrButton);
    connect(m_pskr, &PskReporter::message, this, &MainWindow::log);
    m_pskrRefresh.setInterval(15000); // the tooltip shows when the next send is
    connect(&m_pskrRefresh, &QTimer::timeout, this, &MainWindow::updatePskrButton);
    m_pskrRefresh.start();
    updatePskrButton();
}

void MainWindow::updatePskrButton()
{
    if (!m_pskrBtn)
        return;
    const bool on = m_pskr->enabled();
    const bool problem = on && (!m_pskr->configured() || !m_pskr->lastError().isEmpty());
    QString text = on ? tr("PSKR %1").arg(m_pskr->spotsSent()) : tr("PSKR off");
    if (on && m_pskr->testServer())
        text += tr(" (test)");
    m_pskrBtn->setText(text);
    // green on, amber on with a problem, grey off
    const QString bg = !on ? QStringLiteral("transparent")
        : problem          ? QStringLiteral("#d08a00")
                           : QStringLiteral("#2e8b3a");
    const QString fg = on ? QStringLiteral("white") : palette().color(QPalette::Disabled, QPalette::WindowText).name();
    m_pskrBtn->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border-radius: 3px; padding: 1px 6px; "
                       "font-weight: %3; }")
            .arg(bg, fg, on ? QStringLiteral("bold") : QStringLiteral("normal")));
    m_pskrBtn->setToolTip(m_pskr->statusText() + tr("\nRight-click or Options > PSK Reporter... for settings."));
}

void MainWindow::togglePskReporter()
{
    if (m_pskr->enabled())
    {
        m_pskr->setEnabled(false);
        return;
    }
    if (!m_pskr->configured())
    {
        editPskReporter(); // asks for the call and grid, then turns it on
        return;
    }
    m_pskr->setEnabled(true);
}

void MainWindow::editPskReporter()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("PSK Reporter"));
    auto *form = new QFormLayout(&dlg);
    auto *intro = new QLabel(tr("Sends the callsigns this station hears to pskreporter.info, where they show on "
                                "the map. Reports go out at most every 5 minutes."));
    intro->setWordWrap(true);
    form->addRow(intro);
    auto *enable = new QCheckBox(tr("Report to PSK Reporter"));
    enable->setChecked(m_pskr->enabled() || !m_pskr->configured());
    form->addRow(enable);
    auto *autoDet = new QCheckBox(tr("Auto-detect callsigns in the decoded text"));
    autoDet->setChecked(m_pskr->autoDetect());
    autoDet->setToolTip(tr("Off: only QSOs you log are reported.\nOn: also any call seen once right after CQ, DE or 73 "
                           "(\"CQ DE W1AW K\", \"73 W1AW SK\"), in the CW, RTTY, PSK, Olivia/Contestia, MT63 and AMTOR "
                           "tabs; each call at most once per 10 minutes."));
    form->addRow(autoDet);
    auto *callEdit = new QLineEdit(m_pskr->myCall());
    callEdit->setPlaceholderText(tr("e.g. KC9OXP"));
    callEdit->setToolTip(tr("Your call sign. It is the same My call that every transmit tab and the QSO log use."));
    callEdit->setMaxLength(16);
    form->addRow(tr("Your call"), callEdit);
    auto *grid = new QLineEdit(m_pskr->myGrid());
    grid->setPlaceholderText(tr("e.g. EN71ar"));
    grid->setToolTip(tr("Your Maidenhead grid, 4 or 6 characters (also the QSO log's My grid)."));
    form->addRow(tr("Your grid"), grid);
    auto *ant = new QLineEdit(m_pskr->antenna());
    ant->setPlaceholderText(tr("optional, e.g. 314 ft random wire"));
    form->addRow(tr("Antenna"), ant);
    auto *test = new QCheckBox(tr("Send to the PSK Reporter test server (nothing shows on the map)"));
    test->setChecked(m_pskr->testServer());
    test->setToolTip(tr("pskreporter.info port 14739: the packets are checked, see "
                        "https://pskreporter.info/cgi-bin/psk-analysis.pl"));
    form->addRow(test);
    auto *status = new QLabel(m_pskr->statusText());
    status->setWordWrap(true);
    form->addRow(status);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(bb,
            &QDialogButtonBox::accepted,
            &dlg,
            [&]()
            {
                const QString c = callEdit->text().trimmed().toUpper();
                if (!c.isEmpty() && !callspot::isCallsign(c.toStdString()))
                {
                    QMessageBox::information(&dlg, dlg.windowTitle(), tr("%1 does not look like a call sign.").arg(c));
                    return;
                }
                if (enable->isChecked() && c.isEmpty())
                {
                    QMessageBox::information(&dlg, dlg.windowTitle(), tr("Type your call sign to turn reporting on."));
                    return;
                }
                if (enable->isChecked() && !PskReporter::validGrid(grid->text()))
                {
                    QMessageBox::information(&dlg, dlg.windowTitle(), tr("Your grid should look like EN71 or EN71ar."));
                    return;
                }
                dlg.accept();
            });
    if (dlg.exec() != QDialog::Accepted)
        return;
    // One My call for the whole app: setting it on one engine shares it with every tab, the QSO log and PSKR.
    const QString newCall = callEdit->text().trimmed().toUpper();
    if (!newCall.isEmpty() && newCall != m_psk->myCall())
        m_psk->setMyCall(newCall);
    m_pskr->setMyCall(newCall.isEmpty() ? m_pskr->myCall() : newCall);
    m_pskr->setMyGrid(grid->text());
    m_qso->setMyGrid(grid->text());
    m_pskr->setAntenna(ant->text());
    m_pskr->setTestServer(test->isChecked());
    m_pskr->setAutoDetect(autoDet->isChecked());
    m_pskr->setEnabled(enable->isChecked());
    updatePskrButton();
}

// ---------------------------------------------------------------------------
// Upload indicators (status bar): shown only for the services that are on
// ---------------------------------------------------------------------------

void MainWindow::updateUploadButtons()
{
    if (!m_uploader || !m_qrzBtn)
        return;
    const auto paint = [this](QPushButton *b, bool on, LogUploader::State st, int waiting, const QString &tip)
    {
        b->setVisible(on);
        if (!on)
            return;
        QString bg = QStringLiteral("#2e8b3a"); // ok: green
        if (st == LogUploader::State::Busy)
            bg = QStringLiteral("#3a6ea5"); // sending: blue
        else if (st == LogUploader::State::Waiting)
            bg = QStringLiteral("#d08a00"); // waiting to retry: amber
        else if (st == LogUploader::State::Problem)
            bg = QStringLiteral("#b03030"); // stopped: red
        b->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: white; border-radius: 3px; "
                                        "padding: 1px 6px; font-weight: bold; }")
                             .arg(bg));
        const QString base = b == m_qrzBtn ? tr("QRZ") : tr("LoTW");
        b->setText(waiting > 0 ? tr("%1 %2").arg(base).arg(waiting) : base);
        b->setToolTip(tip + tr("\nClick for Logging and uploads."));
    };
    paint(m_qrzBtn, m_uploader->qrzEnabled(), m_uploader->qrzState(), m_uploader->qrzWaiting(), m_uploader->qrzText());
    paint(m_lotwBtn,
          m_uploader->lotwEnabled(),
          m_uploader->lotwState(),
          m_uploader->lotwWaiting(),
          m_uploader->lotwText());
}

// RF frequency of the signal being decoded on the tab in use (dial + its audio offset);
// the dial if the tab has no single signal frequency.
qint64 MainWindow::currentSignalHz() const
{
    QWidget *w = m_tabs->currentWidget();
    const double audio = w == m_sstvPanel ? 0.0 : currentAudioHz();
    return audio > 0 ? rfHz(audio) : m_client->frequencyHz();
}

double MainWindow::currentAudioHz(double *halfWidthHz) const
{
    double audio = 0, half = 60;
    QWidget *w = m_tabs->currentWidget();
    if (w == m_cwPanel)
    {
        audio = m_cw->currentPitchHz();
        half = 40;
    }
    else if (w == m_rttyPanel)
    {
        audio = m_rtty->markHz() - m_rtty->shift() / 2.0;
        half = m_rtty->shift() / 2.0 + 40;
    }
    else if (w == m_pskPanel)
        audio = m_psk->carrierHz();
    else if (w == m_oliviaPanel)
    {
        audio = m_olivia->carrierHz();
        half = m_olivia->bandwidth() / 2.0;
    }
    else if (w == m_mt63Panel)
    {
        audio = m_mt63->carrierHz();
        half = m_mt63->bandwidth() / 2.0;
    }
    else if (w == m_amtorPanel)
    {
        audio = m_amtor->carrierHz();
        half = 150;
    }
    else if (w == m_hellPanel)
    {
        audio = m_hell->carrierHz();
        half = 150; // Feld Hell is about 245 Hz wide
    }
    else if (w == m_navtexPanel)
    {
        audio = m_navtex->centreHz();
        half = 150;
    }
    else if (w == m_sstvPanel)
    {
        audio = 1900.0 + m_sstv->offsetHz(); // middle of the 1500..2300 Hz picture tones
        half = 420;
    }
    else if (w == m_ftPanel)
    {
        audio = m_ft->rxHz() + m_ft->modeInfo().widthHz / 2.0;
        half = m_ft->modeInfo().widthHz / 2.0;
    }
    else if (w == m_wsprPanel)
    {
        audio = wspr::kCentreHz; // the whole 200 Hz window
        half = wspr::kWindowHalfHz;
    }
    if (halfWidthHz)
        *halfWidthHz = half;
    return audio;
}

// SNR of the signal on the tab in use, from each receive spectrum line, smoothed over a few
// seconds; not while transmitting (the receive audio is then our own signal or nothing).
void MainWindow::trackSnr(const QVector<float> &db, double hzPerBin)
{
    if (anyTransmitting() || (m_client && m_client->radioTransmitting()))
        return;
    double half = 60;
    const double hz = currentAudioHz(&half);
    // RTTY: both mark and space must be there (the weaker one is measured).
    const double s = m_tabs->currentWidget() == m_rttyPanel
        ? sigrep::snrTwoToneDb(
              db.constData(), int(db.size()), hzPerBin, double(m_rtty->markHz()), double(m_rtty->spaceHz()), 40.0)
        : sigrep::snrDb(db.constData(), int(db.size()), hzPerBin, hz, half);
    if (std::isnan(s))
        return;
    // A new signal frequency starts fresh rather than averaging two stations.
    if (std::isnan(m_snr) || std::abs(hz - m_snrHz) > half || !m_snrAge.isValid() || m_snrAge.elapsed() > 10000)
        m_snr = s;
    else
        m_snr += 0.15 * (s - m_snr);
    m_snrHz = hz;
    m_snrAge.start();
}

// Live readout in the top bar: the same measurement the QSO log uses, shown while it is
// fresh. Green from 10 dB (solid copy on most modes), amber 3-10 dB, red below 3 dB.
void MainWindow::updateSnrLabel()
{
    if (!m_snrLabel)
        return;
    QString text = tr("SNR --");
    QString style;
    QString tip;
    double half = 60;
    const double hz = currentAudioHz(&half);
    if (hz <= 0.0)
        tip = tr("SNR: this tab has no single signal frequency to measure.");
    else if (anyTransmitting() || (m_client && m_client->radioTransmitting()))
    {
        text = tr("SNR (TX)");
        tip = tr("SNR is measured while receiving.");
    }
    else if (!std::isnan(m_snr) && m_snrAge.isValid() && m_snrAge.elapsed() < 2000)
    {
        const int snr = int(std::lround(m_snr));
        if (m_snr < sigrep::kMinSnrDb)
            text = tr("SNR --"); // noise alone reads 0 +/- 3 dB: no signal to rate
        else
        {
            text = tr("SNR %1 dB").arg(snr);
            style = snr >= 10 ? QStringLiteral("color: #50d070; font-weight: bold;")
                              : QStringLiteral("color: #e0a030; font-weight: bold;");
        }
    }
    if (tip.isEmpty())
        tip = tr("Signal-to-noise of the signal at %1 Hz (+/- %2 Hz) on this tab: its strongest spectrum bin "
                 "against the typical strongest bin of same-width windows elsewhere in 300-2700 Hz, so noise "
                 "alone reads about 0 dB. RTTY measures the weaker of mark and space (both must be there). "
                 "Smoothed over about a second.\n"
                 "This is not WSJT-X's SNR (which is referred to a 2500 Hz bandwidth and reads much lower).\n"
                 "Green 10 dB and up, amber 3-10 dB; below 3 dB it shows -- (no signal above the noise) and the "
                 "QSO log leaves the SNR out of its signal report.")
                  .arg(qRound(hz))
                  .arg(qRound(half));
    if (m_snrLabel->text() != text)
        m_snrLabel->setText(text);
    if (m_snrLabel->styleSheet() != style)
        m_snrLabel->setStyleSheet(style);
    if (m_snrLabel->toolTip() != tip)
        m_snrLabel->setToolTip(tip);
}

void MainWindow::updateInputLevel()
{
    if (!m_inLevel)
        return;
    const double dt = m_inClock.isValid() ? std::clamp(m_inClock.restart() / 1000.0, 0.0, 2.0) : 0.3;
    if (!m_inClock.isValid())
        m_inClock.start();
    if (!m_client || m_client->state() == TciClient::State::Disconnected)
    {
        m_inLevel->setIdle(tr("--"));
        m_inHold.reset();
    }
    else if (anyTransmitting() || m_client->radioTransmitting())
    {
        // wfview sends silence for receive audio while transmitting
        m_inLevel->setIdle(tr("TX"));
        m_inHold.reset();
    }
    else if (m_inMeter.empty())
    {
        m_inLevel->setIdle(tr("no audio"));
        m_inHold.reset();
    }
    else
    {
        const double peak = m_inHold.update(m_inMeter.peakDb(), dt);
        m_inLevel->setLevel(m_inMeter.rmsDb(), peak);
    }
    m_inMeter.reset();
}

QString MainWindow::signalNote() const
{
    // Measured within the last minute of receiving (you may have transmitted since).
    const double snr = (m_snrAge.isValid() && m_snrAge.elapsed() < 60000) ? m_snr : std::nan("");
    return QString::fromStdString(sigrep::note(snr, m_client ? m_client->sMeterDbm() : std::nan("")));
}

QsoLogDock::Measured MainWindow::measuredReport() const
{
    QsoLogDock::Measured out;
    QWidget *w = m_tabs->currentWidget();
    if (w == m_sstvPanel)
    {
        const SstvEngine::RxReport r = m_sstv->lastReport();
        // The picture you are answering: the last one, if it ended in the last 15 minutes.
        if (!r.valid || !r.at.isValid() || r.at.secsTo(QDateTime::currentDateTimeUtc()) > 15 * 60)
            return out;
        int sDigit = 0;
        QString sHow;
        if (!std::isnan(m_sstvReportDbm))
        {
            sDigit = int(std::clamp(std::lround((m_sstvReportDbm + 127.0) / 6.0), 1L, 9L));
            sHow = tr("S-meter %1").arg(QString::fromStdString(sigrep::sUnits(m_sstvReportDbm)));
        }
        else if (!std::isnan(m_sstvReportSnr))
        {
            sDigit = psk::rsqStrength(m_sstvReportSnr);
            sHow = tr("SNR %1 dB (no S-meter)").arg(qRound(m_sstvReportSnr));
        }
        if (sDigit <= 0)
            return out; // no strength known: no report
        out.rst = QStringLiteral("%1%2%3").arg(r.r).arg(sDigit).arg(r.v);
        out.how = tr("RSV %1 from the %2 picture at %3Z: R%4 (%5 % of line syncs found), S%6 (%7), V%8 (picture "
                     "noise %9 of 255)")
                      .arg(out.rst, QLatin1String(sstv::info(r.mode).name), r.at.toString(QStringLiteral("HH:mm")))
                      .arg(r.r)
                      .arg(qRound(r.syncFraction * 100.0))
                      .arg(sDigit)
                      .arg(sHow)
                      .arg(r.v)
                      .arg(r.pixelNoise, 0, 'f', 1);
        return out;
    }
    if (w == m_pskPanel)
    {
        // Only while the signal is there (the box keeps the last report when it goes).
        if (anyTransmitting() || std::isnan(m_snr) || !m_snrAge.isValid() || m_snrAge.elapsed() > 2000
            || m_snr < sigrep::kMinSnrDb)
            return out;
        if (m_psk->rsqAgeMs() < 0 || m_psk->rsqAgeMs() > 3000)
            return out;
        const PskDemodulator::Rsq m = m_psk->rsq();
        if (m.phaseQuality < 0.0 || !m.idleSeen)
            return out; // Q needs idle reversals (the start or end of an over)
        const double copy = psk::copyFromQuality(m.phaseQuality);
        const int rd = psk::rsqReadability(copy), sd = psk::rsqStrength(m_snr), qd = psk::rsqQuality(m);
        out.rst = QStringLiteral("%1%2%3").arg(rd).arg(sd).arg(qd);
        const QString imd
            = m.imdBelowNoise ? tr("IMD better than %1 dB").arg(qRound(m.imdDb)) : tr("IMD %1 dB").arg(qRound(m.imdDb));
        out.how = tr("RSQ %1: R%2 (about %3 % copy, phase quality %4), S%5 (trace %6 dB over the noise), Q%7 (%8)")
                      .arg(out.rst)
                      .arg(rd)
                      .arg(qRound(copy * 100.0))
                      .arg(m.phaseQuality, 0, 'f', 2)
                      .arg(sd)
                      .arg(qRound(m_snr))
                      .arg(qd)
                      .arg(imd);
        out.comment = imd;
        return out;
    }
    return out;
}

void MainWindow::editCallLookup()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Callsign lookup"));
    auto *form = new QFormLayout(&dlg);
    auto *intro = new QLabel(tr("Fills in Name, QTH and Grid in the QSO log when you enter a call (only boxes that "
                                "are empty). <b>QRZ</b> uses your QRZ.com username and password (not the logbook "
                                "API key); without a QRZ XML subscription QRZ gives name and address but no grid. "
                                "<b>HamQTH</b> is free with a hamqth.com account."));
    intro->setWordWrap(true);
    intro->setTextFormat(Qt::RichText);
    form->addRow(intro);
    auto *svc = new QComboBox();
    svc->addItem(tr("Off"), int(CallLookup::Service::Off));
    svc->addItem(tr("QRZ.com (XML)"), int(CallLookup::Service::Qrz));
    svc->addItem(tr("HamQTH (free)"), int(CallLookup::Service::HamQth));
    svc->setCurrentIndex(svc->findData(int(m_lookup->service())));
    form->addRow(tr("Look up on"), svc);
    auto *user = new QLineEdit(m_lookup->user());
    user->setPlaceholderText(tr("your login name (usually your call)"));
    form->addRow(tr("Username"), user);
    auto *pass = new QLineEdit();
    pass->setEchoMode(QLineEdit::Password);
    const auto passHint = [pass, svc]()
    {
        const auto s = CallLookup::Service(svc->currentData().toInt());
        pass->setEnabled(s != CallLookup::Service::Off);
        pass->setPlaceholderText(s != CallLookup::Service::Off && SecretStore::has(CallLookup::secretName(s))
                                     ? tr("saved (type to change)")
                                     : tr("password"));
    };
    passHint();
    connect(svc, &QComboBox::currentIndexChanged, &dlg, passHint);
    form->addRow(tr("Password"), pass);
    auto *store = new QLabel(tr("The password is kept in Windows Credential Manager (encrypted under your Windows "
                                "login), never in a file. It is sent only to the callbook you choose, over HTTPS."));
    store->setWordWrap(true);
    form->addRow(store);
    auto *testRow = new QHBoxLayout();
    auto *test = new QPushButton(tr("Save and test"));
    auto *forget = new QPushButton(tr("Forget password"));
    testRow->addWidget(test);
    testRow->addWidget(forget);
    testRow->addStretch(1);
    form->addRow(testRow);
    auto *result = new QLabel(m_lookup->statusText());
    result->setWordWrap(true);
    form->addRow(result);
    const auto apply = [this, svc, user, pass]()
    {
        QString pw = pass->text();
        pass->clear();
        m_lookup->setConfig(CallLookup::Service(svc->currentData().toInt()), user->text(), pw); // wipes pw
    };
    connect(test,
            &QPushButton::clicked,
            &dlg,
            [this, apply, result, passHint]()
            {
                apply();
                passHint();
                result->setStyleSheet(QString());
                result->setText(tr("Testing..."));
                m_lookup->test(m_psk->myCall());
            });
    connect(forget,
            &QPushButton::clicked,
            &dlg,
            [this, passHint, result]()
            {
                m_lookup->forgetPassword();
                passHint();
                result->setText(m_lookup->statusText());
            });
    connect(m_lookup,
            &CallLookup::testResult,
            &dlg,
            [result](bool pass, const QString &text)
            {
                result->setStyleSheet(pass ? QStringLiteral("color: white; background: #2e8b3a; padding: 2px;")
                                           : QStringLiteral("color: white; background: #b03030; padding: 2px;"));
                result->setText(text);
            });
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() == QDialog::Accepted
        && (CallLookup::Service(svc->currentData().toInt()) != m_lookup->service()
            || user->text().trimmed() != m_lookup->user() || !pass->text().isEmpty()))
        apply();
    QString leftover = pass->text();
    wipe(leftover);
    pass->clear();
}

// The sub-mode of the tab in use, as the PSK Reporter / ADIF mode needs it.
QString MainWindow::currentSubMode() const
{
    QWidget *w = m_tabs->currentWidget();
    if (w == m_pskPanel)
        return QString::fromLatin1(psk::speedName(m_psk->speed()));
    if (w == m_oliviaPanel)
        return m_olivia->modeName();
    if (w == m_mt63Panel)
        return m_mt63->modeName();
    if (w == m_ftPanel)
        return QString::fromLatin1(m_ft->modeInfo().name);
    return QString();
}
