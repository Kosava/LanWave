// LanWave - ulazna tačka (Qt6 / C++).
#include "config/Constants.h"
#include "config/Settings.h"
#include "core/Identity.h"
#include "core/I18n.h"
#include "core/Resources.h"
#include "ui/MainWindow.h"

#include <QMessageBox>
#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>
#include <cstring>

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--version") || !std::strcmp(argv[i], "-v")) {
            std::printf("%s %s\n", bc::APP_NAME.toUtf8().constData(), bc::APP_VERSION.toUtf8().constData());
            return 0;
        }
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            std::printf("Upotreba: lanwave [--version] [--help]\n");
            return 0;
        }
    }

    QApplication::setApplicationName(bc::APP_NAME);
    QApplication::setApplicationVersion(bc::APP_VERSION);
    QApplication::setOrganizationName(bc::ORG_NAME);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(true);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QDir instanceDir(data + "/instance");
    if (data.isEmpty() || !instanceDir.mkpath(".")) {
        qCritical("LanWave: ne mogu da napravim direktorijum za zaključavanje.");
        return 1;
    }
    QLockFile lock(instanceDir.filePath("client.lock"));
    lock.setStaleLockTime(0); // Aktivna sesija može trajati danima.
    const QString request = instanceDir.filePath("activate");
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError) {
            // Više brzih klikova zahteva samo jedno prikazivanje prozora.
            QFile signalFile(request);
            if (signalFile.open(QIODevice::WriteOnly | QIODevice::NewOnly) || signalFile.exists())
                return 0;
        }
        qCritical("LanWave: ne mogu da zaključam klijent ili aktiviram postojeći prozor.");
        return 1;
    }

    bc::ensureResources();
    app.setWindowIcon(QIcon(":/icons/lanwave.svg"));
    app.setDesktopFileName("lanwave");

    // Jezik se učitava PRE gradnje UI-ja (promena jezika traži restart).
    bc::i18n::setLanguage(bc::settings().language());

    if (!bc::secureConnectionsAvailable()) {
        QMessageBox::critical(nullptr, bc::APP_NAME, "Nedostaju OpenSSL biblioteke, pa LanWave ne može da se poveže. Instaliraj ga ponovo.");
        return 3;
    }
    bc::MainWindow window;
    QFileSystemWatcher watcher;
    auto activate = [&window, request] {
        if (QFile::remove(request)) window.showAndRaise();
    };
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &window, activate);
    QTimer fallback;
    if (!watcher.addPath(instanceDir.absolutePath())) {
        QObject::connect(&fallback, &QTimer::timeout, &window, activate);
        fallback.start(1000);
    }
    window.show();
    activate(); // Zahtev je mogao stići još tokom pokretanja.
    return app.exec();
}
