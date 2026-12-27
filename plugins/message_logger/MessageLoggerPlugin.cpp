#include "IPlugin.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTextStream>

class MessageLoggerPlugin : public QObject, public bc::IPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LANWAVE_PLUGIN_IID)
    Q_INTERFACES(bc::IPlugin)
public:
    QString name() const override { return QStringLiteral("Message Logger"); }
    QString description() const override {
        return QStringLiteral("Upisuje sve primljene poruke u log fajl (~/.lanwave/messages.log).");
    }
    QString author() const override { return QStringLiteral("LanWave"); }

    void onLoad(bc::IAppContext *ctx) override {
        IPlugin::onLoad(ctx);
        const QString dir = QDir::homePath() + "/.lanwave";
        QDir().mkpath(dir);
        m_path = dir + "/messages.log";
    }
    void onMessageReceived(const QString &channel, const QString &senderId, const QString &text) override {
        write(QStringLiteral("[%1] [#%2] %3: %4").arg(ts(), channel, senderId, text));
    }
    void onPrivateMessage(const QString &senderId, const QString &text) override {
        write(QStringLiteral("[%1] [PM] %2: %3").arg(ts(), senderId, text));
    }

private:
    static QString ts() { return QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"); }
    void write(const QString &line) {
        if (m_path.isEmpty()) return;
        QFile f(m_path);
        if (f.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream s(&f);
            s << line << "\n";
        }
    }
    QString m_path;
};

#include "MessageLoggerPlugin.moc"
