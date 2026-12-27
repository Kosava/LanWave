#include "I18n.h"
#include "Resources.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace bc {
namespace i18n {

namespace {
const QString kDefaultLang = QStringLiteral("sr");
QString g_current = kDefaultLang;
QHash<QString, QHash<QString, QString>> g_cache;

const QList<QPair<QString, QString>> kLanguages = {
    {QStringLiteral("sr"), QStringLiteral("Srpski")},
    {QStringLiteral("en"), QStringLiteral("English")},
    {QStringLiteral("de"), QStringLiteral("Deutsch")},
    {QStringLiteral("hu"), QStringLiteral("Magyar")},
    {QStringLiteral("ro"), QStringLiteral("Română")},
    {QStringLiteral("bg"), QStringLiteral("Български")},
    {QStringLiteral("mk"), QStringLiteral("Македонски")},
    {QStringLiteral("zh"), QStringLiteral("中文")},
    {QStringLiteral("hi"), QStringLiteral("हिन्दी")},
    {QStringLiteral("es"), QStringLiteral("Español")},
    {QStringLiteral("fr"), QStringLiteral("Français")},
    {QStringLiteral("ar"), QStringLiteral("العربية")},
    {QStringLiteral("pt"), QStringLiteral("Português")},
    {QStringLiteral("ru"), QStringLiteral("Русский")},
    {QStringLiteral("ur"), QStringLiteral("اردو")},
    {QStringLiteral("id"), QStringLiteral("Bahasa Indonesia")},
    {QStringLiteral("ja"), QStringLiteral("日本語")},
    {QStringLiteral("tr"), QStringLiteral("Türkçe")},
    {QStringLiteral("it"), QStringLiteral("Italiano")},
};

const QHash<QString, QString> &load(const QString &lang) {
    auto it = g_cache.find(lang);
    if (it != g_cache.end()) return it.value();
    ensureResources();
    QHash<QString, QString> data;
    QFile f(QStringLiteral(":/i18n/%1.json").arg(lang));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            for (auto i = o.begin(); i != o.end(); ++i) data.insert(i.key(), i.value().toString());
        }
    }
    return g_cache.insert(lang, data).value();
}
} // namespace

void setLanguage(const QString &lang) {
    bool valid = false;
    for (const auto &p : kLanguages) if (p.first == lang) { valid = true; break; }
    g_current = valid ? lang : kDefaultLang;
    load(g_current);
    load(kDefaultLang);
}

QString language() { return g_current; }
QList<QPair<QString, QString>> availableLanguages() { return kLanguages; }
int keyCount(const QString &lang) { return load(lang).size(); }

QString tr(const QString &key, const QVariantMap &args) {
    const auto &cur = load(g_current);
    QString text;
    auto it = cur.constFind(key);
    if (it != cur.constEnd()) {
        text = it.value();
    } else {
        const auto &def = load(kDefaultLang);
        auto d = def.constFind(key);
        text = (d != def.constEnd()) ? d.value() : key;
    }
    for (auto a = args.constBegin(); a != args.constEnd(); ++a)
        text.replace(QLatin1Char('{') + a.key() + QLatin1Char('}'), a.value().toString());
    return text;
}

QString trStatus(const QString &status) {
    static const QHash<QString, QString> map = {
        {QStringLiteral("online"), QStringLiteral("status.online")},
        {QStringLiteral("away"), QStringLiteral("status.away")},
        {QStringLiteral("busy"), QStringLiteral("status.busy")},
        {QStringLiteral("offline"), QStringLiteral("status.offline")},
    };
    auto it = map.constFind(status);
    return it != map.constEnd() ? tr(it.value()) : status;
}

} // namespace i18n
} // namespace bc
