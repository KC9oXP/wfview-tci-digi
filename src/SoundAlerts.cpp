#include "SoundAlerts.h"

#include "AlertAudio.h"
#include "audioresampler.h"
#include "cwtxcore.h"
#include "wavfile.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtEndian>
#include <algorithm>
#include <cmath>

using alerts::Event;

namespace
{
constexpr int kMaxWaiting = 4; // more than this is stale news; the oldest go
constexpr qint64 kStaleMs = 120000; // an alert held longer than this by a transmission is dropped
constexpr double kPi = 3.14159265358979323846;

const char *const kEventKeys[alerts::EventCount]
    = {"Calling", "Watched", "PictureStart", "PictureDone", "Logged", "AutoLogged", "TxStopped", "NoPower", "LinkLost", "CautionSwr", "HighSwr", "HighAlc"};

// The samples of one of the built-in clips (24 kHz, 16-bit, mono WAV).
QByteArray clip(const QString &name)
{
    QFile f(QStringLiteral(":/sounds/%1.wav").arg(name));
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    const QByteArray d = f.readAll();
    // Chunks after "RIFF....WAVE".
    for (qsizetype i = 12; i + 8 <= d.size();)
    {
        const quint32 n = qFromLittleEndian<quint32>(d.constData() + i + 4);
        if (d.mid(i, 4) == "data")
            return d.mid(i + 8, n);
        i += 8 + qsizetype(n) + (n & 1);
    }
    return QByteArray();
}

QByteArray silence(double sec)
{
    return QByteArray(2 * int(sec * SoundAlerts::sampleRate), '\0');
}

std::string morseCode(char c)
{
    const char *code = cw::morse(c);
    return code ? code : "";
}

QByteArray morse(const QString &text, int wpm)
{
    const int dit = int(1.2 / std::clamp(wpm, 5, 60) * SoundAlerts::sampleRate);
    const int edge = SoundAlerts::sampleRate * 6 / 1000;
    QByteArray out;
    for (const QChar &ch : text)
    {
        const std::string code = morseCode(ch.toLatin1());
        for (char c : code)
        {
            const int n = dit * (c == '-' ? 3 : 1);
            QByteArray el(2 * n, '\0');
            auto *p = reinterpret_cast<qint16 *>(el.data());
            for (int i = 0; i < n; ++i)
            {
                const double e = std::min({1.0, double(i) / edge, double(n - 1 - i) / edge});
                p[i] = qint16(8200 * (0.5 - 0.5 * std::cos(kPi * e)) * std::sin(2 * kPi * 650.0 * i / SoundAlerts::sampleRate));
            }
            out += el + QByteArray(2 * dit, '\0');
        }
        out += QByteArray(4 * dit, '\0');
    }
    return out;
}

QString titleOf(Event e)
{
    switch (e)
    {
    case alerts::Calling:
        return SoundAlerts::tr("Someone is calling you");
    case alerts::Watched:
        return SoundAlerts::tr("A call you are watching for");
    case alerts::PictureStart:
        return SoundAlerts::tr("SSTV picture starting");
    case alerts::PictureDone:
        return SoundAlerts::tr("SSTV picture received");
    case alerts::Logged:
        return SoundAlerts::tr("QSO logged");
    case alerts::AutoLogged:
        return SoundAlerts::tr("QSO logged by Auto log");
    case alerts::TxStopped:
        return SoundAlerts::tr("FT8/FT4 transmit stopped by the watchdog");
    case alerts::NoPower:
        return SoundAlerts::tr("No output power");
    case alerts::LinkLost:
        return SoundAlerts::tr("Connection to wfview lost");
    case alerts::CautionSwr:
        return SoundAlerts::tr("SWR caution (level 1)");
    case alerts::HighSwr:
        return SoundAlerts::tr("High SWR (level 2)");
    case alerts::HighAlc:
        return SoundAlerts::tr("High ALC");
    case alerts::EventCount:
        break;
    }
    return QString();
}

QString tipOf(Event e)
{
    if (e == alerts::Logged)
        return SoundAlerts::tr("A QSO you log yourself: Log QSO, or Yes when FT8/FT4 asks.");
    if (e == alerts::AutoLogged)
        return SoundAlerts::tr("A QSO logged without asking: Auto log on FT8/FT4, Auto log on 73 on the other tabs.");
    return QString();
}

// Rows with cockpit style callouts to choose from.
bool hasStyles(Event e)
{
    return e == alerts::CautionSwr || e == alerts::HighSwr || e == alerts::HighAlc;
}

bool hasModes(Event e)
{
    return e == alerts::Calling || e == alerts::Watched;
}
} // namespace

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

void AlertConfig::load(QSettings *s)
{
    const AlertConfig d;
    s->beginGroup(QStringLiteral("Alerts"));
    on = s->value(QStringLiteral("On"), false).toBool();
    watch = s->value(QStringLiteral("Watch")).toString();
    voiceName = s->value(QStringLiteral("Voice")).toString() == QLatin1String("woman") ? QStringLiteral("woman")
                                                                                       : QStringLiteral("man");
    chimeStyle = s->value(QStringLiteral("ChimeStyle"), d.chimeStyle).toString();
    if (chimeStyle != QLatin1String("soft-bell") && chimeStyle != QLatin1String("radio-beep"))
        chimeStyle = d.chimeStyle;
    volume = std::clamp(s->value(QStringLiteral("Volume"), d.volume).toInt(), 0, 100);
    morseWpm = std::clamp(s->value(QStringLiteral("MorseWpm"), d.morseWpm).toInt(), 10, 50);
    device = s->value(QStringLiteral("Device")).toString();
    voiceFolder = s->value(QStringLiteral("VoiceFolder")).toString();
    onlyInBackground = s->value(QStringLiteral("OnlyInBackground"), false).toBool();
    ftFirstOnly = s->value(QStringLiteral("FtFirstOnly"), false).toBool();
    repeatMin = std::clamp(s->value(QStringLiteral("RepeatMin"), d.repeatMin).toInt(), 1, 60);
    // The first 1.0.3 test builds had one Airbus tick for both SWR levels and one for the ALC.
    const bool oldSwr = s->value(QStringLiteral("AirbusSwr"), false).toBool();
    const bool oldAlc = s->value(QStringLiteral("AirbusAlc"), false).toBool();
    for (int e = 0; e < alerts::EventCount; ++e)
    {
        s->beginGroup(QLatin1String(kEventKeys[e]));
        if (hasStyles(Event(e)))
        {
            const bool old = e == alerts::HighAlc ? oldAlc : oldSwr;
            const QString st = s->value(QStringLiteral("Style"), old ? QStringLiteral("airbus") : QString()).toString();
            rows[e].style = st == QLatin1String("airbus") || st == QLatin1String("boeing") ? st : QString();
        }
        chimeFile[e] = s->value(QStringLiteral("ChimeFile")).toString();
        voiceFile[e] = s->value(QStringLiteral("VoiceFile")).toString();
        rows[e].chime = s->value(QStringLiteral("Chime"), false).toBool();
        rows[e].voice = s->value(QStringLiteral("Voice"), false).toBool();
        rows[e].morse = alerts::hasMorse(Event(e)) && s->value(QStringLiteral("Morse"), false).toBool();
        rows[e].spell = hasModes(Event(e)) && s->value(QStringLiteral("Spell"), false).toBool();
        const QStringList m = s->value(QStringLiteral("Modes")).toStringList();
        rows[e].modes = QSet<QString>(m.begin(), m.end());
        // Auto log has had its own row since 1.0.6; until it is set, it sounds as "QSO logged" does.
        if (e == alerts::AutoLogged && !s->contains(QStringLiteral("Chime")))
        {
            rows[e] = rows[alerts::Logged];
            chimeFile[e] = chimeFile[alerts::Logged];
            voiceFile[e] = voiceFile[alerts::Logged];
        }
        s->endGroup();
    }
    s->endGroup();
}

void AlertConfig::save(QSettings *s) const
{
    s->beginGroup(QStringLiteral("Alerts"));
    s->setValue(QStringLiteral("On"), on);
    s->setValue(QStringLiteral("Watch"), watch);
    s->setValue(QStringLiteral("Voice"), voiceName);
    s->setValue(QStringLiteral("ChimeStyle"), chimeStyle);
    s->setValue(QStringLiteral("Volume"), volume);
    s->setValue(QStringLiteral("MorseWpm"), morseWpm);
    s->setValue(QStringLiteral("Device"), device);
    s->setValue(QStringLiteral("VoiceFolder"), voiceFolder);
    s->setValue(QStringLiteral("OnlyInBackground"), onlyInBackground);
    s->setValue(QStringLiteral("RepeatMin"), repeatMin);
    s->setValue(QStringLiteral("FtFirstOnly"), ftFirstOnly);
    for (int e = 0; e < alerts::EventCount; ++e)
    {
        s->beginGroup(QLatin1String(kEventKeys[e]));
        s->setValue(QStringLiteral("ChimeFile"), chimeFile[e]);
        s->setValue(QStringLiteral("VoiceFile"), voiceFile[e]);
        s->setValue(QStringLiteral("Chime"), rows[e].chime);
        s->setValue(QStringLiteral("Voice"), rows[e].voice);
        if (alerts::hasMorse(Event(e)))
            s->setValue(QStringLiteral("Morse"), rows[e].morse);
        if (hasStyles(Event(e)))
            s->setValue(QStringLiteral("Style"), rows[e].style);
        if (hasModes(Event(e)))
        {
            QStringList m(rows[e].modes.begin(), rows[e].modes.end());
            m.sort();
            s->setValue(QStringLiteral("Modes"), m);
            s->setValue(QStringLiteral("Spell"), rows[e].spell);
        }
        s->endGroup();
    }
    s->endGroup();
}

// ---------------------------------------------------------------------------
// Alerts
// ---------------------------------------------------------------------------

SoundAlerts::SoundAlerts(QSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
    m_audio = new AlertAudio(this);
    m_cfg.load(settings);
    m_silent = qApp && qApp->property("silentAlerts").toBool(); // set by the end-to-end test
    m_calls.watch = alerts::watchList(m_cfg.watch.toStdString());
    connect(m_audio,
            &AlertAudio::finished,
            this,
            [this](const QString &error)
            {
                if (!error.isEmpty() && error != m_lastError)
                    emit message(tr("Sound alert: %1.").arg(error));
                m_lastError = error;
                next();
            });
    // Your call with no "DE <call>" after it, and alerts that waited for the end of a transmission.
    m_tick.setInterval(500);
    connect(&m_tick,
            &QTimer::timeout,
            this,
            [this]()
            {
                if (!m_cfg.on)
                    return;
                hits(m_calls.tick(QDateTime::currentSecsSinceEpoch()), QString());
                next();
            });
    m_tick.start();
}

const QStringList &SoundAlerts::modeKeys()
{
    static const QStringList keys = {QStringLiteral("FT"),
                                     QStringLiteral("CW"),
                                     QStringLiteral("RTTY"),
                                     QStringLiteral("PSK"),
                                     QStringLiteral("Olivia"),
                                     QStringLiteral("MT63"),
                                     QStringLiteral("AMTOR")};
    return keys;
}

void SoundAlerts::setMyCall(const QString &call)
{
    m_myCall = call.trimmed().toUpper();
    m_calls.myCall = m_myCall.toStdString();
}

void SoundAlerts::setConfig(const AlertConfig &c)
{
    m_cfg = c;
    m_cfg.save(m_settings);
    m_calls.watch = alerts::watchList(m_cfg.watch.toStdString());
    m_calls.clear();
    m_limit.clear();
    m_toldProblems.clear();
    if (!m_cfg.on)
        m_queue.clear();
}

void SoundAlerts::receivedText(const QString &stream, const QString &text)
{
    if (!wants(alerts::Calling) && !wants(alerts::Watched))
        return;
    const QString mode = stream.section(QLatin1Char('#'), 0, 0);
    // A mode ticked for neither is not followed at all (its "someone is calling" comes from tick()).
    if (!(wants(alerts::Calling) && m_cfg.rows[alerts::Calling].modes.contains(mode))
        && !(wants(alerts::Watched) && m_cfg.rows[alerts::Watched].modes.contains(mode)))
        return;
    hits(m_calls.text(stream.toStdString(), text.toStdString(), QDateTime::currentSecsSinceEpoch()), mode);
}

void SoundAlerts::ftDecoded(const QString &msg)
{
    if (wants(alerts::Calling) || wants(alerts::Watched))
        hits(m_calls.ft(msg.toStdString()), QStringLiteral("FT"));
}

void SoundAlerts::hits(const std::vector<alerts::Hit> &list, const QString &mode)
{
    // A watched station that is calling you gets one alert, not two.
    QSet<QString> told;
    for (const alerts::Hit &h : list)
    {
        const QString call = QString::fromStdString(h.call);
        const QString m = mode.isEmpty() ? QString::fromStdString(h.stream).section(QLatin1Char('#'), 0, 0) : mode;
        if (h.event == alerts::Calling && wants(h.event) && m_cfg.rows[h.event].modes.contains(m))
            told.insert(call);
        else if (h.event == alerts::Watched && told.contains(call))
            continue;
        const bool ftCall = h.event == alerts::Calling && m == QLatin1String("FT");
        if (ftCall && m_cfg.ftFirstOnly && h.signoff)
            continue; // the end of a QSO is not a new call
        trigger(h.event, call, m, ftCall && !m_cfg.ftFirstOnly);
    }
}

void SoundAlerts::trigger(Event e, const QString &call, const QString &mode, bool always)
{
    if (!wants(e))
        return;
    if (hasModes(e))
    {
        if (!m_cfg.rows[e].modes.contains(mode))
            return;
    }
    if (m_cfg.onlyInBackground && QApplication::activeWindow())
    {
        emit message(tr("Sound alert not played, a TCI Digi window is in use: %1 %2").arg(titleOf(e), call).trimmed());
        return;
    }
    if (hasModes(e)
        && !m_limit.due(e, call.toStdString(), QDateTime::currentSecsSinceEpoch(), m_cfg.repeatMin * 60)
        && !always)
        return;
    // Level 2 does not wait for the caution of level 1 to finish.
    if (e == alerts::HighSwr)
    {
        m_queue.removeIf([](const Waiting &q) { return q.event == alerts::CautionSwr; });
        if (m_audio->busy() && m_playing == alerts::CautionSwr)
            m_audio->stop();
    }
    const Waiting w{e, call, QDateTime::currentMSecsSinceEpoch()};
    if (alerts::urgent(e))
        m_queue.prepend(w);
    else
        m_queue.append(w);
    while (m_queue.size() > kMaxWaiting)
        m_queue.removeAt(alerts::urgent(m_queue.first().event) ? 1 : 0);
    next();
}

void SoundAlerts::next()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (!m_queue.isEmpty() && now - m_queue.first().atMs > kStaleMs)
        m_queue.removeFirst();
    if (m_queue.isEmpty() || m_audio->busy())
        return;
    const bool tx = m_transmitting && m_transmitting();
    int i = 0;
    while (i < m_queue.size() && tx && alerts::waitsForTx(m_queue.at(i).event))
        ++i;
    if (i == m_queue.size())
        return; // all wait for the end of the transmission; the timer looks again
    const Waiting w = m_queue.takeAt(i);
    QStringList problems;
    const QByteArray pcm = render(m_cfg, w.event, w.call, m_myCall, &problems);
    for (const QString &p : problems)
        if (!m_toldProblems.contains(p))
        {
            m_toldProblems << p;
            emit message(tr("Sound alert: %1. The built-in sound is played instead.").arg(p));
        }
    if (pcm.isEmpty())
        return;
    m_playing = w.event;
    emit message(tr("Sound alert: %1 %2").arg(titleOf(w.event), w.call).trimmed());
    emit playing(w.event, w.call);
    if (!m_silent)
        m_audio->play(pcm, sampleRate, m_cfg.device);
}

QByteArray SoundAlerts::loadFile(const QString &path, QString *error)
{
    const auto fail = [error](const QString &why)
    {
        if (error)
            *error = why;
        return QByteArray();
    };
    const QFileInfo fi(path);
    if (!fi.isFile())
        return fail(tr("the file is not there"));
    if (fi.size() > 50 * 1024 * 1024)
        return fail(tr("the file is too big (50 MB at most)"));
    std::vector<float> in, out;
    double rate = 0.0;
    std::string err;
    if (!wav::read(path.toUtf8().toStdString(), in, rate, err))
        return fail(QString::fromStdString(err));
    if (in.empty() || rate < 1000.0)
        return fail(tr("there is no sound in it"));
    in.resize(std::min(in.size(), size_t(30 * rate)));
    AudioResampler(rate, sampleRate).process(in.data(), in.size(), out);
    QByteArray pcm(qsizetype(out.size() * 2), '\0');
    auto *p = reinterpret_cast<qint16 *>(pcm.data());
    for (size_t i = 0; i < out.size(); ++i)
        p[i] = std::isfinite(out[i]) ? qint16(std::lround(std::clamp(double(out[i]), -1.0, 1.0) * 32767.0)) : qint16(0);
    return pcm;
}

int SoundAlerts::exportVoice(const QString &voiceName, const QString &folder)
{
    int n = 0;
    const QDir from(QStringLiteral(":/sounds/") + voiceName);
    for (const QString &name : from.entryList({QStringLiteral("*.wav")}, QDir::Files))
    {
        const QString to = QDir(folder).filePath(name);
        // Never over a file that is there: it may be the user's own recording.
        if (!QFileInfo::exists(to) && QFile::copy(from.filePath(name), to))
        {
            QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner | QFile::WriteUser);
            ++n;
        }
    }
    return n;
}

QByteArray SoundAlerts::render(
    const AlertConfig &c, Event e, const QString &call, const QString &myCall, QStringList *problems)
{
    // An own file if there is one that works, else empty.
    const auto own = [problems](const QString &path)
    {
        if (path.isEmpty())
            return QByteArray();
        QString err;
        const QByteArray d = loadFile(path, &err);
        if (d.isEmpty() && problems)
            problems->append(QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), err));
        return d;
    };
    const AlertConfig::Row &r = c.rows[e];
    QByteArray pcm;
    if (r.chime)
    {
        pcm = own(c.chimeFile[e]);
        if (pcm.isEmpty())
            pcm = clip(QStringLiteral("chime-%1/%2").arg(c.chimeStyle, QString::fromStdString(alerts::chime(e))));
    }
    if (r.voice)
    {
        if (!pcm.isEmpty())
            pcm += silence(0.05);
        // The alert's own file; the callsign in phonetics is put together from single clips instead.
        QByteArray whole = hasModes(e) && r.spell ? QByteArray() : own(c.voiceFile[e]);
        if (whole.isEmpty() && !r.style.isEmpty())
            whole = clip(r.style + QLatin1Char('/') + QString::fromStdString(alerts::clips(e, std::string(), false).front()));
        if (!whole.isEmpty())
            pcm += whole;
        else
            for (const std::string &name : alerts::clips(e, call.toStdString(), r.spell))
            {
                const QString n = QString::fromStdString(name);
                QByteArray part;
                // Not every clip has to be in the own folder; the voice chosen fills in.
                const QString f = QDir(c.voiceFolder).filePath(n + QStringLiteral(".wav"));
                if (!c.voiceFolder.isEmpty() && QFileInfo(f).isFile())
                    part = own(f);
                pcm += (part.isEmpty() ? clip(c.voiceName + QLatin1Char('/') + n) : part) + silence(0.02);
            }
    }
    if (r.morse)
    {
        if (!pcm.isEmpty())
            pcm += silence(0.3);
        pcm += morse(QString::fromStdString(alerts::morseText(e, call.toStdString(), myCall.toStdString())), c.morseWpm);
    }
    if (pcm.isEmpty())
        return pcm;
    // Squared, so the slider's middle sounds like half as loud.
    const double g = c.volume / 100.0 * c.volume / 100.0;
    auto *p = reinterpret_cast<qint16 *>(pcm.data());
    for (qsizetype i = 0; i < pcm.size() / 2; ++i)
        p[i] = qint16(std::lround(p[i] * g));
    // A sound device waking up swallows the first moment.
    return silence(0.15) + pcm + silence(0.1);
}

// ---------------------------------------------------------------------------
// Options > Sound alerts...
// ---------------------------------------------------------------------------

void SoundAlerts::editSettings(QWidget *parent)
{
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("soundAlertsDialog"));
    dlg.setWindowTitle(tr("Sound alerts"));
    // The rows scroll on a small screen; OK and Cancel stay in view.
    auto *outer = new QVBoxLayout(&dlg);
    auto *scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget();
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(0, 0, 6, 0);
    // The switch for all of it: big, red or green, and above the part that scrolls.
    auto *master = new QPushButton();
    master->setObjectName(QStringLiteral("alertsOn"));
    master->setCheckable(true);
    master->setAutoDefault(false);
    master->setChecked(m_cfg.on);
    QFont bold = dlg.font();
    bold.setBold(true);
    master->setMinimumHeight(40);
    master->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #8a2020; color: white; border: 1px solid #c04040; border-radius: 4px;"
        " font-weight: bold; padding: 6px; }"
        "QPushButton:hover { border-color: #ff8080; }"
        "QPushButton:checked { background-color: #1d6a33; border-color: #2f9a4c; }"
        "QPushButton:checked:hover { border-color: #5fd07c; }"));
    const auto showMaster = [master]()
    {
        master->setText(master->isChecked() ? tr("Sound alerts are ON")
                                            : tr("Sound alerts are OFF - click here to turn them on"));
    };
    showMaster();
    connect(master, &QPushButton::toggled, &dlg, showMaster);
    outer->insertWidget(0, master);
    auto *intro = new QLabel(tr("Tick what you want to hear, and when. With more than one ticked, the chime comes first, "
                                "then the voice, then the Morse. Alerts are never sent to the radio. Pictures and "
                                "logged QSOs wait until you stop transmitting."));
    intro->setWordWrap(true);
    v->addWidget(intro);

    struct RowUi
    {
        QCheckBox *chime = nullptr, *voice = nullptr, *morse = nullptr;
        QList<QCheckBox *> modes;
        QCheckBox *spell = nullptr;
        QComboBox *style = nullptr;
        QPushButton *test = nullptr;
    };
    RowUi ui[alerts::EventCount];
    auto *box = new QWidget();
    auto *g = new QGridLayout(box);
    g->setContentsMargins(0, 4, 0, 4);
    g->setHorizontalSpacing(14);
    g->setColumnStretch(0, 1);
    int row = 0;
    const QString heads[] = {tr("Alert"), tr("Chime"), tr("Voice"), tr("Morse")};
    for (int c = 0; c < 4; ++c)
    {
        auto *l = new QLabel(heads[c]);
        l->setFont(bold);
        g->addWidget(l, row, c, c == 0 ? Qt::AlignLeft : Qt::AlignHCenter);
    }
    ++row;
    auto *watch = new QLineEdit(m_cfg.watch);
    watch->setObjectName(QStringLiteral("alertsWatch"));
    watch->setPlaceholderText(tr("Calls to watch for, for example: W1AW 3Y0J VK9*"));
    watch->setToolTip(tr("Calls separated by spaces or commas. VK9* means every call that starts with VK9."));
    auto *firstOnly = new QCheckBox(tr("FT8/FT4: only the first message of each station"));
    firstOnly->setObjectName(QStringLiteral("alertsFtFirstOnly"));
    firstOnly->setToolTip(tr("Not ticked: every message with your call in it, whoever sent it and whatever it says "
                             "(grid, report, RR73, 73, free text)."));
    firstOnly->setChecked(m_cfg.ftFirstOnly);
    for (int i = 0; i < alerts::EventCount; ++i)
    {
        const Event e = Event(i);
        const QString title = titleOf(e);
        if (hasStyles(e))
        {
            ui[i].style = new QComboBox();
            ui[i].style->setObjectName(QStringLiteral("alert%1Style").arg(QLatin1String(kEventKeys[i])));
            ui[i].style->setAccessibleName(tr("%1: voice style").arg(title));
            ui[i].style->addItem(tr("Normal voice"), QString());
            ui[i].style->addItem(tr("Airbus style"), QStringLiteral("airbus"));
            ui[i].style->addItem(tr("Boeing style"), QStringLiteral("boeing"));
            ui[i].style->setCurrentIndex(std::max(0, ui[i].style->findData(m_cfg.rows[i].style)));
            ui[i].style->setToolTip(tr("What is played when Voice is ticked. Each row has its own choice."));
            auto *t = new QHBoxLayout();
            t->addWidget(new QLabel(title), 1);
            t->addWidget(ui[i].style);
            g->addLayout(t, row, 0);
        }
        else
        {
            auto *l = new QLabel(title);
            l->setToolTip(tipOf(e));
            g->addWidget(l, row, 0);
        }
        const auto tick = [&](int col, bool on, const char *name, const QString &what)
        {
            auto *b = new QCheckBox();
            b->setChecked(on);
            b->setObjectName(QStringLiteral("alert%1%2").arg(QLatin1String(kEventKeys[i]), QLatin1String(name)));
            b->setAccessibleName(title + QStringLiteral(": ") + what);
            g->addWidget(b, row, col, Qt::AlignHCenter);
            return b;
        };
        ui[i].chime = tick(1, m_cfg.rows[i].chime, "Chime", heads[1]);
        ui[i].voice = tick(2, m_cfg.rows[i].voice, "Voice", heads[2]);
        if (alerts::hasMorse(e))
            ui[i].morse = tick(3, m_cfg.rows[i].morse, "Morse", heads[3]);
        ui[i].test = new QPushButton(tr("Test"));
        ui[i].test->setObjectName(QStringLiteral("alert%1Test").arg(QLatin1String(kEventKeys[i])));
        ui[i].test->setAutoDefault(false);
        g->addWidget(ui[i].test, row, 4);
        ++row;
        if (e == alerts::Watched)
        {
            auto *w = new QHBoxLayout();
            w->setContentsMargins(20, 0, 0, 0);
            w->addWidget(watch);
            g->addLayout(w, row++, 0, 1, 5);
        }
        if (hasModes(e))
        {
            auto *m = new QHBoxLayout();
            m->setContentsMargins(20, 0, 0, 0);
            m->setSpacing(12);
            m->addWidget(new QLabel(tr("in")));
            for (const QString &key : modeKeys())
            {
                auto *b = new QCheckBox(key == QLatin1String("FT") ? QStringLiteral("FT8/FT4") : key);
                b->setObjectName(QStringLiteral("alert%1Mode%2").arg(QLatin1String(kEventKeys[i]), key));
                b->setProperty("mode", key);
                if (key == QLatin1String("Olivia"))
                    b->setToolTip(tr("Olivia and Contestia"));
                b->setChecked(m_cfg.rows[i].modes.contains(key));
                m->addWidget(b);
                ui[i].modes << b;
            }
            m->addStretch(1);
            g->addLayout(m, row++, 0, 1, 5);
            auto *o = new QHBoxLayout();
            o->setContentsMargins(20, 0, 0, 8);
            o->setSpacing(18);
            ui[i].spell = new QCheckBox(tr("Voice says the callsign in phonetics"));
            ui[i].spell->setObjectName(QStringLiteral("alert%1Spell").arg(QLatin1String(kEventKeys[i])));
            ui[i].spell->setToolTip(e == alerts::Calling
                                        ? tr("Ticked: \"Whiskey one Alpha Whiskey is calling you\". Not ticked: \"Calling you\".")
                                        : tr("Ticked: \"Whiskey one Alpha Whiskey heard\". Not ticked: \"Watched call heard\"."));
            ui[i].spell->setChecked(m_cfg.rows[i].spell);
            o->addWidget(ui[i].spell);
            if (e == alerts::Calling)
                o->addWidget(firstOnly);
            o->addStretch(1);
            g->addLayout(o, row++, 0, 1, 5);
        }
    }
    v->addWidget(box);
    auto *hint = new QLabel();
    hint->setObjectName(QStringLiteral("alertsHint"));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #d08a20;"));
    v->addWidget(hint);
    auto *line = new QFrame();
    line->setFrameShape(QFrame::HLine);
    v->addWidget(line);

    auto *f = new QFormLayout();
    auto *voice = new QComboBox();
    voice->setObjectName(QStringLiteral("alertsVoice"));
    voice->addItem(tr("Man"), QStringLiteral("man"));
    voice->addItem(tr("Woman"), QStringLiteral("woman"));
    voice->setCurrentIndex(voice->findData(m_cfg.voiceName));
    voice->setToolTip(tr("The voices speak English."));
    f->addRow(tr("Voice"), voice);
    auto *style = new QComboBox();
    style->setObjectName(QStringLiteral("alertsChime"));
    style->addItem(tr("Marimba"), QStringLiteral("marimba"));
    style->addItem(tr("Soft bell"), QStringLiteral("soft-bell"));
    style->addItem(tr("Radio beep"), QStringLiteral("radio-beep"));
    style->setCurrentIndex(style->findData(m_cfg.chimeStyle));
    f->addRow(tr("Chime"), style);
    AlertConfig ownSounds = m_cfg; // only its files are used
    auto *ownBtn = new QPushButton(tr("My own sounds..."));
    ownBtn->setObjectName(QStringLiteral("alertsOwn"));
    ownBtn->setAutoDefault(false);
    ownBtn->setToolTip(tr("Use your own WAV files for the chimes and the voice."));
    auto *ownText = new QLabel();
    const auto showOwn = [&ownSounds, ownText]()
    {
        int n = 0;
        for (int i = 0; i < alerts::EventCount; ++i)
            n += !ownSounds.chimeFile[i].isEmpty() + !ownSounds.voiceFile[i].isEmpty();
        QStringList t;
        if (n > 0)
            t << tr("%n own file(s)", "", n);
        if (!ownSounds.voiceFolder.isEmpty())
            t << tr("own voice folder");
        ownText->setText(t.isEmpty() ? tr("none, the built-in sounds are used") : t.join(QStringLiteral(", ")));
    };
    showOwn();
    connect(ownBtn,
            &QPushButton::clicked,
            &dlg,
            [&]()
            {
                ownSounds.voiceName = voice->currentData().toString();
                ownSounds.volume = 100;
                if (editOwnSounds(&dlg, ownSounds))
                    showOwn();
            });
    auto *ownRow = new QHBoxLayout();
    ownRow->addWidget(ownBtn);
    ownRow->addWidget(ownText, 1);
    f->addRow(tr("Own sounds"), ownRow);
    auto *wpm = new QSpinBox();
    wpm->setRange(10, 50);
    wpm->setValue(m_cfg.morseWpm);
    wpm->setSuffix(tr(" WPM"));
    wpm->setToolTip(tr("Sends the call that was heard, PIC for a picture, TU for a logged QSO."));
    f->addRow(tr("Morse"), wpm);
    auto *vol = new QSlider(Qt::Horizontal);
    vol->setObjectName(QStringLiteral("alertsVolume"));
    vol->setRange(0, 100);
    vol->setValue(m_cfg.volume);
    auto *volText = new QLabel();
    volText->setMinimumWidth(volText->fontMetrics().horizontalAdvance(QStringLiteral("100 %")));
    const auto showVol = [volText](int x) { volText->setText(QStringLiteral("%1 %").arg(x)); };
    showVol(vol->value());
    connect(vol, &QSlider::valueChanged, volText, showVol);
    auto *volRow = new QHBoxLayout();
    volRow->addWidget(vol, 1);
    volRow->addWidget(volText);
    f->addRow(tr("Volume"), volRow);
    auto *dev = new QComboBox();
    dev->setObjectName(QStringLiteral("alertsDevice"));
    dev->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    dev->setMinimumContentsLength(30);
    dev->addItem(tr("Default sound device"), QString());
    for (const QString &d : AlertAudio::devices())
        dev->addItem(d, d);
    if (!m_cfg.device.isEmpty() && dev->findData(m_cfg.device) < 0)
        dev->addItem(tr("%1 (not there now)").arg(m_cfg.device), m_cfg.device);
    dev->setCurrentIndex(dev->findData(m_cfg.device));
    f->addRow(tr("Play on"), dev);
    auto *devNote = new QLabel(tr("Choose your speakers or headphones, not the radio's own USB sound device: with VOX or "
                                  "a USB data mode the radio could transmit what is played there."));
    devNote->setWordWrap(true);
    f->addRow(QString(), devNote);
    auto *bg = new QCheckBox(tr("Only when TCI Digi is not the window in use"));
    bg->setObjectName(QStringLiteral("alertsBackground"));
    bg->setChecked(m_cfg.onlyInBackground);
    f->addRow(QString(), bg);
    auto *rep = new QSpinBox();
    rep->setRange(1, 60);
    rep->setValue(m_cfg.repeatMin);
    rep->setSuffix(tr(" min"));
    rep->setToolTip(tr("A station is told again only after it has not been heard for this long. Calls to you in FT8/FT4 "
                       "are told every time, unless only the first message is ticked above."));
    f->addRow(tr("Same caller again after"), rep);
    v->addLayout(f);

    const auto collect = [&]()
    {
        AlertConfig c;
        c.on = master->isChecked();
        for (int i = 0; i < alerts::EventCount; ++i)
        {
            c.rows[i].chime = ui[i].chime->isChecked();
            c.rows[i].voice = ui[i].voice->isChecked();
            if (ui[i].style)
                c.rows[i].style = ui[i].style->currentData().toString();
            c.rows[i].spell = ui[i].spell && ui[i].spell->isChecked();
            c.rows[i].morse = ui[i].morse && ui[i].morse->isChecked();
            for (const QCheckBox *b : ui[i].modes)
                if (b->isChecked())
                    c.rows[i].modes.insert(b->property("mode").toString());
        }
        c.watch = watch->text().trimmed().toUpper();
        for (int i = 0; i < alerts::EventCount; ++i)
        {
            c.chimeFile[i] = ownSounds.chimeFile[i];
            c.voiceFile[i] = ownSounds.voiceFile[i];
        }
        c.voiceFolder = ownSounds.voiceFolder;
        c.voiceName = voice->currentData().toString();
        c.chimeStyle = style->currentData().toString();
        c.volume = vol->value();
        c.morseWpm = wpm->value();
        c.device = dev->currentData().toString();
        c.onlyInBackground = bg->isChecked();
        c.repeatMin = rep->value();
        c.ftFirstOnly = firstOnly->isChecked();
        return c;
    };
    // Says why something ticked would stay silent.
    const auto refresh = [&]()
    {
        const AlertConfig c = collect();
        QStringList why;
        bool any = false;
        for (int i = 0; i < alerts::EventCount; ++i)
        {
            ui[i].test->setEnabled(c.rows[i].any());
            if (ui[i].spell)
                ui[i].spell->setEnabled(c.rows[i].voice);
            if (ui[i].style)
                ui[i].style->setEnabled(c.rows[i].voice);
            any = any || c.rows[i].any();
            if (c.rows[i].any() && hasModes(Event(i)) && c.rows[i].modes.isEmpty())
                why << tr("\"%1\": tick at least one mode.").arg(titleOf(Event(i)));
        }
        if (c.rows[alerts::Watched].any() && alerts::watchList(c.watch.toStdString()).empty())
            why << tr("\"%1\": enter the calls.").arg(titleOf(alerts::Watched));
        if (c.rows[alerts::Calling].any() && m_myCall.isEmpty())
            why << tr("\"%1\": enter My call in one of the tabs first.").arg(titleOf(alerts::Calling));
        if (any && !c.on)
            why.prepend(tr("Sound alerts are off, only Test is heard: click the red button at the top."));
        else if (c.on && !any)
            why << tr("Nothing is ticked yet, so nothing will be heard.");
        if (c.on && c.onlyInBackground)
            why << tr("Nothing is heard while you are using a TCI Digi window (ticked below).");
        hint->setText(why.join(QLatin1Char('\n')));
        hint->setVisible(!why.isEmpty());
    };
    for (QCheckBox *b : dlg.findChildren<QCheckBox *>())
        connect(b, &QCheckBox::toggled, &dlg, refresh);
    connect(master, &QPushButton::toggled, &dlg, refresh);
    connect(watch, &QLineEdit::textChanged, &dlg, refresh);
    refresh();
    auto *result = new QLabel();
    result->setWordWrap(true);
    result->hide();
    v->addWidget(result);
    AlertAudio testAudio;
    connect(&testAudio,
            &AlertAudio::finished,
            &dlg,
            [result](const QString &error)
            {
                result->setText(tr("Test: %1.").arg(error));
                result->setVisible(!error.isEmpty());
            });
    for (int i = 0; i < alerts::EventCount; ++i)
        connect(ui[i].test,
                &QPushButton::clicked,
                &dlg,
                [&, i]()
                {
                    if (testAudio.busy() || m_silent)
                        return;
                    const AlertConfig c = collect();
                    QString call = QStringLiteral("W1AW");
                    const auto list = alerts::watchList(c.watch.toStdString());
                    if (i == alerts::Watched && !list.empty())
                        call = QString::fromStdString(list.front()).remove(QLatin1Char('*'));
                    testAudio.play(render(c, Event(i), call, m_myCall), sampleRate, c.device);
                });

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb,
            &QDialogButtonBox::accepted,
            &dlg,
            [&]()
            {
                bool any = false;
                const AlertConfig c = collect();
                for (const AlertConfig::Row &r : c.rows)
                    any = any || r.any();
                if (any && !c.on)
                {
                    const auto a = QMessageBox::question(
                        &dlg,
                        tr("Sound alerts"),
                        tr("You have alerts ticked, but sound alerts are off, so none of them will be heard. Turn them on?"),
                        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
                        QMessageBox::Yes);
                    if (a == QMessageBox::Cancel)
                        return;
                    if (a == QMessageBox::Yes)
                        master->setChecked(true);
                }
                dlg.accept();
            });
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    outer->addWidget(bb);
    const int width = std::max(620, body->minimumSizeHint().width() + 30);
    scroll->setMinimumWidth(body->minimumSizeHint().width() + 8);
    const QMargins m = outer->contentsMargins();
    const int want = v->totalHeightForWidth(width - m.left() - m.right()) + bb->sizeHint().height() + master->minimumHeight() + 2 * outer->spacing()
        + m.top() + m.bottom() + 4;
    const int room = dlg.screen() ? dlg.screen()->availableGeometry().height() - 60 : want;
    dlg.resize(width, std::min(want, room));
    if (dlg.exec() == QDialog::Accepted)
        setConfig(collect());
}

// My own sounds...: a WAV file per alert for the chime and the voice, and a folder with an own voice.
bool SoundAlerts::editOwnSounds(QWidget *parent, AlertConfig &c)
{
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("ownSoundsDialog"));
    dlg.setWindowTitle(tr("My own sounds"));
    auto *v = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(tr("WAV files, 30 seconds at most. An alert without one keeps its built-in sound. A file only "
                                "sounds when the Chime or Voice of that alert is ticked. The files are played from where "
                                "they are, so leave them there."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    AlertAudio audio;
    auto *status = new QLabel();
    status->setObjectName(QStringLiteral("ownStatus"));
    status->setWordWrap(true);
    status->setStyleSheet(QStringLiteral("color: #d08a20;"));
    connect(&audio,
            &AlertAudio::finished,
            &dlg,
            [status](const QString &error)
            {
                if (!error.isEmpty())
                    status->setText(tr("Play: %1.").arg(error));
            });
    QString startDir = m_settings->value(QStringLiteral("Alerts/LastFolder")).toString();

    auto *g = new QGridLayout();
    g->setHorizontalSpacing(6);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(5, 1);
    g->setColumnMinimumWidth(4, 14);
    const QString heads[] = {tr("Alert"), tr("Chime"), tr("Voice")};
    const int cols[] = {0, 1, 5};
    for (int i = 0; i < 3; ++i)
    {
        auto *l = new QLabel(heads[i]);
        QFont b = l->font();
        b.setBold(true);
        l->setFont(b);
        g->addWidget(l, 0, cols[i]);
    }
    QLineEdit *edit[alerts::EventCount][2];
    for (int i = 0; i < alerts::EventCount; ++i)
    {
        g->addWidget(new QLabel(titleOf(Event(i))), i + 1, 0);
        for (int k = 0; k < 2; ++k)
        {
            const int col = cols[k + 1];
            auto *e = new QLineEdit(QDir::toNativeSeparators(k == 0 ? c.chimeFile[i] : c.voiceFile[i]));
            e->setObjectName(QStringLiteral("own%1%2").arg(QLatin1String(kEventKeys[i]),
                                                           k == 0 ? QStringLiteral("Chime") : QStringLiteral("Voice")));
            e->setAccessibleName(titleOf(Event(i)) + QStringLiteral(": ") + heads[k + 1]);
            e->setPlaceholderText(tr("built-in"));
            e->setClearButtonEnabled(true);
            e->setMinimumWidth(170);
            if (k == 1 && hasModes(Event(i)))
                e->setToolTip(tr("Used while \"Voice says the callsign in phonetics\" is not ticked. The phonetics come "
                                 "from the voice folder below."));
            edit[i][k] = e;
            g->addWidget(e, i + 1, col);
            auto *choose = new QPushButton(tr("Choose..."));
            choose->setAutoDefault(false);
            g->addWidget(choose, i + 1, col + 1);
            auto *play = new QPushButton(tr("Play"));
            play->setAutoDefault(false);
            g->addWidget(play, i + 1, col + 2);
            const auto listen = [this, &audio, status, e, play]()
            {
                if (audio.busy())
                    return;
                QString err;
                const QByteArray d = loadFile(QDir::fromNativeSeparators(e->text().trimmed()), &err);
                status->setText(d.isEmpty() ? QStringLiteral("%1: %2").arg(e->text(), err) : QString());
                if (!d.isEmpty() && !m_silent)
                    audio.play(silence(0.15) + d + silence(0.1), sampleRate, m_cfg.device);
            };
            play->setEnabled(!e->text().isEmpty());
            connect(e, &QLineEdit::textChanged, play, [play](const QString &t) { play->setEnabled(!t.trimmed().isEmpty()); });
            connect(play, &QPushButton::clicked, &dlg, listen);
            connect(choose,
                    &QPushButton::clicked,
                    &dlg,
                    [&, e, listen]()
                    {
                        const QString f = QFileDialog::getOpenFileName(
                            &dlg, tr("Choose a sound"), startDir, tr("WAV files (*.wav);;All files (*)"));
                        if (f.isEmpty())
                            return;
                        startDir = QFileInfo(f).absolutePath();
                        m_settings->setValue(QStringLiteral("Alerts/LastFolder"), startDir);
                        e->setText(QDir::toNativeSeparators(f));
                        listen(); // heard at once, or told what is wrong with it
                    });
        }
    }
    v->addLayout(g);

    auto *line = new QFrame();
    line->setFrameShape(QFrame::HLine);
    v->addWidget(line);
    auto *folderText = new QLabel(
        tr("<b>My own voice for the phonetics:</b> a folder with one WAV per word, named a.wav to z.wav, 0.wav to 9.wav, "
           "slash.wav, portable.wav, is_calling_you.wav, heard.wav and so on. <i>Make a set...</i> writes the built-in "
           "voice into a folder with the right names; record over the ones you want. What is missing is said by the "
           "built-in voice."));
    folderText->setWordWrap(true);
    v->addWidget(folderText);
    auto *folder = new QLineEdit(QDir::toNativeSeparators(c.voiceFolder));
    folder->setObjectName(QStringLiteral("ownVoiceFolder"));
    folder->setPlaceholderText(tr("built-in"));
    folder->setClearButtonEnabled(true);
    auto *pick = new QPushButton(tr("Choose..."));
    pick->setAutoDefault(false);
    auto *make = new QPushButton(tr("Make a set..."));
    make->setAutoDefault(false);
    auto *fr = new QHBoxLayout();
    fr->addWidget(folder, 1);
    fr->addWidget(pick);
    fr->addWidget(make);
    v->addLayout(fr);
    connect(pick,
            &QPushButton::clicked,
            &dlg,
            [&]()
            {
                const QString d = QFileDialog::getExistingDirectory(&dlg, tr("Folder with your voice"), startDir);
                if (d.isEmpty())
                    return;
                folder->setText(QDir::toNativeSeparators(d));
                const int n = int(QDir(d).entryList({QStringLiteral("*.wav")}, QDir::Files).size());
                status->setText(n > 0 ? tr("%n WAV file(s) in the folder.", "", n) : tr("There are no WAV files in that folder."));
            });
    connect(make,
            &QPushButton::clicked,
            &dlg,
            [&]()
            {
                const QString d = QFileDialog::getExistingDirectory(&dlg, tr("Folder for the set (an empty one)"), startDir);
                if (d.isEmpty())
                    return;
                const int n = exportVoice(c.voiceName, d);
                folder->setText(QDir::toNativeSeparators(d));
                status->setText(tr("%n file(s) written. Files that were there already were left alone.", "", n));
            });
    v->addWidget(status);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(bb,
            &QDialogButtonBox::accepted,
            &dlg,
            [&]()
            {
                // A file that cannot be played is told here, not when the alert is due.
                for (int i = 0; i < alerts::EventCount; ++i)
                    for (QLineEdit *e : edit[i])
                    {
                        QString err;
                        const QString f = QDir::fromNativeSeparators(e->text().trimmed());
                        if (!f.isEmpty() && loadFile(f, &err).isEmpty())
                        {
                            status->setText(QStringLiteral("%1: %2").arg(e->text(), err));
                            e->setFocus();
                            return;
                        }
                    }
                const QString d = QDir::fromNativeSeparators(folder->text().trimmed());
                if (!d.isEmpty() && !QFileInfo(d).isDir())
                {
                    status->setText(tr("The voice folder is not there."));
                    folder->setFocus();
                    return;
                }
                dlg.accept();
            });
    v->addWidget(bb);
    dlg.resize(std::max(980, dlg.sizeHint().width()), dlg.sizeHint().height());
    if (dlg.exec() != QDialog::Accepted)
        return false;
    for (int i = 0; i < alerts::EventCount; ++i)
    {
        c.chimeFile[i] = QDir::fromNativeSeparators(edit[i][0]->text().trimmed());
        c.voiceFile[i] = QDir::fromNativeSeparators(edit[i][1]->text().trimmed());
    }
    c.voiceFolder = QDir::fromNativeSeparators(folder->text().trimmed());
    return true;
}
