#include "WsjtxColoursDialog.h"

#include "WsjtxFiles.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

QColor wbTextOn(const QColor &bg, const QColor &fallback)
{
    if (!bg.isValid())
        return fallback;
    const double lum = 0.299 * bg.redF() + 0.587 * bg.greenF() + 0.114 * bg.blueF();
    return lum > 0.5 ? QColor(Qt::black) : QColor(Qt::white);
}

WsjtxColoursDialog::WsjtxColoursDialog(WsjtxFiles *files, QWidget *parent)
    : QDialog(parent)
    , m_files(files)
    , m_list(files->colours())
{
    setWindowTitle(tr("FT8 / FT4 colors and WSJT-X files"));
    auto *root = new QVBoxLayout(this);

    // ---- colours
    auto *cg = new QGroupBox(tr("Decode highlighting (the top one that applies wins, as in WSJT-X)"));
    auto *cl = new QHBoxLayout(cg);
    m_view = new QListWidget();
    m_view->setObjectName(QStringLiteral("wbColours"));
    m_view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_view->setMinimumWidth(300);
    m_view->setMinimumHeight(360);
    cl->addWidget(m_view, 1);
    auto *bl = new QVBoxLayout();
    auto button = [&](const QString &text, const QString &tip)
    {
        auto *b = new QPushButton(text);
        b->setToolTip(tip);
        bl->addWidget(b);
        return b;
    };
    QPushButton *up = button(tr("Up"), tr("Higher priority"));
    QPushButton *down = button(tr("Down"), tr("Lower priority"));
    bl->addSpacing(8);
    QPushButton *bg = button(tr("Background..."), tr("Background colour of this highlight"));
    QPushButton *fg = button(tr("Text color..."), tr("Text colour of this highlight"));
    QPushButton *nobg = button(tr("No background"), tr("This highlight leaves the background to the next one"));
    QPushButton *nofg = button(tr("No text color"), tr("This highlight leaves the text colour to the next one"));
    bl->addSpacing(8);
    QPushButton *defs = button(tr("WSJT-X defaults"), tr("WSJT-X's own list and colours"));
    QPushButton *imp
        = button(tr("Import from WSJT-X"), tr("Read your colours, Highlight by mode and LoTW days from WSJT-X.ini"));
    bl->addStretch();
    cl->addLayout(bl);
    root->addWidget(cg);
    auto *hint = new QLabel(tr("Tick a line to use it. CQ lines get the worked-before highlights (new DXCC, grid, "
                               "call, continent, zone, overall or on the band) and the country after the message."));
    hint->setWordWrap(true);
    root->addWidget(hint);

    // ---- files
    auto *fgp = new QGroupBox(tr("WSJT-X files"));
    auto *fl = new QGridLayout(fgp);
    m_dir = new QLineEdit(m_files->dirSetting());
    m_dir->setObjectName(QStringLiteral("wbDir"));
    m_dir->setPlaceholderText(QDir::toNativeSeparators(WsjtxFiles::autoDir()));
    m_dir->setToolTip(tr("The folder with wsjtx_log.adi and ALL.TXT (WSJT-X: File > Open log directory). Empty: "
                         "WSJT-X's usual place."));
    auto *browse = new QPushButton(tr("Browse..."));
    fl->addWidget(new QLabel(tr("Folder")), 0, 0);
    fl->addWidget(m_dir, 0, 1);
    fl->addWidget(browse, 0, 2);
    m_useLog = new QCheckBox(tr("Worked before from WSJT-X's log (wsjtx_log.adi)"));
    m_writeLog = new QCheckBox(tr("Add FT8 / FT4 QSOs to WSJT-X's log (wsjtx_log.adi, wsjtx.log), as WSJT-X does"));
    m_writeAll = new QCheckBox(tr("Write decodes and transmissions to WSJT-X's ALL.TXT"));
    m_useOwn = new QCheckBox(tr("Count this app's own log too (all modes)"));
    m_byMode = new QCheckBox(tr("Highlight by mode (worked before only counts the same mode)"));
    m_useLog->setChecked(m_files->useLog());
    m_writeLog->setChecked(m_files->writeLog());
    m_writeAll->setChecked(m_files->writeAllTxt());
    m_useOwn->setChecked(m_files->useOwnLog());
    m_byMode->setChecked(m_files->byMode());
    int r = 1;
    for (QCheckBox *c : {m_useLog, m_writeLog, m_writeAll, m_useOwn, m_byMode})
        fl->addWidget(c, r++, 0, 1, 3);
    m_lotwDays = new QSpinBox();
    m_lotwDays->setRange(1, 9999);
    m_lotwDays->setSuffix(tr(" days"));
    m_lotwDays->setValue(m_files->lotwDays());
    m_lotwDays->setToolTip(tr("A LoTW user is one who uploaded within this many days (from WSJT-X's "
                              "lotw-user-activity.csv)."));
    fl->addWidget(new QLabel(tr("LoTW user")), r, 0);
    fl->addWidget(m_lotwDays, r++, 1, Qt::AlignLeft);
    m_status = new QLabel(m_files->status());
    m_status->setObjectName(QStringLiteral("wbStatus"));
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fl->addWidget(m_status, r++, 0, 1, 3);
    root->addWidget(fgp);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
    root->addWidget(box);

    connect(up, &QPushButton::clicked, this, [this]() { move(-1); });
    connect(down, &QPushButton::clicked, this, [this]() { move(1); });
    connect(bg, &QPushButton::clicked, this, [this]() { pickColour(true); });
    connect(fg, &QPushButton::clicked, this, [this]() { pickColour(false); });
    connect(nobg, &QPushButton::clicked, this, [this]() { clearColour(true); });
    connect(nofg, &QPushButton::clicked, this, [this]() { clearColour(false); });
    connect(m_view, &QListWidget::itemDoubleClicked, this, [this]() { pickColour(true); });
    connect(defs,
            &QPushButton::clicked,
            this,
            [this]()
            {
                m_list = wb::defaults();
                fill();
            });
    connect(imp,
            &QPushButton::clicked,
            this,
            [this]()
            {
                QString why;
                if (!m_files->importFromWsjtx(&why))
                {
                    QMessageBox::information(this, windowTitle(), why);
                    return;
                }
                m_list = m_files->colours();
                m_byMode->setChecked(m_files->byMode());
                m_lotwDays->setValue(m_files->lotwDays());
                fill();
            });
    connect(m_view,
            &QListWidget::itemChanged,
            this,
            [this](QListWidgetItem *it)
            {
                const int row = m_view->row(it);
                if (row >= 0 && row < int(m_list.size()))
                    m_list[size_t(row)].enabled = it->checkState() == Qt::Checked;
            });
    connect(browse,
            &QPushButton::clicked,
            this,
            [this]()
            {
                const QString d = QFileDialog::getExistingDirectory(
                    this, tr("WSJT-X log folder"), m_dir->text().isEmpty() ? WsjtxFiles::autoDir() : m_dir->text());
                if (!d.isEmpty())
                    m_dir->setText(QDir::toNativeSeparators(d));
            });
    connect(m_files, &WsjtxFiles::changed, this, [this]() { m_status->setText(m_files->status()); });
    connect(box,
            &QDialogButtonBox::accepted,
            this,
            [this]()
            {
                apply();
                accept();
            });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(box->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &WsjtxColoursDialog::apply);
    fill();
}

void WsjtxColoursDialog::fill()
{
    const QSignalBlocker b(m_view);
    const int keep = m_view->currentRow();
    m_view->clear();
    for (size_t i = 0; i < m_list.size(); ++i)
    {
        auto *it = new QListWidgetItem(m_view);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        showItem(int(i));
    }
    m_view->setCurrentRow(keep < 0 ? 0 : std::min(keep, m_view->count() - 1));
}

void WsjtxColoursDialog::showItem(int row)
{
    QListWidgetItem *it = m_view->item(row);
    if (!it || row >= int(m_list.size()))
        return;
    const QSignalBlocker b(m_view);
    const wb::Style &s = m_list[size_t(row)];
    it->setText(tr(wb::name(s.type)));
    it->setCheckState(s.enabled ? Qt::Checked : Qt::Unchecked);
    const QColor bg = s.bg >= 0 ? QColor(QRgb(s.bg)) : QColor();
    const QColor fg = s.fg >= 0 ? QColor(QRgb(s.fg)) : wbTextOn(bg, palette().text().color());
    it->setData(Qt::BackgroundRole, bg.isValid() ? QVariant(bg) : QVariant());
    it->setData(Qt::ForegroundRole, fg);
}

void WsjtxColoursDialog::move(int by)
{
    const int row = m_view->currentRow();
    const int to = row + by;
    if (row < 0 || to < 0 || to >= int(m_list.size()))
        return;
    std::swap(m_list[size_t(row)], m_list[size_t(to)]);
    showItem(row);
    showItem(to);
    m_view->setCurrentRow(to);
}

void WsjtxColoursDialog::pickColour(bool background)
{
    const int row = m_view->currentRow();
    if (row < 0 || row >= int(m_list.size()))
        return;
    wb::Style &s = m_list[size_t(row)];
    const std::int32_t cur = background ? s.bg : s.fg;
    const QColor c
        = QColorDialog::getColor(cur >= 0 ? QColor(QRgb(cur)) : QColor(Qt::white),
                                 this,
                                 tr("%1: %2").arg(tr(wb::name(s.type)), background ? tr("background") : tr("text")));
    if (!c.isValid())
        return;
    (background ? s.bg : s.fg) = std::int32_t(c.rgb() & 0xffffff);
    showItem(row);
}

void WsjtxColoursDialog::clearColour(bool background)
{
    const int row = m_view->currentRow();
    if (row < 0 || row >= int(m_list.size()))
        return;
    (background ? m_list[size_t(row)].bg : m_list[size_t(row)].fg) = wb::kNone;
    showItem(row);
}

void WsjtxColoursDialog::apply()
{
    m_files->setColours(m_list);
    const QString d = QDir::fromNativeSeparators(m_dir->text().trimmed());
    if (d != m_files->dirSetting())
        m_files->setDir(d);
    m_files->setOptions(m_useLog->isChecked(),
                        m_writeLog->isChecked(),
                        m_writeAll->isChecked(),
                        m_useOwn->isChecked(),
                        m_byMode->isChecked(),
                        m_lotwDays->value());
}
