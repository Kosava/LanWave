#include "Identity.h"
#include "../config/Constants.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <memory>

#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

namespace bc {

QString deviceId(const QSslCertificate &cert) {
    if (cert.isNull()) return {};
    return QString::fromLatin1(QCryptographicHash::hash(cert.publicKey().toDer(), QCryptographicHash::Sha256).toHex());
}

bool isDeviceId(const QString &id) {
    static const QRegularExpression re(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    return re.match(id).hasMatch();
}

QString verificationCode(const QString &a, const QString &b) {
    const QString low = qMin(a, b), high = qMax(a, b);
    const QByteArray h = QCryptographicHash::hash("lanwave-verify-2" + low.toLatin1() + high.toLatin1(),
                                                  QCryptographicHash::Sha256);
    int digits[60] = {};   // heš kao broj po modulu 10^60, najmanja cifra prva
    for (const char byte : h) {
        int carry = quint8(byte);
        for (int &d : digits) {
            carry += d * 256;
            d = carry % 10;
            carry /= 10;
        }
    }
    QString out;
    for (int i = 59; i >= 0; --i) {
        out += QChar('0' + digits[i]);
        if (i && i % 5 == 0) out += ' ';
    }
    return out;
}

static QByteArray generatePem() {
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), EVP_PKEY_free);
    std::unique_ptr<X509, decltype(&X509_free)> cert(X509_new(), X509_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new(BIO_s_mem()), BIO_free);
    if (!key || !cert || !bio) return {};
    X509_set_version(cert.get(), 2);
    ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1);
    ASN1_TIME_set_string(X509_getm_notBefore(cert.get()), "20200101000000Z");
    ASN1_TIME_set_string(X509_getm_notAfter(cert.get()), "20991231235959Z");
    X509_NAME *name = X509_NAME_new();
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("LanWave"), -1, -1, 0);
    X509_set_subject_name(cert.get(), name);
    X509_set_issuer_name(cert.get(), name);
    X509_NAME_free(name);
    if (!X509_set_pubkey(cert.get(), key.get()) || !X509_sign(cert.get(), key.get(), EVP_sha256())
        || !PEM_write_bio_PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr)
        || !PEM_write_bio_X509(bio.get(), cert.get()))
        return {};
    char *data = nullptr;
    const long n = BIO_get_mem_data(bio.get(), &data);
    return QByteArray(data, n);
}

bool Identity::parse(const QByteArray &pem) {
    m_key = QSslKey(pem, QSsl::Ec);
    const auto certs = QSslCertificate::fromData(pem, QSsl::Pem);
    m_cert = certs.isEmpty() ? QSslCertificate() : certs.first();
    m_id = deviceId(m_cert);
    return isValid();
}

bool secureConnectionsAvailable() {
    if (QSslSocket::availableBackends().contains(QStringLiteral("openssl"))
        && QSslSocket::activeBackend() != QLatin1String("openssl"))
        QSslSocket::setActiveBackend(QStringLiteral("openssl"));
    return QSslSocket::activeBackend() == QLatin1String("openssl") && QSslSocket::supportsSsl();
}

Identity Identity::load(const QString &path) {
    secureConnectionsAvailable();
    Identity me;
    QFile f(path);
    if (f.exists()) {
        if (!f.open(QIODevice::ReadOnly)) {   // ne pravi nov ključ preko postojećeg
            qWarning("LanWave: ne mogu da pročitam ključ uređaja %s", qPrintable(path));
            return me;
        }
        const bool ok = me.parse(f.readAll());
        f.close();
        if (ok) {
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            return me;
        }
        const QString backup = path + ".ostecen-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
        qWarning("LanWave: neispravan ključ uređaja je sačuvan kao %s", qPrintable(backup));
        if (!QFile::rename(path, backup)) return Identity();
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QByteArray pem = generatePem();
    if (!me.parse(pem)) {
        qWarning("LanWave: ne mogu da napravim ključ uređaja");
        return Identity();
    }
    QSaveFile out(path);
    if (out.open(QIODevice::WriteOnly)) {
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        out.write(pem);
        if (out.commit()) return me;
    }
    qWarning("LanWave: ključ uređaja nije sačuvan: %s", qPrintable(out.errorString()));
    return me;
}

void useIdentity(QSslSocket *s, const Identity &me, const QList<QByteArray> &protocols, const QString &expectedId) {
    QSslConfiguration c = QSslConfiguration::defaultConfiguration();
    c.setProtocol(QSsl::TlsV1_3OrLater);
    c.setCaCertificates({});
    c.setPeerVerifyMode(QSslSocket::VerifyPeer);
    c.setAllowedNextProtocols(protocols);
    c.setLocalCertificate(me.certificate());
    c.setPrivateKey(me.key());
    s->setSslConfiguration(c);
    // Sertifikati su samopotpisani, pa se ovde uvek dolazi: jedina provera koja važi je ID iz ključa.
    QObject::connect(s, &QSslSocket::sslErrors, s, [s, expectedId](const QList<QSslError> &) {
        const QString id = deviceId(s->peerCertificate());
        if (!id.isEmpty() && (expectedId.isEmpty() || id == expectedId)) s->ignoreSslErrors();
    });
}

void acceptSecure(QSslSocket *s, const Identity &me, const QString &expectedId,
                  std::function<void(const QString &, const QByteArray &)> ready) {
    useIdentity(s, me, {PROTO_CHAT, PROTO_FILE}, expectedId);
    QObject::connect(s, &QSslSocket::disconnected, s, &QObject::deleteLater);
    QObject::connect(s, &QSslSocket::encrypted, s, [s, expectedId, ready] {
        const QString id = deviceId(s->peerCertificate());
        const QByteArray proto = s->sslConfiguration().nextNegotiatedProtocol();
        if (id.isEmpty() || (!expectedId.isEmpty() && id != expectedId) || (proto != PROTO_CHAT && proto != PROTO_FILE))
            s->abort();
        else
            ready(id, proto);
    });
    QTimer::singleShot(HANDSHAKE_TIMEOUT_MS, s, [s] { if (!s->isEncrypted()) s->abort(); });
    s->startServerEncryption();
}

} // namespace bc
