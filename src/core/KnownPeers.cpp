#include "KnownPeers.h"
#include "JsonStore.h"

#include <QJsonObject>

namespace bc {

static constexpr int MaxUnverified = 2000;

static QString plainName(const QString &n) { return n.normalized(QString::NormalizationForm_KC).simplified().toCaseFolded(); }

KnownPeers::KnownPeers(const QString &path) : m_path(path) {
    const QJsonObject o = loadJson(path, JsonRoot::Object).object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonObject p = it.value().toObject();
        m_peers.insert(it.key(), {p.value("nickname").toString(), p.value("verified").toBool()});
    }
}

bool KnownPeers::remember(const QString &id, const QString &nickname) {
    const auto it = m_peers.constFind(id);
    if (it != m_peers.constEnd() && it->nickname == nickname) return false;
    bool taken = false;
    for (auto p = m_peers.constBegin(); p != m_peers.constEnd(); ++p)
        if (p.key() != id && plainName(p->nickname) == plainName(nickname)) { taken = true; break; }
    if (it != m_peers.constEnd() || m_peers.size() < MaxUnverified) {
        m_peers[id].nickname = nickname;
        save();
    }
    return taken;
}

void KnownPeers::setVerified(const QString &id, bool on) {
    m_peers[id].verified = on;
    save();
}

void KnownPeers::save() const {
    QJsonObject o;
    for (auto it = m_peers.begin(); it != m_peers.end(); ++it)
        o.insert(it.key(), QJsonObject{{"nickname", it->nickname}, {"verified", it->verified}});
    saveJson(m_path, QJsonDocument(o));
}

} // namespace bc
