// Mali CLI alat za interop testiranje C++ <-> Python:
//   interop_client server <port>                   -> pokreće C++ ChatServer
//   interop_client client <host> <port> <id> <nick> <script>
//        script: lista komandi odvojenih ';'  (wait=ms, chat=txt, pm=<id>:<txt>, ping=<id>, file=<id>:<path>)
// Ispisuje događaje kao "EVENT ..." linije na stdout.
#include <QCoreApplication>
#include <QTextStream>
#include <QTimer>

#include "core/ChatServer.h"
#include "core/ServerClientNetwork.h"
#include "core/UserManager.h"

using namespace bc;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    const QStringList a = app.arguments();
    if (a.size() >= 3 && a[1] == "server") {
        ChatServer srv(a[2].toInt());
        QObject::connect(&srv, &ChatServer::logMessage, [&](const QString &m) { out << "EVENT log " << m << "\n"; out.flush(); });
        if (!srv.start()) return 1;
        out << "READY " << srv.port() << " " << srv.fileRelayPort() << "\n";
        out.flush();
        return app.exec();
    }
    if (a.size() >= 7 && a[1] == "client") {
        UserManager um(a[4]);
        ServerClientNetwork net(&um, a[4], a[5], a[2], a[3].toInt());
        auto ev = [&](const QString &s) { out << "EVENT " << s << "\n"; out.flush(); };
        QObject::connect(&um, &UserManager::userJoined, [&](const QString &id) { ev("joined " + id + " " + um.getPeer(id)->nickname + " os=" + um.getPeer(id)->osInfo); });
        QObject::connect(&net, &INetwork::chatMessageReceived, [&](const QString &ch, const QString &s, const QString &t, const QString &m) { ev("chat " + ch + " " + s + " " + t + " mid=" + m); });
        QObject::connect(&net, &INetwork::privateMessageReceived, [&](const QString &s, const QString &t, const QString &) { ev("pm " + s + " " + t); });
        QObject::connect(&net, &INetwork::pongReceived, [&](const QString &s, int ms) { ev("pong " + s + " " + QString::number(ms >= 0)); });
        QObject::connect(&net, &INetwork::buzzReceived, [&](const QString &s) { ev("buzz " + s); });
        QObject::connect(&net, &INetwork::reactionReceived, [&](const QString &s, const QString &, const QString &, const QString &e) { ev("reaction " + s + " " + e); });
        QObject::connect(&net, &INetwork::boardSyncReceived, [&](const QJsonArray &p) { ev("board_sync " + QString::number(p.size())); });
        net.start();
        const QStringList cmds = a[6].split(';', Qt::SkipEmptyParts);
        int t = 0;
        for (const QString &c : cmds) {
            const int eq = c.indexOf('=');
            const QString k = c.left(eq), v = c.mid(eq + 1);
            if (k == "wait") { t += v.toInt(); continue; }
            QTimer::singleShot(t, &app, [&, k, v] {
                if (k == "chat") net.sendChatMessage("Main Channel", v);
                else if (k == "pm") net.sendPrivateMessage(v.section(':', 0, 0), v.section(':', 1));
                else if (k == "ping") net.sendPing(v);
                else if (k == "buzz") net.sendBuzz(v);
                else if (k == "react") net.sendChannelReaction("Main Channel", "m", v);
                else if (k == "quit") { net.stop(); QTimer::singleShot(100, &app, &QCoreApplication::quit); }
            });
        }
        return app.exec();
    }
    out << "usage\n";
    return 2;
}
