// Režim sa serverom: kanali idu preko servera, a privatno kroz tunel koji server ne može da čita.
#pragma once
#include "PeerNetwork.h"
#include "ServerAccess.h"

#include <QPointer>
#include <QSet>

namespace bc {

class ServerClientNetwork : public PeerNetwork {
    Q_OBJECT
public:
    ServerClientNetwork(UserManager *um, const Identity &me, const QString &nickname,
                        const ServerAddress &server, QObject *parent = nullptr);
    ~ServerClientNetwork() override;

    void start() override;
    void stop() override;
    bool isServerMode() const override { return true; }
    bool isConnected() const { return m_loggedIn; }
    QSslSocket *openFileStream(const QString &peerId) override;

    void broadcastStatus(const QString &status) override;
    void broadcastFocus(bool active) override;
    void refresh() override;
    void setNickname(const QString &n) override;
    void setAvatar(const QString &b64) override;

protected:
    bool writeText(const QString &recipient, const QByteArray &line) override;

private:
    QStringList channelRecipients() const override { return {QString()}; }
    bool toChannel(const QJsonObject &msg) override { return m_loggedIn && send(msg); }
    bool toPeer(const QString &id, const QJsonObject &msg) override;
    bool channelReceipt(const QString &target, const QJsonObject &msg) override;
    void linkUp(Link *) override {}
    void linkDown(const QString &) override {}
    void linkMessage(Link *link, const QJsonObject &msg) override { dispatch(link->peerId, msg, Scope::Private); }
    void beat() override;

    bool send(const QJsonObject &o);
    void sendHello();
    void tryConnect();
    void onDisconnected();
    void onReadyRead();
    void handle(const QJsonObject &msg);
    Link *openTunnel(const QString &peerId);
    void requestTunnel(QSslSocket *s, const QString &peerId);
    void joinTunnel(const QJsonObject &msg);
    void enterRelay(QSslSocket *s, const QString &ticket, std::function<void()> connected);

    ServerAddress m_address;
    int m_relayPort = 0;
    QByteArray m_buffer;
    QSslSocket *m_sock;
    QTimer m_reconnect;
    QElapsedTimer m_lastReceived;
    QHash<QString, QPointer<QSslSocket>> m_requests;   // tunel koji čeka broj od servera
    QSet<QString> m_online;
    bool m_running = false, m_loggedIn = false;
    int m_retryMs = 1000;
};

} // namespace bc
