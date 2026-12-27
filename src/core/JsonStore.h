// Bezbedno čuvanje malih JSON fajlova: atomičan upis, čitljivo samo vlasniku.
#pragma once
#include <QJsonDocument>
#include <QString>

namespace bc {

enum class JsonRoot { Object, Array };

// Neispravan fajl se ne prepisuje nego preimenuje u "<ime>.ostecen-<vreme>", a vraća se prazan dokument.
QJsonDocument loadJson(const QString &path, JsonRoot root);
bool saveJson(const QString &path, const QJsonDocument &doc);

} // namespace bc
