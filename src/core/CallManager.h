// Tok poziva jedan na jedan: poziv, zvono, prihvatanje, prekid. Dogovor ide šifrovanom vezom.
#pragma once
#include "CallMedia.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QTimer>
#include <functional>

namespace bc {

class INetwork;

class CallManager : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Outgoing, Incoming, Connecting, Active };
    explicit CallManager(INetwork *net, QObject *parent = nullptr);

    State state() const { return m_state; }
    QString peerId() const { return m_peer; }
    int seconds() const { return m_state == State::Active ? int(m_clock.elapsed() / 1000) : 0; }
    bool isRinging() const { return m_ringing; }      // druga strana je potvrdila da zvoni
    CallMedia *media() const { return m_media; }
    void setRingTimeout(int ms) { m_timeout.setInterval(ms); }

    std::function<bool(const QString &)> isAllowedFn = [](const QString &) { return true; };

    bool call(const QString &peerId);
    void accept();
    void hangUp();       // i odbijanje i prekid

signals:
    void stateChanged();
    void ended(const QString &peerId, const QString &text, bool missed);

private:
    void onMessage(const QString &sender, const QJsonObject &msg);
    void send(const QString &to, const QString &type, const QString &callId, const QJsonObject &extra = {});
    void createMedia();
    void setState(State s);
    void finish(const QString &text, const QString &reason = QString());   // reason = javi drugoj strani

    INetwork *m_net;
    State m_state = State::Idle;
    QString m_peer, m_callId, m_offer;
    CallMedia *m_media = nullptr;
    QTimer m_timeout, m_connectTimeout;
    QElapsedTimer m_clock;
    bool m_ringing = false;
};

} // namespace bc
