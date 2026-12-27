// Opcioni server: deli kanale članovima i spaja dva uređaja u tunel koji ne može da čita.
#pragma once
#include "ServerAccess.h"
#include "TlsServer.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <QTimer>

namespace bc {

class TunnelRelay : public QObject {
    Q_OBJECT
public:
    explicit TunnelRelay(QObject *parent = nullptr);
    int start(int portHint);
    void stop();
    int port() const { return m_server->serverPort(); }
    QString issueTicket();             // važi za dve veze, 60 s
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
    QHash<QString, int> m_tickets;     // broj -> koliko veza još sme da ga iskoristi
    QHash<QString, Pending> m_pending;
    QHash<QTcpSocket *, QString> m_pendingId;
};

class ChatServer : public QObject {
    Q_OBJECT
public:
    // dataDir čuva ključ servera i spisak dozvoljenih uređaja.
    ChatServer(int port, const QString &dataDir, QObject *parent = nullptr);
    static QString defaultDataDir();

    bool start();
    void stop();
    int port() const { return m_port; }
    int relayPort() const { return m_relayPort; }
    TunnelRelay *relay() const { return m_relay; }
    QString serverId() const { return m_me.id(); }
    ServerAccess &access() { return m_access; }
    ServerAddress createInvite(const QString &host);
    int clientCount() const;
    void setMaxMessagesPerWindow(int n) { m_maxPerWindow = n; }
    void setTimeouts(int silentMs, int loginMs, int checkEveryMs);

signals:
    void clientConnected(const QString &clientId);
    void clientDisconnected(const QString &clientId);
    void logMessage(const QString &text);

private:
    struct Handle {
        QSslSocket *sock = nullptr;
        QByteArray buffer;
        QString clientId;           // iz ključa
        bool loggedIn = false;
        QJsonObject info;
        QElapsedTimer lastReceived;
        bool closing = false;
        qint64 windowStart = 0;     // ograničenje broja poruka
        int inWindow = 0;
    };
    void addClient(QSslSocket *s, const QString &id);
    void onReadyRead(Handle *h);
    void handleMessage(Handle *h, QJsonObject msg);
    void handleHello(Handle *h, const QJsonObject &msg);
    void reject(Handle *h, const QString &reason);
    void dropSilentClients();
    Handle *find(const QString &id) const;
    void openTunnel(Handle *from, const QJsonObject &msg);
    void broadcast(const QJsonObject &msg, Handle *exclude);
    void sendTo(Handle *h, const QJsonObject &msg);
    void onDisconnected(Handle *h);

    int m_port;
    int m_relayPort = 0;
    Identity m_me;
    ServerAccess m_access;
    TlsServer *m_server;
    TunnelRelay *m_relay;
    QList<Handle *> m_clients;
    QTimer m_watchdog;
    int m_silentMs, m_loginMs;
    int m_maxPerWindow = 600;      // u 10 sekundi, po klijentu
    QElapsedTimer m_clock;
    QJsonArray m_boardPosts;
};

} // namespace bc
