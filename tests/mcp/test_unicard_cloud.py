#!/usr/bin/env python3
"""Svazek ``cloud:`` karty Unicard 0.37 (E7b-5) proti malému HTTP serveru na 127.0.0.1.

Kartu (firmware uc3-0.37) ovládá test přímo přes porty karty (``io_write``
a ``io_read`` na 50h a 51h, mezi příkazy běží snímky). Očekávané hodnoty jsou
podle zdroje vydaného firmwaru (unicard-mk3b ``2feaff1``, ``src/emu_CLOUD.c``
a ``emu_MZFREPO.c`` "Svazek cloud:"). Server je ``unicard_cloud_server.py``
(chování cest je volba testu, ne popis ``api.mzpico.com``); ``CLOUDHOST``
v ``network.cfg`` ukazuje na něj.

  1. INFO bajt 3 s 01h, LISTVOL ``sd:`` 0Dh ``cloud:`` 0Dh, STATUS ``CLOUD=WAIT``;
     kontrola na pozadí za 2 s po lince (``/list?path=/``, hlavičky ``Host``
     s portem, ``User-Agent: Unicard (mz800emu)``, ``Connection: close``),
     pak ``CLOUD=OK``,
  2. FILELIST ``cloud:/`` (čekání = bit 6, záznamy ``jméno[/]`` 0Dh ``velikost`` 0Dh,
     proud = bit 2), cesta s mezerou jako ``%20``; READDIR ``cloud:/featured``
     (55 B: velikost, atribut, 8.3 = začátek jména, LFN),
  3. OPEN ``cloud:/featured/Fatty.mzf`` (chunked): stažení do ``/unicard/cloud.tmp``,
     soubor otevřený pro čtení, data přes port shodná; OPEN pro zápis = FatFs 10,
  4. COPY z cloudu (``slow``): bit 6 a průběh v bajtu 2, data a jiný příkaz během
     čekání chyba 5 a požadavek běží dál, po dokončení cíl shodný; COPY do cloud: = FatFs 10,
  5. STORNO během stahování: spojení zavřené, nedokončený ``cloud.tmp`` smazaný,
  6. chyby: 404 = 7/3, server mlčí = bit 6 ještě za 9,8 s, 7/2 za 10,4 s, výpis nad 8 KB
     = 7/4, neúplný MZF = 7/7, Content-Length nedodaný = 7/3; cíl smazaný,
  7. kontrola na pozadí znovu po 60 s,
  8. snapshot během stahování: spojení padá (pravidlo výpadku), 7/3, cíl smazaný,
  9. kabel vytažený: ``CLOUD=OFF``, LISTVOL bez ``cloud:``, INFO bez 01h, FILELIST 7/1,
 10. výchozí server (``api.mzpico.com``) v režimu offline: jméno se nepřeloží,
     ``CLOUD=FAIL`` deterministicky, FILELIST 7/1; nic nejde mimo 127.0.0.1,
 11. Read-only SD (varianta A): OPEN i COPY z cloudu = FatFs 10 hned, server
     stahování nedostane, SD beze změny; výpis jde.

Na kódu před E7b-5 (`6bc20a2c`) selže bod 1 (INFO bez 01h).
Procesy běží izolovaně (vlastní INI, ``--no-save-ini``); zabíjí se jen vlastní
PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import os
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from unicard_cloud_server import CloudServer, make_mzf  # noqa: E402

#: Porty karty: příkaz / stav, data.
P_CMD, P_DATA = 0x50, 0x51
#: Příkazy karty.
STSR, STORNO, READDIR, FILELIST, OPEN, CLOSE = 0x03, 0x04, 0x41, 0x42, 0x50, 0x54
LISTVOL, GETCONFIG, INFO, COPY = 0x90, 0x92, 0x95, 0x9A
#: Bity stavu bajt 0.
S_PARAM, S_DOUT, S_DIR, S_READ, S_WAIT, S_ERR = 0x01, 0x02, 0x04, 0x08, 0x40, 0x80
#: Soubory serveru.
FATTY = make_mzf("FATTY", 8577 - 128)
SMALL = make_mzf("SMALL", 300)
#: MZF, jehož hlavička slibuje víc dat, než server pošle.
BROKEN = make_mzf("BROKEN", 5000)[:2000]


class Card:
    """Karta přes porty: příkazy, stav, výstup, snímky."""

    def __init__(self, emu):
        self.emu = emu

    def out(self, port, v):
        self.emu.call("io_write", {"port": port, "value": v})

    def inp(self, port):
        return self.emu.call("io_read", {"port": port})["value"]

    def cmd(self, c, params=b""):
        self.out(P_CMD, c)
        for b in params:
            self.out(P_DATA, b)

    def status(self):
        """Stav bajty 0 až 3 (STSR, pak čtení 50h)."""
        self.out(P_CMD, STSR)
        return [self.inp(P_CMD) for _ in range(4)]

    def read(self, n):
        return bytes(self.inp(P_DATA) for _ in range(n))

    def frames(self, n):
        while n > 0:                    # run bere nejvýš 1000 snímků
            k = min(n, 1000)
            self.emu.call("run", {"frames": k}, timeout=120)
            n -= k

    def wait(self, what, max_frames=600):
        """Snímky po 5, dokud bit 6 stavu (požadavek na pozadí) nezmizí; vrací stav."""
        for _ in range(max_frames // 5):
            st = self.status()
            if not st[0] & S_WAIT:
                return st
            self.frames(5)
        check(False, f"{what}: the request did not finish")
        return None

    def info(self):
        self.cmd(INFO)
        self.status()
        return self.read(16)

    def listvol(self):
        self.cmd(LISTVOL)
        st = self.status()
        return self.read(st[2])

    def config(self, section):
        """GETCONFIG: záznamy po 80 B jako slovník."""
        self.cmd(GETCONFIG, section.encode() + b"\r")
        out = {}
        while True:
            st = self.status()
            if not st[0] & S_DIR:
                return out
            rec = self.read(80)
            out[rec[:16].split(b"\0")[0].decode()] = rec[16:].split(b"\0")[0].decode()

    def records(self, size=None):
        """Záznamy výpisu (proud = bit 2): FILELIST po bajtu 2, READDIR po ``size``."""
        out = []
        while True:
            st = self.status()
            if not st[0] & S_DIR:
                return out
            out.append(self.read(size or st[2]))


def start(exe, tmp, name, netcfg=None, readonly=False, files=None):
    """Emulátor offline, karta s kabelem a loopbackem; linka nahoře (70 snímků = 1,4 s)."""
    cfg = tmp / name
    cfg.mkdir()
    sd = tmp / f"sd-{name}"
    (sd / "unicard").mkdir(parents=True)
    if netcfg is not None:
        (sd / "unicard" / "network.cfg").write_bytes(netcfg.encode())
    for n, d in (files or {}).items():
        (sd / n).write_bytes(d)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[UNICARD]\nsd_min_free_mb = 0\nconnected = 1\nfirmware = uc3-0.37\n"
                   f"sd_root = {sd}\nruntime_check_on_connect = 0\n"
                   f"readonly = {1 if readonly else 0}\n"
                   "net_cable = 1\nnet_allow_loopback = 1\n", encoding="utf-8")
    saved = os.environ.get("MZ800EMU_UNICARD_NET")
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    try:
        emu = PipeEmu(exe, cfg, ini)
    finally:
        if saved is None:
            os.environ.pop("MZ800EMU_UNICARD_NET", None)
        else:
            os.environ["MZ800EMU_UNICARD_NET"] = saved
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("run", {"frames": 70}, timeout=60)
    return emu, Card(emu), sd


def sd_tree(sd):
    """Obsah SD: relativní cesta -> data (adresáře None)."""
    return {str(p.relative_to(sd)): (None if p.is_dir() else p.read_bytes()) for p in sorted(sd.rglob("*"))}


def wait_cloud(card, value, what, seconds=5.0):
    """Čeká nejdéle `seconds` skutečného času, až STATUS ukáže CLOUD=value.

    Odpověď serveru jde po skutečném TCP z jiného vlákna; počet snímků emulace
    k ní v MAX SPEED nic neříká (300 snímků je asi 0,1 s skutečného času).
    """
    end = time.monotonic() + seconds
    while True:
        got = card.config("STATUS").get("CLOUD")
        if got == value:
            return
        if time.monotonic() >= end:
            break
        card.frames(10)
        time.sleep(0.005)
    check(False, f"{what}: STATUS CLOUD={value} ({got})")


def server(srv_port_note=None):
    srv = CloudServer()
    srv.add_dir("/", ["featured", "My Games"], {"readme.txt": b"hello cloud!"})
    srv.add_dir("/featured", [], {"Fatty.mzf": FATTY, "A very long name of a game.mzf": SMALL,
                                  "Slow.mzf": FATTY, "Short.mzf": FATTY, "Broken.mzf": BROKEN})
    srv.add_dir("/My Games", [], {"x.mzf": SMALL})
    srv.modes["/featured/Slow.mzf"] = "slow"
    srv.modes["/featured/Short.mzf"] = "short"
    srv.modes["/featured/Broken.mzf"] = "close"
    srv.modes["/featured/A very long name of a game.mzf"] = "length"
    srv.modes["/mute"] = "mute"
    srv.modes["/big"] = "big"
    srv.modes["/featured/No_such_file.mzf"] = "404"
    return srv


def test_cloud(exe, tmp, srv):
    print("1 INFO 01h, LISTVOL, STATUS CLOUD WAIT, the check after 2 s, then OK")
    emu, card, sd = start(exe, tmp, "cloud", f"CLOUDHOST=http://127.0.0.1:{srv.port}/\r\n")
    try:
        info = card.info()
        check(info[3] & 0x01, f"1 INFO byte 3 has the cloud (01h) ({info[3]:02X}h)")
        lv = card.listvol()
        check(lv == b"sd:\rcloud:\r", f"1 LISTVOL: sd: and cloud: ({lv!r})")
        check(card.config("STATUS").get("CLOUD") == "WAIT", "1 STATUS CLOUD=WAIT before the first check")
        check(srv.count("list") == 0, "1 no request before the first check")
        wait_cloud(card, "OK", "1 the background check")
        r = srv.requests[0]
        check(r["line"] == "GET /list?path=/ HTTP/1.1", f"1 check request line ({r['line']})")
        check(r["headers"] == [("Host", f"127.0.0.1:{srv.port}"), ("User-Agent", "Unicard (mz800emu)"),
                               ("Connection", "close")], f"1 request headers ({r['headers']})")
        check(srv.count("list", "/") == 1, "1 exactly one check so far")

        print("2 FILELIST cloud:/ and cloud:/My Games, READDIR cloud:/featured")
        card.cmd(FILELIST, b"cloud:/\r")
        st = card.status()
        check(st[0] & S_WAIT and not st[0] & S_ERR, f"2 FILELIST waits in the background (bit 6) ({st})")
        st = card.wait("2 FILELIST")
        check(st[0] & S_DIR and not st[0] & S_ERR, f"2 FILELIST done, a record stream (bit 2) ({st})")
        recs = card.records()
        check(recs == [b"featured/\r0\r", b"My Games/\r0\r", b"readme.txt\r12\r"], f"2 FILELIST records ({recs})")
        card.cmd(FILELIST, b"cloud:/My Games\r")
        card.wait("2 FILELIST with a space")
        recs = card.records()
        check(recs == [b"x.mzf\r428\r"], f"2 FILELIST cloud:/My Games ({recs})")
        check(srv.requests[-1]["line"] == "GET /list?path=/My%20Games HTTP/1.1",
              f"2 the space is %20 ({srv.requests[-1]['line']})")
        card.cmd(READDIR, b"cloud:/featured\r")
        card.wait("2 READDIR")
        recs = card.records(55)
        check(len(recs) == 5, f"2 READDIR: 5 records ({len(recs)})")
        r0 = recs[0]
        check(r0[0:4] == (8577).to_bytes(4, "little") and r0[4:8] == bytes(4) and r0[8] == 0x20,
              f"2 READDIR Fatty.mzf: size, no date, AM_ARC ({r0[:9].hex()})")
        check(r0[9:22] == b"Fatty.mzf".ljust(13, b"\0") and r0[22] == 9 and r0[23:32] == b"Fatty.mzf",
              f"2 READDIR Fatty.mzf: 8.3 and LFN ({r0[9:32]!r})")
        r1 = recs[1]
        check(r1[9:21] == b"A very long " and r1[21] == 0 and r1[22] == 30 and r1[23:53] == b"A very long name of a game.mzf",
              f"2 READDIR long name: 8.3 = the first 12 characters, LFN ({r1[9:53]!r})")

        print("3 OPEN cloud:/featured/Fatty.mzf (chunked): cache, read")
        card.cmd(OPEN, b"\x01cloud:/featured/Fatty.mzf\r")
        st = card.status()
        check(st[0] & S_WAIT, f"3 OPEN waits in the background ({st})")
        st = card.wait("3 OPEN")
        check(st[0] & S_READ and not st[0] & S_ERR and st[1] == OPEN, f"3 OPEN done, a file open for reading ({st})")
        d = srv.requests[-1]
        check(d["line"] == "GET /download?path=/featured/Fatty.mzf HTTP/1.1", f"3 download request ({d['line']})")
        cache = sd / "unicard" / "cloud.tmp"
        check(cache.exists() and cache.read_bytes() == FATTY, "3 /unicard/cloud.tmp holds the file")
        head = card.read(128)
        check(head == FATTY[:128], "3 the MZF header read through the data port")
        card.cmd(CLOSE)
        card.cmd(OPEN, b"\x02cloud:/featured/Fatty.mzf\r")
        st = card.status()
        check(st[0] & S_ERR and st[2] == 6 and st[3] == 10 and not st[0] & S_WAIT,
              f"3 OPEN for writing: FatFs 10 at once ({st})")

        print("4 COPY from the cloud (slow): progress, busy, done")
        srv.release.clear()
        card.cmd(COPY, b"cloud:/featured/Slow.mzf\r/slow.mzf\r")
        got = None
        for _ in range(100):
            st = card.status()
            check(st[0] & S_WAIT, f"4 COPY waits ({st})")
            got = st[2]
            if got == 1000 * 100 // 8577:
                break
            card.frames(5)
        check(got == 1000 * 100 // 8577, f"4 progress in byte 2 after 1000 B of 8577 ({got})")
        card.out(P_DATA, 0x55)
        st = card.status()
        check(st[0] & S_ERR and st[2] == 5 and st[0] & S_WAIT, f"4 data write while waiting: error 5 ({st})")
        card.cmd(INFO)
        st = card.status()
        check(st[0] & S_ERR and st[2] == 5 and st[0] & S_WAIT, f"4 another command while waiting: error 5 ({st})")
        srv.release.set()
        st = card.wait("4 COPY")
        check(not st[0] & S_ERR and st[1] == COPY, f"4 COPY done ({st})")
        check((sd / "slow.mzf").read_bytes() == FATTY, "4 the target holds the file")
        card.cmd(COPY, b"/slow.mzf\rcloud:/x.mzf\r")
        st = card.status()
        check(st[0] & S_ERR and st[2] == 6 and st[3] == 10, f"4 COPY to cloud: FatFs 10 ({st})")

        print("5 STORNO while downloading: the connection closed, cloud.tmp deleted")
        srv.release.clear()
        card.cmd(OPEN, b"\x01cloud:/featured/Slow.mzf\r")
        for _ in range(100):
            if card.status()[2]:
                break
            card.frames(5)
        check(cache.exists(), "5 cloud.tmp exists while downloading")
        card.cmd(STORNO)
        st = card.status()
        check(not st[0] & (S_WAIT | S_ERR), f"5 STORNO ends the request ({st})")
        check(not cache.exists(), "5 cloud.tmp deleted")
        check(srv.wait(lambda: len(srv.aborted) == 1), "5 the card closed the connection")
        srv.release.set()

        print("6 errors: 404, timeout, too large, incomplete MZF, short body")
        card.cmd(OPEN, b"\x01cloud:/featured/No_such_file.mzf\r")
        st = card.wait("6 404")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 3, f"6 404: 7/3 ({st})")
        check(not cache.exists(), "6 404: no cloud.tmp")
        check(card.config("STATUS").get("CLOUD") == "OK", "6 404: the server answered, CLOUD=OK")
        srv.release.clear()     # mlčící server drží spojení do release
        card.cmd(FILELIST, b"cloud:/mute\r")
        card.frames(490)
        st = card.status()
        check(st[0] & S_WAIT, f"6 mute server: still waiting after 9.8 s ({st})")
        card.frames(30)
        st = card.status()
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 2 and not st[0] & S_WAIT, f"6 mute server: 7/2 after 10.4 s ({st})")
        check(card.config("STATUS").get("CLOUD") == "FAIL", "6 the server did not answer: CLOUD=FAIL")
        srv.release.set()
        card.cmd(FILELIST, b"cloud:/big\r")
        st = card.wait("6 big listing")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 4, f"6 listing over 8 KB: 7/4 ({st})")
        card.cmd(COPY, b"cloud:/featured/Broken.mzf\r/broken.mzf\r")
        st = card.wait("6 incomplete MZF")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 7, f"6 incomplete MZF: 7/7 ({st})")
        check(not (sd / "broken.mzf").exists(), "6 incomplete MZF: the target deleted")
        card.cmd(COPY, b"cloud:/featured/Short.mzf\r/short.mzf\r")
        st = card.wait("6 short body")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 3, f"6 Content-Length not delivered: 7/3 ({st})")
        check(not (sd / "short.mzf").exists(), "6 short body: the target deleted")
        card.cmd(COPY, b"cloud:/featured/A very long name of a game.mzf\r/small.mzf\r")
        st = card.wait("6 Content-Length")
        check(not st[0] & S_ERR and (sd / "small.mzf").read_bytes() == SMALL, f"6 Content-Length body ok ({st})")

        print("7 the background check again after 60 s")
        before = srv.count("list", "/")
        check(before == 2, f"7 no extra check yet: the first check and FILELIST cloud:/ ({before})")
        card.frames(60 * 50 + 50)
        check(srv.wait(lambda: srv.count("list", "/") == before + 1), f"7 one more check ({srv.count('list', '/')})")
        wait_cloud(card, "OK", "7 after the check")

        print("8 a snapshot while downloading: the connection fails, 7/3, target deleted")
        srv.release.clear()
        card.cmd(COPY, b"cloud:/featured/Slow.mzf\r/snap.mzf\r")
        for _ in range(100):
            if card.status()[2]:
                break
            card.frames(5)
        snap = emu.call("snapshot_save_buffer", {"description": "cloud"})["bytes_b64"]
        emu.call("snapshot_load_buffer", {"bytes_b64": snap})
        card.frames(3)
        st = card.wait("8 after the load")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 3, f"8 after the load: 7/3 ({st})")
        check(not (sd / "snap.mzf").exists(), "8 the partial target deleted")
        check(srv.wait(lambda: len(srv.aborted) == 2), "8 the old connection is closed")
        srv.release.set()

        print("9 the cable out: CLOUD=OFF, no cloud:, 7/1")
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
        card.frames(60)
        check(card.config("STATUS").get("CLOUD") == "OFF", "9 STATUS CLOUD=OFF")
        check(card.listvol() == b"sd:\r", "9 LISTVOL without cloud:")
        check(not card.info()[3] & 0x01, "9 INFO without 01h")
        card.cmd(FILELIST, b"cloud:/\r")
        st = card.status()
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 1 and not st[0] & S_WAIT, f"9 FILELIST: 7/1 at once ({st})")
    finally:
        srv.release.set()
        emu.close()


def test_default_offline(exe, tmp, srv):
    print("10 the default server offline: CLOUD=FAIL, 7/1")
    before = len(srv.requests)
    emu, card, _ = start(exe, tmp, "default")
    try:
        check(card.info()[3] & 0x01, "10 INFO byte 3 has the cloud with the default server")
        check(card.config("STATUS").get("CLOUD") == "WAIT", "10 STATUS CLOUD=WAIT before the check")
        card.frames(100)
        check(card.config("STATUS").get("CLOUD") == "FAIL", "10 STATUS CLOUD=FAIL (the name does not resolve)")
        card.cmd(FILELIST, b"cloud:/\r")
        st = card.wait("10 FILELIST")
        check(st[0] & S_ERR and st[2] == 7 and st[3] == 1, f"10 FILELIST: 7/1 ({st})")
        check(len(srv.requests) == before, "10 nothing reached the local server")
    finally:
        emu.close()


def test_readonly(exe, tmp, srv):
    print("11 Read-only SD: OPEN and COPY from the cloud fail at once, the SD unchanged")
    emu, card, sd = start(exe, tmp, "ro", f"CLOUDHOST=127.0.0.1:{srv.port}\r\n", readonly=True,
                          files={"keep.bin": b"keep"})
    try:
        tree = sd_tree(sd)
        before = srv.count("download")
        card.cmd(OPEN, b"\x01cloud:/featured/Fatty.mzf\r")
        st = card.status()
        check(st[0] & S_ERR and st[2] == 6 and st[3] == 10 and not st[0] & S_WAIT, f"11 OPEN: FatFs 10 at once ({st})")
        card.cmd(COPY, b"cloud:/featured/Fatty.mzf\r/fatty.mzf\r")
        st = card.status()
        check(st[0] & S_ERR and st[2] == 6 and st[3] == 10 and not st[0] & S_WAIT, f"11 COPY: FatFs 10 at once ({st})")
        card.cmd(FILELIST, b"cloud:/\r")
        st = card.wait("11 FILELIST")
        check(not st[0] & S_ERR and len(card.records()) == 3, f"11 the listing works ({st})")
        card.frames(20)
        check(srv.count("download") == before, "11 no download request reached the server")
        check(sd_tree(sd) == tree, "11 the SD is unchanged")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    srv = server()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-cloud-") as td:
            tmp = Path(td)
            test_cloud(exe, tmp, srv)
            test_default_offline(exe, tmp, srv)
            test_readonly(exe, tmp, srv)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        srv.close()
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
