// Minimalni ZIP writer (metoda "stored", bez kompresije, bez ZIP64) - dovoljan
// za slanje foldera preko LAN-a bez spoljnih zavisnosti. Čita ga svaki
// standardni unzip (uključujući Python zipfile, Windows Explorer i unzip).
#pragma once
#include <QString>

namespace bc {

// Pakuje ceo folder u zipPath (rekurzivno). Vraća false i postavlja *error
// ako ne uspe (npr. fajl >= 4 GiB ili ukupno >= 4 GiB).
bool zipFolder(const QString &folderPath, const QString &zipPath, QString *error = nullptr);

} // namespace bc
