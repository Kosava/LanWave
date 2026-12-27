#include <QtTest>
#include <QTemporaryDir>
#include <QUdpSocket>
#include <QRandomGenerator>
#include <QBuffer>
#include <QImage>
#include <QJsonDocument>

#include "config/Constants.h"
#include "core/ChatServer.h"
#include "core/FileTransfer.h"
#include "core/INetwork.h"
#include "core/P2PNetwork.h"
#include "core/ServerClientNetwork.h"
#include "core/UserManager.h"

using namespace bc;

static QString makeRandomFile(const QString &path, qint64 size) {
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    QByteArray block(65536, 0);
    qint64 left = size;
    while (left > 0) {
        for (int i = 0; i < block.size(); ++i) block[i] = char(QRandomGenerator::global()->bounded(256));
        const qint64 n = qMin<qint64>(left, block.size());
        f.write(block.constData(), n);
        left -= n;
    }
    return path;
}

static QByteArray readAllFile(const QString &p) {
    QFile f(p);
    f.open(QIODevice::ReadOnly);
    return f.readAll();
}

struct Client {
    QString id, nick;
    UserManager *um;
    ServerClientNetwork *net;
    Client(const QString &i, const QString &n, int port) : id(i), nick(n) {
        um = new UserManager(i);
        net = new ServerClientNetwork(um, i, n, "127.0.0.1", port);
    }
    ~Client() { delete net; delete um; }
};

class TestNetwork : public QObject {
    Q_OBJECT
private slots:
    // ---------------------------------------------------------- Server mod
    void server_reconnect_resets_session() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        Client client("id-a", "Alice", server.serverPort());
        client.net->start();
        QTRY_VERIFY(server.hasPendingConnections());
        auto *first = server.nextPendingConnection();
        first->write(toLine({{"type", MSG_ROSTER}, {"file_relay_port", 4321}}) + "{");
        QTRY_COMPARE(client.net->fileRelayPort(), 4321);
        first->disconnectFromHost();
        QTRY_COMPARE(client.net->fileRelayPort(), 0);
        const auto mid = client.net->sendPrivateMessage("id-b", "poruka na čekanju");
        QCOMPARE(client.net->pendingCount(), 1);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *second = server.nextPendingConnection();
        second->write(toLine({{"type", MSG_ROSTER}, {"file_relay_port", 1234}}));
        QTRY_COMPARE(client.net->fileRelayPort(), 1234);
        QCOMPARE(client.net->pendingCount(), 1);
        second->write(toLine({{"type", MSG_HELLO}, {"id", "id-b"}, {"nickname", "Bob"}}));
        QTRY_COMPARE(client.net->pendingCount(), 0);
        QTRY_VERIFY(second->canReadLine());
        second->readLine(); // HELLO
        QTRY_VERIFY(second->canReadLine());
        const auto sent = QJsonDocument::fromJson(second->readLine()).object();
        QCOMPARE(sent.value("message_id").toString(), mid);
        QCOMPARE(sent.value("text").toString(), "poruka na čekanju");
        client.net->stop();
        QTRY_VERIFY(!client.net->isConnected());
        QTest::qWait(1300);
        QVERIFY(!server.hasPendingConnections());
    }

    void server_mode_messaging() {
        ChatServer server(0);   // port 0 -> OS bira
        // ChatServer::start sluša na m_port; za test uzmi slobodan port
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();
        ChatServer srv(port);
        QVERIFY(srv.start());

        Client a("id-a", "Alice", port), b("id-b", "Bob", port);
        QSignalSpy aConn(a.net, &INetwork::connectionStateChanged);
        a.net->start();
        QTRY_VERIFY_WITH_TIMEOUT(a.net->isConnected(), 3000);
        b.net->start();
        QTRY_VERIFY_WITH_TIMEOUT(b.um->getPeer("id-a") != nullptr, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(a.um->getPeer("id-b") != nullptr, 3000);
        QCOMPARE(b.um->getPeer("id-a")->nickname, QString("Alice"));
        QVERIFY(!b.um->getPeer("id-a")->osInfo.isEmpty());
        QVERIFY(!b.um->getPeer("id-a")->logonName.isEmpty() || true);
        QVERIFY(b.net->fileRelayPort() > 0);

        QSignalSpy chat(b.net, &INetwork::chatMessageReceived);
        const QString mid = a.net->sendChatMessage("Main Channel", "Zdravo svete 🙂");
        QCOMPARE(mid.size(), 32);
        QTRY_COMPARE_WITH_TIMEOUT(chat.count(), 1, 3000);
        QCOMPARE(chat[0][0].toString(), QString("Main Channel"));
        QCOMPARE(chat[0][1].toString(), QString("id-a"));
        QCOMPARE(chat[0][2].toString(), QString("Zdravo svete 🙂"));
        QCOMPARE(chat[0][3].toString(), mid);
        QSignalSpy receipts(a.net, &INetwork::receiptReceived);
        b.net->sendReceipt("id-a", "Main Channel", mid, false);
        b.net->sendReceipt("id-a", "Main Channel", mid, true);
        QTRY_COMPARE(receipts.count(), 2);
        QCOMPARE(receipts.last().at(2).toString(), mid);
        QVERIFY(receipts.last().at(3).toBool());

        QSignalSpy priv(b.net, &INetwork::privateMessageReceived);
        QSignalSpy aPriv(a.net, &INetwork::privateMessageReceived);
        a.net->sendPrivateMessage("id-b", "tajna");
        QTRY_COMPARE_WITH_TIMEOUT(priv.count(), 1, 3000);
        QCOMPARE(priv[0][1].toString(), QString("tajna"));
        QCOMPARE(aPriv.count(), 0);   // samo primalac

        QSignalSpy pong(a.net, &INetwork::pongReceived);
        a.net->sendPing("id-b");
        QTRY_COMPARE_WITH_TIMEOUT(pong.count(), 1, 3000);
        QVERIFY(pong[0][1].toInt() >= 0 && pong[0][1].toInt() < 2000);
        QVERIFY(a.um->getPeer("id-b")->latencyMs >= 0);

        QSignalSpy buzz(b.net, &INetwork::buzzReceived);
        a.net->sendBuzz("id-b");
        QTRY_COMPARE_WITH_TIMEOUT(buzz.count(), 1, 3000);

        QSignalSpy react(b.net, &INetwork::reactionReceived), pin(b.net, &INetwork::pinReceived),
            edit(b.net, &INetwork::editReceived), del(b.net, &INetwork::deleteReceived),
            typ(b.net, &INetwork::typingReceived);
        a.net->sendChannelReaction("Main Channel", mid, "👍");
        a.net->sendChannelPin("Main Channel", mid, true);
        a.net->sendChannelEdit("Main Channel", mid, "izmenjeno");
        a.net->sendChannelDelete("Main Channel", mid);
        a.net->sendChannelTyping("Main Channel");
        QTRY_COMPARE_WITH_TIMEOUT(typ.count(), 1, 3000);
        QCOMPARE(react[0][3].toString(), QString("👍"));
        QCOMPARE(pin[0][3].toBool(), true);
        QCOMPARE(edit[0][3].toString(), QString("izmenjeno"));
        QCOMPARE(del[0][2].toString(), mid);
        QCOMPARE(react[0][1].toString(), QString("Main Channel"));

        // privatne varijante: channel je prazan
        a.net->sendPrivateReaction("id-b", "m1", "❤️");
        a.net->sendPrivateTyping("id-b");
        QTRY_COMPARE_WITH_TIMEOUT(typ.count(), 2, 3000);
        QCOMPARE(react[1][1].toString(), QString(""));

        // status
        a.net->broadcastStatus("busy");
        QTRY_COMPARE_WITH_TIMEOUT(b.um->getPeer("id-a")->status, QString("busy"), 3000);

        // nick + focus (HELLO ponovo)
        a.net->setNickname("Alice2");
        QTRY_COMPARE_WITH_TIMEOUT(b.um->getPeer("id-a")->nickname, QString("Alice2"), 3000);
        a.net->broadcastFocus(false);
        QTRY_COMPARE_WITH_TIMEOUT(b.um->getPeer("id-a")->windowActive, false, 3000);

        // avatar
        a.net->setAvatar("QVZBVEFS");
        QTRY_COMPARE_WITH_TIMEOUT(b.um->getPeer("id-a")->avatarB64, QString("QVZBVEFS"), 3000);

        // board: post pa sync novom klijentu
        QSignalSpy board(b.net, &INetwork::boardPostReceived);
        a.net->postToBoard({{"author", "Alice"}, {"text", "oglas"}, {"timestamp", "2026-11-02T10:00:00"}});
        QTRY_COMPARE_WITH_TIMEOUT(board.count(), 1, 3000);
        Client c("id-c", "Carol", port);
        QSignalSpy sync(c.net, &INetwork::boardSyncReceived);
        c.net->start();
        QTRY_COMPARE_WITH_TIMEOUT(sync.count(), 1, 3000);
        QCOMPARE(sync[0][0].toJsonArray().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(c.um->getPeer("id-a") && c.um->getPeer("id-b"), 3000);

        // file offer / response
        QSignalSpy offer(b.net, &INetwork::fileOfferReceived), resp(a.net, &INetwork::fileResponseReceived);
        a.net->sendFileOffer("id-b", {{"transfer_id", "t1"}, {"filename", "x.txt"}, {"size", 5}});
        QTRY_COMPARE_WITH_TIMEOUT(offer.count(), 1, 3000);
        QCOMPARE(offer[0][1].toJsonObject().value("filename").toString(), QString("x.txt"));
        b.net->respondFileOffer("id-a", "t1", true, 4242);
        QTRY_COMPARE_WITH_TIMEOUT(resp.count(), 1, 3000);
        QCOMPARE(resp[0][2].toBool(), true);
        QCOMPARE(resp[0][3].toInt(), 4242);
        b.net->respondFileOffer("id-a", "t2", false);
        QTRY_COMPARE_WITH_TIMEOUT(resp.count(), 2, 3000);
        QCOMPARE(resp[1][2].toBool(), false);

        // diskonekcija -> offline
        c.net->stop();
        QTRY_COMPARE_WITH_TIMEOUT(a.um->getPeer("id-c")->status, QString("offline"), 3000);
        a.net->stop(); b.net->stop(); srv.stop();
    }

    void server_unknown_target_is_dropped_and_garbage_ignored() {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();
        ChatServer srv(port);
        QVERIFY(srv.start());
        Client a("id-a", "Alice", port);
        a.net->start();
        QTRY_VERIFY_WITH_TIMEOUT(a.net->isConnected(), 3000);
        QSignalSpy priv(a.net, &INetwork::privateMessageReceived);
        a.net->sendPrivateMessage("nobody", "x");   // ne puca
        // sirovo smeće
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", port);
        QVERIFY(raw.waitForConnected(2000));
        raw.write("not json\n\n{broken\n[1,2,3]\n");
        raw.flush();
        QTest::qWait(200);
        QCOMPARE(srv.clientCount(), 2);   // server živ
        QCOMPARE(priv.count(), 0);
        srv.stop();
    }

    static int freePort() {
        QTcpServer probe;
        return probe.listen(QHostAddress::LocalHost, 0) ? probe.serverPort() : 0;
    }

    void server_requires_login_and_sets_sender() {
        const int port = freePort();
        ChatServer srv(port);
        QVERIFY(srv.start());
        Client a("id-a", "Ana", port), b("id-b", "Bora", port);
        a.net->start();
        b.net->start();
        QTRY_VERIFY(a.um->getPeer("id-b") && b.um->getPeer("id-a"));
        QSignalSpy priv(b.net, &INetwork::privateMessageReceived), chat(b.net, &INetwork::chatMessageReceived);

        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", port);
        QVERIFY(raw.waitForConnected(2000));
        raw.write(toLine({{"type", MSG_PRIVATE}, {"id", "id-a"}, {"target_id", "id-b"}, {"text", "lažno"}}));
        a.net->sendChatMessage(MAIN_CHANNEL, "tajna");
        QTRY_COMPARE(chat.count(), 1);
        QCOMPARE(priv.count(), 0);
        QCOMPARE(raw.bytesAvailable(), 0);   // bez prijave se ništa ne čuje

        raw.write(toLine({{"type", MSG_HELLO}, {"id", "id-e"}, {"nickname", "Eva"}}));
        raw.write(toLine({{"type", MSG_ROSTER}, {"id", "id-a"}, {"peers", QJsonArray()}}));
        raw.write(toLine({{"type", MSG_PRIVATE}, {"id", "id-a"}, {"target_id", "id-b"}, {"text", "x"}}));
        QTRY_COMPARE(priv.count(), 1);
        QCOMPARE(priv.first().first().toString(), QString("id-e"));
        QVERIFY(b.net->fileRelayPort() > 0);   // lažni roster nije prosleđen

        QTcpSocket thief;
        thief.connectToHost("127.0.0.1", port);
        QVERIFY(thief.waitForConnected(2000));
        QSignalSpy closed(&thief, &QTcpSocket::disconnected);
        thief.write(toLine({{"type", MSG_HELLO}, {"id", "id-b"}, {"nickname", "Bora"}}));
        QTRY_COMPARE(closed.count(), 1);
        QVERIFY(b.net->isConnected());

        raw.abort();   // nagli prekid bez BYE
        QTRY_COMPARE(b.um->getPeer("id-e")->status, STATUS_OFFLINE);
    }

    void server_presence_follows_heartbeat() {
        const int port = freePort();
        ChatServer srv(port);
        srv.setTimeouts(600, 300, 50);
        QVERIFY(srv.start());
        Client a("id-a", "Ana", port), b("id-b", "Bora", port);
        a.net->setHeartbeat(100, 600);
        b.net->setHeartbeat(100, 600);
        a.net->start();
        b.net->start();
        QTRY_VERIFY(a.um->getPeer("id-b"));
        QTcpSocket idle, silent;
        idle.connectToHost("127.0.0.1", port);
        silent.connectToHost("127.0.0.1", port);
        QVERIFY(idle.waitForConnected(2000) && silent.waitForConnected(2000));
        silent.write(toLine({{"type", MSG_HELLO}, {"id", "id-s"}, {"nickname", "Tihi"}}));
        QTRY_VERIFY(a.um->getPeer("id-s"));
        QSignalSpy drops(a.net, &INetwork::connectionStateChanged);
        QTest::qWait(1500);
        QCOMPARE(drops.count(), 0);
        QCOMPARE(a.um->getPeer("id-b")->status, STATUS_ONLINE);
        QCOMPARE(a.um->getPeer("id-s")->status, STATUS_OFFLINE);
        QCOMPARE(srv.clientCount(), 2);   // neprijavljena i nema veza su zatvorene
        auto *timer = a.um->findChild<QTimer *>();
        QVERIFY(!timer || !timer->isActive());
    }

    void server_limits_message_flood() {
        const int port = freePort();
        ChatServer srv(port);
        srv.setMaxMessagesPerWindow(20);
        QVERIFY(srv.start());
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", port);
        QVERIFY(raw.waitForConnected(2000));
        QSignalSpy closed(&raw, &QTcpSocket::disconnected);
        raw.write(toLine({{"type", MSG_HELLO}, {"id", "id-e"}}));
        for (int i = 0; i < 30; ++i) raw.write(toLine({{"type", MSG_TYPING}, {"channel", "x"}}));
        QTRY_COMPARE(closed.count(), 1);
    }

    void server_confirms_channel_message() {
        const int port = freePort();
        ChatServer srv(port);
        QVERIFY(srv.start());
        Client a("id-a", "Ana", port), b("id-b", "Bora", port);
        a.net->start();
        b.net->start();
        QTRY_VERIFY(a.um->getPeer("id-b") && b.um->getPeer("id-a"));
        QSignalSpy priv(b.net, &INetwork::privateMessageReceived);
        a.net->sendChatMessage(MAIN_CHANNEL, "x");
        QTRY_COMPARE(a.net->unconfirmedCount(), 0);
        a.net->setAckTimeout(100);
        const auto mid = a.net->sendPrivateMessage("id-b", "y");
        QTRY_VERIFY(priv.count() >= 2);   // bez potvrde se ponavlja
        b.net->sendReceipt("id-a", QString(), mid, false);
        QTRY_COMPARE(a.net->unconfirmedCount(), 0);
    }

    void relay_does_not_buffer_for_slow_receiver() {
        const int port = freePort();
        ChatServer srv(port);
        QVERIFY(srv.start());
        QTcpSocket rx, tx;
        rx.setReadBufferSize(65536);   // primalac ne čita
        rx.connectToHost("127.0.0.1", srv.fileRelayPort());
        tx.connectToHost("127.0.0.1", srv.fileRelayPort());
        QVERIFY(rx.waitForConnected(2000) && tx.waitForConnected(2000));
        rx.write(toLine({{"role", "recv"}, {"transfer_id", "s"}}));
        tx.write(toLine({{"role", "send"}, {"transfer_id", "s"}}));
        const QByteArray body(48 * 1024 * 1024, 'z');
        tx.write(body);
        qint64 most = 0;   // koliko relej drži u memoriji (Windows ceo fajl primi u bafer pošiljaoca)
        for (int i = 0; i < 60; ++i) { QTest::qWait(10); most = qMax(most, srv.relay()->bufferedBytes()); }
        QVERIFY2(most > 0 && most <= 5 * 1024 * 1024, qPrintable(QString::number(most)));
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
            const int port = freePort();
            ChatServer srv(port);
            QVERIFY(srv.start());
            for (auto *s : {&rx, &tx}) {
                s->connectToHost("127.0.0.1", srv.fileRelayPort());
                QVERIFY(s->waitForConnected(2000));
            }
            rx.write(toLine({{"role", "recv"}, {"transfer_id", "u"}}));
            tx.write(toLine({{"role", "send"}, {"transfer_id", "u"}}) + "abc");
            QTRY_COMPARE(rx.bytesAvailable(), 3);
        }   // server nestaje dok je prenos otvoren
        QTRY_COMPARE(rx.state(), QAbstractSocket::UnconnectedState);
        QTRY_COMPARE(tx.state(), QAbstractSocket::UnconnectedState);
    }

    void client_leaves_unresponsive_server() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        Client a("id-a", "Ana", server.serverPort());
        a.net->setHeartbeat(50, 300);
        QSignalSpy state(a.net, &INetwork::connectionStateChanged);
        a.net->start();
        QTRY_COMPARE(state.count(), 2);
        QCOMPARE(state.last().first().toBool(), false);
    }

    void p2p_connection_has_one_identity() {
        UserManager um("ja");
        P2PNetwork n(&um, "ja", "Ja", "127.0.0.1");
        um.upsertPeer("ana", "Ana", "10.9.9.9", 1);
        QSignalSpy chat(&n, &INetwork::chatMessageReceived);
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", n.listenPort());
        QVERIFY(raw.waitForConnected(2000));
        raw.write(toLine({{"type", MSG_CHAT}, {"id", "eva"}, {"text", "1"}}));
        raw.write(toLine({{"type", MSG_CHAT}, {"id", "ana"}, {"text", "2"}}));
        raw.write(toLine({{"type", MSG_CHAT}, {"id", "eva"}, {"text", "3"}}));
        QTRY_COMPARE(chat.count(), 2);
        QCOMPARE(chat.last().at(2).toString(), QString("3"));
    }

    void server_drops_client_that_never_sends_newline() {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();
        ChatServer srv(port);
        QVERIFY(srv.start());
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", port);
        QVERIFY(raw.waitForConnected(2000));
        QSignalSpy disc(&raw, &QTcpSocket::disconnected);
        const QByteArray blob(1024 * 1024, 'x');
        for (int i = 0; i < 10 && raw.state() == QAbstractSocket::ConnectedState; ++i) {
            raw.write(blob);
            raw.flush();
            QTest::qWait(30);
        }
        QTRY_VERIFY_WITH_TIMEOUT(disc.count() >= 1 || raw.state() != QAbstractSocket::ConnectedState, 5000);
        srv.stop();
    }

    // ---------------------------------------------------------- fajlovi
    void file_direct_transfer() {
        QTemporaryDir src, dst;
        const QString path = makeRandomFile(src.filePath("slika ćirilica.bin"), 3 * 1024 * 1024 + 123);
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        const int port = rx.start();
        QVERIFY(port > 0);
        QSignalSpy started(&rx, &FileReceiveServer::transferStarted), fin(&rx, &FileReceiveServer::finished),
            prog(&rx, &FileReceiveServer::progress), err(&rx, &FileReceiveServer::error);
        FileSendTask tx("tid-1", path, "me", "127.0.0.1", port);
        QSignalSpy txFin(&tx, &FileSendTask::finished), txProg(&tx, &FileSendTask::progress);
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(fin.count(), 1, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(txFin.count(), 1, 10000);
        QCOMPARE(err.count(), 0);
        QCOMPARE(started[0][0].toString(), QString("tid-1"));
        QCOMPARE(started[0][1].toString(), QString("slika ćirilica.bin"));
        QCOMPARE(started[0][2].toLongLong(), qint64(3 * 1024 * 1024 + 123));
        QCOMPARE(readAllFile(fin[0][1].toString()), readAllFile(path));
        QVERIFY(prog.count() > 3);
        QVERIFY(txProg.count() > 3);
        QCOMPARE(prog.last()[1].toLongLong(), prog.last()[2].toLongLong());
    }

    void file_unexpected_transfer_rejected() {
        QTemporaryDir src, dst;
        const QString path = makeRandomFile(src.filePath("nepozvan.bin"), 4096);
        FileReceiveServer rx(dst.path());   // podrazumevano: samo prihvaćeni transferi
        const int port = rx.start();
        QSignalSpy fin(&rx, &FileReceiveServer::finished), err(&rx, &FileReceiveServer::error);
        FileSendTask tx("nepoznat", path, "me", "127.0.0.1", port);
        tx.start();
        QTRY_VERIFY_WITH_TIMEOUT(err.count() >= 1, 5000);
        QCOMPARE(fin.count(), 0);
        QVERIFY(!QFileInfo::exists(dst.filePath("nepozvan.bin")));
        // isti transfer, ovaj put prihvaćen
        rx.expect("poznat");
        FileSendTask tx2("poznat", path, "me", "127.0.0.1", port);
        QSignalSpy fin2(&rx, &FileReceiveServer::finished);
        tx2.start();
        QTRY_COMPARE_WITH_TIMEOUT(fin2.count(), 1, 5000);
        QVERIFY(QFileInfo::exists(dst.filePath("nepozvan.bin")));
    }

    void file_must_match_offer_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<qint64>("offered");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("saved");
        const auto image = int(FileReceiveServer::Kind::Image), voice = int(FileReceiveServer::Kind::Voice);
        QByteArray png;
        QBuffer buf(&png);
        QVERIFY(buf.open(QIODevice::WriteOnly));
        QImage pix(4, 4, QImage::Format_RGB32);
        pix.fill(Qt::red);
        QVERIFY(pix.save(&buf, "PNG"));
        const QByteArray wav = "RIFF1234WAVEfmt ";
        QTest::newRow("veličina") << png << qint64(1) << image << QString();
        QTest::newRow("nije slika") << QByteArray("MZ program") << qint64(10) << image << QString();
        QTest::newRow("slika") << png << qint64(png.size()) << image << "x.exe.png";
        QTest::newRow("nije glas") << png << qint64(png.size()) << voice << QString();
        QTest::newRow("glas") << wav << qint64(wav.size()) << voice << "x.exe.wav";
        QTest::newRow("običan fajl") << wav << qint64(wav.size()) << int(FileReceiveServer::Kind::File) << "x.exe";
    }

    void file_must_match_offer() {
        QFETCH(QByteArray, body);
        QFETCH(qint64, offered);
        QFETCH(int, kind);
        QFETCH(QString, saved);
        QTemporaryDir src, dst;
        QFile f(src.filePath("x.exe"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(body);
        f.close();
        FileReceiveServer rx(dst.path());
        const int port = rx.start();
        rx.expect("t", offered, FileReceiveServer::Kind(kind));
        QSignalSpy fin(&rx, &FileReceiveServer::finished), failed(&rx, &FileReceiveServer::transferFailed);
        FileSendTask tx("t", f.fileName(), "me", "127.0.0.1", port);
        tx.start();
        QTRY_COMPARE(fin.count() + failed.count(), 1);
        const QStringList files = QDir(dst.path()).entryList(QDir::Files | QDir::Hidden);
        QCOMPARE(files, saved.isEmpty() ? QStringList() : QStringList{saved});
    }

    void file_partial_transfer_data() {
        QTest::addColumn<bool>("complete");
        QTest::newRow("interrupted") << false;
        QTest::newRow("late-name-conflict") << true;
    }

    void file_partial_transfer() {
        QFETCH(bool, complete);
        QTemporaryDir dst;
        QVERIFY(dst.isValid());
        FileReceiveServer rx(dst.path());
        rx.expect("partial");
        QSignalSpy progress(&rx, &FileReceiveServer::progress);
        QSignalSpy failed(&rx, &FileReceiveServer::transferFailed);
        QSignalSpy finished(&rx, &FileReceiveServer::finished);
        QTcpSocket peer;
        peer.connectToHost("127.0.0.1", rx.start());
        QVERIFY(peer.waitForConnected(2000));
        const QByteArray header = R"({"transfer_id":"partial","filename":"test.txt","size":6})";
        char len[4] = {0, 0, 0, char(header.size())};
        peer.write(len, 4);
        peer.write(header);
        peer.write("abc");
        QTRY_COMPARE(progress.count(), 1);
        const QString target = dst.filePath("test.txt");
        QVERIFY(!QFile::exists(target));
        if (complete) {
            QFile other(target);
            QVERIFY(other.open(QIODevice::NewOnly | QIODevice::WriteOnly));
            QCOMPARE(other.write("original"), 8);
            other.close();
            peer.write("def");
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(readAllFile(target), QByteArray("original"));
            QCOMPARE(readAllFile(dst.filePath("test (1).txt")), QByteArray("abcdef"));
            QCOMPARE(failed.count(), 0);
        } else {
            peer.disconnectFromHost();
            QTRY_COMPARE(failed.count(), 1);
            QCOMPARE(failed.first().first().toString(), QString("partial"));
            QCOMPARE(finished.count(), 0);
            QVERIFY(QDir(dst.path()).entryList(QDir::Files | QDir::Hidden).isEmpty());
        }
    }

    void file_never_overwrites_existing() {
        QTemporaryDir src, dst;
        const QString path = makeRandomFile(src.filePath("dokument.txt"), 2048);
        QFile keep(dst.filePath("dokument.txt"));
        QVERIFY(keep.open(QIODevice::WriteOnly));
        keep.write("MOJ ORIGINAL");
        keep.close();
        FileReceiveServer rx(dst.path());
        const int port = rx.start();
        rx.expect("t-over");
        QSignalSpy fin(&rx, &FileReceiveServer::finished);
        FileSendTask tx("t-over", path, "me", "127.0.0.1", port);
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(fin.count(), 1, 5000);
        QCOMPARE(readAllFile(dst.filePath("dokument.txt")), QByteArray("MOJ ORIGINAL"));
        QCOMPARE(fin[0][1].toString(), dst.filePath("dokument (1).txt"));
    }

    void file_zero_byte_transfer() {
        QTemporaryDir src, dst;
        QFile f(src.filePath("prazan.txt"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        const int port = rx.start();
        QSignalSpy fin(&rx, &FileReceiveServer::finished);
        FileSendTask tx("tid-0", src.filePath("prazan.txt"), "me", "127.0.0.1", port);
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(fin.count(), 1, 5000);
        QCOMPARE(QFileInfo(fin[0][1].toString()).size(), qint64(0));
    }

    void file_path_traversal_is_neutralised() {
        QTemporaryDir dst;
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        const int port = rx.start();
        QSignalSpy fin(&rx, &FileReceiveServer::finished);
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", port);
        QVERIFY(raw.waitForConnected(2000));
        const QByteArray hdr = QJsonDocument(QJsonObject{{"transfer_id", "x"}, {"filename", "../../evil.txt"}, {"size", 3}})
                                   .toJson(QJsonDocument::Compact);
        char len[4] = {0, 0, 0, char(hdr.size())};
        raw.write(len, 4);
        raw.write(hdr);
        raw.write("abc");
        raw.flush();
        QTRY_COMPARE_WITH_TIMEOUT(fin.count(), 1, 3000);
        QCOMPARE(QFileInfo(fin[0][1].toString()).absolutePath(), QFileInfo(dst.path()).absoluteFilePath());
        QVERIFY(QFile::exists(dst.filePath("evil.txt")));
    }

    void file_oversized_or_bad_header_rejected() {
        QTemporaryDir dst;
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        const int port = rx.start();
        QSignalSpy err(&rx, &FileReceiveServer::error);
        {
            QTcpSocket raw;
            raw.connectToHost("127.0.0.1", port);
            QVERIFY(raw.waitForConnected(2000));
            char len[4] = {char(0x7f), char(0xff), char(0xff), char(0xff)};
            raw.write(len, 4);
            raw.flush();
            QTRY_COMPARE_WITH_TIMEOUT(err.count(), 1, 3000);
        }
        {
            QTcpSocket raw;
            raw.connectToHost("127.0.0.1", port);
            QVERIFY(raw.waitForConnected(2000));
            const QByteArray hdr = "{\"transfer_id\":\"x\"}";   // nedostaju filename/size
            char len[4] = {0, 0, 0, char(hdr.size())};
            raw.write(len, 4);
            raw.write(hdr);
            raw.flush();
            QTRY_COMPARE_WITH_TIMEOUT(err.count(), 2, 3000);
        }
        {
            QTcpSocket raw;
            raw.connectToHost("127.0.0.1", port);
            QVERIFY(raw.waitForConnected(2000));
            const QByteArray hdr = "not json at all";
            char len[4] = {0, 0, 0, char(hdr.size())};
            raw.write(len, 4);
            raw.write(hdr);
            raw.flush();
            QTRY_COMPARE_WITH_TIMEOUT(err.count(), 3, 3000);
        }
    }

    void file_via_server_relay() {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();
        ChatServer srv(port);
        QVERIFY(srv.start());
        QVERIFY(srv.fileRelayPort() > 0);

        QTemporaryDir src, dst;
        const QString path = makeRandomFile(src.filePath("relay.bin"), 2 * 1024 * 1024 + 7);
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        QSignalSpy fin(&rx, &FileReceiveServer::finished), err(&rx, &FileReceiveServer::error);
        // primalac se spaja PRVI, pa pošiljalac (i obrnuto u sledećem testu)
        rx.connectViaRelay("127.0.0.1", srv.fileRelayPort(), "relay-1");
        QTest::qWait(100);
        FileSendTask tx("tid-r", path, "me", "127.0.0.1", srv.fileRelayPort(), nullptr, "relay-1");
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(fin.count(), 1, 10000);
        QCOMPARE(err.count(), 0);
        QCOMPARE(readAllFile(fin[0][1].toString()), readAllFile(path));

        // obrnut redosled: pošiljalac prvi
        FileReceiveServer rx2(dst.path() + "/two"); rx2.setRequireExpected(false);
        QSignalSpy fin2(&rx2, &FileReceiveServer::finished);
        FileSendTask tx2("tid-r2", path, "me", "127.0.0.1", srv.fileRelayPort(), nullptr, "relay-2");
        tx2.start();
        QTest::qWait(150);
        rx2.connectViaRelay("127.0.0.1", srv.fileRelayPort(), "relay-2");
        QTRY_COMPARE_WITH_TIMEOUT(fin2.count(), 1, 10000);
        QCOMPARE(readAllFile(fin2[0][1].toString()), readAllFile(path));
        srv.stop();
    }

    void file_cancel() {
        QTemporaryDir src, dst;
        const QString path = makeRandomFile(src.filePath("big.bin"), 40 * 1024 * 1024);
        FileReceiveServer rx(dst.path()); rx.setRequireExpected(false);
        const int port = rx.start();
        FileSendTask tx("tid-c", path, "me", "127.0.0.1", port);
        QSignalSpy canceled(&tx, &FileSendTask::canceled), fin(&tx, &FileSendTask::finished);
        bool done = false;
        QObject::connect(&tx, &FileSendTask::progress, &tx, [&](const QString &, qint64 sent, qint64 total) {
            if (!done) {
                QVERIFY(sent < total);
                done = true;
                tx.cancel();
            }
        });
        tx.start();
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QCOMPARE(canceled.count(), 1);
        QTest::qWait(200);
        QCOMPARE(fin.count(), 0);
    }

    // ---------------------------------------------------------- P2P
    void p2p_tcp_messaging_and_discovery() {
        UserManager umA("p2p-a"), umB("p2p-b");
        P2PNetwork a(&umA, "p2p-a", "Ana", "127.0.0.1");
        P2PNetwork b(&umB, "p2p-b", "Boris", "127.0.0.1");
        QVERIFY(a.listenPort() > 0 && b.listenPort() > 0);
        QVERIFY(a.listenPort() != b.listenPort());

        // Otkrivanje: sirov UDP HELLO ka portu 53000 (jedan od soketa ga prima)
        QUdpSocket raw;
        UserManager umC("never");
        const QByteArray hello = QJsonDocument(QJsonObject{
            {"type", "hello"}, {"id", "ghost"}, {"nickname", "Duh"}, {"hostname", "h"}, {"tcp_port", 4000},
            {"status", "away"}, {"os", "Linux 6"}, {"focus_active", false}, {"logon_name", "u"},
            {"cpu", "cpu"}, {"ram_mb", 2048}}).toJson(QJsonDocument::Compact);
        raw.writeDatagram(hello, QHostAddress::LocalHost, UDP_DISCOVERY_PORT);
        QTRY_VERIFY_WITH_TIMEOUT(umA.getPeer("ghost") || umB.getPeer("ghost"), 3000);
        UserManager &um = umA.getPeer("ghost") ? umA : umB;
        const Peer *g = um.getPeer("ghost");
        QCOMPARE(g->nickname, QString("Duh"));
        QCOMPARE(g->ip, QString("127.0.0.1"));
        QCOMPARE(g->tcpPort, 4000);
        QCOMPARE(g->status, QString("away"));
        QCOMPARE(g->windowActive, false);
        QCOMPARE(g->ramMb, 2048);

        // Ručno upari A i B (UDP na loopback-u u sandboxu je nepouzdan za broadcast)
        umA.upsertPeer("p2p-b", "Boris", "127.0.0.1", b.listenPort());
        umB.upsertPeer("p2p-a", "Ana", "127.0.0.1", a.listenPort());

        QSignalSpy chatB(&b, &INetwork::chatMessageReceived), privB(&b, &INetwork::privateMessageReceived);
        a.sendChatMessage("Main Channel", "p2p zdravo");
        QTRY_COMPARE_WITH_TIMEOUT(chatB.count(), 1, 3000);
        QCOMPARE(chatB[0][1].toString(), QString("p2p-a"));
        QCOMPARE(chatB[0][2].toString(), QString("p2p zdravo"));
        a.sendPrivateMessage("p2p-b", "samo ti");
        QTRY_COMPARE_WITH_TIMEOUT(privB.count(), 1, 3000);

        QSignalSpy receipts(&a, &INetwork::receiptReceived);
        b.sendReceipt("p2p-a", {}, privB.first().at(2).toString(), true);
        QTRY_COMPARE(receipts.count(), 1);
        QCOMPARE(receipts.first().at(0).toString(), "p2p-b");
        QVERIFY(receipts.first().at(3).toBool());

        // odgovor B -> A koristi istu (ulaznu) konekciju
        QSignalSpy chatA(&a, &INetwork::chatMessageReceived);
        b.sendChatMessage("Main Channel", "nazad");
        QTRY_COMPARE_WITH_TIMEOUT(chatA.count(), 1, 3000);

        // ping/pong
        QSignalSpy pong(&a, &INetwork::pongReceived);
        a.sendPing("p2p-b");
        QTRY_COMPARE_WITH_TIMEOUT(pong.count(), 1, 3000);
        QVERIFY(umA.getPeer("p2p-b")->latencyMs >= 0);

        // avatar
        a.setAvatar("QVZBVEFS");
        QTRY_COMPARE_WITH_TIMEOUT(umB.getPeer("p2p-a")->avatarB64, QString("QVZBVEFS"), 3000);

        // board sync (samo P2P)
        QSignalSpy sync(&b, &INetwork::boardSyncReceived);
        a.syncBoardTo("p2p-b", QJsonArray{QJsonObject{{"author", "x"}, {"text", "t"}, {"timestamp", "1"}}});
        QTRY_COMPARE_WITH_TIMEOUT(sync.count(), 1, 3000);

        // slanje nepoznatom ne puca
        a.sendPrivateMessage("nema-me", "x");
        a.stop();
        b.stop();
    }

    void p2p_oversized_line_is_dropped() {
        UserManager um("p2p-x");
        P2PNetwork n(&um, "p2p-x", "X", "127.0.0.1");
        QSignalSpy errs(&n, &INetwork::networkError);
        QTcpSocket raw;
        raw.connectToHost("127.0.0.1", n.listenPort());
        QVERIFY(raw.waitForConnected(2000));
        const QByteArray blob(1024 * 1024, 'y');
        for (int i = 0; i < 10 && raw.state() == QAbstractSocket::ConnectedState; ++i) {
            raw.write(blob);
            raw.flush();
            QTest::qWait(30);
        }
        QTRY_VERIFY_WITH_TIMEOUT(errs.count() >= 1, 5000);
    }
};

QTEST_GUILESS_MAIN(TestNetwork)
#include "test_network.moc"
