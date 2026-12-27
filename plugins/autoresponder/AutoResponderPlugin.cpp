#include "IPlugin.h"

#include <QSet>

class AutoResponderPlugin : public QObject, public bc::IPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LANWAVE_PLUGIN_IID)
    Q_INTERFACES(bc::IPlugin)
public:
    QString name() const override { return QStringLiteral("Auto Responder"); }
    QString description() const override {
        return QStringLiteral("Automatski odgovara na privatne poruke kada si Away/Busy.");
    }
    QString author() const override { return QStringLiteral("LanWave"); }

    void onLoad(bc::IAppContext *ctx) override {
        IPlugin::onLoad(ctx);
        m_replied.clear();
    }
    void onPrivateMessage(const QString &senderId, const QString &) override {
        if (!app()) return;
        const QString status = app()->currentStatus();
        if (status != "away" && status != "busy") {
            m_replied.clear();
            return;
        }
        if (m_replied.contains(senderId)) return;
        app()->sendPrivateMessage(senderId, status == "away"
            ? QStringLiteral("[Automatska poruka] Trenutno sam odsutan/na, javiću se čim budem mogao/la.")
            : QStringLiteral("[Automatska poruka] Trenutno sam zauzet/a, molim sačekaj."));
        m_replied.insert(senderId);
    }
    void onUserJoined(const QString &) override {
        if (app()) app()->showNotification(QStringLiteral("LanWave"), QStringLiteral("Novi korisnik se pridružio mreži."));
    }

private:
    QSet<QString> m_replied;
};

#include "AutoResponderPlugin.moc"
