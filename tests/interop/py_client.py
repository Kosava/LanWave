import sys, os
sys.path.insert(0, os.environ.get("LANWAVE_PY_DIR", "../lanwave"))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PyQt6.QtCore import QCoreApplication, QTimer
from core.user_manager import UserManager
from core.network_client import ServerClientNetwork

host, port, cid, nick, script = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4], sys.argv[5]
app = QCoreApplication(sys.argv)
um = UserManager(cid)
net = ServerClientNetwork(um, cid, nick, host, port)
def ev(s): print("EVENT", s, flush=True)
um.userJoined.connect(lambda i: ev(f"joined {i} {um.get_peer(i).nickname} os={um.get_peer(i).os_info}"))
net.chatMessageReceived.connect(lambda ch, s, t, m: ev(f"chat {ch} {s} {t} mid={m}"))
net.privateMessageReceived.connect(lambda s, t, m: ev(f"pm {s} {t}"))
net.pongReceived.connect(lambda s, ms: ev(f"pong {s} {ms >= 0}"))
net.buzzReceived.connect(lambda s: ev(f"buzz {s}"))
net.reactionReceived.connect(lambda s, ch, m, e: ev(f"reaction {s} {e}"))
net.start()
t = 0
for c in script.split(";"):
    if not c: continue
    k, _, v = c.partition("=")
    if k == "wait": t += int(v); continue
    def mk(k=k, v=v):
        def f():
            if k == "chat": net.send_chat_message("Main Channel", v)
            elif k == "pm": net.send_private_message(v.split(":",1)[0], v.split(":",1)[1])
            elif k == "ping": net.send_ping(v)
            elif k == "buzz": net.send_buzz(v)
            elif k == "react": net.send_channel_reaction("Main Channel", "m", v)
            elif k == "quit":
                net.stop(); QTimer.singleShot(100, app.quit)
        return f
    QTimer.singleShot(t, mk())
app.exec()
os._exit(0)
