// TCP server koji prima samo šifrovane veze sa poznatim ključem druge strane.
#pragma once
#include "Identity.h"

#include <QTcpServer>

class QSslSocket;

namespace bc {

class TlsServer : public QTcpServer {
    Q_OBJECT
public:
    explicit TlsServer(const Identity &me, QObject *parent = nullptr) : QTcpServer(parent), m_me(me) {}

signals:
    void ready(QSslSocket *socket, const QString &peerId, const QByteArray &protocol);

protected:
    void incomingConnection(qintptr descriptor) override;

private:
    static constexpr int MaxHandshakes = 128;
    Identity m_me;
    int m_handshakes = 0;
};

} // namespace bc
