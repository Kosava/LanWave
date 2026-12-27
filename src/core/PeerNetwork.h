// Zajednički deo oba režima: šifrovane veze između dva uređaja i raspodela poruka.
#pragma once
#include "INetwork.h"
#include "Identity.h"
#include "UserManager.h"

#include <QElapsedTimer>
#include <QHash>
#include <QSslSocket>

namespace bc {

class PeerNetwork : public INetwork {
    Q_OBJECT
public:
    PeerNetwork(UserManager *um, const Identity &me, const QString &nickname, QObject *parent);
    ~PeerNetwork() override;
    void setHeartbeat(int intervalMs, int timeoutMs) { m_heartbeat.setInterval(intervalMs); m_heartbeatTimeoutMs = timeoutMs; }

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
    void respondFileOffer(const QString &targetId, const QString &transferId, bool accepted) override;
    void sendCallMessage(const QString &targetId, const QJsonObject &message) override { toPeer(targetId, message); }
    void postToBoard(const QJsonObject &post) override;

protected:
    enum class Scope { Any, Channel, Private };
    struct Link {
        QSslSocket *sock = nullptr;
        QString peerId;       // očekivani ID, a kad je ready i dokazan
        QByteArray buffer, pending;
        QElapsedTimer lastReceived;
        bool ready = false;
    };

    virtual QStringList channelRecipients() const = 0;            // "" = server deli dalje
    virtual bool toChannel(const QJsonObject &msg) = 0;
    virtual bool toPeer(const QString &id, const QJsonObject &msg) = 0;
    virtual bool channelReceipt(const QString &target, const QJsonObject &msg) { return toPeer(target, msg); }
    virtual void linkUp(Link *link) = 0;
    virtual void linkDown(const QString &peerId) = 0;             // nestala je poslednja veza sa uređajem
    virtual void linkMessage(Link *link, const QJsonObject &msg) = 0;
    virtual void beat() {}

    Link *addLink(QSslSocket *s, const QString &peerId);          // već šifrovan soket odmah postaje ready
    Link *linkTo(const QString &peerId) const;                    // prednost ima spremna veza
    void dropLink(QSslSocket *s);
    static bool writeLink(Link *link, const QByteArray &line);
    void dispatch(const QString &sender, const QJsonObject &msg, Scope scope);
    QJsonObject helloPayload() const;
    void acceptHello(const QString &id, const QJsonObject &info, const QString &ip, int port);

    UserManager *m_um;
    Identity m_me;
    QHash<QSslSocket *, Link *> m_links;
    QTimer m_heartbeat;
    int m_heartbeatTimeoutMs;

private:
    void readLink(QSslSocket *s);
    void linkEncrypted(QSslSocket *s);
};

} // namespace bc
