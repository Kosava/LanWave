#include "CallWindow.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace bc {

CallWindow::CallWindow(CallManager *calls, std::function<QString(const QString &)> nameOf, QWidget *parent)
    : QDialog(parent), m_calls(calls), m_nameOf(std::move(nameOf)) {
    setWindowTitle("Poziv");
    setMinimumWidth(340);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    m_name = new QLabel;
    m_name->setTextFormat(Qt::PlainText);
    m_name->setAlignment(Qt::AlignCenter);
    m_name->setStyleSheet("font-size: 16pt; font-weight: 600;");
    m_status = new QLabel;
    m_status->setAlignment(Qt::AlignCenter);
    m_hint = new QLabel("Računar nema mikrofon. Čuješ sagovornika, ali on ne čuje tebe.");
    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignCenter);
    m_mute = new QCheckBox("Isključi mikrofon");
    m_accept = new QPushButton("Prihvati");
    m_end = new QPushButton("Prekini");
    for (auto *b : {m_accept, m_end}) b->setAutoDefault(false);   // Enter u toku pisanja ne sme da prihvati poziv
    layout->addWidget(m_name);
    layout->addWidget(m_status);
    layout->addWidget(m_hint);
    layout->addWidget(m_mute, 0, Qt::AlignCenter);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_accept);
    buttons->addWidget(m_end);
    layout->addLayout(buttons);

    connect(m_accept, &QPushButton::clicked, calls, &CallManager::accept);
    connect(m_end, &QPushButton::clicked, this, [this] {
        if (m_calls->state() == CallManager::State::Idle) hide();
        else m_calls->hangUp();
    });
    connect(m_mute, &QCheckBox::toggled, this, [this](bool on) { if (m_calls->media()) m_calls->media()->setMuted(on); });
    connect(calls, &CallManager::stateChanged, this, &CallWindow::refresh);
    connect(calls, &CallManager::ended, this, [this](const QString &, const QString &text) {
        m_status->setText(text);
        m_hideTimer.start();
    });
    m_tick.setInterval(500);
    connect(&m_tick, &QTimer::timeout, this, &CallWindow::refresh);
    m_ringTimer.setInterval(2000);
    connect(&m_ringTimer, &QTimer::timeout, this, [this] { ring(); });
    m_hideTimer.setSingleShot(true);
    m_hideTimer.setInterval(2500);
    connect(&m_hideTimer, &QTimer::timeout, this, &QDialog::hide);
}

void CallWindow::refresh() {
    using S = CallManager::State;
    const S s = m_calls->state();
    if (s != S::Idle) {
        m_hideTimer.stop();
        m_name->setText(m_nameOf(m_calls->peerId()));
    }
    const int t = m_calls->seconds();
    switch (s) {
    case S::Idle: break;
    case S::Outgoing: m_status->setText(m_calls->isRinging() ? "Zvoni…" : "Pozivam…"); break;
    case S::Incoming: m_status->setText("Dolazni poziv"); break;
    case S::Connecting: m_status->setText("Povezujem…"); break;
    case S::Active: m_status->setText(QStringLiteral("U toku  %1:%2").arg(t / 60).arg(t % 60, 2, 10, QChar('0'))); break;
    }
    m_accept->setVisible(s == S::Incoming);
    m_end->setText(s == S::Incoming ? "Odbij" : s == S::Idle ? "Zatvori" : "Prekini");
    const bool talking = s == S::Active || s == S::Connecting;
    const bool mic = m_calls->media() && m_calls->media()->hasMicrophone();
    m_hint->setVisible(m_calls->media() && !mic);
    m_mute->setVisible(talking && mic);
    if (s == S::Idle) m_mute->setChecked(false);
    if (s == S::Active) { if (!m_tick.isActive()) m_tick.start(); } else m_tick.stop();
    if (s == S::Incoming) { if (!m_ringTimer.isActive()) { ring(); m_ringTimer.start(); } } else m_ringTimer.stop();
    if (s != S::Idle && !isVisible()) {
        show();
        raise();
        activateWindow();
    }
}

void CallWindow::closeEvent(QCloseEvent *ev) {
    m_calls->hangUp();
    QDialog::closeEvent(ev);
}
void CallWindow::reject() {
    m_calls->hangUp();
    hide();
}

} // namespace bc
