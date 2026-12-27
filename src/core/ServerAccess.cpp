#include "ServerAccess.h"
#include "Identity.h"
#include "INetwork.h"
#include "JsonStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLockFile>
#include <QRandomGenerator>
#include <QUrl>
#include <array>

namespace bc {

static QString hashOf(const QString &secret) {
    return QString::fromLatin1(QCryptographicHash::hash(secret.toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool ServerAddress::isValid() const { return !host.isEmpty() && port > 0 && port <= 65535 && isDeviceId(serverId); }

QString ServerAddress::toLink() const {
    const QString h = host.contains(':') ? '[' + host + ']' : host;
    return QStringLiteral("lanwave://%1:%2#%3.%4").arg(h).arg(port).arg(serverId, secret);
}

ServerAddress ServerAddress::parse(const QString &link) {
    const QUrl url(link.trimmed(), QUrl::StrictMode);
    ServerAddress a;
    if (!url.isValid() || url.scheme() != QLatin1String("lanwave")) return a;
    a.host = url.host();
    a.port = url.port(0);
    a.serverId = url.fragment().section('.', 0, 0);
    a.secret = url.fragment().section('.', 1, 1);
    return a.isValid() && !a.secret.isEmpty() ? a : ServerAddress();
}

// I čitanje ide pod istom bravom: Windows ne dozvoljava zamenu fajla koji neko drugi drži otvoren.
static QJsonObject read(const QString &path, bool *ok = nullptr) {
    if (ok) *ok = true;
    if (!QFileInfo::exists(path)) return {};
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(3000)) {
        if (ok) *ok = false;
        return {};
    }
    return loadJson(path, JsonRoot::Object).object();
}

template <typename F> static bool change(const QString &path, F f) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(3000)) return false;
    QJsonObject o = loadJson(path, JsonRoot::Object).object();
    return f(o) && saveJson(path, QJsonDocument(o));
}

QString ServerAccess::createInvite() {
    std::array<quint32, 4> r;
    QRandomGenerator::system()->fillRange(r.data(), qsizetype(r.size()));
    const QString secret = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char *>(r.data()), sizeof(r)).toHex());
    const bool ok = change(m_path, [&](QJsonObject &o) { o["invite"] = hashOf(secret); return true; });
    return ok ? secret : QString();
}

bool ServerAccess::hasInvite() const { return !read(m_path).value("invite").toString().isEmpty(); }

bool ServerAccess::allows(const QString &id) const { return read(m_path).value("devices").toObject().contains(id); }

bool ServerAccess::admit(const QString &id, const QString &secret, const QString &nickname) {
    if (secret.isEmpty()) return false;
    return change(m_path, [&](QJsonObject &o) {
        if (o.value("invite").toString() != hashOf(secret)) return false;
        QJsonObject d = o.value("devices").toObject();
        d[id] = nickname;
        o["devices"] = d;
        return true;
    });
}

bool ServerAccess::remove(const QString &id) {
    return change(m_path, [&](QJsonObject &o) {
        QJsonObject d = o.value("devices").toObject();
        if (!d.contains(id)) return false;
        d.remove(id);
        o["devices"] = d;
        o.remove("invite");
        return true;
    });
}

QList<QPair<QString, QString>> ServerAccess::devices(bool *ok) const {
    QList<QPair<QString, QString>> out;
    const QJsonObject d = read(m_path, ok).value("devices").toObject();
    for (auto it = d.begin(); it != d.end(); ++it) out.append({it.key(), it.value().toString()});
    return out;
}

} // namespace bc
