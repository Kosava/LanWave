#include "UserManager.h"
#include "../config/Constants.h"

#include <QDateTime>

namespace bc {

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

UserManager::UserManager(const QString &myClientId, QObject *parent)
    : QObject(parent), m_myId(myClientId) {
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &UserManager::checkTimeouts);
    m_timer.start();
}

void UserManager::upsertPeer(const QString &clientId, const QString &nickname, const QString &ip, int tcpPort,
                             const QString &hostname, const QString &status, std::optional<QString> avatarB64,
                             const QString &osInfo, std::optional<bool> windowActive, const QString &logonName,
                             const QString &cpuInfo, int ramMb) {
    if (clientId == m_myId) return;
    const bool isNew = !m_peers.contains(clientId);
    Peer &p = m_peers[clientId];
    if (isNew) {
        p.clientId = clientId;
        p.nickname = nickname;
        p.ip = ip;
        p.tcpPort = tcpPort;
        p.hostname = hostname;
        p.status = status;
    } else {
        p.nickname = nickname;
        p.ip = ip;
        p.tcpPort = tcpPort;
        if (!hostname.isEmpty()) p.hostname = hostname;
        p.status = status;
    }
    if (avatarB64.has_value()) p.avatarB64 = *avatarB64;
    if (!osInfo.isEmpty()) p.osInfo = osInfo;
    if (windowActive.has_value()) p.windowActive = *windowActive;
    if (!logonName.isEmpty()) p.logonName = logonName;
    if (!cpuInfo.isEmpty()) p.cpuInfo = cpuInfo;
    if (ramMb >= 0) p.ramMb = ramMb;
    p.lastSeen = nowSecs();

    if (isNew) emit userJoined(clientId);
    else emit userUpdated(clientId);
}

void UserManager::markOffline(const QString &clientId) {
    auto it = m_peers.find(clientId);
    if (it != m_peers.end() && it->status != STATUS_OFFLINE) {
        it->status = STATUS_OFFLINE;
        emit userUpdated(clientId);
    }
}

void UserManager::removePeer(const QString &clientId) {
    if (m_peers.remove(clientId)) emit userLeft(clientId);
}

void UserManager::setLatency(const QString &clientId, int ms) {
    auto it = m_peers.find(clientId);
    if (it != m_peers.end()) { it->latencyMs = ms; emit userUpdated(clientId); }
}

void UserManager::setAvatar(const QString &clientId, const QString &avatarB64) {
    auto it = m_peers.find(clientId);
    if (it != m_peers.end() && !avatarB64.isEmpty()) { it->avatarB64 = avatarB64; emit userUpdated(clientId); }
}

void UserManager::setStatus(const QString &clientId, const QString &status) {
    auto it = m_peers.find(clientId);
    if (it != m_peers.end()) { it->status = status; emit userUpdated(clientId); }
}

Peer *UserManager::getPeer(const QString &clientId) {
    auto it = m_peers.find(clientId);
    return it == m_peers.end() ? nullptr : &it.value();
}
const Peer *UserManager::getPeer(const QString &clientId) const {
    auto it = m_peers.constFind(clientId);
    return it == m_peers.constEnd() ? nullptr : &it.value();
}

Peer *UserManager::findByAddr(const QString &ip, int tcpPort) {
    for (auto it = m_peers.begin(); it != m_peers.end(); ++it)
        if (it->ip == ip && it->tcpPort == tcpPort) return &it.value();
    return nullptr;
}

QList<Peer> UserManager::allPeers() const { return m_peers.values(); }

void UserManager::checkTimeouts() {
    const double now = nowSecs();
    const QList<QString> ids = m_peers.keys();
    for (const QString &id : ids) {
        const Peer &p = m_peers[id];
        if (p.status != STATUS_OFFLINE && now - p.lastSeen > DISCOVERY_TIMEOUT_S) markOffline(id);
    }
}

} // namespace bc
