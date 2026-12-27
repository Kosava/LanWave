#pragma once
#include <QList>
#include <QString>

namespace bc {

struct NetIface {
    QString name;
    QString ip;
    QString broadcast;
};

QList<NetIface> listNetworkInterfaces();
bool findInterfaceByIp(const QString &ip, NetIface *out = nullptr);

} // namespace bc
