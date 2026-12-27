// Prozor za dolazni, odlazni i aktivan poziv.
#pragma once
#include "../core/CallManager.h"

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <functional>

namespace bc {

class CallWindow : public QDialog {
    Q_OBJECT
public:
    CallWindow(CallManager *calls, std::function<QString(const QString &)> nameOf, QWidget *parent = nullptr);
    std::function<void()> ring = [] {};     // zvuk dolaznog poziva

    QPushButton *acceptButton() const { return m_accept; }
    QPushButton *endButton() const { return m_end; }
    QString statusText() const { return m_status->text(); }

protected:
    void closeEvent(QCloseEvent *ev) override;
    void reject() override;                 // Esc

private:
    void refresh();
    CallManager *m_calls;
    std::function<QString(const QString &)> m_nameOf;
    QLabel *m_name, *m_status, *m_hint;
    QPushButton *m_accept, *m_end;
    QCheckBox *m_mute;
    QTimer m_tick, m_ringTimer, m_hideTimer;
};

} // namespace bc
