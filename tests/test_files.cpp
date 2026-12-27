#include "net_helpers.h"

#include <QBuffer>
#include <QImage>
#include <QRandomGenerator>

static QString makeFile(const QString &path, qint64 size) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    QByteArray block(65536, 0);
    for (qint64 left = size; left > 0; left -= block.size()) {
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(block.data()), block.size() / 4);
        f.write(block.constData(), qMin<qint64>(left, block.size()));
    }
    return path;
}
static QByteArray content(const QString &p) {
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("?");
}

// Primalac sa serverom za fajlove; pošiljalac je "Ana".
struct Receiver {
    QTemporaryDir dir;
    FileReceiver rx{dir.path()};
    TlsServer server{who("Bora")};
    QSignalSpy fin{&rx, &FileReceiver::finished}, failed{&rx, &FileReceiver::transferFailed}, error{&rx, &FileReceiver::error};
    Receiver() {
        QObject::connect(&server, &TlsServer::ready, &rx, [this](QSslSocket *s, const QString &id) { rx.accept(s, id); });
        server.listen(QHostAddress::LocalHost);
    }
    QStringList files() const { return QDir(dir.path()).entryList(QDir::Files | QDir::Hidden); }
    QSslSocket *stream(const QString &name = "Ana") { return new Raw2(name, server.serverPort()); }
    struct Raw2 : QSslSocket {
        Raw2(const QString &name, int port) {
            useIdentity(this, who(name), {PROTO_FILE}, idOf("Bora"));
            connectToHostEncrypted("127.0.0.1", quint16(port));
        }
    };
};

class TestFiles : public QObject {
    Q_OBJECT

    static void sendHeader(Raw &raw, const QByteArray &header) {
        const char len[4] = {0, 0, 0, char(header.size())};
        raw.write(len, 4);
        raw.write(header);
    }

private slots:
    void direct_transfer() {
        QTemporaryDir src;
        const QString path = makeFile(src.filePath("slika ćirilica.bin"), 3 * 1024 * 1024 + 123);
        Receiver r;
        r.rx.expect("t", idOf("Ana"));
        QSignalSpy started(&r.rx, &FileReceiver::transferStarted), prog(&r.rx, &FileReceiver::progress);
        FileSendTask tx("t", path, r.stream());
        QSignalSpy done(&tx, &FileSendTask::finished), sent(&tx, &FileSendTask::progress);
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QCOMPARE(r.fin.count(), 1);
        QCOMPARE(started[0][1].toString(), QString("slika ćirilica.bin"));
        QCOMPARE(content(r.fin[0][1].toString()), content(path));
        QVERIFY(prog.count() > 3 && sent.count() > 3);
        QCOMPARE(sent.last()[1].toLongLong(), sent.last()[2].toLongLong());
    }

    void only_accepted_and_from_same_device() {
        QTemporaryDir src;
        const QString path = makeFile(src.filePath("a.bin"), 4096);
        Receiver r;
        const auto attempt = [&](const QString &tid, const QString &from) {
            FileSendTask tx(tid, path, r.stream(from));
            QSignalSpy done(&tx, &FileSendTask::finished), err(&tx, &FileSendTask::error);
            tx.start();
            return QTest::qWaitFor([&] { return done.count() + err.count() > 0; }, 5000) && done.count() == 1;
        };
        QVERIFY(!attempt("nepoznat", "Ana"));
        r.rx.expect("t", idOf("Ana"));
        QVERIFY(!attempt("t", "Eva"));        // zna broj transfera, ali nema Anin ključ
        QVERIFY(r.files().isEmpty());
        QVERIFY(attempt("t", "Ana"));         // tuđi pokušaj nije potrošio dozvolu
        QVERIFY(!attempt("t", "Ana"));        // važi samo jednom
        QCOMPARE(r.files(), QStringList{"a.bin"});
    }

    void must_match_offer_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<qint64>("offered");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("saved");
        const auto image = int(FileReceiver::Kind::Image), voice = int(FileReceiver::Kind::Voice);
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
        QTest::newRow("običan fajl") << wav << qint64(wav.size()) << int(FileReceiver::Kind::File) << "x.exe";
        QTest::newRow("prazan fajl") << QByteArray() << qint64(0) << int(FileReceiver::Kind::File) << "x.exe";
    }
    void must_match_offer() {
        QFETCH(QByteArray, body);
        QFETCH(qint64, offered);
        QFETCH(int, kind);
        QFETCH(QString, saved);
        QTemporaryDir src;
        QFile f(src.filePath("x.exe"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(body);
        f.close();
        Receiver r;
        r.rx.expect("t", idOf("Ana"), offered, FileReceiver::Kind(kind));
        FileSendTask tx("t", f.fileName(), r.stream());
        QSignalSpy done(&tx, &FileSendTask::finished), err(&tx, &FileSendTask::error);
        tx.start();
        QTRY_COMPARE(done.count() + err.count(), 1);
        QCOMPARE(done.count(), saved.isEmpty() ? 0 : 1);   // pošiljalac zna pravi ishod
        QCOMPARE(r.files(), saved.isEmpty() ? QStringList() : QStringList{saved});
    }

    void interrupted_and_name_conflict() {
        const QByteArray header = R"({"transfer_id":"p","filename":"test.txt","size":6})";
        {
            Receiver r;
            QSignalSpy progress(&r.rx, &FileReceiver::progress);
            r.rx.expect("p", idOf("Ana"));
            Raw peer("Ana", r.server.serverPort(), PROTO_FILE);
            sendHeader(peer, header);
            peer.write("abc");
            QTRY_COMPARE(progress.count(), 1);
            QVERIFY(!QFile::exists(r.dir.filePath("test.txt")));
            peer.disconnectFromHost();
            QTRY_COMPARE(r.failed.count(), 1);
            QCOMPARE(r.fin.count(), 0);
            QVERIFY(r.files().isEmpty());
        }
        Receiver r;
        QSignalSpy progress(&r.rx, &FileReceiver::progress);
        r.rx.expect("p", idOf("Ana"));
        Raw peer("Ana", r.server.serverPort(), PROTO_FILE);
        sendHeader(peer, header);
        peer.write("abc");
        QTRY_COMPARE(progress.count(), 1);
        QFile other(r.dir.filePath("test.txt"));   // isto ime se pojavi tokom prenosa
        QVERIFY(other.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        other.write("original");
        other.close();
        peer.write("def");
        QTRY_COMPARE(r.fin.count(), 1);
        QCOMPARE(content(other.fileName()), QByteArray("original"));
        QCOMPARE(content(r.dir.filePath("test (1).txt")), QByteArray("abcdef"));
        QTRY_COMPARE(peer.got, QByteArray("{\"ok\":true}\n"));
    }

    void hostile_headers() {
        Receiver r;
        r.rx.expect("x", idOf("Ana"));
        const int port = r.server.serverPort();
        Raw huge("Ana", port, PROTO_FILE);
        huge.write("\x7f\xff\xff\xff", 4);
        QTRY_COMPARE(r.error.count(), 1);
        Raw partial("Ana", port, PROTO_FILE);
        sendHeader(partial, R"({"transfer_id":"x"})");
        QTRY_COMPARE(r.error.count(), 2);
        Raw junk("Ana", port, PROTO_FILE);
        sendHeader(junk, "not json at all");
        QTRY_COMPARE(r.error.count(), 3);
        Raw path("Ana", port, PROTO_FILE);
        sendHeader(path, R"({"transfer_id":"x","filename":"../../evil.txt","size":3})");
        path.write("abc");
        QTRY_COMPARE(r.fin.count(), 1);
        QCOMPARE(r.files(), QStringList{"evil.txt"});
    }

    void cancel_and_pause() {
        QTemporaryDir src;
        const QString path = makeFile(src.filePath("big.bin"), 20 * 1024 * 1024);
        Receiver r;
        r.rx.expect("c", idOf("Ana"));
        FileSendTask tx("c", path, r.stream());
        QSignalSpy canceled(&tx, &FileSendTask::canceled), done(&tx, &FileSendTask::finished), err(&tx, &FileSendTask::error);
        qint64 most = 0;
        connect(&tx, &FileSendTask::progress, &tx, [&](const QString &, qint64 sent, qint64 total) {
            most = qMax(most, sent);
            if (most > total / 4) tx.pause();
        });
        tx.start();
        QTRY_VERIFY(most > 5 * 1024 * 1024);
        QTest::qWait(300);
        QVERIFY(most < 20 * 1024 * 1024 && done.count() == 0);
        tx.cancel();
        QCOMPARE(canceled.count(), 1);
        QTRY_COMPARE(r.failed.count(), 1);
        QCOMPARE(done.count() + err.count(), 0);
        QVERIFY(r.files().isEmpty());
    }

    void unavailable_recipient_is_reported() {
        FileSendTask tx("t", QCoreApplication::applicationFilePath(), nullptr);
        QSignalSpy err(&tx, &FileSendTask::error);
        tx.start();
        QTRY_COMPARE(err.count(), 1);
    }

    void through_network_data() {
        QTest::addColumn<bool>("server");
        QTest::newRow("bez servera") << false;
        QTest::newRow("tunel") << true;
    }
    void through_network() {
        QFETCH(bool, server);
        QTemporaryDir src, dst;
        const QString path = makeFile(src.filePath("f.bin"), 2 * 1024 * 1024 + 7);
        TestServer srv;
        QVERIFY(srv.start());
        Client ca("Ana", srv.address), cb("Bora", srv.address);
        Peer2 pa("Ana"), pb("Bora");
        PeerNetwork *a = server ? static_cast<PeerNetwork *>(&ca.net) : &pa.net;
        PeerNetwork *b = server ? static_cast<PeerNetwork *>(&cb.net) : &pb.net;
        if (server) { ca.net.start(); cb.net.start(); }
        else pa.net.connectToAddress("127.0.0.1", pb.net.listenPort());
        UserManager &um = server ? ca.um : pa.um;
        QTRY_VERIFY(um.getPeer(idOf("Bora")));
        FileReceiver rx(dst.path());
        connect(b, &INetwork::fileStreamReceived, &rx, &FileReceiver::accept);
        rx.expect("t", idOf("Ana"), QFileInfo(path).size());
        FileSendTask tx("t", path, a->openFileStream(idOf("Bora")));
        QSignalSpy done(&tx, &FileSendTask::finished), err(&tx, &FileSendTask::error);
        tx.start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count() + err.count(), 1, 10000);
        QCOMPARE(err.count(), 0);
        QCOMPARE(content(dst.filePath("f.bin")), content(path));
    }
};

QTEST_GUILESS_MAIN(TestFiles)
#include "test_files.moc"
