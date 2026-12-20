#pragma once

// Appends to files on a background thread, so a slow disk or a virus scanner checking a big
// ALL.TXT never holds up the window. Writes to one file keep their order.

#include <QByteArray>
#include <QString>

namespace AsyncAppend
{
void append(const QString &path, const QByteArray &data);
// Waits until everything queued so far is written (tests, quitting).
void flush();
} // namespace AsyncAppend
