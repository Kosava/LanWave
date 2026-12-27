// Prijem zvuka u pozivu: ispravlja redosled paketa, nadoknađuje izgubljene i drži malu rezervu.
#pragma once
#include <QByteArray>
#include <map>
#include <mutex>

struct OpusDecoder;

namespace bc {

class JitterBuffer {
public:
    static constexpr int Rate = 48000, Frame = 960;   // 20 ms, mono, 16 bita
    struct Stats { quint64 received = 0, late = 0, lost = 0, gaps = 0; int depth = 0, target = 0; };

    JitterBuffer();
    ~JitterBuffer();
    JitterBuffer(const JitterBuffer &) = delete;
    JitterBuffer &operator=(const JitterBuffer &) = delete;

    void push(quint16 sequence, QByteArray payload);
    bool pull(qint16 *pcm);     // uvek popuni Frame uzoraka; false = tišina jer nema šta da se čuje
    Stats stats();

private:
    void decode(const QByteArray &packet, qint16 *pcm, int fec);

    static constexpr int MinTarget = 2, MaxTarget = 12, Slack = 4, MaxPackets = 100;
    std::mutex m_mutex;
    OpusDecoder *m_decoder;
    std::map<qint64, QByteArray> m_packets;
    qint64 m_last = -1, m_next = 0;
    int m_target = 3, m_missing = 0, m_calm = 0;
    bool m_playing = false;
    Stats m_stats;
};

} // namespace bc
