// Uređaji koje smo već videli: nadimak i da li je osoba proverena kodom.
#pragma once
#include <QHash>
#include <QString>

namespace bc {

class KnownPeers {
public:
    explicit KnownPeers(const QString &path);
    // Pamti uređaj. Vraća true ako nov ili preimenovan uređaj koristi nadimak nekog drugog poznatog uređaja.
    bool remember(const QString &id, const QString &nickname);
    bool isVerified(const QString &id) const { return m_peers.value(id).verified; }
    void setVerified(const QString &id, bool on);

private:
    struct Known { QString nickname; bool verified = false; };
    void save() const;
    QString m_path;
    QHash<QString, Known> m_peers;
};

} // namespace bc
