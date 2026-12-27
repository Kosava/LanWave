#include "SystemInfo.h"

#include <QFile>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QProcessEnvironment>
#include <QSysInfo>
#include <QTextStream>
#include <algorithm>

#ifdef Q_OS_WIN
#  include <windows.h>
#else
#  include <unistd.h>
#endif

namespace bc {
namespace sysinfo {

QString osInfo() {
#ifdef Q_OS_WIN
    return QSysInfo::prettyProductName();
#else
    QString kt = QSysInfo::kernelType();
    if (!kt.isEmpty()) kt[0] = kt[0].toUpper();
    return kt + QLatin1Char(' ') + QSysInfo::kernelVersion();
#endif
}

QString logonName() {
    const auto env = QProcessEnvironment::systemEnvironment();
    QString n = env.value(QStringLiteral("USERNAME"));
    if (n.isEmpty()) n = env.value(QStringLiteral("USER"));
    if (n.isEmpty()) n = env.value(QStringLiteral("LOGNAME"));
    return n;
}

QString cpuInfo() {
#ifdef Q_OS_LINUX
    QFile f(QStringLiteral("/proc/cpuinfo"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&f);
        while (!in.atEnd()) {
            const QString line = in.readLine();
            if (line.startsWith(QLatin1String("model name"))) {
                const int idx = line.indexOf(QLatin1Char(':'));
                if (idx > 0) return line.mid(idx + 1).trimmed();
            }
        }
    }
#endif
#ifdef Q_OS_WIN
    const QString p = QProcessEnvironment::systemEnvironment().value(QStringLiteral("PROCESSOR_IDENTIFIER"));
    if (!p.isEmpty()) return p;
#endif
    const QString arch = QSysInfo::currentCpuArchitecture();
    return arch.isEmpty() ? QStringLiteral("Nepoznato") : arch;
}

int ramMb() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX st;
    st.dwLength = sizeof(st);
    if (GlobalMemoryStatusEx(&st)) return int(st.ullTotalPhys / (1024 * 1024));
    return -1;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long psize = sysconf(_SC_PAGE_SIZE);
    if (pages > 0 && psize > 0) return int((qint64(pages) * psize) / (1024 * 1024));
    return -1;
#endif
}

QString hostName() { return QSysInfo::machineHostName(); }

QStringList localIps() {
    QStringList out;
    for (const QHostAddress &a : QNetworkInterface::allAddresses()) {
        if (a.protocol() != QAbstractSocket::IPv4Protocol) continue;
        const QString s = a.toString();
        if (s.startsWith(QLatin1String("127."))) continue;
        if (!out.contains(s)) out << s;
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace sysinfo
} // namespace bc
