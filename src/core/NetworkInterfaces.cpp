#include "NetworkInterfaces.h"

#include <QNetworkInterface>

namespace bc {

QList<NetIface> listNetworkInterfaces() {
    QList<NetIface> res;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp)) continue;
        if (flags & QNetworkInterface::IsLoopBack) continue;
        QString name = iface.humanReadableName();
        if (name.isEmpty()) name = iface.name();
        for (const QNetworkAddressEntry &e : iface.addressEntries()) {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            const QString ip = e.ip().toString();
            if (ip.startsWith(QLatin1String("127."))) continue;
            res.append({name, ip, e.broadcast().toString()});
        }
    }
    return res;
}

bool findInterfaceByIp(const QString &ip, NetIface *out) {
    for (const NetIface &i : listNetworkInterfaces()) {
        if (i.ip == ip) { if (out) *out = i; return true; }
    }
    return false;
}

} // namespace bc
