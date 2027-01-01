#pragma once

// "Auto log on 73 (F4)": the check box near the top of the CW, RTTY, PSK, Olivia and MT63 tabs.
// It names the macro buttons that will log the QSO, and follows the macros when they are edited.

#include <QCheckBox>
#include <QStringList>

class AutoLogBox : public QCheckBox
{
    Q_OBJECT

public:
    // E: ModemEngine or RttyEngine (the same functions, no common base class).
    template<class E>
    explicit AutoLogBox(E *engine, QWidget *parent = nullptr)
        : QCheckBox(parent)
    {
        setObjectName(QStringLiteral("autoLog"));
        const auto sync = [this, engine]() { show73(engine->autoLog(), engine->macroNames(), engine->macroTexts()); };
        connect(engine, &E::settingsChanged, this, sync);
        connect(engine, &E::macrosChanged, this, sync);
        connect(this, &QCheckBox::toggled, engine, &E::setAutoLog);
        sync();
    }

private:
    void show73(bool on, const QStringList &names, const QStringList &texts);
};
