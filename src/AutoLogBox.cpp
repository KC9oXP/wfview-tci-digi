#include "AutoLogBox.h"

#include "signoff.h"

#include <QSignalBlocker>

void AutoLogBox::show73(bool on, const QStringList &names, const QStringList &texts)
{
    const QSignalBlocker b(this);
    setChecked(on);
    QStringList keys, full;
    for (int i = 0; i < texts.size(); ++i)
    {
        if (!signoff::has73(texts.at(i).toStdString()))
            continue;
        keys << QStringLiteral("F%1").arg(i + 1);
        full << QStringLiteral("F%1 %2").arg(i + 1).arg(names.value(i));
    }
    const QString label = keys.isEmpty() ? tr("Auto log on 73 (no macro has 73)")
                                         : tr("Auto log on 73 (%1)").arg(keys.join(QStringLiteral(", ")));
    if (text() == label)
        return;
    setText(label);
    setToolTip(tr("On: sending a macro with 73 in it logs the QSO by itself when that transmission ends, without "
                  "asking. Off: log it with Log QSO (Ctrl+L).\n"
                  "Macros that log: %1.\n"
                  "It logs what is in the QSO log's boxes, so check the call and reports before you send 73. Typed "
                  "text does not log, nor does a transmission you abort. The same station on the same band and mode "
                  "is not logged twice within 10 minutes.")
                   .arg(full.isEmpty() ? tr("none; add 73 to one with Edit...") : full.join(QStringLiteral(", "))));
}
