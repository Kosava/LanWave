// Probni audio poziv: telefon otvara https stranicu u Chrome-u, a računar koristi libdatachannel + Opus.
// Meri gubitak paketa, prekide i kašnjenje, da se odluči da li je ova tehnologija dobra za LanWave 3.0.
#include "../../src/core/Identity.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaDevices>
#include <QNetworkInterface>
#include <QPointer>
#include <QRandomGenerator>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTimer>
#include <atomic>
#include <cmath>
#include <csignal>
#include <map>
#include <mutex>
#include <opus.h>
#include <rtc/rtc.hpp>
#ifdef HAVE_APM
#include <modules/audio_processing/include/audio_processing.h>
#endif

static constexpr int Rate = 48000, Frame = 960, FrameBytes = Frame * 2;   // 20 ms, mono, 16 bita
static constexpr int MediaPorts[] = {53021, 53029};
static std::atomic<bool> g_stop{false};
static int g_drop = 0;   // procenat paketa koji se namerno odbacuje, samo za proveru

static bool dropped() { return g_drop > 0 && int(QRandomGenerator::global()->bounded(100)) < g_drop; }

static void say(const QString &s) {
    std::printf("%s\n", s.toUtf8().constData());
    std::fflush(stdout);
}

// ------------------------------------------------------------------ uklanjanje eha
class Echo {
public:
#ifdef HAVE_APM
    Echo() : m_apm(webrtc::AudioProcessingBuilder().Create()) {
        webrtc::AudioProcessing::Config c;
        c.echo_canceller.enabled = true;
        c.high_pass_filter.enabled = true;
        c.noise_suppression.enabled = true;
        c.gain_controller1.enabled = true;
        c.gain_controller1.mode = webrtc::AudioProcessing::Config::GainController1::kAdaptiveDigital;
        m_apm->ApplyConfig(c);
    }
    void played(int16_t *pcm) {
        const webrtc::StreamConfig cfg(Rate, 1);
        for (int i = 0; i < Frame; i += Rate / 100) m_apm->ProcessReverseStream(pcm + i, cfg, cfg, pcm + i);
    }
    void recorded(int16_t *pcm, int delayMs) {
        const webrtc::StreamConfig cfg(Rate, 1);
        for (int i = 0; i < Frame; i += Rate / 100) {
            m_apm->set_stream_delay_ms(delayMs);
            m_apm->ProcessStream(pcm + i, cfg, cfg, pcm + i);
        }
    }
private:
    rtc::scoped_refptr<webrtc::AudioProcessing> m_apm;
#else
    void played(int16_t *) {}
    void recorded(int16_t *, int) {}
#endif
};

// ------------------------------------------------------------------ prijem: redosled, gubitak, rezerva
class JitterBuffer {
public:
    struct Stats { quint64 received = 0, late = 0, lost = 0, gaps = 0, frames = 0; int depth = 0, target = 0; };
    JitterBuffer() { int e; m_dec = opus_decoder_create(Rate, 1, &e); }
    ~JitterBuffer() { opus_decoder_destroy(m_dec); }
    JitterBuffer(const JitterBuffer &) = delete;
    JitterBuffer &operator=(const JitterBuffer &) = delete;

    void push(quint16 seq16, QByteArray payload) {
        std::lock_guard lock(m_mutex);
        const qint64 seq = m_last < 0 ? 65536 + seq16 : m_last + qint16(seq16 - quint16(m_last));
        m_last = qMax(m_last, seq);
        ++m_stats.received;
        if (m_playing && seq < m_next) { ++m_stats.late; return; }
        m_packets[seq] = std::move(payload);
    }
    // Uvek popuni 20 ms; vraća false kad nema šta da se čuje.
    bool pull(int16_t *pcm) {
        std::lock_guard lock(m_mutex);
        if (!m_playing) {
            if (int(m_packets.size()) < m_target) { std::fill_n(pcm, Frame, int16_t(0)); return false; }
            m_playing = true;
            m_next = m_packets.begin()->first;
            m_missing = 0;
        }
        ++m_stats.frames;
        // stalni višak znači nepotrebno kašnjenje: preskoči jedan paket
        if (int(m_packets.size()) > m_target + 4) { m_packets.erase(m_packets.begin()); m_next = m_packets.begin()->first; }
        const auto it = m_packets.find(m_next);
        if (it != m_packets.end()) {
            decode(it->second, pcm, 0);
            m_packets.erase(it);
            m_missing = 0;
            if (++m_calm > 1500 && m_target > MinTarget) { --m_target; m_calm = 0; }   // 30 s bez prekida
        } else if (const auto next = m_packets.find(m_next + 1); next != m_packets.end()) {
            decode(next->second, pcm, 1);   // rezervna kopija prethodnog paketa (FEC)
            ++m_stats.lost;
        } else {
            decode({}, pcm, 0);             // nadomesti rupu
            m_calm = 0;
            if (m_packets.empty()) {
                if (++m_missing == 1) { ++m_stats.gaps; m_target = qMin(m_target + 1, 12); }
                if (m_missing >= 5) { m_playing = false; return false; }
                return true;                // paket kasni, ali još nije izgubljen: ne pomeraj redosled
            }
            ++m_stats.lost;
        }
        ++m_next;
        return true;
    }
    Stats stats() {
        std::lock_guard lock(m_mutex);
        Stats s = m_stats;
        s.depth = int(m_packets.size());
        s.target = m_target;
        return s;
    }

private:
    void decode(const QByteArray &p, int16_t *pcm, int fec) {
        const int n = opus_decode(m_dec, p.isEmpty() ? nullptr : reinterpret_cast<const unsigned char *>(p.constData()),
                                  int(p.size()), pcm, Frame, fec);
        if (n < Frame) std::fill(pcm + qMax(0, n), pcm + Frame, int16_t(0));
    }
    static constexpr int MinTarget = 2;
    std::mutex m_mutex;
    OpusDecoder *m_dec;
    std::map<qint64, QByteArray> m_packets;
    qint64 m_last = -1, m_next = 0;
    int m_target = 3, m_missing = 0, m_calm = 0;
    bool m_playing = false;
    Stats m_stats;
};

// Zvučnik traži podatke odavde.
class Speaker : public QIODevice {
public:
    Speaker(JitterBuffer &jb, Echo &echo) : m_jb(jb), m_echo(echo) { open(QIODevice::ReadOnly); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 4 * FrameBytes + QIODevice::bytesAvailable(); }
protected:
    qint64 readData(char *data, qint64 max) override {
        qint64 done = 0;
        while (done < max) {
            if (m_rest.isEmpty()) {
                int16_t pcm[Frame];
                m_jb.pull(pcm);
                m_echo.played(pcm);
                m_rest = QByteArray(reinterpret_cast<const char *>(pcm), FrameBytes);
            }
            const qint64 n = qMin<qint64>(max - done, m_rest.size());
            memcpy(data + done, m_rest.constData(), size_t(n));
            m_rest.remove(0, n);
            done += n;
        }
        return done;
    }
    qint64 writeData(const char *, qint64) override { return -1; }
private:
    JitterBuffer &m_jb;
    Echo &m_echo;
    QByteArray m_rest;
};

// ------------------------------------------------------------------ poziv
class Call : public QObject {
    Q_OBJECT
public:
    Call(bool tone, QObject *parent) : QObject(parent), m_tone(tone) {
        int e;
        m_enc = opus_encoder_create(Rate, 1, OPUS_APPLICATION_VOIP, &e);
        opus_encoder_ctl(m_enc, OPUS_SET_BITRATE(32000));
        opus_encoder_ctl(m_enc, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(m_enc, OPUS_SET_PACKET_LOSS_PERC(5));

        rtc::Configuration cfg;   // bez STUN/TURN: samo lokalna mreža
        cfg.portRangeBegin = MediaPorts[0];
        cfg.portRangeEnd = MediaPorts[1];
        m_pc = std::make_shared<rtc::PeerConnection>(cfg);
        m_pc->onStateChange([this](rtc::PeerConnection::State s) {
            QMetaObject::invokeMethod(this, [this, s] { onState(s); }, Qt::QueuedConnection);
        });
        m_pc->onGatheringStateChange([this](rtc::PeerConnection::GatheringState s) {
            if (s == rtc::PeerConnection::GatheringState::Complete)
                QMetaObject::invokeMethod(this, [this] { emit offerReady(describe()); }, Qt::QueuedConnection);
        });
        const rtc::SSRC ssrc = QRandomGenerator::global()->generate();
        rtc::Description::Audio media("audio", rtc::Description::Direction::SendRecv);
        media.addOpusCodec(111);
        media.addSSRC(ssrc, "lanwave", "lanwave", "audio");
        m_track = m_pc->addTrack(media);
        m_rtp = std::make_shared<rtc::RtpPacketizationConfig>(ssrc, "lanwave", 111, Rate);
        auto packetizer = std::make_shared<rtc::OpusRtpPacketizer>(m_rtp);
        packetizer->addToChain(std::make_shared<rtc::RtcpSrReporter>(m_rtp));
        packetizer->addToChain(std::make_shared<rtc::RtcpReceivingSession>());
        m_track->setMediaHandler(packetizer);
        m_track->onMessage([this](rtc::binary b) { onRtp(b); }, nullptr);
        m_stats = m_pc->createDataChannel("stats");
        m_stats->onMessage(nullptr, [this](std::string s) {
            const auto o = QJsonDocument::fromJson(QByteArray::fromStdString(s)).object();
            QMetaObject::invokeMethod(this, [this, o] { m_phone = o; }, Qt::QueuedConnection);
        });
        m_pc->setLocalDescription();
        connect(&m_second, &QTimer::timeout, this, &Call::report);
    }
    ~Call() override {
        m_pc->resetCallbacks();
        m_track->resetCallbacks();
        m_stats->resetCallbacks();
        m_pc->close();
        if (m_source) m_source->stop();
        if (m_sink) m_sink->stop();
        opus_encoder_destroy(m_enc);
    }
    void answer(const QJsonObject &o) {
        m_pc->setRemoteDescription(rtc::Description(o["sdp"].toString().toStdString(), o["type"].toString().toStdString()));
    }
    QString summary() {
        const auto s = m_jb.stats();
        const double all = double(s.received + s.lost);
        return QStringLiteral("\n--- Rezultat (%1 s) ---\nTelefon -> računar: primljeno %2, izgubljeno %3 (%4%), prekida %5, rezerva %6 ms\n"
                              "Računar -> telefon: primljeno %7, izgubljeno %8, popunjeno %9% zvuka, rezerva %10 ms\nKašnjenje mreže (tamo i nazad): prosek %11 ms, najviše %12 ms")
            .arg(m_seconds).arg(s.received).arg(s.lost).arg(all > 0 ? 100.0 * double(s.lost) / all : 0, 0, 'f', 2).arg(s.gaps).arg(s.target * 20)
            .arg(m_phone["received"].toInt()).arg(m_phone["lost"].toInt())
            .arg(m_phone["total"].toDouble() > 0 ? 100 * m_phone["concealed"].toDouble() / m_phone["total"].toDouble() : 0, 0, 'f', 2)
            .arg(m_phone["buffer"].toInt()).arg(m_rttCount ? m_rttSum / m_rttCount : -1).arg(m_rttMax);
    }
    double heardTone = 0;   // frekvencija primljenog tona, samo u probi bez zvučne kartice

signals:
    void offerReady(const QJsonObject &sdp);
    void ended();

private:
    QJsonObject describe() const {
        const auto d = m_pc->localDescription();
        return {{"type", QString::fromStdString(d->typeString())}, {"sdp", QString::fromStdString(std::string(*d))}};
    }
    void onRtp(const rtc::binary &b) {
        if (b.size() < sizeof(rtc::RtpHeader) || rtc::IsRtcp(b)) return;
        const auto *h = reinterpret_cast<const rtc::RtpHeader *>(b.data());
        size_t head = h->getSize();
        if (h->extension()) {
            if (b.size() < head + 4) return;
            head += h->getExtensionHeaderSize();
        }
        if (dropped()) return;
        const size_t pad = h->padding() ? size_t(b.back()) : 0;
        if (h->payloadType() != 111 || b.size() <= head + pad) return;
        m_jb.push(h->seqNumber(), QByteArray(reinterpret_cast<const char *>(b.data()) + head, qsizetype(b.size() - head - pad)));
    }
    void onState(rtc::PeerConnection::State s) {
        using State = rtc::PeerConnection::State;
        if (s == State::Connected && !m_started) { m_started = true; startAudio(); m_second.start(1000); say("Veza je uspostavljena."); }
        if (s == State::Disconnected) say("Veza je slaba…");
        if (s == State::Failed || s == State::Closed) emit ended();
    }
    void startAudio() {
        m_clock.start();
        if (m_tone) {
            connect(&m_toneTimer, &QTimer::timeout, this, &Call::toneTick);
            m_toneTimer.setTimerType(Qt::PreciseTimer);
            m_toneTimer.start(5);
            return;
        }
        QAudioFormat f;
        f.setSampleRate(Rate);
        f.setChannelCount(1);
        f.setSampleFormat(QAudioFormat::Int16);
        const auto in = QMediaDevices::defaultAudioInput(), out = QMediaDevices::defaultAudioOutput();
        say(QStringLiteral("Mikrofon: %1\nZvučnik: %2").arg(in.isNull() ? "NEMA" : in.description(), out.isNull() ? "NEMA" : out.description()));
        m_speaker = std::make_unique<Speaker>(m_jb, m_echo);
        m_sink = std::make_unique<QAudioSink>(out, f);
        m_sink->setBufferSize(3 * FrameBytes);
        m_sink->start(m_speaker.get());
        m_source = std::make_unique<QAudioSource>(in, f);
        m_source->setBufferSize(4 * FrameBytes);
        QIODevice *dev = m_source->start();
        if (!dev) { say("Mikrofon ne može da se otvori."); return; }
        connect(dev, &QIODevice::readyRead, this, [this, dev] {
            m_mic += dev->readAll();
            while (m_mic.size() >= FrameBytes) {
                int16_t pcm[Frame];
                memcpy(pcm, m_mic.constData(), FrameBytes);
                m_mic.remove(0, FrameBytes);
                m_echo.recorded(pcm, 60);
                sendFrame(pcm);
            }
        });
    }
    void sendFrame(const int16_t *pcm) {
        unsigned char out[1500];
        const int n = opus_encode(m_enc, pcm, Frame, out, sizeof(out));
        m_time += Frame;
        for (int i = 0; i < Frame; i += 8) m_level = qMax(m_level, std::abs(int(pcm[i])));
        if (n > 0 && m_track->isOpen()) m_track->sendFrame(reinterpret_cast<const rtc::byte *>(out), size_t(n), rtc::FrameInfo(m_time));
    }
    void toneTick() {   // bez zvučne kartice: šalje 440 Hz i meri šta je stiglo
        while (m_toneFrames * 20 < m_clock.elapsed()) {
            int16_t pcm[Frame];
            for (int i = 0; i < Frame; ++i) pcm[i] = int16_t(8000 * std::sin(2 * M_PI * 440 * double(m_toneFrames * Frame + i) / Rate));
            ++m_toneFrames;
            sendFrame(pcm);
            if (!m_jb.pull(pcm)) continue;
            for (int i = 1; i < Frame; ++i) m_crossings += (pcm[i - 1] < 0) != (pcm[i] < 0);
            if (++m_heard == 100) { heardTone = m_crossings / 2.0 / 2.0; m_heard = m_crossings = 0; }
        }
    }
    void report() {
        ++m_seconds;
        const auto s = m_jb.stats();
        const int rtt = m_phone["rtt"].toInt(-1);
        if (rtt >= 0) { m_rttSum += rtt; ++m_rttCount; m_rttMax = qMax(m_rttMax, rtt); }
        say(QStringLiteral("%1 s | sa telefona: %2 paketa, izgubljeno %3, prekida %4, rezerva %5 ms | ka telefonu: izgubljeno %6 | mreža %7 ms | mikrofon %8%")
                .arg(m_seconds, 3).arg(s.received).arg(s.lost).arg(s.gaps).arg(s.depth * 20).arg(m_phone["lost"].toInt()).arg(rtt)
                .arg(m_level * 100 / 32768));
        m_level = 0;
    }

    bool m_tone, m_started = false;
    std::shared_ptr<rtc::PeerConnection> m_pc;
    std::shared_ptr<rtc::Track> m_track;
    std::shared_ptr<rtc::DataChannel> m_stats;
    std::shared_ptr<rtc::RtpPacketizationConfig> m_rtp;
    OpusEncoder *m_enc;
    JitterBuffer m_jb;
    Echo m_echo;
    std::unique_ptr<Speaker> m_speaker;
    std::unique_ptr<QAudioSink> m_sink;
    std::unique_ptr<QAudioSource> m_source;
    QByteArray m_mic;
    QTimer m_second, m_toneTimer;
    QElapsedTimer m_clock;
    QJsonObject m_phone;
    uint32_t m_time = 0;
    qint64 m_toneFrames = 0;
    int m_seconds = 0, m_level = 0, m_heard = 0, m_crossings = 0, m_rttSum = 0, m_rttCount = 0, m_rttMax = -1;
};

// ------------------------------------------------------------------ stranica i dogovor o pozivu
class Web : public QTcpServer {
    Q_OBJECT
public:
    Web(const QString &code, const bc::Identity *me, bool tone, QObject *parent)
        : QTcpServer(parent), m_code(code), m_me(me), m_tone(tone) {}
    Call *call() const { return m_call; }
    void finish() {
        if (!m_call) return;
        say(m_call->summary());
        if (m_tone) say(QStringLiteral("Primljeni ton: %1 Hz").arg(m_call->heardTone));
        m_call->deleteLater();
        m_call = nullptr;
    }

protected:
    void incomingConnection(qintptr d) override {
        QTcpSocket *s;
        if (m_me) {
            auto *t = new QSslSocket(this);
            t->setSocketDescriptor(d);
            auto c = QSslConfiguration::defaultConfiguration();
            c.setLocalCertificate(m_me->certificate());
            c.setPrivateKey(m_me->key());
            c.setPeerVerifyMode(QSslSocket::VerifyNone);
            t->setSslConfiguration(c);
            t->startServerEncryption();
            s = t;
        } else {
            s = new QTcpSocket(this);
            s->setSocketDescriptor(d);
        }
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        QTimer::singleShot(30000, s, [s] { s->abort(); });
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onData(s); });
    }

private:
    void onData(QTcpSocket *s) {
        QByteArray buf = s->property("buf").toByteArray() + s->readAll();
        s->setProperty("buf", buf);
        if (buf.size() > 256 * 1024) { s->abort(); return; }
        const int end = buf.indexOf("\r\n\r\n");
        if (end < 0) return;
        qsizetype length = 0;
        for (const QByteArray &l : buf.left(end).split('\n'))
            if (l.toLower().startsWith("content-length:")) length = l.mid(15).trimmed().toLongLong();
        if (length < 0 || buf.size() < end + 4 + length) return;
        const QList<QByteArray> first = buf.left(buf.indexOf('\r')).split(' ');
        const QByteArray body = buf.mid(end + 4, length);
        s->setProperty("buf", QByteArray());
        const QString path = QString::fromLatin1(first.value(1)).section('?', 0, 0);
        const QString root = '/' + m_code;
        if (first.value(0) == "GET" && (path == root || path == root + '/')) {
            QFile f(":/page.html");
            if (!f.open(QIODevice::ReadOnly)) { reply(s, 500, "text/plain", "Nema stranice"); return; }
            reply(s, 200, "text/html; charset=utf-8", f.readAll());
        } else if (first.value(0) == "POST" && path == root + "/offer") {
            finish();
            m_call = new Call(m_tone, this);
            connect(m_call, &Call::ended, this, &Web::finish);
            say("\nTelefon poziva…");
            QPointer<QTcpSocket> sock(s);
            connect(m_call, &Call::offerReady, s, [this, sock](const QJsonObject &o) {
                if (sock) reply(sock, 200, "application/json", QJsonDocument(o).toJson(QJsonDocument::Compact));
            });
        } else if (first.value(0) == "POST" && path == root + "/answer" && m_call) {
            try {
                m_call->answer(QJsonDocument::fromJson(body).object());
                reply(s, 200, "text/plain", "ok");
            } catch (const std::exception &e) {
                reply(s, 400, "text/plain", e.what());
            }
        } else {
            reply(s, 404, "text/plain", "Adresa nije ispravna. Proveri kod na kraju adrese.");
        }
    }
    static void reply(QTcpSocket *s, int status, const QByteArray &type, const QByteArray &body) {
        s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: " + type + "\r\nContent-Length: "
                 + QByteArray::number(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body);
        s->disconnectFromHost();
    }
    QString m_code;
    const bc::Identity *m_me;
    bool m_tone;
    QPointer<Call> m_call;
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser args;
    args.setApplicationDescription("Probni audio poziv između računara i telefona na istoj mreži.");
    args.addHelpOption();
    args.addOptions({{"port", "Port stranice.", "port", "53020"},
                     {"test-tone", "Za automatsku proveru: http samo na ovom računaru, ton umesto mikrofona."},
                     {"drop", "Namerno odbaci toliko procenata primljenih paketa.", "procenat", "0"}});
    args.process(app);
    const bool tone = args.isSet("test-tone");
    g_drop = qBound(0, args.value("drop").toInt(), 90);
    rtc::InitLogger(rtc::LogLevel::Error);

    QTemporaryDir dir;   // ključ važi samo za ovu probu
    const bc::Identity me = bc::Identity::load(dir.filePath("probe.pem"));
    QString code;
    for (int i = 0; i < 8; ++i) code += QStringLiteral("abcdefghjkmnpqrstuvwxyz23456789")[QRandomGenerator::system()->bounded(31)];
    if (tone) code = "test";
    Web web(code, tone ? nullptr : &me, tone, &app);
    if (!web.listen(tone ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::AnyIPv4), args.value("port").toUShort())) {
        say("Port je zauzet: " + web.errorString());
        return 1;
    }
    if (tone) {
        say(QStringLiteral("http://127.0.0.1:%1/test?auto").arg(web.serverPort()));
    } else {
        say("Na telefonu, na istoj Wi-Fi mreži, otvori u Chrome-u:\n");
        for (const auto &i : QNetworkInterface::allInterfaces()) {
            if (!(i.flags() & QNetworkInterface::IsUp) || (i.flags() & QNetworkInterface::IsLoopBack)) continue;
            for (const auto &e : i.addressEntries())
                if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                    say(QStringLiteral("    https://%1:%2/%3    (%4)").arg(e.ip().toString()).arg(web.serverPort()).arg(code, i.humanReadableName()));
        }
        say("\nChrome će upozoriti na sertifikat, jer ga je napravio ovaj program: Napredno -> Nastavi.\n"
            "Zatim pritisni \"Pozovi računar\" i dozvoli mikrofon. Ctrl+C prekida probu.");
        say(QStringLiteral("\nAko se stranica ne otvara, dozvoli portove u firewall-u (ufw):\n"
                           "    sudo ufw allow %1/tcp\n    sudo ufw allow %2:%3/udp\n"
                           "Posle probe ih zatvori istim komandama sa \"delete\" posle \"ufw\".")
                .arg(web.serverPort()).arg(MediaPorts[0]).arg(MediaPorts[1]));
#ifndef HAVE_APM
        say("Uklanjanje eha nije dostupno na računaru: koristi slušalice.");
#endif
    }
    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &app, [&] { if (g_stop) { web.finish(); app.quit(); } });
    poll.start(100);
    return app.exec();
}
#include "main.moc"
