#include "JsonStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace bc {

static constexpr auto OwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QJsonDocument loadJson(const QString &path, JsonRoot root) {
    QFile f(path);
    if (!f.exists()) return {};
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        f.close();
        if (root == JsonRoot::Object ? doc.isObject() : doc.isArray()) {
            QFile::setPermissions(path, OwnerOnly);
            return doc;
        }
    }
    const QString backup = path + QStringLiteral(".ostecen-")
                           + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    if (QFile::rename(path, backup))
        qWarning("LanWave: neispravan fajl je sačuvan kao %s", qPrintable(backup));
    else
        qWarning("LanWave: ne mogu da pročitam ni sklonim %s", qPrintable(path));
    return {};
}

bool saveJson(const QString &path, const QJsonDocument &doc) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        qWarning("LanWave: ne mogu da upišem %s: %s", qPrintable(path), qPrintable(f.errorString()));
        return false;
    }
    f.setPermissions(OwnerOnly);
    f.write(doc.toJson(QJsonDocument::Indented));
    if (f.commit()) return true;
    qWarning("LanWave: upis nije uspeo %s: %s", qPrintable(path), qPrintable(f.errorString()));
    return false;
}

} // namespace bc
