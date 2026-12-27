// Pozivi: tok poziva i stvaran prenos zvuka (ton umesto mikrofona).
#include "net_helpers.h"
#include "core/CallManager.h"

using State = CallManager::State;

struct Caller : Peer2 {
    CallManager calls;
    explicit Caller(const QString &name) : Peer2(name), calls(&net) {}
};

class TestCalls : public QObject {
    Q_OBJECT
    static void join(Peer2 &a, Peer2 &b) {
        a.net.connectToAddress("127.0.0.1", b.net.listenPort());
        QTRY_VERIFY(a.um.getPeer(b.id()) && b.um.getPeer(a.id()));
    }
private slots:
    void initTestCase() {
        QVERIFY(CallMedia::available());
        CallMedia::testTone = true;
    }

    void audio_goes_both_ways() {
        Caller ana("ana"), boki("boki");
        join(ana, boki);
        QVERIFY(ana.um.getPeer(boki.id())->canCall);
        QVERIFY(ana.calls.call(boki.id()));
        QTRY_COMPARE(boki.calls.state(), State::Incoming);
        QTRY_VERIFY(ana.calls.isRinging());
        QVERIFY(!boki.calls.media());      // pre prihvatanja nema ni veze ni mikrofona
        boki.calls.accept();
        QTRY_COMPARE_WITH_TIMEOUT(ana.calls.state(), State::Active, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(boki.calls.state(), State::Active, 15000);
        for (Caller *c : {&ana, &boki})
            QTRY_VERIFY_WITH_TIMEOUT(qAbs(c->calls.media()->stats().toneHz - 440) < 15, 15000);
        QSignalSpy ended(&boki.calls, &CallManager::ended);
        ana.calls.hangUp();
        QCOMPARE(ana.calls.state(), State::Idle);
        QTRY_COMPARE(ended.size(), 1);
        QCOMPARE(ended[0][2].toBool(), false);
        QCOMPARE(boki.calls.state(), State::Idle);
    }

    void works_through_server_tunnel() {
        TestServer server;
        QVERIFY(server.start());
        Client ana("ana", server.address), boki("boki", server.address);
        ana.net.start();
        QTRY_VERIFY(server.clientCount() == 1);
        boki.net.start();
        QTRY_VERIFY(ana.um.getPeer(boki.id()) && boki.um.getPeer(ana.id()));
        QVERIFY(ana.um.getPeer(boki.id())->canCall);
        QVERIFY(boki.um.getPeer(ana.id())->canCall);
        CallManager a(&ana.net), b(&boki.net);
        QVERIFY(a.call(boki.id()));
        QTRY_COMPARE_WITH_TIMEOUT(b.state(), State::Incoming, 10000);
        b.accept();
        QTRY_COMPARE_WITH_TIMEOUT(a.state(), State::Active, 15000);
    }

    void decline_busy_timeout_and_blocked() {
        Caller ana("ana"), boki("boki"), ceca("ceca");
        join(ana, boki);
        join(ceca, boki);
        QSignalSpy anaEnd(&ana.calls, &CallManager::ended), cecaEnd(&ceca.calls, &CallManager::ended), bokiEnd(&boki.calls, &CallManager::ended);
        QVERIFY(ana.calls.call(boki.id()));
        QVERIFY(!ana.calls.call(boki.id()));               // jedan poziv u isto vreme
        QTRY_COMPARE(boki.calls.state(), State::Incoming);
        QVERIFY(ceca.calls.call(boki.id()));
        QTRY_COMPARE(cecaEnd.size(), 1);
        QVERIFY(cecaEnd[0][1].toString().contains("zauzet"));
        QCOMPARE(boki.calls.peerId(), ana.id());
        boki.calls.hangUp();
        QTRY_COMPARE(anaEnd.size(), 1);
        QVERIFY(anaEnd[0][1].toString().contains("odbijen"));
        QCOMPARE(bokiEnd.last()[2].toBool(), false);

        ana.calls.setRingTimeout(300);
        QVERIFY(ana.calls.call(boki.id()));
        QTRY_COMPARE(anaEnd.size(), 2);
        QTRY_COMPARE(bokiEnd.size(), 2);
        QCOMPARE(bokiEnd.last()[2].toBool(), true);        // propušten

        boki.calls.isAllowedFn = [](const QString &) { return false; };
        QVERIFY(ana.calls.call(boki.id()));
        QTRY_COMPARE(anaEnd.size(), 3);
        QCOMPARE(boki.calls.state(), State::Idle);
        QCOMPARE(bokiEnd.size(), 2);
    }

    void only_participant_controls_call() {
        Caller ana("ana"), boki("boki"), ceca("ceca");
        join(ana, boki);
        join(ceca, boki);
        QString callId;
        connect(&boki.net, &INetwork::callMessageReceived, this, [&](const QString &, const QJsonObject &m) { callId = m["call_id"].toString(); });
        QVERIFY(ana.calls.call(boki.id()));
        QTRY_COMPARE(boki.calls.state(), State::Incoming);
        ceca.net.sendCallMessage(boki.id(), {{"type", MSG_CALL_END}, {"call_id", callId}, {"reason", "hangup"}});
        QTest::qWait(200);
        QCOMPARE(boki.calls.state(), State::Incoming);
        disconnect(&boki.net, nullptr, this, nullptr);
    }

    void crossed_calls_become_one() {
        Caller ana("ana"), boki("boki");
        join(ana, boki);
        QVERIFY(ana.calls.call(boki.id()));
        QVERIFY(boki.calls.call(ana.id()));
        QTRY_COMPARE_WITH_TIMEOUT(ana.calls.state(), State::Active, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(boki.calls.state(), State::Active, 15000);
    }

    void bad_descriptions_are_refused() {
        Caller ana("ana"), boki("boki");
        join(ana, boki);
        for (const QString &sdp : {QString(), QString("v=0\r\nbesmislica"), QString(100 * 1024, 'x')}) {
            ana.net.sendCallMessage(boki.id(), {{"type", MSG_CALL_OFFER}, {"call_id", "x1"}, {"sdp", sdp}});
            QTRY_COMPARE(boki.calls.state(), State::Incoming);
            boki.calls.accept();
            QCOMPARE(boki.calls.state(), State::Idle);
        }
    }
};
QTEST_GUILESS_MAIN(TestCalls)
#include "test_calls.moc"
