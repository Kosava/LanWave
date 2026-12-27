#include "net_helpers.h"

#include <QUdpSocket>

// "Tunel" u kome se umesto traženog uređaja javlja sam server.
struct FakeRelay : QTcpServer {
    QSslSocket *middle = nullptr;
    bool started = false;
    QByteArray got;
    void incomingConnection(qintptr d) override {
        middle = new QSslSocket(this);
        middle->setSocketDescriptor(d);
        connect(middle, &QSslSocket::readyRead, this, [this] {
            if (started) { got += middle->readAll(); return; }
            if (!middle->canReadLine()) return;
            middle->readLine();
            started = true;
            useIdentity(middle, who("Server"), {PROTO_CHAT});
            middle->startServerEncryption();
        });
    }
};

class TestNetwork : public QObject {
    Q_OBJECT

    static bool meet(Client &a, Client &b) {
        a.net.start();
        b.net.start();
        return QTest::qWaitFor([&] { return a.um.getPeer(b.id()) && b.um.getPeer(a.id()); }, 5000);
    }
    static bool meet(Peer2 &a, Peer2 &b) {
        a.net.connectToAddress("127.0.0.1", b.net.listenPort(), b.id());
        return QTest::qWaitFor([&] { return a.um.getPeer(b.id()) && b.um.getPeer(a.id()); }, 5000);
    }

private slots:
    // ---------------------------------------------------------- ključevi i TLS
    void tls_rejects_wrong_or_missing_key() {
        TlsServer server(who("Ana"));
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QSignalSpy ready(&server, &TlsServer::ready);
        {
            Raw wrong("Bora", server.serverPort(), PROTO_CHAT, idOf("Eva"));   // očekuje Evu, a tu je Ana
            QTRY_VERIFY(wrong.closed());
            QVERIFY(!wrong.isEncrypted());
        }
        {
            QSslSocket none;
            QSslConfiguration c = QSslConfiguration::defaultConfiguration();
            c.setPeerVerifyMode(QSslSocket::VerifyNone);
            c.setAllowedNextProtocols({PROTO_CHAT});
            none.setSslConfiguration(c);
            none.connectToHostEncrypted("127.0.0.1", server.serverPort());
            QTRY_COMPARE(none.state(), QAbstractSocket::UnconnectedState);
        }
        {
            Raw other("Bora", server.serverPort(), "nesto-drugo");
            QTRY_VERIFY(other.closed());
        }
        QTcpSocket plain;
        plain.connectToHost("127.0.0.1", server.serverPort());
        QVERIFY(plain.waitForConnected(2000));
        plain.write(toLine({{"type", MSG_CHAT}, {"text", "nešifrovano"}}));
        QTRY_COMPARE(plain.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(ready.count(), 0);
        Raw good("Bora", server.serverPort(), PROTO_CHAT, idOf("Ana"));
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(ready[0][1].toString(), idOf("Bora"));
    }

    // ---------------------------------------------------------- server
    void server_messaging() {
        TestServer srv;
        QVERIFY(srv.start());
        Client a("Ana", srv.address), b("Bora", srv.address);
        a.net.shareSystemInfo = true;
        QVERIFY(meet(a, b));
        QCOMPARE(b.um.getPeer(a.id())->nickname, QString("Ana"));
        QVERIFY(!b.um.getPeer(a.id())->osInfo.isEmpty());
        QVERIFY(a.um.getPeer(b.id())->osInfo.isEmpty());        // Bora nije dozvolio deljenje
        QVERIFY(a.um.getPeer(b.id())->hostname.isEmpty());

        QSignalSpy chat(&b.net, &INetwork::chatMessageReceived);
        const QString mid = a.net.sendChatMessage(MAIN_CHANNEL, "Zdravo svete 🙂");
        QTRY_COMPARE(chat.count(), 1);
        QCOMPARE(chat[0][1].toString(), a.id());
        QCOMPARE(chat[0][2].toString(), QString("Zdravo svete 🙂"));
        QCOMPARE(chat[0][3].toString(), mid);
        QTRY_COMPARE(a.net.unconfirmedCount(), 0);
        QSignalSpy receipts(&a.net, &INetwork::receiptReceived);
        b.net.sendReceipt(a.id(), MAIN_CHANNEL, mid, true);
        QTRY_COMPARE(receipts.count(), 1);
        QCOMPARE(receipts[0][1].toString(), MAIN_CHANNEL);

        QSignalSpy react(&b.net, &INetwork::reactionReceived), pin(&b.net, &INetwork::pinReceived),
            edit(&b.net, &INetwork::editReceived), del(&b.net, &INetwork::deleteReceived), typ(&b.net, &INetwork::typingReceived);
        a.net.sendChannelReaction(MAIN_CHANNEL, mid, "👍");
        a.net.sendChannelPin(MAIN_CHANNEL, mid, true);
        a.net.sendChannelEdit(MAIN_CHANNEL, mid, "izmenjeno");
        a.net.sendChannelDelete(MAIN_CHANNEL, mid);
        a.net.sendChannelTyping(MAIN_CHANNEL);
        QTRY_COMPARE(typ.count(), 1);
        QCOMPARE(react[0][3].toString(), QString("👍"));
        QVERIFY(pin[0][3].toBool());
        QCOMPARE(edit[0][3].toString(), QString("izmenjeno"));
        QCOMPARE(del[0][2].toString(), mid);

        a.net.broadcastStatus("busy");
        QTRY_COMPARE(b.um.getPeer(a.id())->status, QString("busy"));
        a.net.setNickname("Ana2");
        QTRY_COMPARE(b.um.getPeer(a.id())->nickname, QString("Ana2"));
        a.net.broadcastFocus(false);
        QTRY_VERIFY(!b.um.getPeer(a.id())->windowActive);
        a.net.setAvatar("QVZBVEFS");
        QTRY_COMPARE(b.um.getPeer(a.id())->avatarB64, QString("QVZBVEFS"));

        QSignalSpy board(&b.net, &INetwork::boardPostReceived);
        a.net.postToBoard({{"author", "Ana"}, {"text", "oglas"}, {"timestamp", "2026-11-02T10:00:00"}});
        QTRY_COMPARE(board.count(), 1);
        Client c("Ceca", srv.address);
        QSignalSpy sync(&c.net, &INetwork::boardSyncReceived);
        c.net.start();
        QTRY_COMPARE(sync.count(), 1);
        QCOMPARE(sync[0][0].toJsonArray().size(), 1);
        QTRY_VERIFY(c.um.getPeer(a.id()) && c.um.getPeer(b.id()) && a.um.getPeer(c.id()));
        c.net.stop();
        QTRY_COMPARE(a.um.getPeer(c.id())->status, STATUS_OFFLINE);
    }

    void private_goes_through_tunnel() {
        TestServer srv;
        QVERIFY(srv.start());
        Client a("Ana", srv.address), b("Bora", srv.address), c("Ceca", srv.address);
        QVERIFY(meet(a, b));
        c.net.start();
        QTRY_VERIFY(c.um.getPeer(a.id()));
        QSignalSpy priv(&b.net, &INetwork::privateMessageReceived), other(&c.net, &INetwork::privateMessageReceived);
        const QString mid = a.net.sendPrivateMessage(b.id(), "tajna");
        QTRY_COMPARE(priv.count(), 1);
        QCOMPARE(priv[0][0].toString(), a.id());
        QCOMPARE(priv[0][1].toString(), QString("tajna"));
        QSignalSpy receipts(&a.net, &INetwork::receiptReceived);
        b.net.sendReceipt(a.id(), QString(), mid, false);
        QTRY_COMPARE(receipts.count(), 1);
        QTRY_COMPARE(a.net.unconfirmedCount(), 0);

        QSignalSpy pong(&a.net, &INetwork::pongReceived), buzz(&b.net, &INetwork::buzzReceived),
            typ(&b.net, &INetwork::typingReceived), offer(&b.net, &INetwork::fileOfferReceived),
            resp(&a.net, &INetwork::fileResponseReceived), edit(&b.net, &INetwork::editReceived);
        a.net.sendPing(b.id());
        a.net.sendBuzz(b.id());
        a.net.sendPrivateTyping(b.id());
        a.net.sendPrivateEdit(b.id(), mid, "nova");
        a.net.sendFileOffer(b.id(), {{"transfer_id", "t1"}, {"filename", "x.txt"}, {"size", 5}});
        QTRY_VERIFY(pong.count() == 1 && buzz.count() == 1 && typ.count() == 1 && edit.count() == 1 && offer.count() == 1);
        QVERIFY(edit[0][1].toString().isEmpty());
        b.net.respondFileOffer(a.id(), "t1", true);
        b.net.respondFileOffer(a.id(), "t2", false);
        QTRY_COMPARE(resp.count(), 2);
        QVERIFY(resp[0][2].toBool() && !resp[1][2].toBool());
        QCOMPARE(other.count(), 0);
        // novi tunel posle odlaska i povratka
        b.net.stop();
        QTRY_COMPARE(a.um.getPeer(b.id())->status, STATUS_OFFLINE);
        a.net.sendPrivateMessage(b.id(), "čeka");
        QCOMPARE(a.net.pendingCount(), 1);
        b.net.start();
        QTRY_VERIFY_WITH_TIMEOUT(priv.count() == 2, 8000);
        QCOMPARE(priv[1][1].toString(), QString("čeka"));
    }

    // Server (ili neko ko ga kontroliše) pokušava da ubaci ili pročita privatnu poruku.
    void hostile_server_cannot_forge_private() {
        TlsServer fake(who("Server"));
        QVERIFY(fake.listen(QHostAddress::LocalHost));
        FakeRelay relay;
        QVERIFY(relay.listen(QHostAddress::LocalHost));
        QSslSocket *conn = nullptr;
        connect(&fake, &TlsServer::ready, this, [&](QSslSocket *s) { conn = s; });
        Client a("Ana", {"127.0.0.1", idOf("Server"), QString(), fake.serverPort()});
        QSignalSpy priv(&a.net, &INetwork::privateMessageReceived), chat(&a.net, &INetwork::chatMessageReceived);
        a.net.start();
        QTRY_VERIFY(conn);
        conn->write(toLine({{"type", MSG_ROSTER}, {"relay_port", relay.serverPort()},
                            {"peers", QJsonArray{QJsonObject{{"id", idOf("Bora")}, {"nickname", "Bora"}}}}}));
        QTRY_VERIFY(a.um.getPeer(idOf("Bora")));
        conn->write(toLine({{"type", MSG_PRIVATE}, {"id", idOf("Bora")}, {"text", "lažno"}, {"message_id", "1"}}));
        conn->write(toLine({{"type", MSG_CHAT}, {"id", idOf("Bora")}, {"channel", MAIN_CHANNEL}, {"text", "kanal"}}));
        QTRY_COMPARE(chat.count(), 1);
        QCOMPARE(priv.count(), 0);
        // u tunelu se umesto Bore javlja server
        a.net.sendPrivateMessage(idOf("Bora"), "samo za Boru");
        QTRY_VERIFY(conn->canReadLine());
        QJsonObject request;
        QTRY_VERIFY(([&] {
            while (conn->canReadLine()) {
                const auto o = QJsonDocument::fromJson(conn->readLine()).object();
                if (o.value("type").toString() == MSG_TUNNEL) request = o;
            }
            return !request.isEmpty();
        })());
        QVERIFY(!QJsonDocument(request).toJson().contains("samo za Boru"));
        conn->write(toLine({{"type", MSG_TUNNEL}, {"request", request.value("request")}, {"ticket", "x"}}));
        QTRY_VERIFY(relay.middle);
        QTRY_COMPARE(relay.middle->state(), QAbstractSocket::UnconnectedState);
        QVERIFY(relay.started && relay.got.isEmpty());
        QCOMPARE(a.net.unconfirmedCount(), 0);
        QCOMPARE(a.net.pendingCount(), 1);
    }

    void server_requires_invite() {
        TestServer srv;
        srv.setTimeouts(30000, 10000, 50);
        QVERIFY(srv.start());
        ServerAddress wrong = srv.address;
        wrong.secret = "pogresno";
        Client eva("Eva", wrong);
        QSignalSpy errors(&eva.net, &INetwork::networkError);
        eva.net.start();
        QTRY_VERIFY(errors.count() >= 1);
        QVERIFY(errors[0][0].toString().contains("pozivnica"));
        QVERIFY(!eva.net.isConnected());
        eva.net.stop();

        ServerAddress known = srv.address;
        known.secret.clear();
        {
            Client a("Ana", srv.address);
            a.net.start();
            QTRY_VERIFY(a.net.isConnected());
        }
        Client a("Ana", known);   // uređaj je zapamćen, pozivnica više nije potrebna
        a.net.start();
        QTRY_VERIFY(a.net.isConnected());
        QVERIFY(srv.access().remove(a.id()));
        QTRY_VERIFY(!a.net.isConnected());

        ServerAddress impostor = srv.address;   // na istoj adresi je drugi ključ
        impostor.serverId = idOf("Server");
        Client b("Bora", impostor);
        QSignalSpy bErrors(&b.net, &INetwork::networkError);
        b.net.start();
        QTRY_VERIFY(bErrors.count() >= 1);
        QVERIFY2(bErrors[0][0].toString().contains("Ključ servera"), qPrintable(bErrors[0][0].toString()));
        QVERIFY(!srv.access().allows(b.id()));
    }

    void server_sets_sender_and_filters() {
        TestServer srv;
        QVERIFY(srv.start());
        Client a("Ana", srv.address), b("Bora", srv.address);
        QVERIFY(meet(a, b));
        QSignalSpy priv(&b.net, &INetwork::privateMessageReceived), chat(&b.net, &INetwork::chatMessageReceived);
        Raw eva("Eva", srv.port());
        eva.say({{"type", MSG_CHAT}, {"id", a.id()}, {"channel", MAIN_CHANNEL}, {"text", "pre prijave"}});
        QTRY_VERIFY(eva.isEncrypted());
        a.net.sendChatMessage(MAIN_CHANNEL, "tajna");
        QTRY_COMPARE(chat.count(), 1);
        QCOMPARE(chat[0][2].toString(), QString("tajna"));
        QTest::qWait(100);
        QVERIFY(eva.got.isEmpty());   // bez prijave se ništa ne čuje
        eva.say({{"type", MSG_HELLO}, {"nickname", "Eva"}, {"invite", srv.address.secret}});
        eva.say({{"type", MSG_ROSTER}, {"id", a.id()}, {"peers", QJsonArray()}});
        eva.say({{"type", MSG_PRIVATE}, {"id", a.id()}, {"target_id", b.id()}, {"text", "x"}});
        eva.say({{"type", MSG_CHAT}, {"id", a.id()}, {"channel", MAIN_CHANNEL}, {"text", "y"}});
        QTRY_COMPARE(chat.count(), 2);
        QCOMPARE(chat[1][1].toString(), eva.localCertificate().isNull() ? QString() : idOf("Eva"));
        QCOMPARE(priv.count(), 0);
        QVERIFY(b.net.isConnected());
        eva.abort();   // nagli prekid bez odjave
        QTRY_COMPARE(b.um.getPeer(idOf("Eva"))->status, STATUS_OFFLINE);

        // sirovo smeće ne obara server
        Raw junk("Eva", srv.port());
        junk.write("not json\n\n{broken\n[1,2,3]\n");
        QTest::qWait(150);
        QVERIFY(a.net.isConnected());
    }

    void server_presence_follows_heartbeat() {
        TestServer srv;
        srv.setTimeouts(600, 300, 50);
        QVERIFY(srv.start());
        Client a("Ana", srv.address), b("Bora", srv.address);
        a.net.setHeartbeat(100, 600);
        b.net.setHeartbeat(100, 600);
        QVERIFY(meet(a, b));
        Raw idle("Eva", srv.port()), silent("Tihi", srv.port());
        silent.say({{"type", MSG_HELLO}, {"nickname", "Tihi"}, {"invite", srv.address.secret}});
        QTRY_VERIFY(a.um.getPeer(idOf("Tihi")));
        QSignalSpy drops(&a.net, &INetwork::connectionStateChanged);
        QTest::qWait(1500);
        QCOMPARE(drops.count(), 0);
        QCOMPARE(a.um.getPeer(b.id())->status, STATUS_ONLINE);
        QCOMPARE(a.um.getPeer(idOf("Tihi"))->status, STATUS_OFFLINE);
        QCOMPARE(srv.clientCount(), 2);
    }

    void client_reconnects_and_keeps_queue() {
        TestServer srv;
        QVERIFY(srv.start());
        Client a("Ana", srv.address);
        QSignalSpy state(&a.net, &INetwork::connectionStateChanged);
        a.net.start();
        QTRY_COMPARE(state.count(), 1);
        srv.stop();
        QTRY_COMPARE(state.count(), 2);
        a.net.sendChatMessage(MAIN_CHANNEL, "kad se vratiš");
        QCOMPARE(a.net.pendingCount(), 1);
        QVERIFY(srv.start());
        QTRY_VERIFY_WITH_TIMEOUT(a.net.isConnected(), 8000);
        QTRY_COMPARE(a.net.unconfirmedCount() + a.net.pendingCount(), 0);
        a.net.stop();
        QTRY_VERIFY(!a.net.isConnected());
        QTest::qWait(1200);
        QCOMPARE(srv.clientCount(), 0);
    }

    void client_leaves_unresponsive_server() {
        TlsServer server(who("Server"));
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &TlsServer::ready, this, [](QSslSocket *s) { s->write(toLine({{"type", MSG_ROSTER}})); });
        Client a("Ana", {"127.0.0.1", idOf("Server"), QString(), server.serverPort()});
        a.net.setHeartbeat(50, 300);
        QSignalSpy state(&a.net, &INetwork::connectionStateChanged);
        a.net.start();
        QTRY_COMPARE(state.count(), 2);
        QVERIFY(!state.last().first().toBool());
    }

    void unconfirmed_private_is_repeated() {
        TestServer srv;
        QVERIFY(srv.start());
        Client a("Ana", srv.address), b("Bora", srv.address);
        QVERIFY(meet(a, b));
        QSignalSpy priv(&b.net, &INetwork::privateMessageReceived);
        a.net.setAckTimeout(200);
        const auto mid = a.net.sendPrivateMessage(b.id(), "y");
        QTRY_VERIFY(priv.count() >= 2);
        b.net.sendReceipt(a.id(), QString(), mid, false);
        QTRY_COMPARE(a.net.unconfirmedCount(), 0);
    }

    void server_limits() {
        TestServer srv;
        srv.setMaxMessagesPerWindow(20);
        QVERIFY(srv.start());
        Raw flood("Eva", srv.port()), big("Bora", srv.port());
        flood.say({{"type", MSG_HELLO}, {"invite", srv.address.secret}});
        for (int i = 0; i < 30; ++i) flood.say({{"type", MSG_TYPING}, {"channel", "x"}});
        QTRY_VERIFY(flood.closed());
        big.write(QByteArray(10 * 1024 * 1024, 'x'));   // nikad ne šalje kraj reda
        QTRY_VERIFY(big.closed());
        QTcpSocket stranger;   // tunel bez broja koji je server izdao
        stranger.connectToHost("127.0.0.1", srv.relayPort());
        QVERIFY(stranger.waitForConnected(2000));
        stranger.write(toLine({{"ticket", "izmisljen"}}));
        QTRY_COMPARE(stranger.state(), QAbstractSocket::UnconnectedState);
    }

    void relay_does_not_buffer_for_slow_receiver() {
        TestServer srv;
        QVERIFY(srv.start());
        const QString ticket = srv.relay()->issueTicket();
        QTcpSocket rx, tx, third;
        rx.setReadBufferSize(65536);   // primalac ne čita
        for (auto *s : {&rx, &tx}) {
            s->connectToHost("127.0.0.1", srv.relayPort());
            QVERIFY(s->waitForConnected(2000));
            s->write(toLine({{"ticket", ticket}}));
        }
        const QByteArray body(48 * 1024 * 1024, 'z');
        tx.write(body);
        qint64 most = 0;
        for (int i = 0; i < 60; ++i) { QTest::qWait(10); most = qMax(most, srv.relay()->bufferedBytes()); }
        QVERIFY2(most > 0 && most <= 5 * 1024 * 1024, qPrintable(QString::number(most)));
        third.connectToHost("127.0.0.1", srv.relayPort());
        QVERIFY(third.waitForConnected(2000));
        third.write(toLine({{"ticket", ticket}}));   // broj važi samo za dve veze
        QTRY_COMPARE(third.state(), QAbstractSocket::UnconnectedState);
        rx.setReadBufferSize(0);
        QByteArray got;
        connect(&rx, &QTcpSocket::readyRead, &rx, [&] { got += rx.readAll(); });
        got += rx.readAll();
        tx.disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(got.size(), body.size(), 15000);
        QTRY_COMPARE(rx.state(), QAbstractSocket::UnconnectedState);
    }

    void server_stops_during_transfer() {
        QTcpSocket rx, tx;
        {
            TestServer srv;
            QVERIFY(srv.start());
            const QString ticket = srv.relay()->issueTicket();
            for (auto *s : {&rx, &tx}) {
                s->connectToHost("127.0.0.1", srv.relayPort());
                QVERIFY(s->waitForConnected(2000));
                s->write(toLine({{"ticket", ticket}}));
            }
            tx.write("abc");
            QTRY_COMPARE(rx.bytesAvailable(), 3);
        }   // server nestaje dok je prenos otvoren
        QTRY_COMPARE(rx.state(), QAbstractSocket::UnconnectedState);
        QTRY_COMPARE(tx.state(), QAbstractSocket::UnconnectedState);
    }

    // ---------------------------------------------------------- bez servera
    void p2p_messaging() {
        Peer2 a("Ana"), b("Bora");
        a.net.avatarB64 = "QVZBVEFS";
        QVERIFY(a.net.listenPort() != b.net.listenPort());
        QVERIFY(meet(a, b));
        QTRY_COMPARE(b.um.getPeer(a.id())->avatarB64, QString("QVZBVEFS"));
        QVERIFY(b.um.getPeer(a.id())->cpuInfo.isEmpty());
        QCOMPARE(b.um.getPeer(a.id())->tcpPort, a.net.listenPort());
        QSignalSpy chatA(&a.net, &INetwork::chatMessageReceived), chatB(&b.net, &INetwork::chatMessageReceived),
            privB(&b.net, &INetwork::privateMessageReceived), receipts(&a.net, &INetwork::receiptReceived),
            pong(&a.net, &INetwork::pongReceived), sync(&b.net, &INetwork::boardSyncReceived);
        a.net.sendChatMessage(MAIN_CHANNEL, "p2p zdravo");
        b.net.sendChatMessage(MAIN_CHANNEL, "nazad");
        const QString mid = a.net.sendPrivateMessage(b.id(), "samo ti");
        a.net.sendPing(b.id());
        a.net.syncBoardTo(b.id(), QJsonArray{QJsonObject{{"author", "x"}, {"text", "t"}, {"timestamp", "1"}}});
        QTRY_VERIFY(chatA.count() == 1 && chatB.count() == 1 && privB.count() == 1 && pong.count() == 1 && sync.count() == 1);
        QCOMPARE(chatB[0][1].toString(), a.id());
        b.net.sendReceipt(a.id(), {}, mid, true);
        QTRY_COMPARE(receipts.count(), 1);
        a.net.broadcastStatus(STATUS_AWAY);
        QTRY_COMPARE(b.um.getPeer(a.id())->status, STATUS_AWAY);
        a.net.setNickname("Ana2");
        QTRY_COMPARE(b.um.getPeer(a.id())->nickname, QString("Ana2"));
        a.net.sendPrivateMessage(QString(64, '0'), "x");   // nepoznatom: ne puca, čeka
        b.net.stop();
        QTRY_COMPARE(a.um.getPeer(b.id())->status, STATUS_OFFLINE);
        a.net.sendPrivateMessage(b.id(), "posle povratka");
        Peer2 b2("Bora");
        QSignalSpy later(&b2.net, &INetwork::privateMessageReceived);
        QVERIFY(meet(a, b2));
        QTRY_COMPARE_WITH_TIMEOUT(later.count(), 1, 8000);
    }

    void p2p_discovery_is_only_a_hint() {
        Peer2 a("Ana");
        TlsServer eva(who("Eva"));
        QVERIFY(eva.listen(QHostAddress::LocalHost));
        QUdpSocket udp;
        const auto beacon = [&](Peer2 &to, const QJsonObject &o) {
            udp.writeDatagram(QJsonDocument(o).toJson(QJsonDocument::Compact), QHostAddress::LocalHost, quint16(to.udp));
        };
        // lažna objava: Borin ID na Evinoj adresi. Eva nema Borin ključ, pa se niko ne pojavljuje.
        for (int i = 0; i < 4; ++i) beacon(a, {{"lanwave", 2}, {"id", idOf("Bora")}, {"port", eva.serverPort()}, {"nickname", "Bora"}});
        beacon(a, {{"type", "hello"}, {"id", "stari-klijent"}, {"nickname", "x"}, {"tcp_port", 4000}});   // 1.x
        QTest::qWait(400);
        QVERIFY(a.um.allPeers().isEmpty());
        Peer2 b("Ceca");
        // samo jedna strana čuje objave; uređaj sa većim ID-jem se javlja tek posle trećeg puta
        Peer2 &higher = a.id() < b.id() ? b : a, &lower = a.id() < b.id() ? a : b;
        const auto announce = [&] { beacon(higher, {{"lanwave", 2}, {"id", lower.id()}, {"port", lower.net.listenPort()}}); };
        announce();
        announce();
        QTest::qWait(200);
        QVERIFY(!higher.um.getPeer(lower.id()));
        announce();
        QTRY_VERIFY(a.um.getPeer(b.id()) && b.um.getPeer(a.id()));
    }

    void p2p_sender_is_the_key() {
        Peer2 a("Ana"), b("Bora");
        QVERIFY(meet(a, b));
        QSignalSpy chat(&a.net, &INetwork::chatMessageReceived), errors(&a.net, &INetwork::networkError);
        Raw eva("Eva", a.net.listenPort());
        eva.say({{"type", MSG_CHAT}, {"id", b.id()}, {"text", "bez predstavljanja"}});
        eva.say({{"type", MSG_HELLO}, {"id", b.id()}, {"nickname", "Bora"}});
        eva.say({{"type", MSG_CHAT}, {"id", b.id()}, {"text", "ja sam Bora"}});
        eva.say({{"type", MSG_BYE}, {"id", b.id()}});
        QTRY_COMPARE(chat.count(), 1);
        QCOMPARE(chat[0][1].toString(), idOf("Eva"));
        QTRY_COMPARE(a.um.getPeer(idOf("Eva"))->status, STATUS_OFFLINE);
        QCOMPARE(a.um.getPeer(b.id())->status, STATUS_ONLINE);
        Raw big("Eva", a.net.listenPort());
        big.write(QByteArray(10 * 1024 * 1024, 'y'));
        QTRY_VERIFY(big.closed());
        QVERIFY(errors.count() >= 1);
    }

    void p2p_silent_peer_goes_offline() {
        Peer2 a("Ana");
        a.net.setHeartbeat(50, 300);
        Raw eva("Eva", a.net.listenPort());
        eva.say({{"type", MSG_HELLO}, {"nickname", "Eva"}});
        QTRY_VERIFY(a.um.getPeer(idOf("Eva")));
        QTRY_COMPARE(a.um.getPeer(idOf("Eva"))->status, STATUS_OFFLINE);
        QTRY_VERIFY(eva.closed());
    }
};

QTEST_GUILESS_MAIN(TestNetwork)
#include "test_network.moc"
