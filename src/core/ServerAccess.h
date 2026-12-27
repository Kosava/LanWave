// Pozivnica za server i spisak uređaja kojima je ulaz dozvoljen.
#pragma once
#include <QList>
#include <QPair>
#include <QString>

class QJsonObject;

namespace bc {

// lanwave://adresa:port#<ID servera>.<tajna>
struct ServerAddress {
    QString host, serverId, secret;
    int port = 0;
    bool isValid() const;
    QString toLink() const;
    static ServerAddress parse(const QString &link);
};

// Svaka operacija čita i upisuje fajl, pa komandna linija radi i dok je server pokrenut.
class ServerAccess {
public:
    explicit ServerAccess(const QString &path) : m_path(path) {}
    QString createInvite();                 // vraća tajnu; prethodna pozivnica prestaje da važi
    bool hasInvite() const;
    bool allows(const QString &deviceId) const;
    bool admit(const QString &deviceId, const QString &secret, const QString &nickname);
    bool remove(const QString &deviceId);   // poništava i pozivnicu
    // ID i nadimak. *ok je false ako spisak trenutno ne može da se pročita.
    QList<QPair<QString, QString>> devices(bool *ok = nullptr) const;

private:
    QString m_path;
};

} // namespace bc
