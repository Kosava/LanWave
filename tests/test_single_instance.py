"""Linux smoke test: python3 tests/test_single_instance.py build/lanwave"""
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def wait_for(condition):
    deadline = time.monotonic() + 5
    while not condition():
        if time.monotonic() >= deadline:
            raise AssertionError("Timed out waiting for LanWave")
        time.sleep(0.05)


with tempfile.TemporaryDirectory() as home:
    root = Path(home)
    config = root / "config/LanWave/LanWave.conf"
    config.parent.mkdir(parents=True)
    config.write_text("[General]\nsound_enabled=false\ntoggle_hotkey=\nnickname=Tester\n")
    env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=str(root / "config"),
               XDG_DATA_HOME=str(root / "data"), QT_QPA_PLATFORM="offscreen")
    folder = root / "data/LanWave/LanWave/instance"
    lock = folder / "client.lock"
    request = folder / "activate"
    for run in range(2):
        clients = []
        try:
            for _ in range(6):
                clients.append(subprocess.Popen([sys.argv[1]], env=env))
            wait_for(lambda: sum(p.poll() is None for p in clients) == 1)
            primary = next(p for p in clients if p.poll() is None)
            assert all(p.poll() in (None, 0) for p in clients)
            assert int(lock.read_text().splitlines()[0]) == primary.pid
            wait_for(lambda: not request.exists())
            request.touch()
            wait_for(lambda: not request.exists())
            assert primary.poll() is None
            print("PASS", run + 1, "one client, PID", primary.pid)
        finally:
            # Force an unclean exit to test stale lock recovery on the next run.
            for client in clients:
                if client.poll() is None:
                    client.kill()
                client.wait()
