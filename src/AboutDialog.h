// Help > About: what the program is made of, with the copyright notice WSJT-X requires of
// programs that use its code always in view, and the third-party notices and the GPL.
#pragma once

#include <QDialog>

class AboutDialog : public QDialog
{
    Q_OBJECT
public:
    AboutDialog(const QString &title, const QString &html, QWidget *parent = nullptr);

    static QString wsjtxNotice(); // engine/wsjtx/NOTICE.txt, not translated
    static QString notices(); // THIRD-PARTY-NOTICES.txt

private:
    void showLicenses();
};
