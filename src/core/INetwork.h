// Zajednički interfejs za oba mrežna backend-a (P2P i Server-klijent).
// UI radi isključivo sa INetwork* - nema grananja po modu.
#pragma once
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

class QSslSocket;

namespace bc {

class INetwork : public QObject {
    Q_OBJECT
public:
    explicit INetwork(QObject *parent = nullptr);
    int pendingCount() const;        // još nije predato mreži
    int unconfirmedCount() const { return int(m_outbox.size()) - pendingCount(); }
    void setAckTimeout(int ms) { m_ackTimeoutMs = ms; m_retry.setInterval(qMax(20, ms / 2)); }
    void discardPendingFor(const QString &recipient);
    ~INetwork() override = default;

    QString clientId;
    QString nickname;
    QString status = QStringLiteral("online");
    QString avatarB64;
    bool windowActive = true;
    bool shareSystemInfo = false;    // ime računara, sistem, procesor... samo ako korisnik dozvoli

    virtual void start() = 0;
    virtual void stop() = 0;
    virtual bool isServerMode() const { return false; }
    virtual int listenPort() const { return 0; }

    // --- slanje ---
    virtual QString sendChatMessage(const QString &channel, const QString &text, const QString &messageId = QString()) = 0;
    virtual QString sendPrivateMessage(const QString &targetId, const QString &text, const QString &messageId = QString()) = 0;
    virtual void sendChannelReaction(const QString &channel, const QString &messageId, const QString &emoji) = 0;
    virtual void sendPrivateReaction(const QString &targetId, const QString &messageId, const QString &emoji) = 0;
    virtual void sendChannelPin(const QString &channel, const QString &messageId, bool pinned) = 0;
    virtual void sendPrivatePin(const QString &targetId, const QString &messageId, bool pinned) = 0;
    virtual void sendChannelEdit(const QString &channel, const QString &messageId, const QString &newText) = 0;
    virtual void sendPrivateEdit(const QString &targetId, const QString &messageId, const QString &newText) = 0;
    virtual void sendChannelDelete(const QString &channel, const QString &messageId) = 0;
    virtual void sendPrivateDelete(const QString &targetId, const QString &messageId) = 0;
    virtual void sendChannelTyping(const QString &channel) = 0;
    virtual void sendPrivateTyping(const QString &targetId) = 0;
    virtual void sendReceipt(const QString &target, const QString &channel, const QString &mid, bool read) = 0;
    virtual void sendPing(const QString &targetId) = 0;
    virtual void sendBuzz(const QString &targetId) = 0;
    virtual void sendFileOffer(const QString &targetId, const QJsonObject &fileInfo) = 0;
    virtual void respondFileOffer(const QString &targetId, const QString &transferId, bool accepted) = 0;
    // Nova šifrovana veza za jedan fajl; šalje se tek posle signala encrypted(). Može biti nullptr.
    virtual QSslSocket *openFileStream(const QString &targetId) = 0;
    virtual void sendCallMessage(const QString &targetId, const QJsonObject &message) = 0;
    virtual void postToBoard(const QJsonObject &post) = 0;
    virtual void syncBoardTo(const QString &targetId, const QJsonArray &posts) { Q_UNUSED(targetId); Q_UNUSED(posts); }
    virtual void broadcastStatus(const QString &status) = 0;
    virtual void broadcastFocus(bool active) = 0;
    virtual void refresh() = 0;
    virtual void setNickname(const QString &newNickname) = 0;
    virtual void setAvatar(const QString &avatarB64) = 0;

protected:
    bool submitText(const QStringList &recipients, const QJsonObject &message);
    void retryPending();
    void changePending(const QString &mid, const QString &text);
    void removePending(const QString &mid);
    void acknowledge(const QString &recipient, const QString &mid);
    void requeue(const QString &recipient);   // veza je pukla: nepotvrđeno se šalje ponovo
    void requeueAll();
    virtual bool writeText(const QString &recipient, const QByteArray &line) = 0;

private:
    struct Pending {
        QString recipient, mid;
        QByteArray line;
        qint64 sentAt = -1;   // -1 = čeka slanje, inače vreme predaje mreži
        int attempts = 0;     // koliko puta je potvrda izostala
    };
    QElapsedTimer m_clock;
    int m_ackTimeoutMs;
    QList<Pending> m_outbox;
    QTimer m_retry;
    void updatePending();

signals:
    void receiptReceived(const QString &sender, const QString &channel, const QString &mid, bool read);
    void pendingChanged(int count);
    void chatMessageReceived(const QString &channel, const QString &senderId, const QString &text, const QString &messageId);
    void privateMessageReceived(const QString &senderId, const QString &text, const QString &messageId);
    void pongReceived(const QString &clientId, int latencyMs);
    void buzzReceived(const QString &senderId);
    void fileOfferReceived(const QString &senderId, const QJsonObject &fileInfo);
    void fileResponseReceived(const QString &senderId, const QString &transferId, bool accepted);
    void fileStreamReceived(QSslSocket *socket, const QString &senderId);   // pošiljalac je proveren
    void callMessageReceived(const QString &senderId, const QJsonObject &message);
    void boardPostReceived(const QJsonObject &post);
    void boardSyncReceived(const QJsonArray &posts);
    void reactionReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &emoji);
    void pinReceived(const QString &senderId, const QString &channel, const QString &messageId, bool pinned);
    void editReceived(const QString &senderId, const QString &channel, const QString &messageId, const QString &newText);
    void deleteReceived(const QString &senderId, const QString &channel, const QString &messageId);
    void typingReceived(const QString &senderId, const QString &channel);
    void networkError(const QString &message);
    void connectionStateChanged(bool connected);   // samo Server mod
};

// --- Pomoćne JSON funkcije (newline-delimited JSON) ---
enum class MessageRead { Ready, Incomplete, Oversized };
MessageRead takeMessage(QByteArray &buffer, QJsonObject *out);
QByteArray toLine(const QJsonObject &o);
bool parseJsonObject(const QByteArray &raw, QJsonObject *out);
QString newMessageId();     // uuid4().hex
QString newUuid();          // uuid4 sa crticama

} // namespace bc
