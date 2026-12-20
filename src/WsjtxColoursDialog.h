#pragma once

// FT8 / FT4 "Colors and WSJT-X files": the decode highlight list as in WSJT-X's
// Settings > Colors (priority order, on/off, text and background colour), and
// where WSJT-X's log, ALL.TXT and settings are, and what to do with them.

#include "workedb4.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class WsjtxFiles;

class WsjtxColoursDialog : public QDialog
{
    Q_OBJECT

public:
    WsjtxColoursDialog(WsjtxFiles *files, QWidget *parent = nullptr);

private:
    void fill();
    void apply();
    void move(int by);
    void pickColour(bool background);
    void clearColour(bool background);
    void showItem(int row);

    WsjtxFiles *m_files;
    std::vector<wb::Style> m_list;
    QListWidget *m_view = nullptr;
    QLineEdit *m_dir = nullptr;
    QCheckBox *m_useLog = nullptr, *m_writeLog = nullptr, *m_writeAll = nullptr, *m_useOwn = nullptr,
              *m_byMode = nullptr;
    QSpinBox *m_lotwDays = nullptr;
    QLabel *m_status = nullptr;
};

// Text colour that reads on this background when the highlight sets none (WSJT-X's colours are light).
QColor wbTextOn(const QColor &bg, const QColor &fallback);
