// LanWave - samostalni (headless) server: chat + relej fajlova.
// Upotreba: lanwave-server [port]   (podrazumevano 53010)
#include "config/Constants.h"
#include "core/ChatServer.h"

#include <QCoreApplication>
#include <QSocketNotifier>
#include <csignal>
#include <cstdio>
#include <cstring>

#ifndef _WIN32
#include <unistd.h>
static int g_sigPipe[2];
static void onSignal(int) { char c = 1; (void)!::write(g_sigPipe[1], &c, 1); }
#else
static void onSignalWin(int) { QMetaObject::invokeMethod(qApp, "quit", Qt::QueuedConnection); }
#endif

int main(int argc, char *argv[]) {
    int port = bc::DEFAULT_SERVER_PORT;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            std::printf("Upotreba: lanwave-server [port]\n  Podrazumevani port: %d (relej fajlova: %d)\n",
                        bc::DEFAULT_SERVER_PORT, bc::TCP_FILE_RELAY_PORT);
            return 0;
        }
        if (!std::strcmp(argv[i], "--version") || !std::strcmp(argv[i], "-v")) {
            std::printf("LanWave server %s\n", bc::APP_VERSION.toUtf8().constData());
            return 0;
        }
        bool ok = false;
        const int p = QString::fromLocal8Bit(argv[i]).toInt(&ok);
        if (!ok || p < 1 || p > 65535) {
            std::fprintf(stderr, "Neispravan port: %s\n", argv[i]);
            return 2;
        }
        port = p;
    }

    QCoreApplication app(argc, argv);
    bc::ChatServer server(port);
    QObject::connect(&server, &bc::ChatServer::logMessage, &app, [](const QString &m) {
        std::printf("%s\n", m.toUtf8().constData());
        std::fflush(stdout);
    });
    if (!server.start()) {
        std::fprintf(stderr, "Server nije mogao da se pokrene na portu %d\n", port);
        return 1;
    }
    std::printf("LanWave server radi na portu %d (relej fajlova: %d). Ctrl+C za izlaz.\n", server.port(),
                server.fileRelayPort());
    std::fflush(stdout);

#ifndef _WIN32
    if (::pipe(g_sigPipe) == 0) {
        auto *sn = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, &app, [&] { server.stop(); app.quit(); });
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
    }
#else
    std::signal(SIGINT, onSignalWin);
    std::signal(SIGBREAK, onSignalWin);
#endif
    return app.exec();
}
