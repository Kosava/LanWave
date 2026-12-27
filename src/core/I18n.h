// Jednostavan JSON-rečnik lokalizacije (19 jezika, fallback na srpski).
#pragma once
#include <QList>
#include <QPair>
#include <QString>
#include <QVariantMap>
#include <initializer_list>

namespace bc {
namespace i18n {

void setLanguage(const QString &lang);
QString language();
QList<QPair<QString, QString>> availableLanguages();   // (kod, prirodni naziv)

// tr("key") ili tr("key", {{"name", "Marko"}}) - zamenjuje {name} placeholdere.
QString tr(const QString &key, const QVariantMap &args = {});
QString trStatus(const QString &status);
int keyCount(const QString &lang);

} // namespace i18n

inline QString tr(const QString &key, const QVariantMap &args = {}) { return i18n::tr(key, args); }
inline QString trStatus(const QString &status) { return i18n::trStatus(status); }

} // namespace bc
