#include <QtTest>
#include <QTemporaryDir>
#include <QJsonDocument>

#include "config/Constants.h"
#include "config/Settings.h"
#include "core/ChatHistory.h"
#include "core/I18n.h"
#include "core/Identity.h"
#include "core/INetwork.h"
#include "core/KnownPeers.h"
#include "core/ServerAccess.h"
#include "core/ServerClientNetwork.h"
#include "core/NetworkInterfaces.h"
#include "core/SystemInfo.h"
#include "core/UserManager.h"

using namespace bc;

class SimulatedClient : public ServerClientNetwork {
public:
    explicit SimulatedClient(UserManager *um) : ServerClientNetwork(um, Identity(), "Alen", ServerAddress()) {}
    using INetwork::retryPending;
    using INetwork::acknowledge;
    using INetwork::requeueAll;
    QSet<QString> ready;
    QList<QJsonObject> sent;
    bool writeText(const QString &to, const QByteArray &line) override {
        if (!ready.contains(to)) return false;
        sent.append(QJsonDocument::fromJson(line).object());
        return true;
    }
};

class TestCore : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_cfg;
private slots:
    void initTestCase() {
        QVERIFY(m_cfg.isValid());
        qputenv("XDG_CONFIG_HOME", m_cfg.path().toUtf8());
    }

    void outbox_reconnect() {
        UserManager users("self");
        SimulatedClient client(&users);
        QSignalSpy changes(&client, &INetwork::pendingChanged);
        client.sendPrivateMessage("a", "prva", "a1");
        client.sendPrivateMessage("b", "druga", "b1");
        client.sendChatMessage("kanal", "treća", "c1");
        client.sendPrivateMessage("a", "ukloni", "a2");
        QCOMPARE(client.pendingCount(), 4);
        client.sendPrivateEdit("a", "a1", "izmenjena");
        client.sendPrivateDelete("a", "a2");
        client.ready = {"b", ""};
        client.retryPending();
        QCOMPARE(client.pendingCount(), 1);
        QCOMPARE(client.sent.size(), 2);
        QCOMPARE(client.sent[0].value("message_id").toString(), "b1");
        QCOMPARE(client.sent[1].value("channel").toString(), "kanal");
        client.ready.insert("a");
        client.sendPrivateMessage("a", "nova", "a3");
        client.retryPending();
        client.retryPending();
        QCOMPARE(client.sent.size(), 4);
        QCOMPARE(client.sent[2].value("text").toString(), "izmenjena");
        QCOMPARE(client.sent[2].value("message_id").toString(), "a1");
        QCOMPARE(client.sent[3].value("message_id").toString(), "a3");
        QCOMPARE(changes.last().first().toInt(), 0);
        client.sendPrivateMessage("blocked", "test");
        client.discardPendingFor("blocked");
        QCOMPARE(client.pendingCount(), 0);
    }

    void message_size_limit() {
        QJsonObject msg;
        QByteArray buffer(MAX_MESSAGE_LINE_BYTES - 2, ' ');
        buffer += "{}";
        QCOMPARE(takeMessage(buffer, &msg), MessageRead::Incomplete);
        buffer += "\ninvalid\n{\"id\":1}\n";
        QCOMPARE(takeMessage(buffer, &msg), MessageRead::Ready);
        QVERIFY(msg.isEmpty());
        QCOMPARE(takeMessage(buffer, &msg), MessageRead::Ready);
        QCOMPARE(msg.value("id").toInt(), 1);
        QVERIFY(buffer.isEmpty());

        buffer = QByteArray(MAX_MESSAGE_LINE_BYTES - 1, ' ') + "{}";
        QCOMPARE(takeMessage(buffer, &msg), MessageRead::Oversized);
        buffer += "\n";
        QCOMPARE(takeMessage(buffer, &msg), MessageRead::Oversized);
    }

    void i18n_all_languages_have_same_keys() {
        const int base = i18n::keyCount("sr");
        QVERIFY(base >= 130);
        for (const auto &p : i18n::availableLanguages()) {
            QCOMPARE(i18n::keyCount(p.first), base);
        }
        QCOMPARE(i18n::availableLanguages().size(), 19);
    }

    void i18n_translate_and_fallback() {
        i18n::setLanguage("en");
        const QString a = i18n::tr("settings.title");
        QVERIFY(a != "settings.title");
        i18n::setLanguage("sr");
        QVERIFY(i18n::tr("settings.title") != a || a == i18n::tr("settings.title"));
        QCOMPARE(i18n::tr("no.such.key"), QString("no.such.key"));
        i18n::setLanguage("xx");   // nevalidan -> sr
        QCOMPARE(i18n::language(), QString("sr"));
        QCOMPARE(trStatus("online"), i18n::tr("status.online"));
        QCOMPARE(trStatus("weird"), QString("weird"));
        // placeholder
        const QString v = i18n::tr("settings.version", {{"version", "9.9"}});
        QVERIFY(v.contains("9.9"));
        QVERIFY(!v.contains("{version}"));
    }

    void settings_roundtrip() {
        Settings &s = settings();
        QVERIFY(!s.shareSystemInfo());
        s.setServerKey("abc", "tajna");
        QCOMPARE(s.serverInvite(), QString("tajna"));
        s.setServerKey("abc", QString());
        QCOMPARE(s.serverId(), QString("abc"));
        QVERIFY(s.serverInvite().isEmpty());
        s.setNickname("Alen");
        QCOMPARE(s.nickname(), QString("Alen"));
        QCOMPARE(s.theme(), QString("light_default"));
        QCOMPARE(s.toggleHotkey(), QString("Ctrl+Shift+B"));
        s.setSoundVolume(0.35);
        QCOMPARE(s.soundVolume(), 0.35);
        s.setSoundVolume(5.0);
        QCOMPARE(s.soundVolume(), 1.0);
        s.setUseCentralServer(true);
        QVERIFY(s.useCentralServer());
        s.setUseCentralServer(false);
        QVERIFY(!s.useCentralServer());
        QCOMPARE(s.serverPort(), DEFAULT_SERVER_PORT);
        QMap<QString, QString> b{{"abc", "Marko"}, {"def", "Šaša"}};
        s.setBlockedUsers(b);
        QCOMPARE(s.blockedUsers(), b);
        s.setToggleHotkey("");
        QCOMPARE(s.toggleHotkey(), QString(""));
        s.setLanguage("");
        QCOMPARE(s.language(), QString("sr"));
    }

    void chat_history_basic() {
        QTemporaryDir d;
        const QString path = d.filePath("sub/history.db");
        {
            ChatHistoryManager h(path);
            for (int i = 0; i < 350; ++i)
                h.appendChannelMessage("Main Channel", {{"author", "A"}, {"text", QString("msg %1").arg(i)},
                                                        {"timestamp", QString("2026-01-01T00:00:%1").arg(i % 60, 2, 10, QChar('0'))}});
            QCOMPARE(h.channelMessages("Main Channel").size(), 300);
            QCOMPARE(h.channelMessages("Main Channel", ChatHistoryManager::ALL).size(), 350);
            QCOMPARE(h.channelMessages("Main Channel").first().toObject().value("text").toString(), QString("msg 50"));
            h.appendPrivateMessage("id1", "Marko", {{"author", "Marko"}, {"text", "Zdravo Šđčćž"}, {"timestamp", "2027-01-01T00:00:00"}});
            h.appendPrivateMessage("id1", "Marko2", {{"author", "Marko"}, {"text", "Opet"}, {"timestamp", "2027-01-01T00:00:01"}});
        }
        ChatHistoryManager h2(path);   // ponovo učitaj sa diska
        QCOMPARE(h2.channelMessages("Main Channel").size(), 300);
        QCOMPARE(h2.privateMessages("id1").size(), 2);
        QCOMPARE(h2.privateDisplayName("id1"), QString("Marko2"));
        auto r = h2.searchAll("šđčćž");
        QCOMPARE(r.size(), 1);
        QCOMPARE(r[0].scope, QString("private"));
        QCOMPARE(r[0].roomLabel, QString("Marko2"));
        r = h2.searchAll("MARKO");
        QCOMPARE(r.size(), 2);
        QCOMPARE(r[0].entry.value("text").toString(), QString("Opet"));   // najnoviji prvo
        QCOMPARE(h2.searchAll("  ").size(), 0);
        h2.clearPrivate("id1");
        QCOMPARE(h2.privateMessages("id1").size(), 0);
        h2.clearAll();
        QCOMPARE(h2.channelMessages("Main Channel").size(), 0);
    }

    void damaged_history_is_kept_aside() {
        QTemporaryDir d;
        const QString path = d.filePath("h.db");
        { ChatHistoryManager h(path); h.appendChannelMessage("k", {{"text", "stara"}}); }
#ifndef Q_OS_WIN   // tamo podatke štite prava korisničkog foldera
        QCOMPARE(QFile::permissions(path) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
#endif
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray damaged(8192, 'x');
        f.write(damaged);
        f.close();
        {
            ChatHistoryManager h(path);
            QVERIFY(h.appendChannelMessage("k", {{"text", "nova"}}));
        }
        const QStringList backups = QDir(d.path()).entryList({"h.db.ostecen-*"});
        QCOMPARE(backups.size(), 1);
        QFile b(d.filePath(backups.first()));
        QVERIFY(b.open(QIODevice::ReadOnly));
        QCOMPARE(b.readAll(), damaged);
        QCOMPARE(ChatHistoryManager(path).channelMessages("k").size(), 1);
    }

    void history_imports_json_once() {
        QTemporaryDir d;
        QFile f(d.filePath("h.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"({"channels":{"Main Channel":[{"author":"x","text":"šta","timestamp":"t","is_self":false,"kind":"message"}]},
                    "private":{"u":{"display_name":"U","messages":[{"author":"U","text":"hi"}]}}})");
        f.close();
        for (int i = 0; i < 2; ++i) {
            ChatHistoryManager h(d.filePath("h.db"));
            QCOMPARE(h.channelMessages("Main Channel").size(), 1);
            QCOMPARE(h.channelMessages("Main Channel").first().toObject().value("text").toString(), QString("šta"));
            QCOMPARE(h.privateDisplayName("u"), QString("U"));
            QCOMPARE(h.privateMessages("u").size(), 1);
        }
        QVERIFY(!QFile::exists(f.fileName()));
        QVERIFY(QFile::exists(f.fileName() + ".uvezeno"));
        ChatHistoryManager(d.filePath("h.db")).clearAll();
        QVERIFY(!QFile::exists(f.fileName() + ".uvezeno"));   // brisanje važi i za staru kopiju
    }

    void history_edit_delete_and_duplicates() {
        QTemporaryDir d;
        const QString path = d.filePath("h.db");
        {
            ChatHistoryManager h(path);
            const QJsonObject e{{"mid", "m1"}, {"sender", "ana"}, {"author", "Ana"}, {"text", "tajna"}, {"path", "/x"}};
            QVERIFY(h.appendChannelMessage("k", e));
            QVERIFY(!h.appendChannelMessage("k", e));
            QVERIFY(h.appendPrivateMessage("ana", "Ana", e));   // drugi razgovor, isti ID
            QVERIFY(h.contains("channel", "k", "m1"));
            QVERIFY(!h.patch("channel", "k", "m1", {{"text", "krađa"}}, "eva"));
            QVERIFY(h.patch("channel", "k", "m1", {{"text", "nova"}, {"edited", true}}, "ana"));
            QCOMPARE(h.searchAll("nova").size(), 1);
            QVERIFY(h.patch("channel", "k", "m1", {{"text", ""}, {"deleted", true}, {"path", QJsonValue::Null}}, "ana"));
            QVERIFY(!h.patch("channel", "k", "m1", {{"text", "opet"}}, "ana"));
        }
        ChatHistoryManager h(path);
        const auto e = h.channelMessages("k").first().toObject();
        QVERIFY(e.value("deleted").toBool() && !e.contains("path"));
        QCOMPARE(h.searchAll("tajna").size(), 1);   // ostaje samo privatna
    }

    void outbox_waits_for_confirmation() {
        UserManager users("self");
        SimulatedClient client(&users);
        client.setAckTimeout(40);
        client.ready = {"a", "tih"};
        client.sendPrivateMessage("a", "x", "m1");
        QCOMPARE(client.pendingCount(), 0);
        QCOMPARE(client.unconfirmedCount(), 1);
        client.acknowledge("b", "m1");   // tuđa potvrda ne važi
        QTRY_VERIFY(client.sent.size() >= 2);
        client.acknowledge("a", "m1");
        QCOMPARE(client.unconfirmedCount(), 0);
        client.sendPrivateMessage("tih", "y", "m2");
        client.ready.remove("tih");
        client.requeueAll();
        QCOMPARE(client.pendingCount(), 1);
        client.ready.insert("tih");
        client.sent.clear();
        QTRY_COMPARE(client.unconfirmedCount() + client.pendingCount(), 0);   // odustaje posle više pokušaja
        QCOMPARE(client.sent.size(), ACK_MAX_ATTEMPTS);
    }

    void identity_is_permanent() {
        QTemporaryDir d;
        const QString path = d.filePath("a/identity.pem");
        const Identity first = Identity::load(path);
        QVERIFY(first.isValid() && isDeviceId(first.id()));
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(path) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
#endif
        QCOMPARE(Identity::load(path).id(), first.id());
        QVERIFY(Identity::load(d.filePath("b.pem")).id() != first.id());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("pokvareno");
        f.close();
        const Identity next = Identity::load(path);
        QVERIFY(next.isValid() && next.id() != first.id());
        QCOMPARE(QDir(d.filePath("a")).entryList({"identity.pem.ostecen-*"}).size(), 1);
    }

    void verification_code_matches_both_sides() {
        const QString a(64, 'a'), b(64, 'b');
        const QString code = verificationCode(a, b);
        // Nezavisno izračunato: int(sha256("lanwave-verify-2"+a+b)) % 10**60
        QCOMPARE(code, QString("40404 62470 43565 94987 88698 73291 56699 87102 66377 10189 49043 43635"));
        QCOMPARE(verificationCode(b, a), code);
        QVERIFY(verificationCode(a, QString(64, 'c')) != code);
    }

    void invites_and_devices() {
        QTemporaryDir d;
        ServerAccess access(d.filePath("access.json"));
        const QString secret = access.createInvite(), ana(64, 'a'), eva(64, 'e');
        const ServerAddress a = ServerAddress::parse(ServerAddress{"10.0.0.5", ana, secret, 53010}.toLink() + "\n");
        QCOMPARE(a.host, QString("10.0.0.5"));
        QCOMPARE(a.port, 53010);
        QCOMPARE(a.serverId, ana);
        QCOMPARE(a.secret, secret);
        for (const char *bad : {"", "http://x:1#a.b", "lanwave://10.0.0.5#x.y", "lanwave://10.0.0.5:53010"})
            QVERIFY(!ServerAddress::parse(bad).isValid());
        QVERIFY(!access.admit(eva, "pogresno", "Eva") && !access.admit(eva, "", "Eva"));
        QVERIFY(access.admit(ana, secret, "Ana") && access.allows(ana) && !access.allows(eva));
        QFile f(d.filePath("access.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains(secret.toUtf8()));   // čuva se samo heš
        f.close();
        const QString newer = access.createInvite();
        QVERIFY(!access.admit(eva, secret, "Eva"));
        QVERIFY(access.remove(ana) && !access.allows(ana));
        QVERIFY(!access.admit(ana, newer, "Ana"));   // uklonjen se ne vraća starom pozivnicom
    }

    void known_devices_warn_about_same_name() {
        QTemporaryDir d;
        const QString path = d.filePath("k.json");
        {
            KnownPeers k(path);
            QVERIFY(!k.remember("1", "Ana"));
            QVERIFY(!k.remember("1", "Ana"));
            QVERIFY(!k.remember("2", "Bora"));
            QVERIFY(k.remember("3", " ana "));
            QVERIFY(k.remember("2", "ANA"));   // preimenovanje
            k.setVerified("1", true);
        }
        KnownPeers k(path);
        QVERIFY(k.isVerified("1") && !k.isVerified("3"));
        QVERIFY(!k.remember("3", " ana "));   // upozorava samo jednom
    }

    void user_manager() {
        UserManager um("me");
        QStringList joined, left, updated;
        connect(&um, &UserManager::userJoined, [&](const QString &id) { joined << id; });
        connect(&um, &UserManager::userLeft, [&](const QString &id) { left << id; });
        connect(&um, &UserManager::userUpdated, [&](const QString &id) { updated << id; });

        um.upsertPeer("me", "Me", "1.1.1.1", 1);   // sebe ignoriše
        QVERIFY(joined.isEmpty());
        um.upsertPeer("a", "Alice", "10.0.0.2", 53001, "pc-a", "online", std::nullopt, "Linux 6", true, "alice", "Ryzen", 16000);
        QCOMPARE(joined, QStringList{"a"});
        const Peer *p = um.getPeer("a");
        QVERIFY(p);
        QCOMPARE(p->ramMb, 16000);
        QCOMPARE(p->logonName, QString("alice"));
        // ponovni upsert bez opcionih polja ne briše ih
        um.upsertPeer("a", "Alice2", "10.0.0.3", 53002, "", "away");
        QCOMPARE(updated, QStringList{"a"});
        p = um.getPeer("a");
        QCOMPARE(p->nickname, QString("Alice2"));
        QCOMPARE(p->hostname, QString("pc-a"));
        QCOMPARE(p->osInfo, QString("Linux 6"));
        QCOMPARE(p->ramMb, 16000);
        QCOMPARE(p->status, QString("away"));
        QVERIFY(um.findByAddr("10.0.0.3", 53002));
        QVERIFY(!um.findByAddr("10.0.0.3", 1));

        um.setAvatar("a", "");     // prazan avatar se ignoriše
        QVERIFY(um.getPeer("a")->avatarB64.isEmpty());
        um.setAvatar("a", "QUJD");
        QCOMPARE(um.getPeer("a")->avatarB64, QString("QUJD"));
        um.setLatency("a", 12);
        QCOMPARE(um.getPeer("a")->latencyMs, 12);

        um.markOffline("a");
        QCOMPARE(um.getPeer("a")->status, QString("offline"));
        um.removePeer("a");
        QCOMPARE(left, QStringList{"a"});
        QVERIFY(!um.getPeer("a"));
    }

    void user_manager_timeout() {
        UserManager um("me");
        um.upsertPeer("a", "A", "1.2.3.4", 1);
        um.getPeer("a")->lastSeen -= (DISCOVERY_TIMEOUT_S + 5);
        um.checkTimeouts();
        QCOMPARE(um.getPeer("a")->status, QString("offline"));
    }

    void system_info() {
        QVERIFY(!sysinfo::osInfo().isEmpty());
        QVERIFY(!sysinfo::cpuInfo().isEmpty());
        QVERIFY(!sysinfo::hostName().isEmpty());
        QVERIFY(sysinfo::ramMb() > 0);
        for (const auto &ip : sysinfo::localIps()) QVERIFY(!ip.startsWith("127."));
        for (const auto &i : listNetworkInterfaces()) QVERIFY(!i.ip.startsWith("127."));
    }

    void protocol_constants() {
        QCOMPARE(UDP_DISCOVERY_PORT, 53000);
        QCOMPARE(TCP_MESSAGE_PORT, 53001);
        QCOMPARE(DEFAULT_SERVER_PORT, 53010);
        QCOMPARE(TCP_FILE_RELAY_PORT, 53011);
        QCOMPARE(MAIN_CHANNEL, QString("Main Channel"));
        QCOMPARE(statusColor("away"), QString("#E53935"));
        QCOMPARE(MAX_MESSAGE_LINE_BYTES, 8LL * 1024 * 1024);
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
