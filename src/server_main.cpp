// LanWave - samostalni (headless) server: kanali i tunel za privatne poruke.
// Upotreba: lanwave-server [port] [--invite | --list | --remove ID]
#include "config/Constants.h"
#include "core/Identity.h"
#include "core/ChatServer.h"
#include "core/SystemInfo.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <csignal>
#include <cstdio>

#ifndef _WIN32
#include <unistd.h>
static int g_sigPipe[2];
static void onSignal(int) { char c = 1; (void)!::write(g_sigPipe[1], &c, 1); }
#else
static void onSignalWin(int) { QMetaObject::invokeMethod(qApp, "quit", Qt::QueuedConnection); }
#endif

static void say(const QString &text) {
    std::printf("%s\n", text.toUtf8().constData());
    std::fflush(stdout);
}

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationVersion(bc::APP_VERSION);
    QCommandLineParser args;
    args.setApplicationDescription("LanWave server. Bez opcija pokreće server.");
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("port", QStringLiteral("Port za poruke (podrazumevano %1).").arg(bc::DEFAULT_SERVER_PORT), "[port]");
    args.addOptions({{"data", "Folder sa ključem servera i spiskom uređaja.", "folder", bc::ChatServer::defaultDataDir()},
                     {"host", "Adresa servera koja se upisuje u pozivnicu.", "adresa"},
                     {"invite", "Napravi novu pozivnicu; prethodna prestaje da važi."},
                     {"list", "Prikaži uređaje kojima je ulaz dozvoljen."},
                     {"remove", "Ukloni uređaj i poništi pozivnicu.", "ID"}});
    args.process(app);

    bool ok = true;
    const QStringList pos = args.positionalArguments();
    const int port = pos.isEmpty() ? bc::DEFAULT_SERVER_PORT : pos.first().toInt(&ok);
    if (!ok || port < 1 || port > 65535 || pos.size() > 1) {
        std::fprintf(stderr, "Neispravan port: %s\n", pos.join(' ').toUtf8().constData());
        return 2;
    }
    if (!bc::secureConnectionsAvailable()) {
        std::fprintf(stderr, "Nedostaju OpenSSL biblioteke ili Qt dodatak za OpenSSL. Instaliraj LanWave ponovo.\n");
        return 3;
    }
    bc::ChatServer server(port, args.value("data"));
    const auto invite = [&] {
        const QStringList ips = bc::sysinfo::localIps();
        const QString host = args.isSet("host") ? args.value("host") : ips.value(0, "127.0.0.1");
        const bc::ServerAddress a = server.createInvite(host);
        if (a.secret.isEmpty()) say("Pozivnica nije sačuvana.");
        else say("Pozivnica (šalji je samo ljudima koje želiš na serveru):\n" + a.toLink());
        return a.secret.isEmpty() ? 1 : 0;
    };

    if (args.isSet("list")) {
        const auto devices = server.access().devices();
        for (const auto &d : devices) say(d.first + "  " + d.second);
        if (devices.isEmpty()) say("Nema uređaja.");
        return 0;
    }
    if (args.isSet("remove")) {
        if (!server.access().allows(args.value("remove"))) { say("Uređaj nije na spisku."); return 1; }
        const bool removed = server.access().remove(args.value("remove"));
        say(removed ? "Uređaj je uklonjen, a pozivnica poništena. Za nove korisnike napravi novu sa --invite."
                    : "Spisak nije sačuvan. Uređaj NIJE uklonjen, pokušaj ponovo.");
        return removed ? 0 : 1;
    }
    if (args.isSet("invite")) return invite();

    QObject::connect(&server, &bc::ChatServer::logMessage, &app, say);
    if (!server.start()) {
        std::fprintf(stderr, "Server nije mogao da se pokrene na portu %d\n", port);
        return 1;
    }
    if (!server.access().hasInvite() && server.access().devices().isEmpty()) invite();
    say("LanWave server radi. Ctrl+C za izlaz.");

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
