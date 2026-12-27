#include "TlsServer.h"

#include <QSslSocket>
#include <memory>

namespace bc {

void TlsServer::incomingConnection(qintptr descriptor) {
    auto *s = new QSslSocket(this);
    if (!s->setSocketDescriptor(descriptor) || m_handshakes >= MaxHandshakes) {
        s->abort();
        s->deleteLater();
        return;
    }
    ++m_handshakes;
    auto counted = std::make_shared<bool>(true);
    const auto done = [this, counted] { if (*counted) { *counted = false; --m_handshakes; } };
    connect(s, &QSslSocket::disconnected, this, done);
    acceptSecure(s, m_me, QString(), [this, s, done](const QString &id, const QByteArray &proto) {
        done();
        emit ready(s, id, proto);
    });
}

} // namespace bc
