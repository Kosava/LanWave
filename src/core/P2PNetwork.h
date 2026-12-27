// Režim bez servera: UDP nagoveštaj adrese + jedna šifrovana veza sa svakim uređajem.
#pragma once
#include "PeerNetwork.h"
#include "TlsServer.h"
#include "../config/Constants.h"

#include <QHostAddress>
#include <QUdpSocket>

namespace bc {

class P2PNetwork : public PeerNetwork {
    Q_OBJECT
public:
    P2PNetwork(UserManager *um, const Identity &me, const QString &nickname,
               const QString &broadcastAddress = QString(), QObject *parent = nullptr,
               int discoveryPort = UDP_DISCOVERY_PORT);

    void start() override;
    void stop() override;
    int listenPort() const override { return m_server->serverPort(); }
    QSslSocket *openFileStream(const QString &peerId) override;
    // Ručno zadata adresa, za mreže gde broadcast ne prolazi. ID se saznaje iz ključa.
    void connectToAddress(const QString &host, int port, const QString &expectedId = QString());

    void syncBoardTo(const QString &targetId, const QJsonArray &posts) override;
    void broadcastStatus(const QString &status) override;
    void broadcastFocus(bool active) override;
    void refresh() override { sendBeacon(); }
    void setNickname(const QString &n) override;
    void setAvatar(const QString &b64) override;

private:
    struct Address { QString ip; int port = 0; int unanswered = 0; };

    QStringList channelRecipients() const override;
    bool toChannel(const QJsonObject &msg) override;
    bool toPeer(const QString &id, const QJsonObject &msg) override;
    bool writeText(const QString &recipient, const QByteArray &line) override;
    void linkUp(Link *link) override;
    void linkDown(const QString &peerId) override;
    void linkMessage(Link *link, const QJsonObject &msg) override;

    void sendBeacon();
    void onUdpReadyRead();
    void handleBeacon(const QJsonObject &msg, const QString &ip);

    QHostAddress m_broadcastTarget;
    int m_discoveryPort;
    QUdpSocket *m_udp;
    QTimer m_beacon;
    TlsServer *m_server;
    QHash<QString, Address> m_addresses;
};

} // namespace bc
