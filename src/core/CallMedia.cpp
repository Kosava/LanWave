#include "CallMedia.h"

namespace bc { bool CallMedia::testTone = false; }

#ifndef LANWAVE_HAVE_CALLS
namespace bc {
struct CallMedia::Private {};
bool CallMedia::available() { return false; }
CallMedia::CallMedia(QObject *parent) : QObject(parent) {}
CallMedia::~CallMedia() = default;
void CallMedia::createOffer() {}
bool CallMedia::createAnswer(const QString &) { return false; }
bool CallMedia::setAnswer(const QString &) { return false; }
void CallMedia::setMuted(bool) {}
bool CallMedia::hasMicrophone() const { return false; }
CallMedia::Stats CallMedia::stats() const { return {}; }
} // namespace bc
#else

#include "JitterBuffer.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QElapsedTimer>
#include <QIODevice>
#include <QMediaDevices>
#include <QRandomGenerator>
#include <QTimer>
#include <atomic>
#include <cmath>
#include <cstring>
#include <opus.h>
#include <rtc/rtc.hpp>
#ifdef LANWAVE_HAVE_APM
#include <modules/audio_processing/include/audio_processing.h>
#endif

namespace bc {

static constexpr int Rate = JitterBuffer::Rate, Frame = JitterBuffer::Frame, FrameBytes = Frame * 2;
static constexpr int MaxSdp = 64 * 1024;

// Uklanja iz mikrofona ono što svira zvučnik. Bez biblioteke ne radi ništa.
class EchoCanceller {
public:
#ifdef LANWAVE_HAVE_APM
    EchoCanceller() : m_apm(webrtc::AudioProcessingBuilder().Create()) {
        webrtc::AudioProcessing::Config c;
        c.echo_canceller.enabled = true;
        c.high_pass_filter.enabled = true;
        c.noise_suppression.enabled = true;
        c.gain_controller1.enabled = true;
        c.gain_controller1.mode = webrtc::AudioProcessing::Config::GainController1::kAdaptiveDigital;
        m_apm->ApplyConfig(c);
    }
    void played(qint16 *pcm) {
        const webrtc::StreamConfig cfg(Rate, 1);
        for (int i = 0; i < Frame; i += Rate / 100) m_apm->ProcessReverseStream(pcm + i, cfg, cfg, pcm + i);
    }
    void recorded(qint16 *pcm, int delayMs) {
        const webrtc::StreamConfig cfg(Rate, 1);
        for (int i = 0; i < Frame; i += Rate / 100) {
            m_apm->set_stream_delay_ms(delayMs);
            m_apm->ProcessStream(pcm + i, cfg, cfg, pcm + i);
        }
    }
private:
    rtc::scoped_refptr<webrtc::AudioProcessing> m_apm;
#else
    void played(qint16 *) {}
    void recorded(qint16 *, int) {}
#endif
};

// Zvučnik povlači zvuk odavde, u svojoj niti.
class CallSpeaker : public QIODevice {
public:
    CallSpeaker(JitterBuffer &jitter, EchoCanceller &echo) : m_jitter(jitter), m_echo(echo) { open(QIODevice::ReadOnly); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 4 * FrameBytes + QIODevice::bytesAvailable(); }
protected:
    qint64 readData(char *data, qint64 max) override {
        qint64 done = 0;
        while (done < max) {
            if (m_rest.isEmpty()) {
                qint16 pcm[Frame];
                m_jitter.pull(pcm);
                m_echo.played(pcm);
                m_rest = QByteArray(reinterpret_cast<const char *>(pcm), FrameBytes);
            }
            const qint64 n = qMin<qint64>(max - done, m_rest.size());
            std::memcpy(data + done, m_rest.constData(), size_t(n));
            m_rest.remove(0, n);
            done += n;
        }
        return done;
    }
    qint64 writeData(const char *, qint64) override { return -1; }
private:
    JitterBuffer &m_jitter;
    EchoCanceller &m_echo;
    QByteArray m_rest;
};

struct CallMedia::Private {
    CallMedia *q;
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> track;
    OpusEncoder *encoder = nullptr;
    JitterBuffer jitter;
    EchoCanceller echo;
    std::unique_ptr<CallSpeaker> speaker;
    std::unique_ptr<QAudioSink> sink;
    std::unique_ptr<QAudioSource> source;
    std::atomic<int> payloadType{111};
    QByteArray mic;
    QTimer toneTimer;
    QElapsedTimer clock;
    uint32_t time = 0;
    qint64 toneFrames = 0;
    int heard = 0, crossings = 0;
    double toneHz = 0;
    bool started = false, muted = false;

    explicit Private(CallMedia *owner) : q(owner) {
        int error = 0;
        encoder = opus_encoder_create(Rate, 1, OPUS_APPLICATION_VOIP, &error);
        opus_encoder_ctl(encoder, OPUS_SET_BITRATE(32000));
        opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(5));
        rtc::Configuration config;
        config.disableAutoNegotiation = true;
        pc = std::make_shared<rtc::PeerConnection>(config);
        pc->onStateChange([this](rtc::PeerConnection::State s) {
            QMetaObject::invokeMethod(q, [this, s] { onState(s); }, Qt::QueuedConnection);
        });
        pc->onGatheringStateChange([this](rtc::PeerConnection::GatheringState s) {
            if (s != rtc::PeerConnection::GatheringState::Complete) return;
            QMetaObject::invokeMethod(q, [this] {
                if (const auto local = pc->localDescription()) emit q->localDescription(QString::fromStdString(std::string(*local)));
            }, Qt::QueuedConnection);
        });
    }
    ~Private() {
        pc->resetCallbacks();
        if (track) track->resetCallbacks();
        pc->close();
        if (source) source->stop();
        if (sink) sink->stop();
        opus_encoder_destroy(encoder);
    }

    void addTrack(const std::string &mid, int type) {
        payloadType = type;
        const rtc::SSRC ssrc = QRandomGenerator::global()->generate() | 1;
        rtc::Description::Audio media(mid, rtc::Description::Direction::SendRecv);
        media.addOpusCodec(type);
        media.addSSRC(ssrc, "lanwave", "lanwave", "audio");
        track = pc->addTrack(media);
        auto rtp = std::make_shared<rtc::RtpPacketizationConfig>(ssrc, "lanwave", uint8_t(type), Rate);
        auto packetizer = std::make_shared<rtc::OpusRtpPacketizer>(rtp);
        packetizer->addToChain(std::make_shared<rtc::RtcpSrReporter>(rtp));
        packetizer->addToChain(std::make_shared<rtc::RtcpReceivingSession>());
        track->setMediaHandler(packetizer);
        track->onMessage([this](rtc::binary b) { onPacket(b); }, nullptr);
    }

    void onPacket(const rtc::binary &b) {   // nit biblioteke
        if (b.size() < sizeof(rtc::RtpHeader) || rtc::IsRtcp(b)) return;
        const auto *h = reinterpret_cast<const rtc::RtpHeader *>(b.data());
        size_t head = h->getSize();
        if (h->extension()) {
            if (b.size() < head + 4) return;
            head += h->getExtensionHeaderSize();
        }
        const size_t pad = h->padding() ? size_t(b.back()) : 0;
        if (h->payloadType() != payloadType || b.size() <= head + pad) return;
        jitter.push(h->seqNumber(), QByteArray(reinterpret_cast<const char *>(b.data()) + head, qsizetype(b.size() - head - pad)));
    }

    void onState(rtc::PeerConnection::State s) {
        using State = rtc::PeerConnection::State;
        if (s == State::Connected && !started) {
            started = true;
            startAudio();
            emit q->connected();
        } else if (s == State::Failed || s == State::Closed) {
            emit q->failed();
        }
    }

    void startAudio() {
        clock.start();
        if (testTone) {
            QObject::connect(&toneTimer, &QTimer::timeout, q, [this] { toneTick(); });
            toneTimer.setTimerType(Qt::PreciseTimer);
            toneTimer.start(5);
            return;
        }
        QAudioFormat f;
        f.setSampleRate(Rate);
        f.setChannelCount(1);
        f.setSampleFormat(QAudioFormat::Int16);
        if (const auto out = QMediaDevices::defaultAudioOutput(); !out.isNull()) {
            speaker = std::make_unique<CallSpeaker>(jitter, echo);
            sink = std::make_unique<QAudioSink>(out, f);
            sink->setBufferSize(3 * FrameBytes);
            sink->start(speaker.get());
        }
        const auto in = QMediaDevices::defaultAudioInput();
        if (in.isNull()) return;
        source = std::make_unique<QAudioSource>(in, f);
        source->setBufferSize(4 * FrameBytes);
        QIODevice *dev = source->start();
        if (!dev) { source.reset(); return; }
        QObject::connect(dev, &QIODevice::readyRead, q, [this, dev] {
            mic += dev->readAll();
            while (mic.size() >= FrameBytes) {
                qint16 pcm[Frame];
                std::memcpy(pcm, mic.constData(), FrameBytes);
                mic.remove(0, FrameBytes);
                echo.recorded(pcm, 60);
                sendFrame(pcm);
            }
        });
    }

    void sendFrame(qint16 *pcm) {
        if (muted) std::fill_n(pcm, Frame, qint16(0));
        unsigned char out[1500];
        const int n = opus_encode(encoder, pcm, Frame, out, sizeof(out));
        time += Frame;
        try {
            if (n > 0 && track && track->isOpen())
                track->sendFrame(reinterpret_cast<const rtc::byte *>(out), size_t(n), rtc::FrameInfo(time));
        } catch (const std::exception &) {}   // veza se upravo zatvorila
    }

    void toneTick() {
        while (toneFrames * 20 < clock.elapsed()) {
            qint16 pcm[Frame];
            for (int i = 0; i < Frame; ++i)
                pcm[i] = qint16(8000 * std::sin(2 * 3.14159265358979 * 440 * double(toneFrames * Frame + i) / Rate));
            ++toneFrames;
            sendFrame(pcm);
            if (!jitter.pull(pcm)) continue;
            for (int i = 1; i < Frame; ++i) crossings += (pcm[i - 1] < 0) != (pcm[i] < 0);
            if (++heard == 25) { toneHz = crossings / 2.0 / 0.5; heard = crossings = 0; }
        }
    }
};

bool CallMedia::available() { return true; }

CallMedia::CallMedia(QObject *parent) : QObject(parent), d(std::make_unique<Private>(this)) {}
CallMedia::~CallMedia() = default;

void CallMedia::createOffer() {
    d->addTrack("audio", 111);
    d->pc->setLocalDescription();
}

bool CallMedia::createAnswer(const QString &sdp) {
    if (sdp.size() > MaxSdp) return false;
    try {
        rtc::Description offer(sdp.toStdString(), rtc::Description::Type::Offer);
        for (int i = 0; i < offer.mediaCount(); ++i) {
            const auto entry = offer.media(i);
            const auto *media = std::get_if<rtc::Description::Media *>(&entry);
            if (!media || (*media)->type() != "audio") continue;
            for (const int type : (*media)->payloadTypes()) {
                const auto *map = (*media)->rtpMap(type);
                if (QString::fromStdString(map->format).compare("opus", Qt::CaseInsensitive) != 0) continue;
                d->addTrack((*media)->mid(), type);   // isti mid kao u ponudi, da odgovor sadrži i naš zvuk
                d->pc->setRemoteDescription(offer);
                d->pc->setLocalDescription();
                return true;
            }
        }
    } catch (const std::exception &) {}
    return false;
}

bool CallMedia::setAnswer(const QString &sdp) {
    if (sdp.size() > MaxSdp) return false;
    try {
        d->pc->setRemoteDescription(rtc::Description(sdp.toStdString(), rtc::Description::Type::Answer));
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

void CallMedia::setMuted(bool muted) { d->muted = muted; }
bool CallMedia::hasMicrophone() const { return testTone || !QMediaDevices::defaultAudioInput().isNull(); }
CallMedia::Stats CallMedia::stats() const {
    const auto s = d->jitter.stats();
    return {s.received, s.lost, d->toneHz};
}

} // namespace bc
#endif
