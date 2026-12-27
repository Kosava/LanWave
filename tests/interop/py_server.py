import sys, os
sys.path.insert(0, os.environ.get("LANWAVE_PY_DIR", "../lanwave"))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PyQt6.QtCore import QCoreApplication
from core.network_server import ChatServer
app = QCoreApplication(sys.argv)
s = ChatServer(int(sys.argv[1]))
s.logMessage.connect(lambda m: print("EVENT log", m, flush=True))
assert s.start()
print("READY", s.port, s.file_relay_port, flush=True)
app.exec()
