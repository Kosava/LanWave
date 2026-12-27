#include <QtTest>
#include <QTemporaryDir>

#include "plugins/PluginManager.h"

using namespace bc;

namespace {
struct FakeApp : IAppContext {
    QStringList channelMsgs, privMsgs, notes;
    QString status = "online";
    void sendChatMessage(const QString &c, const QString &t) override { channelMsgs << c + "|" + t; }
    void sendPrivateMessage(const QString &c, const QString &t) override { privMsgs << c + "|" + t; }
    void showNotification(const QString &t, const QString &x) override { notes << t + "|" + x; }
    QString currentStatus() const override { return status; }
    QString displayNameFor(const QString &id) const override { return id; }
};
}

class TestPlugins : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    FakeApp app;
    PluginManager *pm = nullptr;

    IPlugin *find(const QString &name) {
        for (IPlugin *p : pm->plugins()) if (p->name() == name) return p;
        return nullptr;
    }
private slots:
    void initTestCase() {
        QVERIFY(m_home.isValid());
        qputenv("HOME", m_home.path().toUtf8());
        pm = new PluginManager(&app);
        pm->setPluginDirs({QCoreApplication::applicationDirPath() + "/../plugins"});
        const QStringList errs = pm->discoverAndLoad();
        QVERIFY2(errs.isEmpty(), qPrintable(errs.join("\n")));
        QCOMPARE(pm->plugins().size(), 3);
    }
    void cleanupTestCase() { delete pm; }

    void metadata() {
        QVERIFY(find("Message Logger"));
        QVERIFY(find("Auto Responder"));
        QVERIFY(find(QString::fromUtf8("Pretvarač valuta")));
        for (IPlugin *p : pm->plugins()) {
            QVERIFY(!p->description().isEmpty());
            QCOMPARE(p->version(), QString("1.0"));
        }
    }
    void currency_channel_and_private() {
        pm->dispatchMessageReceived("Main Channel", "u1", "!convert 100 eur rsd");
        QCOMPARE(app.channelMsgs.size(), 1);
        QCOMPARE(app.channelMsgs[0], QString::fromUtf8("Main Channel|[Pretvarač valuta] 100 EUR ≈ 11723.33 RSD (fiksni offline kurs)"));
        pm->dispatchPrivateMessage("u2", "!convert 5,5 usd eur");
        QCOMPARE(app.privMsgs.size(), 1);
        QVERIFY(app.privMsgs[0].startsWith("u2|"));
        QVERIFY(app.privMsgs[0].contains("5.5 USD ≈ 5.06 EUR"));
        pm->dispatchMessageReceived("c", "u", "!convert 1 eur xyz");
        QVERIFY(app.channelMsgs.last().contains("Nepoznata valuta"));
        const int n = app.channelMsgs.size();
        pm->dispatchMessageReceived("c", "u", "obicna poruka");
        pm->dispatchMessageReceived("c", "u", "!convert abc eur rsd");
        QCOMPARE(app.channelMsgs.size(), n);
    }
    void autoresponder_once_per_sender() {
        app.status = "online";
        pm->dispatchPrivateMessage("u3", "hej");
        QVERIFY(!app.privMsgs.join("").contains("u3|"));
        app.status = "away";
        pm->dispatchPrivateMessage("u3", "hej");
        pm->dispatchPrivateMessage("u3", "hej opet");
        int c = 0;
        for (const QString &m : app.privMsgs) if (m.startsWith("u3|[Automatska poruka]") && m.contains("odsutan")) ++c;
        QCOMPARE(c, 1);
        app.status = "busy";
        pm->dispatchPrivateMessage("u4", "hej");
        QVERIFY(app.privMsgs.last().contains("zauzet"));
        pm->dispatchUserJoined("u9");
        QCOMPARE(app.notes.size(), 1);
        app.status = "online";
        pm->dispatchPrivateMessage("u4", "x");   // online briše listu
        app.status = "away";
        pm->dispatchPrivateMessage("u3", "ponovo");
        c = 0;
        for (const QString &m : app.privMsgs) if (m.startsWith("u3|[Automatska poruka]")) ++c;
        QCOMPARE(c, 2);
    }
    void logger_writes_file() {
        pm->dispatchMessageReceived("Main Channel", "u1", "log me");
        pm->dispatchPrivateMessage("u1", "tajna");
        QFile f(m_home.path() + "/.lanwave/messages.log");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString s = QString::fromUtf8(f.readAll());
        QVERIFY(s.contains("[#Main Channel] u1: log me"));
        QVERIFY(s.contains("[PM] u1: tajna"));
    }
    void disabled_plugin_skipped() {
        IPlugin *cc = find(QString::fromUtf8("Pretvarač valuta"));
        cc->enabled = false;
        const int n = app.channelMsgs.size();
        pm->dispatchMessageReceived("c", "u", "!convert 1 eur rsd");
        QCOMPARE(app.channelMsgs.size(), n);
        cc->enabled = true;
    }
    void bad_dir_and_bad_file() {
        QTemporaryDir d;
        QFile bad(d.path() + "/broken.so");
        QVERIFY(bad.open(QIODevice::WriteOnly)); bad.write("not an elf"); bad.close();
        PluginManager m2(&app);
        m2.setPluginDirs({d.path(), "/nema/ovog/foldera"});
        const QStringList errs = m2.discoverAndLoad();
        QCOMPARE(errs.size(), 1);
        QVERIFY(errs[0].contains("broken.so"));
        QCOMPARE(m2.plugins().size(), 0);
    }
    void unload_and_reload() {
        pm->unloadAll();
        QCOMPARE(pm->plugins().size(), 0);
        QVERIFY(pm->discoverAndLoad().isEmpty());
        QCOMPARE(pm->plugins().size(), 3);
    }
};

QTEST_MAIN(TestPlugins)
#include "test_plugins.moc"
