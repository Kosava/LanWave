// Prikupljanje sistemskih podataka o ovoj mašini (šalje se u HELLO poruci).
#pragma once
#include <QString>
#include <QStringList>

namespace bc {
namespace sysinfo {

QString osInfo();          // npr. "Linux 6.18.4" / "Windows 11"
QString logonName();       // OS korisničko ime
QString cpuInfo();
int ramMb();               // -1 ako se ne može utvrditi
QString hostName();
QStringList localIps();    // IPv4, bez 127.x

} // namespace sysinfo
} // namespace bc
