// Serverless P2P mrežni sloj: UDP broadcast otkrivanje + TCP poruke.
#pragma once
#include "INetwork.h"
#include "UserManager.h"

#include <QHash>
#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>

namespace bc {

class P2PNetwork : public INetwork {
    Q_OBJECT
public:
    P2PNetwork(UserManager *um, const QString &clientId, const QString &nickname,
               const QString &broadcastAddress = QString(), QObject *parent = nullptr);
    ~P2PNetwork() override;

    void start() override;
    void stop() override;
    int listenPort() const override { return m_listenPort; }

    QString sendChatMessage(const QString &channel, const QString &text, const QString &messageId = QString()) override;
    QString sendPrivateMessage(const QString &targetId, const QString &text, const QString &messageId = QString()) override;
    void sendChannelReaction(const QString &channel, const QString &messageId, const QString &emoji) override;
    void sendPrivateReaction(const QString &targetId, const QString &messageId, const QString &emoji) override;
    void sendChannelPin(const QString &channel, const QString &messageId, bool pinned) override;
    void sendPrivatePin(const QString &targetId, const QString &messageId, bool pinned) override;
    void sendChannelEdit(const QString &channel, const QString &messageId, const QString &newText) override;
    void sendPrivateEdit(const QString &targetId, const QString &messageId, const QString &newText) override;
    void sendChannelDelete(const QString &channel, const QString &messageId) override;
    void sendPrivateDelete(const QString &targetId, const QString &messageId) override;
    void sendChannelTyping(const QString &channel) override;
    void sendPrivateTyping(const QString &targetId) override;
    void sendReceipt(const QString &target, const QString &channel, const QString &mid, bool read) override;
    void sendPing(const QString &targetId) override;
    void sendBuzz(const QString &targetId) override;
    void sendFileOffer(const QString &targetId, const QJsonObject &fileInfo) override;
    void respondFileOffer(const QString &targetId, const QString &transferId, bool accepted, int filePort = -1) override;
    void postToBoard(const QJsonObject &post) override;
    void syncBoardTo(const QString &targetId, const QJsonArray &posts) override;
    void broadcastStatus(const QString &status) override;
    void broadcastFocus(bool active) override;
    void refresh() override { broadcastHello(); }
    void setNickname(const QString &n) override;
    void setAvatar(const QString &b64) override;

    void broadcastHello();
    void broadcastBye();

private:
    bool writeText(const QString &recipient, const QByteArray &line) override;
    struct Conn {
        QTcpSocket *sock = nullptr;
        QByteArray buffer;
        QString peerId;       // prvi ID viđen na vezi; kasnije ne sme da se promeni
        QByteArray pending;   // izlazni bajtovi dok se veza još uspostavlja
    };

    void sendUdp(const QJsonObject &payload);
    void onUdpReadyRead();
    void handleUdp(const QJsonObject &msg, const QString &senderIp);

    void onNewConnection();
    Conn *getOrCreateOutConn(const QString &clientId);
    bool sendToPeer(const QString &clientId, const QJsonObject &payload);
    void broadcastToAll(const QJsonObject &payload);
    void onTcpReadyRead(Conn *c);
    void handleTcp(const QJsonObject &msg, Conn *c);
    void sendAvatarToNewPeer(const QString &clientId);
    void dropConn(Conn *c);

    UserManager *m_um;
    QHostAddress m_broadcastTarget;
    QUdpSocket *m_udp;
    QTimer *m_helloTimer;
    QTcpServer *m_server;
    int m_listenPort = 0;
    QHash<QString, Conn *> m_out;      // vlasnik: m_all
    QList<Conn *> m_in;
    QList<Conn *> m_all;               // svi živi Conn objekti (vlasništvo)
};

} // namespace bc
