// Klijent za Dedicated Server mod - isti interfejs kao P2PNetwork.
#pragma once
#include "INetwork.h"
#include "UserManager.h"

#include <QTcpSocket>
#include <QTimer>
#include <QElapsedTimer>
#include <QSet>

namespace bc {

class ServerClientNetwork : public INetwork {
    Q_OBJECT
public:
    ServerClientNetwork(UserManager *um, const QString &clientId, const QString &nickname,
                        const QString &host, int port, QObject *parent = nullptr);

    void start() override;
    void stop() override;
    bool isServerMode() const override { return true; }
    int fileRelayPort() const override { return m_fileRelayPort; }
    QString fileRelayHost() const override { return m_host; }
    void setHeartbeat(int intervalMs, int timeoutMs) { m_heartbeat->setInterval(intervalMs); m_heartbeatTimeoutMs = timeoutMs; }
    bool isConnected() const { return m_sock->state() == QAbstractSocket::ConnectedState; }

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
    void broadcastStatus(const QString &status) override;
    void broadcastFocus(bool active) override;
    void refresh() override;
    void setNickname(const QString &n) override;
    void setAvatar(const QString &b64) override;

private:
    bool writeText(const QString &recipient, const QByteArray &line) override;
    bool send(const QJsonObject &o);
    void tryConnect();
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void handle(const QJsonObject &msg);
    QJsonObject helloPayload() const;

    UserManager *m_um;
    QString m_host;
    int m_port;
    int m_fileRelayPort = 0;
    QByteArray m_buffer;
    QTcpSocket *m_sock;
    QTimer *m_reconnect;
    QTimer *m_heartbeat;
    int m_heartbeatTimeoutMs;
    QElapsedTimer m_lastReceived;
    QString m_session;            // dokazuje serveru da se vraća isti klijent
    QSet<QString> m_online;
    bool m_running = false;
    int m_retryMs = 1000;
};

} // namespace bc
