#!/usr/bin/env python3
"""Síť karty uc3-0.26 s kabelem (E7b-6): TCP a DNS jako ``emu_TCP.c`` a ``emu_DNS.c`` 0.26.

Očekávané hodnoty jsou podle zdroje vydaného firmwaru 0.26 (unicard-mk3b
``0b8374c``: ``src/emu_TCP.c``, ``emu_DNS.c``, ``main.c``, lwIP 1.4.1 ``tcp.c``
a ``dns.c``; rozbor v oddílu 17 plánu E7b). Kartu ovládá test přes porty
karty (``io_write`` a ``io_read`` na 50h a 51h, mezi příkazy běží snímky),
v bodě G program na MZ. Emulátor je v režimu offline s tabulkou jmen
``echo.test`` = 127.0.0.1, loopback povolený, servery běží na 127.0.0.1.

  A  echo: ``network.cfg`` s ``TCPADDR`` a ``TCPPORT`` (čte se při zapnutí
     karty i bez kabelu): TCPSTATUS hned po zapnutí ukazuje adresu a port;
     TCPOPEN, po navázání bajt 0 = 1 a bajt 1 = 0; TCPSEND s bitem 15,
     TCPRECV vrátí echo,
  B  ztráta nad 1 KB: server pošle 3000 B, program nečte; TCPSTATUS délka
     1024, TCPRECV vrátí prvních 1024 B, data poslaná serverem potom přijdou
     (okno se vrací hned),
  C  zavření serverem: bajt 0 = 0, buffer se dá dočíst,
  D  dva TCPOPEN za sebou: v bufferu data obou spojení; TCPCLOSE zavře jen
     uložené spojení, data sirotka chodí dál do bufferu,
  E  DNS s kabelem: jméno z tabulky stav 1, pak 2 a adresa; totéž jméno
     znovu hned 2 (cache do vypnutí karty); neznámé jméno 1, pak 3; dotaz
     bez kabelu zůstane 1 i po zapojení,
  F  10x TCPOPEN bez kabelu, zapojení, TCPOPEN na echo: bajt 0 zůstane 0
     a server spojení nedostane (pool pcb vyčerpaný ztracenými pcb),
  G  záznam programu na MZ s echo spojením a přehrání bez sítě: bez
     odchýlení, shodný otisk stroje a RAM programu; snapshot uprostřed
     spojení: po načtení bajt 0 = 0, buffer zůstane.

Na kódu před E7b-6 selže bod A (TCPSTATUS bez adresy z ``network.cfg``).
Procesy běží izolovaně (vlastní INI, ``--no-save-ini``); zabíjí se jen vlastní
PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import base64
import os
import socket
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_026_units1500 import _find_exe  # noqa: E402

#: Porty karty: příkaz / stav, data.
P_CMD, P_DATA = 0x50, 0x51
#: Příkazy karty (emu_MZFREPO.c 0.26).
TCPSTATUS, TCPIP, TCPPORT, TCPOPEN, TCPCLOSE, TCPSEND, TCPRECV = 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86
DNSREQ, DNSRES = 0x88, 0x89
FILELIST = 0x42
#: Snímků do první kontroly linky (1 s od zapnutí karty, MZ-1500 60 Hz) s rezervou.
LINK_FRAMES = 70
#: Čekání na síť (Card.wait): kroky po STEP_FRAMES snímcích s pauzou STEP_SLEEP s.
#: Změřeno (5 běhů, 2026-12-04, stroj bez zátěže): spojení, echo, 3000 B, zavření
#: serverem, dva tagy i odpověď DNS přišly do 1 až 2 snímků, nejvýš 14 ms skutečného
#: času. 100 kroků = 500 snímků a nejméně 2 s, tedy rezerva přes 100x i při make test
#: pod zátěží; chyba testu se tím prodlouží jen o pár sekund.
WAIT_TRIES = 100
STEP_FRAMES = 5
STEP_SLEEP = 0.02
#: Negativní kontroly (spojení nevznikne, dotaz neodejde): 12 kroků = 60 snímků
#: a nejméně 240 ms, 17x změřené nejdelší navázání spojení (7 ms).
IDLE_STEPS = 12
#: Interval hashů záznamu (snímky).
HASH_INTERVAL = 5
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000
#: Program na MZ a jeho výsledky (TCPSTATUS 3810h, ukazatel dat 3820h, data od 3900h).
ADDR = 0x3000
RES = 0x3800
RES_LEN = 0x200


class Server:
    """TCP server na 127.0.0.1 ve vláknech; chování nového spojení určuje `mode`.

    ``echo`` vrací data, ``burst`` pošle hned 3000 B (bajt i = i mod 251), pak
    vrací data, ``tag`` pošle hned jeden bajt ``A`` + pořadí spojení, pak vrací
    data, ``bye`` pošle ``bye`` a spojení zavře.
    """

    def __init__(self, mode="echo"):
        self.mode = mode
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.accepted = 0
        self.conns = []
        self.got = b""
        self.lock = threading.Lock()
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            with self.lock:
                self.accepted += 1
                n = self.accepted
                self.conns.append(c)
            threading.Thread(target=self._serve, args=(c, n), daemon=True).start()

    def _serve(self, c, n):
        try:
            if self.mode == "burst":
                c.sendall(bytes(i % 251 for i in range(3000)))
            elif self.mode == "tag":
                c.sendall(bytes([0x40 + n]))
            elif self.mode == "bye":
                c.sendall(b"bye")
                c.close()
                return
            while True:
                d = c.recv(4096)
                if not d:
                    break
                if self.mode == "sink":
                    with self.lock:
                        self.got += d
                    continue
                c.sendall(d)
        except OSError:
            pass

    def push(self, data):
        """Pošle data do všech spojení (bez žádosti klienta); zavřená přeskočí."""
        with self.lock:
            for c in self.conns:
                try:
                    c.sendall(data)
                except OSError:
                    pass

    def close(self):
        self.sock.close()
        with self.lock:
            for c in self.conns:
                try:
                    c.close()
                except OSError:
                    pass


class Card:
    """Karta 0.26 přes porty: příkazy, výstup, snímky."""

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

    def read(self, n):
        return bytes(self.inp(P_DATA) for _ in range(n))

    def frames(self, n):
        while n > 0:                    # run bere nejvýš 1000 snímků
            k = min(n, 1000)
            self.emu.call("run", {"frames": k}, timeout=120)
            n -= k

    def status(self):
        """TCPSTATUS: (bajt 0, bajt 1, přijato, adresa, port)."""
        self.cmd(TCPSTATUS)
        r = self.read(10)
        return r[0], r[1], r[2] | (r[3] << 8), tuple(r[4:8]), r[8] | (r[9] << 8)

    def target(self, port, ip=(127, 0, 0, 1)):
        self.cmd(TCPIP, bytes(ip))
        self.cmd(TCPPORT, bytes((port & 0xFF, port >> 8)))

    def send(self, data, now=True):
        n = len(data) | (0x8000 if now else 0)
        self.cmd(TCPSEND, bytes((n & 0xFF, n >> 8)) + data)

    def recv(self, n=253):
        """TCPRECV: nejvýš `n` bajtů (buffer parametrů má 255 B)."""
        self.cmd(TCPRECV, bytes((n & 0xFF, n >> 8)))
        h = self.read(2)
        return self.read(h[0] | (h[1] << 8))

    def recv_all(self):
        out = b""
        while True:
            d = self.recv()
            if not d:
                return out
            out += d

    def dns(self, name):
        self.cmd(DNSREQ, name.encode() + b"\r")

    def dnsres(self):
        self.cmd(DNSRES)
        r = self.read(5)
        return r[0], tuple(r[1:5])

    def wait(self, pred, what, get=None):
        """Snímky po `STEP_FRAMES` s pauzou `STEP_SLEEP`, dokud stav nesplní podmínku.

        `get` = funkce stavu (výchozí TCPSTATUS); vrací poslední stav.
        """
        get = get or self.status
        for _ in range(WAIT_TRIES):
            st = get()
            if pred(st):
                return st
            self.frames(STEP_FRAMES)
            time.sleep(STEP_SLEEP)
        check(False, f"{what} ({get()})")
        return None

    def idle(self, n):
        """`n` kroků po `STEP_FRAMES` s pauzou (čas pro vrstvu hostitele před negativní kontrolou)."""
        for _ in range(n):
            self.frames(STEP_FRAMES)
            time.sleep(STEP_SLEEP)


def _env_offline():
    """Prostředí procesu emulátoru: offline s tabulkou jmen echo.test."""
    return {"MZ800EMU_UNICARD_NET": "offline", "MZ800EMU_UNICARD_NET_HOSTS": "echo.test=127.0.0.1"}


def start(exe, tmp, name, cable=1, netcfg=None, history="OFF"):
    """mz1500emu s kartou uc3-0.26, kabel podle `cable`, loopback povolený, offline."""
    cfg = tmp / name
    cfg.mkdir()
    sd = tmp / f"sd-{name}"
    (sd / "unicard").mkdir(parents=True)
    if netcfg is not None:
        (sd / "unicard" / "network.cfg").write_bytes(netcfg.encode())
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[REPLAY]\nhistory = {history}\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.26\n"
                   f"sd_root = {sd}\nruntime_check_on_connect = 0\n"
                   f"net_cable = {cable}\nnet_allow_loopback = 1\n", encoding="utf-8")
    env = _env_offline()
    saved = {k: os.environ.get(k) for k in env}
    os.environ.update(env)
    try:
        emu = PipeEmu(exe, cfg, ini)
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu, Card(emu)


def test_echo_burst_close(exe, tmp):
    print("A echo with TCPADDR / TCPPORT from network.cfg")
    srv = Server("echo")
    emu, card = start(exe, tmp, "a", netcfg=f"[NETWORK]\r\nTCPADDR=127.0.0.1\r\nTCPPORT={srv.port}\r\n")
    try:
        st = card.status()
        check(st[3] == (127, 0, 0, 1) and st[4] == srv.port,
              f"A TCPSTATUS right after power on shows TCPADDR and TCPPORT from network.cfg ({st})")
        check(st[0] == 0 and st[1] == 0 and st[2] == 0, f"A not connected, nothing received ({st})")
        card.frames(LINK_FRAMES)
        card.cmd(TCPOPEN)
        st = card.wait(lambda s: s[0] == 1, "A the connection is up")
        check(st[1] == 0, f"A byte 1 stays 0 in 0.26 ({st[1]})")
        card.send(b"hello")
        card.wait(lambda s: s[2] == 5, "A the echo arrived")
        got = card.recv(32)
        check(got == b"hello", f"A TCPRECV returns the echo ({got!r})")

        print("B data over 1 KB are lost, the window comes back at once")
        srv.mode = "burst"
        card.cmd(TCPOPEN)
        card.wait(lambda s: s[0] == 1 and s[2] >= 1024, "B the burst arrived")
        card.idle(IDLE_STEPS)
        st = card.status()
        check(st[2] == 1024, f"B TCPSTATUS length is 1024 ({st[2]})")
        got = card.recv_all()
        check(got == bytes(i % 251 for i in range(1024)), f"B TCPRECV returns the first 1024 B ({len(got)} B)")
        srv.push(b"MORE")
        card.wait(lambda s: s[2] == 4, "B data sent after the burst arrive")
        got = card.recv_all()
        check(got == b"MORE", f"B later data arrive ({got!r})")

        print("C the server closes: byte 0 = 0, the buffer can still be read")
        srv.mode = "bye"
        card.cmd(TCPOPEN)
        st = card.wait(lambda s: s[0] == 0 and s[2] == 3, "C the server sent bye and closed")
        got = card.recv_all()
        check(got == b"bye", f"C the buffer is readable without a connection ({got!r})")
    finally:
        emu.close()
        srv.close()


def test_send_over_buffer(exe, tmp):
    print("H TCPSEND longer than the parameter buffer: the count as on the card, bytes past buf_byte are 00h")
    srv = Server("sink")
    emu, card = start(exe, tmp, "h")
    try:
        # Výpis adresáře naplní ukazatel a záznam za buf_byte (filebuf, filebuf_byte):
        # starý kód je pak posílal na server.
        (tmp / "sd-h" / "ABCDEFGH.TXT").write_bytes(b"x" * 1234)
        card.cmd(FILELIST, b"/\r")
        first = card.read(4)
        check(first[:1] != b"\x00", f"H FILELIST streams a record ({first!r})")
        card.frames(LINK_FRAMES)
        card.target(srv.port)
        card.cmd(TCPOPEN)
        card.wait(lambda s: s[0] == 1, "H the connection is up")
        n = 300
        # 0.26 délku nekontroluje: parametry končí prvním bajtem dat (len + 2 >= 255)
        card.cmd(TCPSEND, bytes(((n & 0xFF), (n >> 8) | 0x80, 0x5A)))
        for _ in range(WAIT_TRIES):
            with srv.lock:
                got = srv.got
            if len(got) >= n:
                break
            card.frames(STEP_FRAMES)
            time.sleep(STEP_SLEEP)
        card.idle(IDLE_STEPS)
        with srv.lock:
            got = srv.got
        check(len(got) == n, f"H the server got {n} B as from the card ({len(got)} B)")
        check(got[:1] == b"\x5a", f"H the first byte is the one sent ({got[:1]!r})")
        tail = got[253:]
        check(tail == bytes(len(tail)), f"H bytes past the 255 B parameter buffer are 00h ({tail[:16].hex()})")
    finally:
        emu.close()
        srv.close()


def test_orphan(exe, tmp):
    print("D two TCPOPEN in a row: data of both connections mix, TCPCLOSE closes only the stored one")
    srv = Server("tag")
    emu, card = start(exe, tmp, "d")
    try:
        card.frames(LINK_FRAMES)
        card.target(srv.port)
        card.cmd(TCPOPEN)
        card.cmd(TCPOPEN)
        st = card.wait(lambda s: s[0] == 1 and s[2] == 2, "D both connections sent their tag")
        got = card.recv_all()
        check(sorted(got) == [0x41, 0x42], f"D the buffer holds data of both connections ({got!r})")
        check(srv.accepted == 2, f"D the server got two connections ({srv.accepted})")
        card.cmd(TCPCLOSE)
        card.idle(IDLE_STEPS)
        st = card.status()
        check(st[0] == 0, f"D after TCPCLOSE byte 0 = 0 ({st})")
        srv.push(b"Z")
        card.wait(lambda s: s[2] == 1, "D the orphan still delivers data")
        card.idle(IDLE_STEPS)
        got = card.recv_all()
        check(got == b"Z", f"D only the orphan connection delivered ({got!r})")
    finally:
        emu.close()
        srv.close()


def test_dns(exe, tmp):
    print("E DNS with a cable: cache until power off, NXDOMAIN 3")
    emu, card = start(exe, tmp, "e")
    try:
        card.frames(LINK_FRAMES)
        card.dns("echo.test")
        st = card.dnsres()
        check(st[0] == 1, f"E the first query is resolving (state 1) ({st})")
        st = card.wait(lambda s: s[0] != 1, "E the query finished", card.dnsres)
        check(st == (2, (127, 0, 0, 1)), f"E the name resolved ({st})")
        card.dns("10.9.8.7")
        check(card.dnsres() == (2, (10, 9, 8, 7)), "E a numeric address resolves at once")
        card.dns("echo.test")
        st = card.dnsres()
        check(st == (2, (127, 0, 0, 1)), f"E the same name again is cached (state 2 at once) ({st})")
        card.dns("nope.test")
        check(card.dnsres()[0] == 1, "E an unknown name is resolving first")
        st = card.wait(lambda s: s[0] != 1, "E the query for an unknown name finished", card.dnsres)
        check(st[0] == 3, f"E an unknown name (offline: NXDOMAIN) gives state 3 ({st})")
    finally:
        emu.close()
    emu, card = start(exe, tmp, "e2", cable=0)
    try:
        card.frames(LINK_FRAMES)
        card.dns("echo.test")
        check(card.dnsres()[0] == 1, "E without a cable the query is resolving")
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true"})
        card.frames(LINK_FRAMES)
        card.idle(IDLE_STEPS)
        st = card.dnsres()
        check(st[0] == 1, f"E a query sent without a link never leaves (state 1 after plugging) ({st})")
    finally:
        emu.close()


def test_lost_pcbs(exe, tmp):
    print("F ten TCPOPEN without a cable exhaust the pcb pool")
    srv = Server("echo")
    emu, card = start(exe, tmp, "f", cable=0)
    try:
        card.frames(LINK_FRAMES)
        card.target(srv.port)
        for _ in range(10):
            card.cmd(TCPOPEN)
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true"})
        card.frames(LINK_FRAMES)
        card.cmd(TCPOPEN)
        card.idle(IDLE_STEPS)
        st = card.status()
        check(st[0] == 0, f"F TCPOPEN does nothing until the card is powered off ({st})")
        check(srv.accepted == 0, f"F the server got no connection ({srv.accepted})")
    finally:
        emu.close()
        srv.close()


def assemble(port):
    """Program na MZ: echo spojení s ``hello``, příjem do 3900h, po 30 průchodech TCPCLOSE."""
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
    b(0x3E, 0x81, 0xD3, 0x50)               # TCPIP 127.0.0.1
    b(0x3E, 127, 0xD3, 0x51, 0xAF, 0xD3, 0x51, 0xD3, 0x51, 0x3C, 0xD3, 0x51)
    b(0x3E, 0x82, 0xD3, 0x50, 0x3E, lo, 0xD3, 0x51, 0x3E, hi, 0xD3, 0x51)   # TCPPORT
    b(0x3E, 0x83, 0xD3, 0x50)               # TCPOPEN
    lbl("w1")
    ab(0xCD, "status")
    b(0x3A, 0x10, 0x38, 0xB7)               # LD A,(3810h); OR A
    jr(0x28, "w1")
    b(0x3E, 0x85, 0xD3, 0x50, 0x3E, 0x05, 0xD3, 0x51, 0x3E, 0x80, 0xD3, 0x51)   # TCPSEND 5 | 8000h
    ab(0x21, "hello")
    b(0x06, 0x05)
    lbl("sd1")
    b(0x7E, 0xD3, 0x51, 0x23)
    jr(0x10, "sd1")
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
    lbl("hello")
    items.append(b"hello")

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


def res(emu):
    return base64.b64decode(emu.call("mem_read", {"addr": RES, "len": RES_LEN})["data_b64"])


def received(r):
    """Data, která program přijal (od 3900h po ukazatel 3820h)."""
    ptr = r[0x20] | (r[0x21] << 8)
    return r[0x100:ptr - RES] if RES + 0x100 <= ptr <= RES + RES_LEN else b"?"


def load_program(emu, port):
    """Linka karty nahoře, program v RAM, PC na začátek."""
    emu.call("reset")
    emu.call("run", {"frames": LINK_FRAMES}, timeout=60)
    emu.call("mem_write", {"addr": ADDR, "data_hex": assemble(port).hex().upper()})
    emu.call("set_register", {"reg": "PC", "value": ADDR})


def test_replay_snapshot(exe, tmp):
    print("G record a program with an echo connection, play back without network")
    srv = Server("echo")
    rec = tmp / "net026.mzr"
    try:
        emu, card = start(exe, tmp, "g-rec")
        try:
            emu.call("set_speed", {"mode": "normal"})
            load_program(emu, srv.port)
            st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                                  "description": "unicard 0.26 net"})
            check(st.get("mode") == "recording", "G recording started")
            emu.call("run", {"frames": 90}, timeout=120)
            st = emu.call("replay_record_stop")
            check(st.get("outcome") == "recorded", f"G recording saved ({st.get('outcome_message')})")
            h_rec, r_rec = emu.call("machine_hash", {})["sha256"], res(emu)
        finally:
            emu.close()
        check(received(r_rec) == b"hello", f"G the program received the echo ({received(r_rec)!r})")
        check(r_rec[0x10] == 0, f"G the program closed the connection (byte 0 = {r_rec[0x10]})")
        accepted = srv.accepted

        emu, card = start(exe, tmp, "g-play")
        try:
            play_run = emu.call("get_state")["run_seq"] + 1
            st = emu.call("replay_play", {"path": str(rec)})
            check(st.get("mode") == "playing", "G playback started")
            w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
            reason = (w.get("record") or {}).get("reason")
            st = emu.call("replay_status")
            check(w.get("done") is True and reason == "replay_end",
                  f"G playback ended ({reason}: {st.get('outcome_message')})")
            check(st.get("outcome") == "ended" and st.get("deviated") is False,
                  f"G no desync, no deviation ({st.get('outcome')}, {st.get('outcome_message')})")
            h_play, r_play = emu.call("machine_hash", {})["sha256"], res(emu)
        finally:
            emu.close()
        check(h_play == h_rec, "G the machine hash after playback equals the recording")
        check(r_play == r_rec, "G the program RAM after playback equals the recording")
        check(srv.accepted == accepted, f"G playback opened no connection ({srv.accepted - accepted})")

        print("G a snapshot in the middle of a connection: after loading byte 0 = 0, the buffer stays")
        emu, card = start(exe, tmp, "g-snap")
        try:
            card.frames(LINK_FRAMES)
            card.target(srv.port)
            card.cmd(TCPOPEN)
            card.wait(lambda s: s[0] == 1, "G connected")
            card.send(b"abc")
            card.wait(lambda s: s[2] == 3, "G the echo arrived")
            snap = emu.call("snapshot_save_buffer", {"description": "net026"})["bytes_b64"]
            emu.call("snapshot_load_buffer", {"bytes_b64": snap})
            card.frames(3)
            st = card.status()
            check(st[0] == 0 and st[2] == 3, f"G after the load the connection is gone, the buffer stays ({st})")
            got = card.recv_all()
            check(got == b"abc", f"G the buffer is readable ({got!r})")
        finally:
            emu.close()
    finally:
        srv.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc26-net-") as td:
            tmp = Path(td)
            test_echo_burst_close(exe, tmp)
            test_send_over_buffer(exe, tmp)
            test_orphan(exe, tmp)
            test_dns(exe, tmp)
            test_lost_pcbs(exe, tmp)
            test_replay_snapshot(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
