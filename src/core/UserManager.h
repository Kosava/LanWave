// Praćenje prisutnih korisnika (peer-ova): IP, status, avatar, timeout.
#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <optional>

namespace bc {

struct Peer {
    QString clientId;
    QString nickname;
    QString ip;
    int tcpPort = 0;
    QString hostname;
    QString status = QStringLiteral("online");
    QString avatarB64;
    int latencyMs = -1;
    QString osInfo;
    bool windowActive = true;
    QString logonName;
    QString cpuInfo;
    int ramMb = -1;            // -1 = nepoznato
    bool phone = false, canCall = false, canReceiveFiles = true;   // iz predstavljanja
    double lastSeen = 0;       // sekunde od epohe
};

class UserManager : public QObject {
    Q_OBJECT
public:
    explicit UserManager(const QString &myClientId, QObject *parent = nullptr);

    void upsertPeer(const QString &clientId, const QString &nickname, const QString &ip, int tcpPort,
                    const QString &hostname = QString(), const QString &status = QStringLiteral("online"),
                    std::optional<QString> avatarB64 = std::nullopt, const QString &osInfo = QString(),
                    std::optional<bool> windowActive = std::nullopt, const QString &logonName = QString(),
                    const QString &cpuInfo = QString(), int ramMb = -1);
    void markOffline(const QString &clientId);
    void removePeer(const QString &clientId);
    void setLatency(const QString &clientId, int ms);
    void setAvatar(const QString &clientId, const QString &avatarB64);
    void setStatus(const QString &clientId, const QString &status);   // + userUpdated

    Peer *getPeer(const QString &clientId);
    const Peer *getPeer(const QString &clientId) const;
    Peer *findByAddr(const QString &ip, int tcpPort);
    QList<Peer> allPeers() const;

    QString myClientId() const { return m_myId; }
    void checkTimeouts();   // javno radi testova
    // U server modu prisutnost javlja server, pa tajmaut otkrivanja ne važi.
    void setTimeoutsEnabled(bool on) { on ? m_timer.start() : m_timer.stop(); }

signals:
    void userJoined(const QString &clientId);
    void userLeft(const QString &clientId);
    void userUpdated(const QString &clientId);

private:
    QString m_myId;
    QHash<QString, Peer> m_peers;
    QTimer m_timer;
};

} // namespace bc
