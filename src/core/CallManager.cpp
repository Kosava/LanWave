#include "CallManager.h"
#include "INetwork.h"
#include "../config/Constants.h"

namespace bc {

CallManager::CallManager(INetwork *net, QObject *parent) : QObject(parent), m_net(net) {
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(CALL_RING_TIMEOUT_MS);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finish(m_state == State::Incoming ? "Propušten poziv." : "Nema odgovora.", "timeout");
    });
    m_connectTimeout.setSingleShot(true);
    m_connectTimeout.setInterval(CALL_CONNECT_TIMEOUT_MS);
    connect(&m_connectTimeout, &QTimer::timeout, this, [this] {
        finish("Veza za zvuk nije uspostavljena. Proveri firewall.", "failed");
    });
    connect(net, &INetwork::callMessageReceived, this, &CallManager::onMessage);
}

void CallManager::send(const QString &to, const QString &type, const QString &callId, const QJsonObject &extra) {
    QJsonObject o = extra;
    o.insert("type", type);
    o.insert("call_id", callId);
    m_net->sendCallMessage(to, o);
}

void CallManager::setState(State s) {
    m_state = s;
    emit stateChanged();
}

void CallManager::createMedia() {
    m_media = new CallMedia(this);
    connect(m_media, &CallMedia::connected, this, [this] {
        if (m_state != State::Connecting) return;
        m_connectTimeout.stop();
        m_clock.start();
        setState(State::Active);
    });
    connect(m_media, &CallMedia::failed, this, [this] { finish("Veza je prekinuta.", "failed"); });
}

bool CallManager::call(const QString &peerId) {
    if (m_state != State::Idle || !CallMedia::available() || !isAllowedFn(peerId)) return false;
    m_peer = peerId;
    m_callId = newMessageId();
    m_ringing = false;
    createMedia();
    connect(m_media, &CallMedia::localDescription, this, [this](const QString &sdp) {
        send(m_peer, MSG_CALL_OFFER, m_callId, {{"sdp", sdp}, {"media", "audio"}});
    });
    m_timeout.start();
    setState(State::Outgoing);
    m_media->createOffer();
    return true;
}

void CallManager::accept() {
    if (m_state != State::Incoming) return;
    createMedia();
    connect(m_media, &CallMedia::localDescription, this, [this](const QString &sdp) {
        send(m_peer, MSG_CALL_ANSWER, m_callId, {{"sdp", sdp}});
    });
    if (!m_media->createAnswer(m_offer)) { finish("Poziv nije ispravan.", "failed"); return; }
    m_timeout.stop();
    m_connectTimeout.start();
    setState(State::Connecting);
}

void CallManager::hangUp() {
    if (m_state == State::Idle) return;
    finish(m_state == State::Incoming ? "Poziv je odbijen." : "Poziv je završen.", m_state == State::Incoming ? "declined" : "hangup");
}

void CallManager::finish(const QString &text, const QString &reason) {
    if (m_state == State::Idle) return;
    const QString peer = m_peer, callId = m_callId;
    const bool missed = m_state == State::Incoming && reason != QLatin1String("declined");
    m_timeout.stop();
    m_connectTimeout.stop();
    if (m_media) {
        m_media->disconnect(this);
        m_media->deleteLater();   // može da se pozove iz njegovog signala
        m_media = nullptr;
    }
    m_peer.clear();
    m_callId.clear();
    m_offer.clear();
    if (!reason.isEmpty()) send(peer, MSG_CALL_END, callId, {{"reason", reason}});
    setState(State::Idle);
    emit ended(peer, text, missed);
}

void CallManager::onMessage(const QString &sender, const QJsonObject &msg) {
    const QString type = msg.value("type").toString();
    const QString callId = msg.value("call_id").toString();
    if (callId.isEmpty() || callId.size() > 64) return;

    if (type == MSG_CALL_OFFER) {
        if (!isAllowedFn(sender)) return;                        // blokiran: ne odajemo ni da postojimo
        if (!CallMedia::available()) { send(sender, MSG_CALL_END, callId, {{"reason", "unsupported"}}); return; }
        // Oboje zovu u isto vreme: važi poziv uređaja sa manjim ID-jem, a drugi ga odmah prihvata.
        const bool crossed = m_state == State::Outgoing && sender == m_peer;
        if (crossed && m_net->clientId < sender) return;
        if (m_state != State::Idle && !crossed) { send(sender, MSG_CALL_END, callId, {{"reason", "busy"}}); return; }
        if (crossed) {
            m_media->disconnect(this);
            m_media->deleteLater();
            m_media = nullptr;
        }
        m_peer = sender;
        m_callId = callId;
        m_offer = msg.value("sdp").toString();
        m_timeout.start();
        m_state = State::Incoming;
        if (crossed) { accept(); return; }
        send(sender, MSG_CALL_RINGING, callId);
        emit stateChanged();
        return;
    }
    if (sender != m_peer || callId != m_callId) return;          // samo učesnik može da menja poziv
    if (type == MSG_CALL_RINGING && m_state == State::Outgoing) {
        m_ringing = true;
        emit stateChanged();
    } else if (type == MSG_CALL_ANSWER && m_state == State::Outgoing) {
        if (!m_media->setAnswer(msg.value("sdp").toString())) { finish("Odgovor na poziv nije ispravan.", "failed"); return; }
        m_timeout.stop();
        m_connectTimeout.start();
        setState(State::Connecting);
    } else if (type == MSG_CALL_END) {
        const QString r = msg.value("reason").toString();
        finish(r == "declined" ? "Poziv je odbijen." : r == "busy" ? "Korisnik je zauzet." : r == "timeout" ? "Nema odgovora."
               : r == "unsupported" ? "Korisnikov program ne podržava pozive." : r == "failed" ? "Veza nije uspostavljena."
               : m_state == State::Incoming ? "Propušten poziv." : "Poziv je završen.");
    }
}

} // namespace bc
