#include "WsjtxFiles.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QThread>
#include <QTimeZone>

namespace
{
std::string readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::string();
    return f.readAll().toStdString();
}

QString ctyVersionOf(const std::string &text)
{
    static const QRegularExpression ver(QStringLiteral("=VER(\\d{8})"));
    const QRegularExpressionMatch m = ver.match(QString::fromLatin1(text.c_str(), int(text.size())));
    return m.hasMatch() ? m.captured(1) : QString();
}

QStringList ctyCandidates(const QString &dir)
{
    QStringList c {QDir(dir).filePath(QStringLiteral("cty.dat"))}; // WSJT-X's downloaded update
#if defined(Q_OS_WIN)
    c << QStringLiteral("C:/WSJT-X/share/wsjtx/cty.dat") << QStringLiteral("C:/Program Files/wsjtx/share/wsjtx/cty.dat")
      << QStringLiteral("C:/Program Files (x86)/wsjtx/share/wsjtx/cty.dat");
#elif defined(Q_OS_MACOS)
    c << QStringLiteral("/Applications/wsjtx.app/Contents/Resources/cty.dat");
#else
    c << QStringLiteral("/usr/share/wsjtx/cty.dat") << QStringLiteral("/usr/local/share/wsjtx/cty.dat");
#endif
    c << QStringLiteral(":/cty.dat"); // ours
    return c;
}

QString adifField(const char *name, const QString &value)
{
    return QStringLiteral("<%1:%2>%3").arg(QLatin1String(name)).arg(value.size()).arg(value);
}
} // namespace

WsjtxFiles::WsjtxFiles(QSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
    m_settings->beginGroup(QStringLiteral("WSJTX"));
    m_dirSetting = m_settings->value(QStringLiteral("Dir")).toString();
    m_useLog = m_settings->value(QStringLiteral("UseLog"), true).toBool();
    m_writeLog = m_settings->value(QStringLiteral("WriteLog"), true).toBool();
    m_writeAll = m_settings->value(QStringLiteral("WriteAllTxt"), true).toBool();
    m_useOwn = m_settings->value(QStringLiteral("UseOwnLog"), true).toBool();
    m_byMode = m_settings->value(QStringLiteral("ByMode"), false).toBool();
    m_lotwDays = m_settings->value(QStringLiteral("LotwDays"), 365).toInt();
    const bool haveColours = m_settings->contains(QStringLiteral("Colours"));
    m_colours = wb::load(m_settings->value(QStringLiteral("Colours")).toString().toStdString());
    m_settings->endGroup();
    if (!haveColours)
        save(); // WSJT-X's defaults; the first-run question offers WSJT-X's own colours
    m_reloadLater.setSingleShot(true);
    m_reloadLater.setInterval(2000);
    connect(&m_reloadLater, &QTimer::timeout, this, &WsjtxFiles::reload);
    connect(&m_watcher,
            &QFileSystemWatcher::fileChanged,
            this,
            [this](const QString &)
            {
                if (QDateTime::currentMSecsSinceEpoch() - m_ownWriteMs > 3000)
                    m_reloadLater.start(); // WSJT-X (or someone) changed it
                watch(); // re-add (some editors replace the file)
            });
}

QString WsjtxFiles::autoDir()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
        .filePath(QStringLiteral("WSJT-X"));
}

QString WsjtxFiles::dir() const
{
    return m_dirSetting.isEmpty() ? autoDir() : m_dirSetting;
}

void WsjtxFiles::setDir(const QString &dir)
{
    m_dirSetting = dir.trimmed();
    save();
    reload();
}

bool WsjtxFiles::found() const
{
    const QDir d(dir());
    return d.exists(QStringLiteral("wsjtx_log.adi")) || d.exists(QStringLiteral("ALL.TXT"))
        || d.exists(QStringLiteral("wsjtx.log"));
}

QString WsjtxFiles::adifPath() const
{
    return QDir(dir()).filePath(QStringLiteral("wsjtx_log.adi"));
}

QString WsjtxFiles::csvPath() const
{
    return QDir(dir()).filePath(QStringLiteral("wsjtx.log"));
}

QString WsjtxFiles::allTxtPath() const
{
    return m_writeAll && found() ? QDir(dir()).filePath(QStringLiteral("ALL.TXT")) : QString();
}

QString WsjtxFiles::iniPath() const
{
    const QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QStringList c {QDir(dir()).filePath(QStringLiteral("WSJT-X.ini")),
                         QDir(cfg).filePath(QStringLiteral("WSJT-X/WSJT-X.ini")),
                         QDir(cfg).filePath(QStringLiteral("WSJT-X.ini"))};
    for (const QString &p : c)
        if (QFileInfo::exists(p))
            return p;
    return QString();
}

void WsjtxFiles::setOwnLogPath(const QString &path)
{
    m_ownLog = path;
}

void WsjtxFiles::setOptions(bool useLog, bool writeLog, bool writeAllTxt, bool useOwnLog, bool byMode, int lotwDays)
{
    const bool reread = useLog != m_useLog || useOwnLog != m_useOwn || lotwDays != m_lotwDays;
    m_useLog = useLog;
    m_writeLog = writeLog;
    m_writeAll = writeAllTxt;
    m_useOwn = useOwnLog;
    m_byMode = byMode;
    m_lotwDays = std::max(1, lotwDays);
    save();
    if (reread)
        reload();
    else
        emit changed();
}

void WsjtxFiles::setColours(const std::vector<wb::Style> &list)
{
    m_colours = wb::load(wb::save(list));
    save();
    emit changed();
}

bool WsjtxFiles::importFromWsjtx(QString *why)
{
    const QString path = iniPath();
    if (path.isEmpty())
    {
        if (why)
            *why = tr("WSJT-X.ini was not found (looked in %1 and the settings folder).").arg(dir());
        return false;
    }
    const wb::WsjtxIni ini = wb::readWsjtxIni(readAll(path));
    if (ini.colours.empty())
    {
        if (why)
            *why = tr("%1 has no decode colours this app can read (WSJT-X uses its defaults until you change "
                      "one).")
                       .arg(path);
        return false;
    }
    m_colours = ini.colours;
    m_byMode = ini.byMode;
    if (ini.lotwDays > 0)
        m_lotwDays = ini.lotwDays;
    save();
    emit changed();
    return true;
}

void WsjtxFiles::save()
{
    m_settings->beginGroup(QStringLiteral("WSJTX"));
    m_settings->setValue(QStringLiteral("Dir"), m_dirSetting);
    m_settings->setValue(QStringLiteral("UseLog"), m_useLog);
    m_settings->setValue(QStringLiteral("WriteLog"), m_writeLog);
    m_settings->setValue(QStringLiteral("WriteAllTxt"), m_writeAll);
    m_settings->setValue(QStringLiteral("UseOwnLog"), m_useOwn);
    m_settings->setValue(QStringLiteral("ByMode"), m_byMode);
    m_settings->setValue(QStringLiteral("LotwDays"), m_lotwDays);
    m_settings->setValue(QStringLiteral("Colours"), QString::fromStdString(wb::save(m_colours)));
    m_settings->endGroup();
}

void WsjtxFiles::watch()
{
    const QStringList now = m_watcher.files();
    if (!now.isEmpty())
        m_watcher.removePaths(now);
    QStringList want;
    if (m_useLog && QFileInfo::exists(adifPath()))
        want << adifPath();
    const QString lotw = QDir(dir()).filePath(QStringLiteral("lotw-user-activity.csv"));
    if (QFileInfo::exists(lotw))
        want << lotw;
    const QString cty = QDir(dir()).filePath(QStringLiteral("cty.dat"));
    if (QFileInfo::exists(cty))
        want << cty;
    if (!want.isEmpty())
        m_watcher.addPaths(want);
}

std::shared_ptr<WsjtxFiles::Data> WsjtxFiles::load(
    const QString &adif, const QString &own, const QString &dir, const QString &lotwPath, int lotwDays)
{
    auto d = std::make_shared<Data>();
    // cty.dat: the newest of WSJT-X's update, WSJT-X's install and ours.
    std::string best;
    for (const QString &p : ctyCandidates(dir))
    {
        std::string t = readAll(p);
        if (t.empty())
            continue;
        const QString v = ctyVersionOf(t);
        if (best.empty() || v > d->ctyVersion)
        {
            best.swap(t);
            d->ctyVersion = v;
            d->ctyFrom = p.startsWith(QLatin1Char(':')) ? QCoreApplication::translate("WsjtxFiles", "built in") : p;
        }
    }
    d->db.load(best);
    d->states.load(readAll(QStringLiteral(":/gridstate.txt")));
    if (!adif.isEmpty())
        wb::readAdif(readAll(adif),
                     [&](const wb::AdifQso &q)
                     {
                         d->book.add(q, d->db);
                         ++d->wsjtxQsos;
                     });
    if (!own.isEmpty())
        wb::readAdif(readAll(own),
                     [&](const wb::AdifQso &q)
                     {
                         d->book.add(q, d->db);
                         ++d->ownQsos;
                     });
    if (!lotwPath.isEmpty())
    {
        const QDate today = QDateTime::currentDateTimeUtc().date();
        d->lotw.load(
            readAll(lotwPath), wb::LotwUsers::daysFromCivil(today.year(), today.month(), today.day()), lotwDays);
        d->lotwUsers = int(d->lotw.size());
    }
    return d;
}

void WsjtxFiles::reload()
{
    if (m_loading)
    {
        m_reloadAgain = true;
        return;
    }
    m_loading = true;
    const QString adif = m_useLog ? adifPath() : QString();
    const QString own = m_useOwn ? m_ownLog : QString();
    const QString d = dir();
    const QString lotw = QDir(d).filePath(QStringLiteral("lotw-user-activity.csv"));
    const int days = m_lotwDays;
    QPointer<WsjtxFiles> self(this);
    QThread *t = QThread::create(
        [self, adif, own, d, lotw, days]()
        {
            std::shared_ptr<Data> data = load(adif, own, d, lotw, days);
            QMetaObject::invokeMethod(
                qApp,
                [self, data]()
                {
                    if (!self)
                        return;
                    self->m_data = data;
                    for (const Qso &q : self->m_pending)
                        self->countWorked(q);
                    self->m_pending.clear();
                    self->m_loading = false;
                    self->watch();
                    emit self->logLine(self->status());
                    emit self->changed();
                    if (self->m_reloadAgain)
                    {
                        self->m_reloadAgain = false;
                        self->reload();
                    }
                },
                Qt::QueuedConnection);
        });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start(QThread::LowPriority);
}

QString WsjtxFiles::status() const
{
    QStringList parts;
    if (!found())
        parts << tr("WSJT-X files not found in %1").arg(QDir::toNativeSeparators(dir()));
    if (!m_data)
        return parts.isEmpty() ? tr("Reading the logs ...") : parts.join(QStringLiteral("; "));
    if (found())
        parts << tr("Worked before: %n QSO(s) from WSJT-X", "", m_data->wsjtxQsos);
    if (m_useOwn)
        parts << tr("%n from this app's log", "", m_data->ownQsos);
    parts << tr("cty.dat %1 (%2)").arg(m_data->ctyVersion, QDir::toNativeSeparators(m_data->ctyFrom));
    if (m_data->lotwUsers > 0)
        parts << tr("%n LoTW user(s)", "", m_data->lotwUsers);
    return parts.join(QStringLiteral("; "));
}

cty::Record WsjtxFiles::country(const QString &call) const
{
    return m_data ? m_data->db.lookup(call.toStdString()) : cty::Record();
}

WsjtxFiles::Info WsjtxFiles::classify(
    const QString &from, const QString &grid, bool cq, bool toMe, qint64 dialHz, const QString &mode) const
{
    Info i;
    if (toMe)
        i.types.push_back(wb::MyCall);
    if (cq && !from.isEmpty())
    {
        if (m_data)
        {
            const std::string band = wb::bandFor(dialHz);
            const wb::Status s = m_data->book.status(from.toStdString(),
                                                     grid.toStdString(),
                                                     band,
                                                     m_byMode ? mode.toStdString() : std::string(),
                                                     m_data->db);
            const std::vector<wb::Highlight> t = wb::cqTypes(s, m_data->lotw.user(from.toStdString()));
            i.types.insert(i.types.end(), t.begin(), t.end());
        }
        else
            i.types.push_back(wb::CQ);
    }
    i.colours = wb::pick(m_colours, i.types);
    if (cq && m_data)
    {
        const cty::Record r = m_data->db.lookup(from.toStdString());
        i.append = QString::fromStdString(wb::appendage(i.colours.top, r));
        // With the country: the state / province the grid is in (US, Canada, Australia).
        const bool countryShown = i.colours.top != wb::Continent && i.colours.top != wb::ContinentBand
            && i.colours.top != wb::CQZone && i.colours.top != wb::CQZoneBand && i.colours.top != wb::ITUZone
            && i.colours.top != wb::ITUZoneBand;
        const std::string state
            = r.state.empty() ? m_data->states.lookup(grid.toStdString(), gs::isoFor(r.name)) : r.state;
        if (countryShown && !state.empty() && !i.append.isEmpty())
            i.append = QString::fromStdString(state) + QStringLiteral(", ") + i.append;
    }
    return i;
}

wb::Colours WsjtxFiles::txColours() const
{
    return wb::pick(m_colours, {wb::Tx});
}

void WsjtxFiles::qsoLogged(const Qso &q)
{
    const bool ft = q.mode.compare(QLatin1String("FT8"), Qt::CaseInsensitive) == 0
        || q.submode.compare(QLatin1String("FT4"), Qt::CaseInsensitive) == 0;
    if (ft && m_writeLog)
        appendWsjtx(q);
    if (m_loading || !m_data)
    {
        m_pending << q; // counted when the reload finishes (it may not have read the line just written)
        return;
    }
    countWorked(q);
}

void WsjtxFiles::countWorked(const Qso &q)
{
    wb::AdifQso a;
    a.call = q.call.toUpper().toStdString();
    a.grid = q.grid.toUpper().left(4).toStdString();
    a.band = wb::bandFor(q.freqHz);
    a.mode = (q.submode.isEmpty() ? q.mode : q.submode).toUpper().toStdString();
    m_data->book.add(a, m_data->db);
    emit changed();
}

void WsjtxFiles::appendWsjtx(const Qso &q)
{
    if (!found())
        return; // no WSJT-X here: nothing to keep up to date
    m_ownWriteMs = QDateTime::currentMSecsSinceEpoch();
    const QString mode = q.submode.isEmpty() ? q.mode.toUpper() : q.submode.toUpper();
    const QString dial = QString::number(double(q.freqHz) / 1e6, 'f', 6);
    const QString band = Adif::band(q.freqHz);
    // wsjtx_log.adi, field for field as WSJT-X's LogBook::QSOToADIF.
    QString t = adifField("call", q.call.toUpper());
    t += QLatin1Char(' ') + adifField("gridsquare", q.grid.toUpper());
    if (mode == QLatin1String("FT4"))
        t += QStringLiteral(" <mode:4>MFSK ") + adifField("submode", mode);
    else
        t += QLatin1Char(' ') + adifField("mode", mode);
    t += QLatin1Char(' ') + adifField("rst_sent", q.rstSent);
    t += QLatin1Char(' ') + adifField("rst_rcvd", q.rstRcvd);
    t += QLatin1Char(' ') + adifField("qso_date", q.on.toString(QStringLiteral("yyyyMMdd")));
    t += QLatin1Char(' ') + adifField("time_on", q.on.toString(QStringLiteral("hhmmss")));
    t += QLatin1Char(' ') + adifField("qso_date_off", q.off.toString(QStringLiteral("yyyyMMdd")));
    t += QLatin1Char(' ') + adifField("time_off", q.off.toString(QStringLiteral("hhmmss")));
    t += QLatin1Char(' ') + adifField("band", band);
    t += QLatin1Char(' ') + adifField("freq", dial);
    t += QLatin1Char(' ') + adifField("station_callsign", q.myCall.toUpper());
    if (!q.myGrid.isEmpty())
        t += QLatin1Char(' ') + adifField("my_gridsquare", q.myGrid);
    if (!q.txPwr.isEmpty())
        t += QLatin1Char(' ') + adifField("tx_pwr", q.txPwr);
    if (!q.comment.isEmpty())
        t += QLatin1Char(' ') + adifField("comment", q.comment);
    if (!q.name.isEmpty())
        t += QLatin1Char(' ') + adifField("name", q.name);
    QFile f(adifPath());
    if (f.open(QIODevice::Text | QIODevice::Append))
    {
        QTextStream out(&f);
        if (f.size() == 0)
        {
            const QString ts = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd HHmmss"));
            const QString ver = QStringLiteral("wfview TCI Digi ") + QCoreApplication::applicationVersion();
            out << QStringLiteral("ADIF Export\n<adif_ver:5>3.1.1\n<created_timestamp:15>%1\n<programid:6>WSJT-X\n"
                                  "<programversion:%2>%3\n<eoh>\n")
                       .arg(ts)
                       .arg(ver.size())
                       .arg(ver);
        }
        out << t << QStringLiteral(" <eor>\n");
    }
    else
        emit logLine(tr("Could not add the QSO to %1: %2").arg(adifPath(), f.errorString()));
    // wsjtx.log, as WSJT-X's LogQSO::accept.
    QFile c(csvPath());
    if (c.open(QIODevice::Text | QIODevice::Append))
    {
        QTextStream out(&c);
        out << q.on.toString(QStringLiteral("yyyy-MM-dd,hh:mm:ss,"))
            << q.off.toString(QStringLiteral("yyyy-MM-dd,hh:mm:ss,")) << q.call.toUpper() << ',' << q.grid.toUpper()
            << ',' << dial << ',' << mode << ',' << q.rstSent << ',' << q.rstRcvd << ',' << q.txPwr << ',' << q.comment
            << ',' << q.name << ",,,,\n";
    }
}
