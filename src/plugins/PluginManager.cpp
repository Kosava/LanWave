#include "PluginManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <exception>

namespace bc {

QStringList PluginManager::defaultPluginDirs() {
    const QString app = QCoreApplication::applicationDirPath();
    return {app + "/plugins",
            QDir::cleanPath(app + "/../lib/lanwave/plugins"),
            QDir::homePath() + "/.lanwave/plugins"};
}

QStringList PluginManager::discoverAndLoad() {
    m_errors.clear();
    QStringList seen;
    for (const QString &dirPath : pluginDirs()) {
        QDir dir(dirPath);
        if (!dir.exists()) continue;
        const auto files = dir.entryInfoList(QDir::Files, QDir::Name);
        for (const QFileInfo &fi : files) {
            if (!QLibrary::isLibrary(fi.fileName())) continue;
            const QString canon = fi.canonicalFilePath();
            if (seen.contains(canon)) continue;
            seen << canon;

            auto loader = std::make_unique<QPluginLoader>(fi.absoluteFilePath());
            QObject *obj = loader->instance();
            if (!obj) {
                m_errors << QStringLiteral("%1: greška pri učitavanju\n%2").arg(fi.fileName(), loader->errorString());
                continue;
            }
            auto *plugin = qobject_cast<IPlugin *>(obj);
            if (!plugin) {
                loader->unload();
                m_errors << QStringLiteral("%1: nije LanWave plugin (nedostaje IPlugin interfejs)").arg(fi.fileName());
                continue;
            }
            try {
                plugin->onLoad(m_ctx);
            } catch (const std::exception &e) {
                m_errors << QStringLiteral("%1: greška pri inicijalizaciji\n%2").arg(fi.fileName(), e.what());
                loader->unload();
                continue;
            }
            m_plugins.append(plugin);
            m_loaders.push_back(std::move(loader));
        }
    }
    return m_errors;
}

void PluginManager::unloadAll() {
    for (IPlugin *p : std::as_const(m_plugins)) {
        try { p->onUnload(); } catch (...) {}
    }
    m_plugins.clear();
    for (auto &l : m_loaders) l->unload();
    m_loaders.clear();
}

template <typename F> void PluginManager::dispatch(const char *hook, F &&fn) {
    for (IPlugin *p : std::as_const(m_plugins)) {
        if (!p->enabled) continue;
        try {
            fn(p);
        } catch (const std::exception &e) {
            m_errors << QStringLiteral("%1.%2: %3").arg(p->name(), hook, e.what());
        } catch (...) {
            m_errors << QStringLiteral("%1.%2: nepoznata greška").arg(p->name(), hook);
        }
    }
}

void PluginManager::dispatchMessageReceived(const QString &channel, const QString &senderId, const QString &text) {
    dispatch("onMessageReceived", [&](IPlugin *p) { p->onMessageReceived(channel, senderId, text); });
}
void PluginManager::dispatchPrivateMessage(const QString &senderId, const QString &text) {
    dispatch("onPrivateMessage", [&](IPlugin *p) { p->onPrivateMessage(senderId, text); });
}
void PluginManager::dispatchUserJoined(const QString &clientId) {
    dispatch("onUserJoined", [&](IPlugin *p) { p->onUserJoined(clientId); });
}
void PluginManager::dispatchUserLeft(const QString &clientId) {
    dispatch("onUserLeft", [&](IPlugin *p) { p->onUserLeft(clientId); });
}
void PluginManager::dispatchFileOffer(const QString &senderId, const QJsonObject &fileInfo) {
    dispatch("onFileOffer", [&](IPlugin *p) { p->onFileOffer(senderId, fileInfo); });
}

} // namespace bc
