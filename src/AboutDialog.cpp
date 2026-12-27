#include "AboutDialog.h"

#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace
{
QString readResource(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}
} // namespace

QString AboutDialog::wsjtxNotice()
{
    return readResource(QStringLiteral(":/WSJTX-NOTICE.txt")).simplified();
}

QString AboutDialog::notices()
{
    return readResource(QStringLiteral(":/THIRD-PARTY-NOTICES.txt"));
}

AboutDialog::AboutDialog(const QString &title, const QString &html, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    auto *v = new QVBoxLayout(this);
    auto *text = new QTextBrowser();
    text->setOpenExternalLinks(true);
    text->setHtml(html);
    v->addWidget(text, 1);

    // The notice stays in English, as the WSJT-X authors wrote it.
    auto *notice = new QLabel(QStringLiteral("<b>FT8, FT4, WSPR - WSJT-X</b><br>%1").arg(wsjtxNotice().toHtmlEscaped()));
    notice->setObjectName(QStringLiteral("wsjtxNotice"));
    notice->setWordWrap(true);
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    notice->setFrameShape(QFrame::StyledPanel);
    notice->setMargin(8);
    v->addWidget(notice);

    auto *gpl = new QLabel(tr("This program is free software under the GNU GPL, version 3, and comes with ABSOLUTELY NO "
                              "WARRANTY. Source code: %1")
                               .arg(QStringLiteral("<a href=\"https://github.com/KC9oXP/wfview-tci-digi\">"
                                                   "github.com/KC9oXP/wfview-tci-digi</a>")));
    gpl->setWordWrap(true);
    gpl->setOpenExternalLinks(true);
    v->addWidget(gpl);

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok);
    auto *lic = bb->addButton(tr("Licenses and credits..."), QDialogButtonBox::ActionRole);
    connect(lic, &QPushButton::clicked, this, &AboutDialog::showLicenses);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    v->addWidget(bb);
    resize(720, 680);
}

void AboutDialog::showLicenses()
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Licenses and credits"));
    auto *v = new QVBoxLayout(&dlg);
    auto *tabs = new QTabWidget();
    const auto add = [tabs](const QString &name, const QString &text)
    {
        auto *e = new QPlainTextEdit(text);
        e->setReadOnly(true);
        e->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        tabs->addTab(e, name);
    };
    add(tr("Credits"), notices());
    add(QStringLiteral("GNU GPL v3"), readResource(QStringLiteral(":/LICENSE")));
    v->addWidget(tabs);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.resize(820, 640);
    dlg.exec();
}
