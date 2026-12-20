#pragma once

// WSJT-X's own files, so someone coming from WSJT-X keeps their history:
//  - reads wsjtx_log.adi (and this app's log) for worked before: new DXCC, grid, call,
//    continent, CQ / ITU zone, overall and on the band, with AD1C's cty.dat;
//  - appends our FT8 / FT4 QSOs to wsjtx_log.adi and wsjtx.log as WSJT-X writes them,
//    and decodes / transmissions to its ALL.TXT;
//  - the decode colours, in WSJT-X's priority list (imported from WSJT-X.ini when found);
//  - LoTW users from WSJT-X's lotw-user-activity.csv.
// The files are re-read in the background when WSJT-X changes them.

#include "QsoLog.h"
#include "gridstate.h"
#include "workedb4.h"

#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <memory>

class QSettings;

class WsjtxFiles : public QObject
{
    Q_OBJECT

public:
    WsjtxFiles(QSettings *settings, QObject *parent = nullptr);

    // ---- where
    static QString autoDir(); // %LOCALAPPDATA%/WSJT-X, ~/.local/share/WSJT-X, ~/Library/Application Support/WSJT-X
    QString dir() const; // the set folder, or autoDir()
    QString dirSetting() const
    {
        return m_dirSetting;
    }
    void setDir(const QString &dir); // "" = auto
    bool found() const; // wsjtx_log.adi (or ALL.TXT / WSJT-X.ini) is in dir()
    QString adifPath() const;
    QString csvPath() const;
    QString allTxtPath() const; // "" unless writing it is on and the folder exists
    QString iniPath() const; // WSJT-X.ini, "" if not found
    void setOwnLogPath(const QString &path);

    // ---- options
    bool useLog() const
    {
        return m_useLog;
    }
    bool writeLog() const
    {
        return m_writeLog;
    }
    bool writeAllTxt() const
    {
        return m_writeAll;
    }
    bool useOwnLog() const
    {
        return m_useOwn;
    }
    bool byMode() const
    {
        return m_byMode;
    }
    int lotwDays() const
    {
        return m_lotwDays;
    }
    void setOptions(bool useLog, bool writeLog, bool writeAllTxt, bool useOwnLog, bool byMode, int lotwDays);

    const std::vector<wb::Style> &colours() const
    {
        return m_colours;
    }
    void setColours(const std::vector<wb::Style> &list);
    // Reads the colours (and Highlight by mode, LoTW days) from WSJT-X.ini. False + why on failure.
    bool importFromWsjtx(QString *why);

    // ---- use
    struct Info
    {
        std::vector<wb::Highlight> types;
        wb::Colours colours;
        QString append; // country (with the state / province from the grid) / continent / zone after a CQ
    };
    // For a decoded message: CQ / QRZ get worked-before types, a message with myCall gets MyCall.
    Info classify(
        const QString &from, const QString &grid, bool cq, bool toMe, qint64 dialHz, const QString &mode) const;
    wb::Colours txColours() const;
    cty::Record country(const QString &call) const;

    QString status() const; // one line for the Options dialog / log
    bool loading() const
    {
        return m_loading;
    }

public slots:
    void reload();
    // A QSO this app logged (any mode): counted at once; FT8 / FT4 also written to WSJT-X's files.
    void qsoLogged(const Qso &q);

signals:
    void changed(); // reloaded, or colours / options changed
    void logLine(const QString &line);

private:
    struct Data
    {
        cty::Database db;
        wb::Book book;
        wb::LotwUsers lotw;
        gs::Table states;
        QString ctyFrom, ctyVersion;
        int wsjtxQsos = 0, ownQsos = 0, lotwUsers = 0;
        QString error;
    };
    static std::shared_ptr<Data> load(
        const QString &adif, const QString &own, const QString &dir, const QString &lotwPath, int lotwDays);
    QString ctyPath() const;
    void watch();
    void save();
    void appendWsjtx(const Qso &q);
    void countWorked(const Qso &q);

    QSettings *m_settings;
    QString m_dirSetting, m_ownLog;
    bool m_useLog = true, m_writeLog = true, m_writeAll = true, m_useOwn = true, m_byMode = false;
    int m_lotwDays = 365;
    std::vector<wb::Style> m_colours;
    std::shared_ptr<Data> m_data;
    QList<Qso> m_pending; // logged while a reload runs
    bool m_loading = false, m_reloadAgain = false;
    QFileSystemWatcher m_watcher;
    QTimer m_reloadLater;
    qint64 m_ownWriteMs = 0; // when we last wrote wsjtx_log.adi (its change signal is ours)
};
