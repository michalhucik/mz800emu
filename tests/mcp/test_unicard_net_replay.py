#!/usr/bin/env python3
"""Síť karty Unicard v záznamu vstupů: záznam faktů a přehrání bez sítě (E7b-2, E7b-3).

Kartu (firmware uc3-0.37) ovládá program na MZ v RAM od 3000h přes porty karty
(50h, 51h): DNSREQ ``ECHO.TEST`` (testovací tabulka jmen hostitele ->
127.0.0.1), TCPIP z výsledku DNSRES, TCPPORT echo serveru testu, TCPOPEN,
TCPSEND ``hello`` s okamžitým odesláním, pak smyčka asi po snímku: TCPSTATUS
do 3810h, přijatá data (TCPRECV) za sebou od 3900h (ukazatel 3820h); 30.
průchod pošle ``second``, 60. průchod spojení zavře (TCPCLOSE). Linka karty
je před startem programu nahoře (kontrola linky 1 s po zapnutí karty).

  1. záznam (kabel zapojený, loopback povolený, offline): po zavření spojení
     se kabel vytáhne a zase zapojí přes ``settings_set`` (fakty LINK);
     v ``inputs.jsonl`` jsou události ``unicard_net`` (dns, conn, data
     base64, sent, link 0 a 1), v manifestu ``unicard_net_cable`` 1
     a ``unicard_net_state``; program přijal ``hellosecond``,
  2. přehrání v novém procesu: echo server dál naslouchá a tabulka jmen je
     tatáž, ale vrstva soket neotevře (server nepřijme žádné další
     spojení); konec ``replay_end`` bez odchýlení a rozjetí hashů, RAM
     programu i otisk stroje na konci shodné se záznamem; ``settings_set``
     kabelu za přehrávání odmítnut,
  3. starší záznam (kabel vytažený, manifest bez ``unicard_net_cable``
     a ``unicard_net_state``, bez událostí ``unicard_net``): přehraje se do
     konce s linkou 0 bez odchýlení,
  4. strop dat sítě v záznamu (``MZ800EMU_REPLAY_UNICARD_NET_LIMIT=3``):
     data nad strop se nedoručí, spojení padá (program vidí stav 3), fakt
     ``fail`` s hodnotou 2, v manifestu varování; přehrání dá týž otisk,
  5. načtení snapshotu živě: otevřené spojení padá (program vidí stav 3),
  6. krok zpět (historie ``ALWAYS``) přes síťovou aktivitu: síť osu
     nepřeruší (žádný řez), ``replay_goto`` před připojení ukáže stav bez
     dat, ``replay_goto`` na konec osy přehraje fakty z osy (stejný stav,
     žádné nové spojení na server); na konci osy spojení pokračuje živě
     (data, která server mezitím poslal, přijdou); po ``step_back``
     v minulosti živá data čekají a běh přes bod kroku zpět spojení
     převezme (data přijdou, pořád jedno spojení),
  7. zásah v minulosti (``mem_write`` s ``on_history_change: truncate``):
     pokračování z minulosti = výpadek, program vidí stav 3; osa běží dál,
  8. nastavení DHCP v záznamu: karta s ``DHCP=1`` dostane adresu za
     záznamu (kabel zapojený až za záznamu); manifest nese
     ``unicard_net_dhcp`` z INI; přehrání s jiným INI ``net_dhcp_*`` bez
     odchýlení se stejným otiskem stroje; manifest s jinou adresou dá na
     konci jiný stav karty (hashe záznamu stav karty nenesou, otisk stroje
     ano); záznam bez klíče (starší) se přehraje s výchozími hodnotami, ne
     s INI.
  9. NTP v záznamu (E7b-6): program od resetu nastaví hodiny karty na rok
     2000, NTP je po lince nastaví (jméno serveru přes tabulku jmen, čas
     UTC ze základu záznamu a ``rtc_utc_offset`` v manifestu, pásmo
     z ``TIMEZONE``); hodiny karty (RTCGETD a RTCGETT po otisku) = UTC
     hostitele + CET nebo CEST; přehrání dá týž otisk stroje i hodiny;
     manifest s ``rtc_utc_offset`` + 1 h dá hodiny o hodinu dřív a jiný
     otisk (otisk stroje hodiny karty nese).
  10. kabel v historii (E7b-7): vytažení kabelu (``settings_set``) osu
     nepřeruší (fakt LINK se zapíše do osy), goto před vytažení dá stav
     s linkou, goto na konec týž stav jako živě; v minulosti kabel chce
     ``on_history_change``, s ním osu zkrátí a pokračuje živě bez řezu.

Na kódu před E7b-3 selže bod 1 (modul se k vrstvě hostitele nepřipojuje,
DNSREQ skončí stavem 1 a TCPOPEN stavem 3, žádná událost ``unicard_net``),
před E7b-3b body 6 (síť osu řeže, cíl před připojením leží před začátkem
historie) a 8 (manifest bez ``unicard_net_dhcp``, přehrání podle INI).
Procesy běží izolovaně (vlastní INI, ``--no-save-ini``); zabíjí se jen
vlastní PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import datetime
import json
import os
import socket
import sys
import tempfile
import threading
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back import call_err, step_back  # noqa: E402

#: Interval hashů záznamu (snímky).
HASH_INTERVAL = 5
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000
#: Adresa programu.
ADDR = 0x3000
#: Oblast výsledků programu (DNSRES 3800h, TCPSTATUS 3810h, ukazatel 3820h, data od 3900h).
RES = 0x3800
RES_LEN = 0x200


def assemble(port):
    """Program na MZ (strojový kód Z80) pro echo server na portu `port`."""
    items = []

    def b(*xs):
        items.append(bytes(xs))

    def lbl(name):
        items.append(("L", name))

    def jr(op, name):
        items.append(("R", op, name))

    def ab(op, name):
        items.append(("A", op, name))

    lo, hi = port & 0xFF, port >> 8
    b(0xF3)                                 # DI
    b(0x31, 0xF0, 0x37)                     # LD SP,37F0h
    b(0x21, 0x00, 0x39, 0x22, 0x20, 0x38)   # LD HL,3900h; LD (3820h),HL
    b(0x21, 0x00, 0x00, 0x22, 0x22, 0x38)   # LD HL,0; LD (3822h),HL
    b(0x3E, 0x88, 0xD3, 0x50)               # DNSREQ
    ab(0x21, "name")                        # LD HL,name
    lbl("s1")
    b(0x7E, 0xD3, 0x51, 0x23, 0xFE, 0x0D)   # LD A,(HL); OUT (51h),A; INC HL; CP 0Dh
    jr(0x20, "s1")
    lbl("p1")
    b(0x3E, 0x89, 0xD3, 0x50)               # DNSRES
    b(0x21, 0x00, 0x38, 0x06, 0x05)         # LD HL,3800h; LD B,5
    lbl("p1r")
    b(0xDB, 0x51, 0x77, 0x23)               # IN A,(51h); LD (HL),A; INC HL
    jr(0x10, "p1r")                         # DJNZ
    b(0x3A, 0x00, 0x38, 0xFE, 0x01)         # LD A,(3800h); CP 1
    jr(0x28, "p1")
    b(0xFE, 0x02)                           # CP 2
    ab(0xC2, "loop")                        # JP NZ,loop (bez adresy jen stav)
    b(0x3E, 0x81, 0xD3, 0x50)               # TCPIP
    b(0x21, 0x01, 0x38, 0x06, 0x04)         # LD HL,3801h; LD B,4
    lbl("t1")
    b(0x7E, 0xD3, 0x51, 0x23)
    jr(0x10, "t1")
    b(0x3E, 0x82, 0xD3, 0x50, 0x3E, lo, 0xD3, 0x51, 0x3E, hi, 0xD3, 0x51)   # TCPPORT
    b(0x3E, 0x83, 0xD3, 0x50)               # TCPOPEN
    lbl("w1")
    ab(0xCD, "status")
    b(0x3A, 0x11, 0x38, 0xFE, 0x01)         # LD A,(3811h); CP 1
    jr(0x28, "w1")
    ab(0x21, "hello")
    b(0x06, 0x05)
    ab(0xCD, "send")
    lbl("loop")
    ab(0xCD, "status")
    b(0x3A, 0x12, 0x38, 0x4F, 0x3A, 0x13, 0x38, 0xB1)   # LD A,(3812h); LD C,A; LD A,(3813h); OR C
    jr(0x28, "norx")
    b(0x3E, 0x86, 0xD3, 0x50, 0x3E, 0x20, 0xD3, 0x51, 0xAF, 0xD3, 0x51)    # TCPRECV 32
    b(0xDB, 0x51, 0x47, 0xDB, 0x51, 0x78, 0xB7)         # IN A,(51h); LD B,A; IN A,(51h); LD A,B; OR A
    jr(0x28, "norx")
    b(0x2A, 0x20, 0x38)                     # LD HL,(3820h)
    lbl("r1")
    b(0xDB, 0x51, 0x77, 0x23)
    jr(0x10, "r1")
    b(0x22, 0x20, 0x38)                     # LD (3820h),HL
    lbl("norx")
    b(0x2A, 0x22, 0x38, 0x23, 0x22, 0x22, 0x38)         # počítadlo průchodů
    b(0x7C, 0xB7)                           # LD A,H; OR A
    jr(0x20, "dly")
    b(0x7D, 0xFE, 30)                       # LD A,L; CP 30
    jr(0x20, "c2")
    ab(0x21, "second")
    b(0x06, 0x06)
    ab(0xCD, "send")
    jr(0x18, "dly")
    lbl("c2")
    b(0xFE, 60)
    jr(0x20, "dly")
    b(0x3E, 0x84, 0xD3, 0x50)               # TCPCLOSE
    lbl("dly")
    b(0x21, 0x28, 0x0A)                     # LD HL,2600 (asi snímek)
    lbl("d1")
    b(0x2B, 0x7C, 0xB5)
    jr(0x20, "d1")
    ab(0xC3, "loop")
    lbl("status")
    b(0x3E, 0x80, 0xD3, 0x50, 0x21, 0x10, 0x38, 0x06, 0x0A)
    lbl("st1")
    b(0xDB, 0x51, 0x77, 0x23)
    jr(0x10, "st1")
    b(0xC9)
    lbl("send")                             # HL = data, B = délka (s okamžitým odesláním)
    b(0x3E, 0x85, 0xD3, 0x50, 0x78, 0xD3, 0x51, 0x3E, 0x80, 0xD3, 0x51)
    lbl("sd1")
    b(0x7E, 0xD3, 0x51, 0x23)
    jr(0x10, "sd1")
    b(0xC9)
    lbl("name")
    items.append(b"ECHO.TEST\r")
    lbl("hello")
    items.append(b"hello")
    lbl("second")
    items.append(b"second")

    labels, pc = {}, ADDR
    for it in items:
        if isinstance(it, bytes):
            pc += len(it)
        elif it[0] == "L":
            labels[it[1]] = pc
        elif it[0] == "R":
            pc += 2
        else:
            pc += 3
    out, pc = bytearray(), ADDR
    for it in items:
        if isinstance(it, bytes):
            out += it
            pc += len(it)
        elif it[0] == "R":
            d = labels[it[2]] - (pc + 2)
            assert -128 <= d <= 127, it
            out += bytes((it[1], d & 0xFF))
            pc += 2
        elif it[0] == "A":
            a = labels[it[2]]
            out += bytes((it[1], a & 0xFF, a >> 8))
            pc += 3
    return bytes(out)


class EchoServer:
    """Echo server na 127.0.0.1 ve vláknech; počítá přijatá spojení, umí poslat data sám."""

    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(8)
        self.port = self.sock.getsockname()[1]
        self.accepted = 0
        self.conns = []
        self.lock = threading.Lock()
        self.stop = False
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while not self.stop:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            with self.lock:
                self.accepted += 1
                self.conns.append(c)
            threading.Thread(target=self._echo, args=(c,), daemon=True).start()

    @staticmethod
    def _echo(c):
        try:
            while True:
                d = c.recv(4096)
                if not d:
                    break
                c.sendall(d)
        except OSError:
            pass

    def push(self, data):
        """Pošle data do všech otevřených spojení (bez žádosti klienta)."""
        with self.lock:
            for c in self.conns:
                try:
                    c.sendall(data)
                except OSError:
                    pass

    def close(self):
        self.stop = True
        self.sock.close()
        with self.lock:
            for c in self.conns:
                try:
                    c.close()
                except OSError:
                    pass


def _ini(tmp, name, history="OFF", cable=1, dhcp=None, netcfg=None):
    """INI: karta uc3-0.37, kabel podle `cable`, loopback povolený.

    `dhcp` = slovník klíčů ``net_dhcp_*`` (bez předpony): SD dostane
    ``unicard/network.cfg`` s ``DHCP=1`` a INI tyto klíče. `netcfg` = jiný
    obsah ``unicard/network.cfg`` (bytes, jen bez `dhcp`).
    """
    cfg = tmp / name
    cfg.mkdir()
    sd = tmp / f"sd-{name}"
    sd.mkdir()
    extra = ""
    if dhcp is not None:
        (sd / "unicard").mkdir()
        (sd / "unicard" / "network.cfg").write_bytes(b"DHCP=1\r\n")
        extra = "".join(f"net_dhcp_{k} = {v}\n" for k, v in dhcp.items())
    elif netcfg is not None:
        (sd / "unicard").mkdir()
        (sd / "unicard" / "network.cfg").write_bytes(netcfg)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[REPLAY]\nhistory = {history}\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.37\n"
                   f"sd_root = {sd}\nruntime_check_on_connect = 0\n"
                   f"net_cable = {cable}\nnet_allow_loopback = 1\n" + extra, encoding="utf-8")
    return cfg, ini


def start(exe, tmp, name, limit=None, history="OFF", cable=1, dhcp=None, netcfg=None):
    """Emulátor offline s tabulkou jmen echo.test (prostředí jen pro tento proces)."""
    env = {"MZ800EMU_UNICARD_NET": "offline",
           "MZ800EMU_UNICARD_NET_HOSTS": "echo.test=127.0.0.1"}
    if limit is not None:
        env["MZ800EMU_REPLAY_UNICARD_NET_LIMIT"] = str(limit)
    saved = {k: os.environ.get(k) for k in list(env) + ["MZ800EMU_REPLAY_UNICARD_NET_LIMIT"]}
    os.environ.pop("MZ800EMU_REPLAY_UNICARD_NET_LIMIT", None)
    os.environ.update(env)
    try:
        cfg, ini = _ini(tmp, name, history, cable, dhcp, netcfg)
        return PipeEmu(exe, cfg, ini)
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def load_program(emu, port):
    """Linka karty nahoře (1,4 s od zapnutí), program v RAM, PC na začátek."""
    emu.call("pause")
    emu.call("reset")
    emu.call("run", {"frames": 70}, timeout=60)
    emu.call("mem_write", {"addr": ADDR, "data_hex": assemble(port).hex().upper()})
    emu.call("set_register", {"reg": "PC", "value": ADDR})


def res(emu):
    """Oblast výsledků programu (bytes)."""
    return base64.b64decode(emu.call("mem_read", {"addr": RES, "len": RES_LEN})["data_b64"])


def received(r):
    """Data, která program přijal (od 3900h po ukazatel 3820h)."""
    ptr = r[0x20] | (r[0x21] << 8)
    return r[0x100:ptr - RES] if RES + 0x100 <= ptr <= RES + RES_LEN else b"?"


def tcp_state(r):
    """Stav spojení z posledního TCPSTATUS programu."""
    return r[0x11]


def events(rec):
    with zipfile.ZipFile(rec) as z:
        return [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]


def manifest(rec):
    with zipfile.ZipFile(rec) as z:
        return json.loads(z.read("manifest.json").decode())


def record(exe, tmp, name, port, rec, frames=110, cable_toggle=False, limit=None, cable=1):
    """Záznam běhu programu; vrátí (otisk stroje, oblast výsledků) na konci."""
    emu = start(exe, tmp, name, limit=limit, cable=cable)
    try:
        emu.call("set_speed", {"mode": "normal"})
        load_program(emu, port)
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": f"unicard net {name}"})
        check(st.get("mode") == "recording", f"{name}: recording started")
        if cable_toggle:
            emu.call("run", {"frames": frames - 20}, timeout=120)
            emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
            emu.call("run", {"frames": 5}, timeout=60)
            emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true"})
            emu.call("run", {"frames": 15}, timeout=60)
        else:
            emu.call("run", {"frames": frames}, timeout=120)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
        return emu.call("machine_hash", {})["sha256"], res(emu)
    finally:
        emu.close()


def play(exe, tmp, name, rec, refuse_cable=False, dhcp=None, probe=None):
    """Přehrání v novém procesu; vrátí (otisk stroje, oblast výsledků) na konci.

    S `probe` (funkce nad emulátorem, volá se až po otisku) vrátí trojici
    (otisk stroje, oblast výsledků, výsledek `probe`).
    """
    emu = start(exe, tmp, name, dhcp=dhcp)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", f"{name}: playback started")
        if refuse_cable:
            err = call_err(emu, "settings_set", {"key": "UNICARD/net_cable", "value": "false"})
            check("played" in err, f"{name}: the cable cannot change while a replay is played ({err})")
            emu.call("run", {})
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
        reason = (w.get("record") or {}).get("reason")
        st = emu.call("replay_status")
        check(w.get("done") is True and reason == "replay_end",
              f"{name}: playback ended ({reason}: {st.get('outcome_message')})")
        check(st.get("outcome") == "ended" and st.get("deviated") is False,
              f"{name}: no desync, no deviation ({st.get('outcome')}, {st.get('outcome_message')})")
        h, r = emu.call("machine_hash", {})["sha256"], res(emu)
        return (h, r) if probe is None else (h, r, probe(emu))
    finally:
        emu.close()


def run_until(emu, pred, what, tries=60):
    """Běží po 5 snímcích, dokud oblast výsledků nesplní podmínku."""
    for _ in range(tries):
        if pred(res(emu)):
            return
        emu.call("run", {"frames": 5}, timeout=60)
        time.sleep(0.02)
    check(False, what)


def test_record_play(exe, tmp, srv):
    print("1-2 record the program with a cable toggle, play back without network")
    rec = tmp / "net.mzr"
    h_rec, r_rec = record(exe, tmp, "rec", srv.port, rec, frames=110, cable_toggle=True)
    check(received(r_rec) == b"hellosecond", f"1 the program received the echo ({received(r_rec)!r})")
    check(tcp_state(r_rec) == 0, f"1 the program closed the connection (state {tcp_state(r_rec)})")
    ev = [e for e in events(rec) if e.get("k") == "unicard_net"]
    kinds = [e.get("e") for e in ev]
    check(srv.accepted == 1, f"1 the card connected to the echo server once ({srv.accepted})")
    check(all(k in kinds for k in ("dns", "conn", "data", "sent")),
          f"1 unicard_net events dns, conn, data, sent ({kinds})")
    links = [e.get("v") for e in ev if e.get("e") == "link"]
    check(links == [0, 1], f"1 the cable change while recording is a link fact ({links})")
    data = b"".join(base64.b64decode(e["d"]) for e in ev if e.get("e") == "data")
    check(data == b"hellosecond", f"1 the received data are in the recording ({data!r})")
    check(all(e.get("at") == "b" for e in ev), "1 unicard_net events are at the frame boundary")
    m = manifest(rec)
    check(m.get("unicard_net_cable") == 1 and m.get("unicard_net_state"),
          f"1 manifest has unicard_net_cable 1 and unicard_net_state ({m.get('unicard_net_cable')})")

    h_play, r_play = play(exe, tmp, "play", rec, refuse_cable=True)
    check(srv.accepted == 1, f"2 playback opened no socket (server connections {srv.accepted})")
    check(r_play == r_rec, f"2 program results of the playback equal the recording ({received(r_play)!r})")
    check(h_rec == h_play, "2 machine hash at the end of the playback equals the recording")


def test_old_recording(exe, tmp, srv):
    print("3 older recording without the network keys plays back with link 0")
    rec = tmp / "nocable.mzr"
    before = srv.accepted
    h_rec, r_rec = record(exe, tmp, "nocable", srv.port, rec, frames=60, cable=0)
    check(srv.accepted == before, "3 without the cable the card opened no socket")
    check(r_rec[0] == 1, f"3 without the link the DNS query is still running (state {r_rec[0]})")
    check(manifest(rec).get("unicard_net_cable") == 0, "3 manifest has unicard_net_cable 0")
    old = tmp / "old.mzr"
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(old, "w", zipfile.ZIP_DEFLATED) as zo:
        for item in zi.infolist():
            data = zi.read(item.filename)
            if item.filename == "manifest.json":
                m = json.loads(data.decode())
                m.pop("unicard_net_cable", None)
                m.pop("unicard_net_state", None)
                data = json.dumps(m).encode()
            elif item.filename == "inputs.jsonl":
                lines = [l for l in data.decode().splitlines() if l.strip() and '"unicard_net"' not in l]
                data = ("\n".join(lines) + "\n").encode()
            zo.writestr(item.filename, data)
    h_play, r_play = play(exe, tmp, "old", old)
    check(h_play == h_rec and r_play == r_rec, "3 the older recording plays back with the same hash")


def _hooks_missing():
    """True = binárka je sestavená bez testovacích háčků (MZ_TEST_HOOKS=OFF, ctest předá 0)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"


def test_limit(exe, tmp, srv):
    print("4 network data limit while recording: outage and warning")
    if _hooks_missing():
        # snížený strop z MZ800EMU_REPLAY_UNICARD_NET_LIMIT je jen v binárce s háčky
        print("  SKIP: built without test hooks (MZ_TEST_HOOKS=OFF)")
        return
    rec = tmp / "limit.mzr"
    before = srv.accepted
    h_rec, r_rec = record(exe, tmp, "limit", srv.port, rec, frames=50, limit=3)
    check(srv.accepted == before + 1, "4 the card connected")
    check(received(r_rec) == b"", f"4 data over the limit are not delivered ({received(r_rec)!r})")
    check(tcp_state(r_rec) == 3, f"4 the program sees the connection failed (state {tcp_state(r_rec)})")
    ev = [e for e in events(rec) if e.get("k") == "unicard_net"]
    check(any(e.get("e") == "fail" and e.get("v") == 2 for e in ev), f"4 fail fact with reset ({ev})")
    w = manifest(rec).get("warnings") or []
    check(any("network data exceeded" in x for x in w), f"4 warning in the manifest ({w})")
    h_play, r_play = play(exe, tmp, "limit-play", rec)
    check(h_play == h_rec and r_play == r_rec, "4 playback gives the same hash and program results")


def test_snapshot_outage(exe, tmp, srv):
    print("5 loading a snapshot live: the open connection fails")
    emu = start(exe, tmp, "snap")
    try:
        load_program(emu, srv.port)
        run_until(emu, lambda r: received(r) == b"hello", "5 echo data arrived")
        check(tcp_state(res(emu)) == 2, "5 connected before the snapshot")
        snap = emu.call("snapshot_save_buffer", {"description": "net"})["bytes_b64"]
        emu.call("snapshot_load_buffer", {"bytes_b64": snap})
        emu.call("run", {"frames": 3}, timeout=60)
        check(tcp_state(res(emu)) == 3, f"5 after the load the connection failed (state {tcp_state(res(emu))})")
    finally:
        emu.close()


def ticks(emu):
    """Emulovaný čas v taktech (pro replay_goto)."""
    return int(emu.call("state_observe", {"windows": []})["time"]["ticks"])


def hist(emu):
    """Objekt history z history_info."""
    return emu.call("history_info")["history"]


def goto(emu, t):
    """replay_goto na čas t na ose historie."""
    return emu.call("replay_goto", {"t": t, "timeout_ms": 20000}, timeout=40)


def parts(emu):
    """Části otisku stroje bez periph (instruction_addr se liší podle toho, kde pauza vznikla)."""
    p = emu.call("machine_hash", {})["parts"]
    return {k: v for k, v in p.items() if k != "periph"}


def test_history(exe, tmp, srv):
    print("6 step back over network activity: facts replay from the history, the connection goes on at the end")
    emu = start(exe, tmp, "hist", history="ALWAYS")
    try:
        load_program(emu, srv.port)
        t0 = ticks(emu)
        cuts = hist(emu)["cuts"]
        accepted = srv.accepted
        run_until(emu, lambda r: received(r) == b"hello", "6 echo data arrived")
        emu.call("run", {"frames": 10}, timeout=60)
        check(srv.accepted == accepted + 1, "6 the card connected to the echo server")
        end_res, end_parts = res(emu), parts(emu)
        h = hist(emu)
        check(h["active"] and h["cuts"] == cuts and h["begin_reason"] != "unicard_net",
              f"6 the network does not cut the history ({h['cuts']} cuts, begin {h['begin_reason']})")
        goto(emu, t0)
        check(hist(emu)["past"], "6 goto before the connection moved into the past")
        check(b"hello" not in received(res(emu)), "6 before the connection the program has no data")
        goto(emu, hist(emu)["end_t"])
        check(res(emu) == end_res and parts(emu) == end_parts,
              "6 replaying the network facts from the history gives the same state at the end")
        check(srv.accepted == accepted + 1, f"6 the replay opened no socket (server connections {srv.accepted})")
        srv.push(b"push")
        time.sleep(0.3)
        run_until(emu, lambda r: b"push" in received(r),
                  "6 after the end of the history the connection goes on live (pushed data arrive)")
        check(tcp_state(res(emu)) == 2, f"6 the connection is still open (state {tcp_state(res(emu))})")
        check(not hist(emu)["past"], "6 the history is live again")
        step_back(emu, 50000)
        check(hist(emu)["past"], "6 step back moved into the past again")
        srv.push(b"more")
        time.sleep(0.3)
        emu.call("run", {"frames": 1}, timeout=60)
        check(b"more" not in received(res(emu)), "6 in the past the live data wait")
        run_until(emu, lambda r: b"more" in received(r),
                  "6 running over the point of the step back continues the connection (data arrive)")
        check(tcp_state(res(emu)) == 2 and srv.accepted == accepted + 1,
              f"6 still the same open connection (state {tcp_state(res(emu))}, server connections {srv.accepted})")
    finally:
        emu.close()


def test_history_truncate(exe, tmp, srv):
    print("7 continuing from the past: the connection of the dropped future fails")
    emu = start(exe, tmp, "trunc", history="ALWAYS")
    try:
        load_program(emu, srv.port)
        run_until(emu, lambda r: received(r) == b"hello", "7 echo data arrived")
        t1 = ticks(emu)
        emu.call("run", {"frames": 10}, timeout=60)
        goto(emu, t1)
        check(hist(emu)["past"] and tcp_state(res(emu)) == 2, "7 in the past the connection is open")
        emu.call("mem_write", {"addr": 0x3F00, "data_hex": "55", "on_history_change": "truncate"})
        emu.call("run", {"frames": 5}, timeout=60)
        h = hist(emu)
        check(not h["past"] and h["active"], "7 the history goes on live after the write")
        check(tcp_state(res(emu)) == 3, f"7 the connection failed like an outage (state {tcp_state(res(emu))})")
    finally:
        emu.close()


def test_history_cable(exe, tmp, srv):
    print("10 the cable in the history: a LINK fact, no cut; a step back replays it")
    emu = start(exe, tmp, "cable", history="ALWAYS")
    try:
        load_program(emu, srv.port)
        run_until(emu, lambda r: received(r) == b"hello", "10 echo data arrived")
        h = hist(emu)
        cuts, begin = h["cuts"], h["begin_reason"]
        ta, pa = ticks(emu), parts(emu)
        emu.call("run", {"frames": 5}, timeout=60)
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
        emu.call("run", {"frames": 20}, timeout=60)
        h = hist(emu)
        check(h["active"] and h["cuts"] == cuts and h["begin_reason"] == begin,
              f"10 unplugging the cable does not cut the history ({h['cuts']} cuts, begin {h['begin_reason']})")
        te, pe = h["end_t"], parts(emu)
        check(pe["unicard"] != pa["unicard"], "10 the card state changed after unplugging the cable")
        goto(emu, ta)
        check(hist(emu)["past"] and parts(emu) == pa,
              "10 goto before the unplugging gives the state from before (the card still has the link)")
        goto(emu, te)
        check(parts(emu) == pe, "10 replaying the LINK fact from the history gives the same state at the end")
        goto(emu, ta)
        err = call_err(emu, "settings_set", {"key": "UNICARD/net_cable", "value": "true"})
        check("on_history_change" in err, f"10 in the past the cable needs on_history_change ({err})")
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true", "on_history_change": "truncate"})
        h = hist(emu)
        check(h["active"] and not h["past"] and h["cuts"] == cuts,
              f"10 plugging the cable in the past truncates the history and goes on live without a cut "
              f"(active {h['active']}, past {h['past']}, {h['cuts']} cuts)")
        emu.call("run", {"frames": 5}, timeout=60)
        h = hist(emu)
        check(h["active"] and h["cuts"] == cuts and h["begin_reason"] == begin,
              f"10 the history goes on from the same beginning ({h['cuts']} cuts, begin {h['begin_reason']})")
    finally:
        emu.close()


#: Nastavení DHCP při záznamu (bod 8).
DHCP_A = {"ip": "10.1.2.3", "netmask": "255.0.0.0", "gateway": "10.0.0.1", "dns": "10.0.0.53", "dns2": "10.0.0.54"}
#: Jiné nastavení při přehrání (bod 8).
DHCP_B = {"ip": "172.16.5.6", "netmask": "255.255.0.0", "gateway": "172.16.0.1", "dns": "172.16.0.53", "dns2": "0.0.0.0"}


def record_dhcp(exe, tmp, name, rec, dhcp):
    """Záznam: karta s DHCP=1 bez kabelu, kabel se zapojí za záznamu; vrátí otisk stroje."""
    emu = start(exe, tmp, name, cable=0, dhcp=dhcp)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 10}, timeout=60)
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": f"unicard dhcp {name}"})
        check(st.get("mode") == "recording", f"{name}: recording started")
        emu.call("run", {"frames": 10}, timeout=60)
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true"})
        emu.call("run", {"frames": 200}, timeout=120)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
        return emu.call("machine_hash", {})["sha256"]
    finally:
        emu.close()


def rewrite_manifest(src, dst, fn):
    """Kopie záznamu s manifestem upraveným funkcí fn(dict)."""
    with zipfile.ZipFile(src) as zi, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zo:
        for item in zi.infolist():
            data = zi.read(item.filename)
            if item.filename == "manifest.json":
                m = json.loads(data.decode())
                fn(m)
                data = json.dumps(m).encode()
            zo.writestr(item.filename, data)


def test_dhcp(exe, tmp):
    print("8 DHCP settings in the recording: playback with another INI does not deviate")
    rec = tmp / "dhcp.mzr"
    h_rec = record_dhcp(exe, tmp, "dhcp-rec", rec, DHCP_A)
    m = manifest(rec)
    check(m.get("unicard_net_dhcp") == DHCP_A, f"8 manifest has unicard_net_dhcp from the INI ({m.get('unicard_net_dhcp')})")
    h_play, _ = play(exe, tmp, "dhcp-play", rec, dhcp=DHCP_B)
    check(h_play == h_rec, "8 playback with another INI net_dhcp_* gives the same machine hash")
    other = tmp / "dhcp-other.mzr"
    rewrite_manifest(rec, other, lambda mm: mm["unicard_net_dhcp"].update(ip="10.9.9.9"))
    h_other, _ = play(exe, tmp, "dhcp-other", other, dhcp=DHCP_A)
    check(h_other != h_rec, "8 a recording with another DHCP address ends with another card state "
          "(the DHCP address comes from the manifest, not from the INI)")

    print("8 an older recording without unicard_net_dhcp plays back with the default DHCP settings")
    rec2 = tmp / "dhcp-def.mzr"
    h_rec2 = record_dhcp(exe, tmp, "dhcp-def", rec2, {})
    old = tmp / "dhcp-old.mzr"
    rewrite_manifest(rec2, old, lambda mm: mm.pop("unicard_net_dhcp", None))
    h_play2, _ = play(exe, tmp, "dhcp-old-play", old, dhcp=DHCP_A)
    check(h_play2 == h_rec2, "8 the older recording plays back with the default DHCP settings, not with the INI")


#: network.cfg bodu 9: pásmo s letním časem, server NTP přes tabulku jmen testu.
NTP_NETCFG = b"TIMEZONE=CET-1CEST,M3.5.0,M10.5.0/3\r\nNTP_SERVER=echo.test\r\n"
#: Program bodu 9: DI, RTCSETD 1. 1. 2000 (hodiny nenastavené), JR $.
NTP_PROG = "F3" "3E60D350" "3E01D351" "3E01D351" "3E14D351" "18FE"
#: Snímků záznamu bodu 9. Změřeno (3 běhy, 2026-12-04): NTP přejde na SET ve snímku 52
#: od resetu (linka po 1 s = 50 snímků, pak DNS z tabulky jmen a odpověď za 50 ms);
#: běží v emulovaném čase, 150 snímků je asi trojnásobek.
NTP_FRAMES = 150


def ntp_probe(emu):
    """Stav NTP a hodiny karty (s od 1970 jako by šlo o UTC) přes porty karty.

    GETCONFIG STATUS, RTCGETD (62h) a RTCGETT (63h) mění stav karty, proto až po otisku.
    """
    from test_unicard_cloud import Card
    card = Card(emu)
    ntp = card.config("STATUS").get("NTP")
    card.cmd(0x62)
    d = card.read(3)
    card.cmd(0x63)
    tm = card.read(3)
    clk = datetime.datetime(1980 + d[2], d[1], d[0], tm[0], tm[1], tm[2],
                            tzinfo=datetime.timezone.utc).timestamp()
    return ntp, clk


def record_ntp(exe, tmp, name, rec):
    """Záznam od resetu: program nastaví hodiny na rok 2000, NTP je po lince nastaví.

    Vrátí (otisk stroje, (stav NTP, hodiny karty)) na konci záznamu.
    """
    emu = start(exe, tmp, name, netcfg=NTP_NETCFG)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "normal"})
        emu.call("reset")
        emu.call("mem_write", {"addr": ADDR, "data_hex": NTP_PROG})
        emu.call("set_register", {"reg": "PC", "value": ADDR})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": f"unicard ntp {name}"})
        check(st.get("mode") == "recording", f"{name}: recording started")
        emu.call("run", {"frames": NTP_FRAMES}, timeout=120)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
        return emu.call("machine_hash", {})["sha256"], ntp_probe(emu)
    finally:
        emu.close()


def test_ntp(exe, tmp):
    print("9 NTP in a recording: SET from the UTC base of the recording, the same machine hash on playback")
    rec = tmp / "ntp.mzr"
    h_rec, (ntp_rec, clk_rec) = record_ntp(exe, tmp, "ntp-rec", rec)
    check(ntp_rec == "SET", f"9 NTP set the card clock while recording ({ntp_rec})")
    utc = time.time()
    shift = clk_rec - utc
    check(any(abs(shift - z) < 30 for z in (3600, 7200)),
          f"9 the card clock is host UTC + CET or CEST ({shift:.0f} s)")
    m = manifest(rec)
    check(isinstance(m.get("rtc_utc_offset"), int), f"9 manifest has rtc_utc_offset ({m.get('rtc_utc_offset')})")
    h_play, _, (ntp_play, clk_play) = play(exe, tmp, "ntp-play", rec, probe=ntp_probe)
    check(h_play == h_rec, "9 playback gives the same machine hash")
    check(ntp_play == "SET" and abs(clk_play - clk_rec) < 30,
          f"9 playback sets the same card clock ({ntp_play}, {clk_play - clk_rec:.0f} s)")
    other = tmp / "ntp-other.mzr"
    rewrite_manifest(rec, other, lambda mm: mm.update(rtc_utc_offset=mm["rtc_utc_offset"] + 3600))
    h_other, _, (ntp_other, clk_other) = play(exe, tmp, "ntp-other", other, probe=ntp_probe)
    check(ntp_other == "SET" and abs(clk_other - clk_play + 3600) < 30,
          f"9 rtc_utc_offset + 1 h in the manifest: NTP sets the card clock 1 h earlier in UTC, "
          f"so the card shows 1 h earlier ({clk_other - clk_play:.0f} s)")
    check(h_other != h_rec, "9 the machine hash covers the card clock (another rtc_utc_offset, another hash)")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    srv = EchoServer()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-net-") as td:
            tmp = Path(td)
            test_record_play(exe, tmp, srv)
            test_old_recording(exe, tmp, srv)
            test_limit(exe, tmp, srv)
            test_snapshot_outage(exe, tmp, srv)
            test_history(exe, tmp, srv)
            test_history_truncate(exe, tmp, srv)
            test_dhcp(exe, tmp)
            test_ntp(exe, tmp)
            test_history_cable(exe, tmp, srv)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        srv.close()
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
