// Učitavanje C++ plugina preko QPluginLoader i prosleđivanje događaja.
#pragma once
#include "IPlugin.h"

#include <QList>
#include <QPluginLoader>
#include <QStringList>
#include <memory>

namespace bc {

class PluginManager {
public:
    explicit PluginManager(IAppContext *ctx) : m_ctx(ctx) {}
    ~PluginManager() { unloadAll(); }

    // Podrazumevane lokacije: <app>/plugins, <app>/../lib/lanwave/plugins, ~/.lanwave/plugins
    static QStringList defaultPluginDirs();

    void setPluginDirs(const QStringList &dirs) { m_dirs = dirs; }
    QStringList pluginDirs() const { return m_dirs.isEmpty() ? defaultPluginDirs() : m_dirs; }

    // Vraća listu grešaka (prazna = sve OK).
    QStringList discoverAndLoad();
    void unloadAll();

    const QList<IPlugin *> &plugins() const { return m_plugins; }
    const QStringList &errors() const { return m_errors; }

    void dispatchMessageReceived(const QString &channel, const QString &senderId, const QString &text);
    void dispatchPrivateMessage(const QString &senderId, const QString &text);
    void dispatchUserJoined(const QString &clientId);
    void dispatchUserLeft(const QString &clientId);
    void dispatchFileOffer(const QString &senderId, const QJsonObject &fileInfo);

private:
    template <typename F> void dispatch(const char *hook, F &&fn);

    IAppContext *m_ctx;
    QStringList m_dirs;
    QList<IPlugin *> m_plugins;
    std::vector<std::unique_ptr<QPluginLoader>> m_loaders;
    QStringList m_errors;
};

} // namespace bc
