// Ključ uređaja i pravila za šifrovane veze (docs/PROTOCOL.md).
#pragma once
#include <QSslCertificate>
#include <QSslKey>
#include <QString>
#include <functional>

class QSslSocket;

namespace bc {

inline const QByteArray PROTO_CHAT = QByteArrayLiteral("lanwave/2");
inline const QByteArray PROTO_FILE = QByteArrayLiteral("lanwave-file/2");

class Identity {
public:
    // Učitava ključ, ili ga pravi ako ne postoji. Neispravan fajl se čuva sa strane.
    static Identity load(const QString &path);
    bool isValid() const { return !m_cert.isNull() && !m_key.isNull(); }
    QString id() const { return m_id; }
    const QSslCertificate &certificate() const { return m_cert; }
    const QSslKey &key() const { return m_key; }

private:
    bool parse(const QByteArray &pem);
    QSslCertificate m_cert;
    QSslKey m_key;
    QString m_id;
};

QString deviceId(const QSslCertificate &cert);            // SHA-256 javnog ključa, 64 hex znaka
bool isDeviceId(const QString &id);
QString verificationCode(const QString &a, const QString &b);   // 12 grupa po 5 cifara, isto na obe strane

// Bira OpenSSL u Qt-u. Vraća false ako ga nema: Qt-ov Windows dodatak (schannel) nije dovoljan za protokol 2.
bool secureConnectionsAvailable();

// TLS 1.3 sa obostranim ključevima. Ako je expectedId zadat, drugi ključ prekida vezu pre prve poruke.
void useIdentity(QSslSocket *s, const Identity &me, const QList<QByteArray> &protocols,
                 const QString &expectedId = QString());
// Prijem veze: posle uspešne provere zove ready(id, protokol); inače se soket sam briše.
void acceptSecure(QSslSocket *s, const Identity &me, const QString &expectedId,
                  std::function<void(const QString &id, const QByteArray &protocol)> ready);

} // namespace bc
