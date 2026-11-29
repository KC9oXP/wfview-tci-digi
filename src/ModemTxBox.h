#pragma once

// Transmit area shared by the PSK, Hell and CW tabs: mode warning, Call /
// My call, ten macro buttons (F1-F10 while the tab shows), the type-ahead
// box and Send / TX / RX / Abort / Hold TX / TX level.

#include <QWidget>

class ModemEngine;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class TxLevelSlider;
class TxToolButtons;

class ModemTxBox : public QWidget
{
    Q_OBJECT

public:
    // name is the mode as shown to the user ("PSK", "Hell", "CW").
    ModemTxBox(ModemEngine *engine, const QString &name, QWidget *parent = nullptr);

    // Installs F1-F10 and Esc on shortcutParent (the whole tab).
    void installShortcuts(QWidget *shortcutParent);
    QLineEdit *callField() const
    {
        return m_call;
    }

public slots:
    void setRadioState(bool ready, bool canTransmit, const QString &mode);
    void syncSettings();
    void syncTransmitting(bool on);
    // Copies a word double-clicked in a receive pane into Call if it looks like a call sign.
    void offerCall(const QString &word);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void syncMacros();
    void sendTyped();
    void editMacros();

private:
    void updateModeWarning();
    // Typing while transmitting: each key goes out at once and is shown at the end of the
    // box in the "sent" colour; that part is taken out again when the transmission ends.
    void liveType(const QString &s);
    void endLive();

    ModemEngine *m_engine;
    QString m_name;
    bool m_ready = false;
    bool m_canTx = false;
    QString m_mode;

    QLabel *m_modeWarning = nullptr;
    QLineEdit *m_call = nullptr;
    QLineEdit *m_myCall = nullptr;
    QList<QPushButton *> m_macroButtons;
    QPlainTextEdit *m_txText = nullptr;
    int m_liveStart = -1; // where the text typed live starts in the box (-1: none)
    QPushButton *m_send = nullptr;
    QPushButton *m_txBtn = nullptr;
    QPushButton *m_rxBtn = nullptr;
    QPushButton *m_abort = nullptr;
    QCheckBox *m_hold = nullptr;
    TxLevelSlider *m_txLevel = nullptr;
    TxToolButtons *m_tools = nullptr;
};
