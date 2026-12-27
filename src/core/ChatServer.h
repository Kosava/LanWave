// Opcioni centralizovani server (Dedicated Server mod) + relej za fajlove.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

namespace bc {

class FileRelay : public QObject {
    Q_OBJECT
public:
    explicit FileRelay(QObject *parent = nullptr);
    int start(int portHint);
    void stop();
    int port() const { return m_server->serverPort(); }

private:
    struct Pending {
        QTcpSocket *sock = nullptr;
        QByteArray leftover;
    };
    void onNewConnection();
    void onPreambleRead(QTcpSocket *s);
    void wirePair(QTcpSocket *a, QTcpSocket *b);
    void onSideDisconnected(QTcpSocket *s);

    QTcpServer *m_server;
    QHash<QTcpSocket *, QByteArray> m_preamble;
    QHash<QString, Pending> m_pending;
    QHash<QTcpSocket *, QString> m_pendingId;
};

class ChatServer : public QObject {
    Q_OBJECT
public:
    explicit ChatServer(int port, QObject *parent = nullptr);

    bool start();
    void stop();
    int port() const { return m_port; }
    int fileRelayPort() const { return m_fileRelayPort; }
    int clientCount() const;

signals:
    void clientConnected(const QString &clientId);
    void clientDisconnected(const QString &clientId);
    void logMessage(const QString &text);

private:
    struct Handle {
        QTcpSocket *sock = nullptr;
        QByteArray buffer;
        QString clientId;
        QJsonObject info;
    };
    void onNewConnection();
    void onReadyRead(Handle *h);
    void handleMessage(Handle *h, const QJsonObject &msg);
    void relay(const QJsonObject &msg, Handle *exclude);
    void sendTo(Handle *h, const QJsonObject &msg);
    void onDisconnected(Handle *h);

    int m_port;
    int m_fileRelayPort = 0;
    QTcpServer *m_server;
    FileRelay *m_relay;
    QList<Handle *> m_clients;
    QJsonArray m_boardPosts;
};

} // namespace bc
