// LanWave - SDK zaglavlje za C++ plugine (QPluginLoader).
//
// Plugin je deljena biblioteka sa JEDNOM klasom koja nasleđuje QObject i
// bc::IPlugin, npr.:
//
//   class MyPlugin : public QObject, public bc::IPlugin {
//       Q_OBJECT
//       Q_PLUGIN_METADATA(IID LANWAVE_PLUGIN_IID)
//       Q_INTERFACES(bc::IPlugin)
//   public:
//       QString name() const override { return "My Plugin"; }
//       void onMessageReceived(const QString &ch, const QString &from, const QString &text) override { ... }
//   };
//
// Sve hook metode imaju bezopasnu (no-op) podrazumevanu implementaciju.
// Kompajlirani .so/.dll se kopira u folder "plugins" pored programa (ili u
// ~/.lanwave/plugins).
#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QtPlugin>

#define LANWAVE_PLUGIN_IID "rs.lanwave.ng.IPlugin/1.0"

namespace bc {

// Šta plugin sme da traži od aplikacije.
class IAppContext {
public:
    virtual ~IAppContext() = default;
    virtual void sendChatMessage(const QString &channel, const QString &text) = 0;
    virtual void sendPrivateMessage(const QString &clientId, const QString &text) = 0;
    virtual void showNotification(const QString &title, const QString &text) = 0;
    virtual QString currentStatus() const = 0;                       // online|away|busy|offline
    virtual QString displayNameFor(const QString &clientId) const = 0;
};

class IPlugin {
public:
    virtual ~IPlugin() = default;

    virtual QString name() const = 0;
    virtual QString description() const { return {}; }
    virtual QString author() const { return {}; }
    virtual QString version() const { return QStringLiteral("1.0"); }

    // Poziva se jednom kad je plugin učitan; ctx važi do onUnload().
    virtual void onLoad(IAppContext *ctx) { m_app = ctx; }
    virtual void onUnload() { m_app = nullptr; }

    virtual void onMessageReceived(const QString &channel, const QString &senderId, const QString &text) {
        Q_UNUSED(channel); Q_UNUSED(senderId); Q_UNUSED(text);
    }
    virtual void onPrivateMessage(const QString &senderId, const QString &text) {
        Q_UNUSED(senderId); Q_UNUSED(text);
    }
    virtual void onUserJoined(const QString &clientId) { Q_UNUSED(clientId); }
    virtual void onUserLeft(const QString &clientId) { Q_UNUSED(clientId); }
    virtual void onFileOffer(const QString &senderId, const QJsonObject &fileInfo) {
        Q_UNUSED(senderId); Q_UNUSED(fileInfo);
    }

    bool enabled = true;

protected:
    IAppContext *app() const { return m_app; }

private:
    IAppContext *m_app = nullptr;
};

} // namespace bc

Q_DECLARE_INTERFACE(bc::IPlugin, LANWAVE_PLUGIN_IID)
