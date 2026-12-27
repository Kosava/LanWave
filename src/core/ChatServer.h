// Opcioni centralizovani server (Dedicated Server mod) + relej za fajlove.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <QTimer>

namespace bc {

class FileRelay : public QObject {
    Q_OBJECT
public:
    explicit FileRelay(QObject *parent = nullptr);
    int start(int portHint);
    void stop();
    int port() const { return m_server->serverPort(); }
    qint64 bufferedBytes() const;      // za testove

private:
    struct Pending {
        QTcpSocket *sock = nullptr;
        QByteArray leftover;
    };
    void onNewConnection();
    void onPreambleRead(QTcpSocket *s);
    void wirePair(QTcpSocket *a, QTcpSocket *b);
    void onSideDisconnected(QTcpSocket *s);
    void expire(QTcpSocket *s);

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
    FileRelay *relay() const { return m_relay; }
    int clientCount() const;
    void setMaxMessagesPerWindow(int n) { m_maxPerWindow = n; }
    void setTimeouts(int silentMs, int loginMs, int checkEveryMs);

signals:
    void clientConnected(const QString &clientId);
    void clientDisconnected(const QString &clientId);
    void logMessage(const QString &text);

private:
    struct Handle {
        QTcpSocket *sock = nullptr;
        QByteArray buffer;
        QString clientId;           // prazno dok se klijent ne prijavi (HELLO)
        QString session;
        QJsonObject info;
        QElapsedTimer lastReceived;
        bool closing = false;
        qint64 windowStart = 0;     // ograničenje broja poruka
        int inWindow = 0;
    };
    void onNewConnection();
    void onReadyRead(Handle *h);
    void handleMessage(Handle *h, QJsonObject msg);
    void handleHello(Handle *h, const QJsonObject &msg);
    void reject(Handle *h, const QString &reason);
    void dropSilentClients();
    void broadcast(const QJsonObject &msg, Handle *exclude);
    void sendTo(Handle *h, const QJsonObject &msg);
    void onDisconnected(Handle *h);

    int m_port;
    int m_fileRelayPort = 0;
    QTcpServer *m_server;
    FileRelay *m_relay;
    QList<Handle *> m_clients;
    QTimer m_watchdog;
    int m_silentMs, m_loginMs;
    int m_maxPerWindow = 600;      // u 10 sekundi, po klijentu
    QElapsedTimer m_clock;
    QJsonArray m_boardPosts;
};

} // namespace bc
