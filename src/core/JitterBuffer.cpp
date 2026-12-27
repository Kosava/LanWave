#ifdef LANWAVE_HAVE_CALLS
#include "JitterBuffer.h"

#include <algorithm>
#include <opus.h>

namespace bc {

JitterBuffer::JitterBuffer() {
    int error = 0;
    m_decoder = opus_decoder_create(Rate, 1, &error);
}
JitterBuffer::~JitterBuffer() { opus_decoder_destroy(m_decoder); }

void JitterBuffer::push(quint16 sequence, QByteArray payload) {
    std::lock_guard lock(m_mutex);
    // 16-bitni broj se vrti u krug, pa ga proširujemo u odnosu na poslednji viđen
    const qint64 seq = m_last < 0 ? 65536 + sequence : m_last + qint16(sequence - quint16(m_last));
    m_last = std::max(m_last, seq);
    ++m_stats.received;
    if (m_playing && seq < m_next) { ++m_stats.late; return; }
    m_packets[seq] = std::move(payload);
    if (int(m_packets.size()) > MaxPackets) m_packets.erase(m_packets.begin());
}

bool JitterBuffer::pull(qint16 *pcm) {
    std::lock_guard lock(m_mutex);
    if (!m_playing) {
        if (int(m_packets.size()) < m_target) { std::fill_n(pcm, Frame, qint16(0)); return false; }
        m_playing = true;
        m_next = m_packets.begin()->first;
        m_missing = 0;
    }
    if (int(m_packets.size()) > m_target + Slack) {   // stalni višak je nepotrebno kašnjenje
        while (int(m_packets.size()) > m_target + 1) m_packets.erase(m_packets.begin());
        m_next = m_packets.begin()->first;
    }
    const auto it = m_packets.find(m_next);
    if (it != m_packets.end()) {
        decode(it->second, pcm, 0);
        m_packets.erase(it);
        m_missing = 0;
        if (++m_calm > 500 && m_target > MinTarget) { --m_target; m_calm = 0; }   // 10 s bez prekida
    } else if (const auto next = m_packets.find(m_next + 1); next != m_packets.end()) {
        decode(next->second, pcm, 1);   // sledeći paket nosi rezervnu kopiju izgubljenog
        ++m_stats.lost;
    } else {
        decode({}, pcm, 0);
        m_calm = 0;
        if (m_packets.empty()) {        // kasni, ali možda nije izgubljen: redosled ostaje
            if (++m_missing == 1) { ++m_stats.gaps; m_target = std::min(m_target + 1, MaxTarget); }
            if (m_missing >= 5) m_playing = false;
            return m_playing;
        }
        ++m_stats.lost;
    }
    ++m_next;
    return true;
}

JitterBuffer::Stats JitterBuffer::stats() {
    std::lock_guard lock(m_mutex);
    Stats s = m_stats;
    s.depth = int(m_packets.size());
    s.target = m_target;
    return s;
}

void JitterBuffer::decode(const QByteArray &p, qint16 *pcm, int fec) {
    const int n = opus_decode(m_decoder, p.isEmpty() ? nullptr : reinterpret_cast<const unsigned char *>(p.constData()),
                              int(p.size()), pcm, Frame, fec);
    if (n < Frame) std::fill(pcm + std::max(0, n), pcm + Frame, qint16(0));
}

} // namespace bc
#endif
