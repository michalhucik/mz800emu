#!/usr/bin/env python3
"""Událost MCP ``unicard.network_blocked`` od přihlášení po přečtení (E19, dokumentace E17).

Karta uc3-0.26 na MZ-1500 (porty karty přes ``io_write`` a ``io_read`` jako
``test_unicard_026_net.py``), ``network.cfg`` s ``TCPADDR = 127.0.0.1``
a výchozí pravidla sítě (profil ``internet``: loopback zakázaný):

  A  bez odběratele: TCPOPEN na 127.0.0.1 se odmítne, fronta událostí prázdná;
  B  ``event_subscribe`` tématu a další TCPOPEN: ``event_poll`` vrátí
     událost ``unicard.network_blocked`` s obsahem ``op`` tcp, ``ip``
     127.0.0.1, ``port`` z ``network.cfg``, ``reason``, ``profile``
     internet a ``count`` (zákazů cíle od startu, tedy aspoň 2);
  C  server na portu spojení nedostal.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (bez mz1500emu).
"""

import os
import socket
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_026_net import LINK_FRAMES, TCPOPEN, Card  # noqa: E402
from test_unicard_026_units1500 import _find_exe  # noqa: E402

TOPIC = "unicard.network_blocked"


def poll(emu):
    """Všechny události ve frontě (bez čekání)."""
    return emu.call("event_poll", {"timeout_ms": 0, "max_events": 100}).get("events") or []


def run(exe, tmp):
    lsn = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    lsn.bind(("127.0.0.1", 0))
    lsn.listen(4)
    lsn.settimeout(0.2)
    port = lsn.getsockname()[1]
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    (sd / "unicard" / "network.cfg").write_bytes(
        f"[NETWORK]\r\nTCPADDR=127.0.0.1\r\nTCPPORT={port}\r\n".encode())
    ini = tmp / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.26\n"
                   f"sd_root = {sd.as_posix()}\nruntime_check_on_connect = 0\n"
                   "net_cable = 1\n", encoding="utf-8")
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    emu = PipeEmu(exe, tmp, ini)
    try:
        emu.call("pause")
        card = Card(emu)
        card.frames(LINK_FRAMES)

        print("A no subscriber: the refusal raises no event")
        poll(emu)
        card.cmd(TCPOPEN)
        card.frames(5)
        check(not [e for e in poll(emu) if e.get("topic") == TOPIC], "A no event without a subscriber")

        print("B subscribe, refuse again, poll")
        emu.call("event_subscribe", {"topics": [TOPIC]})
        card.cmd(TCPOPEN)
        card.frames(5)
        ev = [e for e in poll(emu) if e.get("topic") == TOPIC]
        check(len(ev) >= 1, f"B the event arrives ({len(ev)})")
        d = ev[0].get("data") or {}
        print(f"  event data: {d}")
        check(d.get("op") == "tcp" and d.get("ip") == "127.0.0.1" and d.get("port") == port,
              f"B op, ip and port of the refused target ({d})")
        check(d.get("profile") == "internet" and isinstance(d.get("reason"), str) and d.get("reason"),
              f"B profile and reason ({d})")
        check(isinstance(d.get("count"), int) and d["count"] >= 2, f"B count of refusals since start ({d.get('count')})")

        print("C the server got no connection")
        got = True
        try:
            c, _ = lsn.accept()
            c.close()
        except socket.timeout:
            got = False
        check(not got, "C no connection reached the server")
    finally:
        emu.close()
        lsn.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: mz1500emu not built")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-netev-") as td:
            run(exe, Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
