#!/usr/bin/env python3
"""NET karty Unicard 0.37 (síťová hra přes relay, E7b-4) proti malé relay na 127.0.0.1.

Kartu (firmware uc3-0.37) ovládá test přímo přes porty karty (``io_write``
a ``io_read`` na 50h a 51h, mezi příkazy běží snímky). Očekávané hodnoty jsou
podle zdroje vydaného firmwaru (unicard-mk3b ``2feaff1``, ``src/emu_NET.c``,
``emu_MZFREPO.c`` do_cmdNET a stav bajt 0 bit 6). Relay je
``unicard_relay.py`` (chování místností je volba testu, ne popis skutečné
relay). Druhého hráče hraje test sám (JSON řádky přímo do relay).

  1. JSON řádky (``NETRELAYADDR``, ``NETRELAYPORT``): INFO bit 08h, NETSTATUS
     stav 1 s linkou; NETCREATE čeká na relay (bit 6), řádek ``create`` přesně
     jako karta, výstup kód + 0Dh + slot; druhý hráč, ``members``, NETREADY bez
     startu FFh, start (seed, snímek), NETSEND / NETPOLL se vstupy obou hráčů,
     NETMSG / NETRECV, NETHASH, ``desync``, NETLEAVE (řádek ``leave``, spojení
     zavřené, stav 1); NETJOIN s neznámým kódem = chyba 7 z relay, s neplatným
     znakem chyba 10 hned; mimo místnost chyba 8,
  2. relay neodpovídá: bit 6 ještě za 14,8 s, za 15,2 s chyba 9 a spojení
     zavřené; nový příkaz čekání zruší, pozdní ``room`` přesto místnost nastaví,
  3. relay spojení zavře: v místnosti stav 5,
  4. WebSocket (``NETRELAY=ws://relay.test:port``, jméno přes tabulku jmen
     hostitele): požadavek Upgrade (cesta s hrou, ``Host`` s portem,
     ``User-Agent: Unicard (mz800emu)``, klíč 16 B v base64, verze 13),
     maskované rámce, ping -> pong se stejnými daty, zprávy přes WebSocket
     a JSON řádky v jedné místnosti, close od relay = odpověď close se stejným
     kódem a stav 5; odmítnutý Upgrade (403) = chyba 9,
  5. výchozí relay (``api.mzpico.com``) v režimu offline: jméno se nepřeloží,
     NETCREATE chyba 9; nic nejde mimo 127.0.0.1.
  6. načtení snapshotu živě v místnosti přes WebSocket: místnost ze snapshotu
     zůstane, spojení s relay padá (pravidlo výpadku), stav 5.
  7. NETLEAVE přes WebSocket: ``leave`` v textovém rámci, pak close 1000, stav 1.

Na kódu před E7b-4 (`3e884e66`) selže bod 1 (NETSTATUS stav 0, NETCREATE hned chyba 9).
Procesy běží izolovaně (vlastní INI, ``--no-save-ini``); zabíjí se jen vlastní
PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import os
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from unicard_relay import Peer, Relay  # noqa: E402

#: Porty karty: příkaz / stav, data.
P_CMD, P_DATA = 0x50, 0x51
#: Příkaz STSR (jen vynuluje pozici čtení stavu, čekání NET neruší).
STSR = 0x03
#: Hra a build v testu.
GAME, BUILD = 0x1234, 7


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
        self.emu.call("run", {"frames": n}, timeout=120)

    def settle(self, seconds=0.1):
        """Nechá emulaci běžet aspoň `seconds` skutečného času (po snímcích).

        Pro čekání na zprávu, která ke kartě jde po skutečném TCP z jiného vlákna:
        pevný počet snímků je v MAX SPEED jen pár milisekund skutečného času
        (5 snímků asi 2 ms) a zpráva ho pod zátěží nestihne. Počet uběhlých snímků
        není daný; nepoužívat tam, kde test měří čas emulace.
        """
        end = time.monotonic() + seconds
        while True:
            self.frames(5)
            if time.monotonic() >= end:
                return
            time.sleep(0.005)

    def net(self, c, params=b"", nout=0):
        """Příkaz NET s okamžitým výsledkem: (stav, výstup); pak 2 snímky (odeslání jde ven v B_f)."""
        self.cmd(c, params)
        st = self.status()
        out = self.read(nout) if nout and not (st[0] & 0x80) else b""
        self.frames(2)
        return st, out

    def netstatus(self):
        return self.net(0xA0, nout=8)[1]

    def wait(self, what, max_frames=500):
        """Snímky po 5, dokud bit 6 stavu (čekání na relay) nezmizí; vrací stav."""
        for _ in range(max_frames // 5):
            st = self.status()
            if not st[0] & 0x40:
                return st
            self.frames(5)
        check(False, f"{what}: the card stopped waiting for the relay")
        return None


def create_params(slots=2, nbytes=2, settings=b"\x01\x02\x03"):
    p = bytes((GAME & 0xFF, GAME >> 8, BUILD & 0xFF, BUILD >> 8, slots, nbytes, len(settings)))
    return p + settings.ljust(16, b"\0")


def join_params(code):
    return bytes((GAME & 0xFF, GAME >> 8, BUILD & 0xFF, BUILD >> 8)) + code.encode() + b"\r"


def start(exe, tmp, name, netcfg=None):
    """Emulátor offline (tabulka jmen relay.test), karta s kabelem a loopbackem; linka nahoře."""
    cfg = tmp / name
    cfg.mkdir()
    sd = tmp / f"sd-{name}"
    sd.mkdir()
    if netcfg is not None:
        (sd / "unicard").mkdir()
        (sd / "unicard" / "network.cfg").write_bytes(netcfg.encode())
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.37\n"
                   f"sd_root = {sd}\nruntime_check_on_connect = 0\n"
                   "net_cable = 1\nnet_allow_loopback = 1\n", encoding="utf-8")
    env = {"MZ800EMU_UNICARD_NET": "offline", "MZ800EMU_UNICARD_NET_HOSTS": "relay.test=127.0.0.1"}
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
    emu.call("run", {"frames": 70}, timeout=60)
    return emu, Card(emu)


def card_clients(relay, peers=()):
    """Spojení karty v relay (bez pomocných hráčů), v pořadí přijetí."""
    ports = {p.sock.getsockname()[1] for p in peers}
    out = []
    for c in relay.clients:
        try:
            port = c.sock.getpeername()[1]
        except OSError:
            port = None
        if port not in ports:
            out.append(c)
    return out


def test_tcp(exe, tmp, relay):
    print("1 JSON lines: create, join, ready, start, input, msg, hash, desync, leave")
    emu, card = start(exe, tmp, "tcp", f"NETRELAYADDR=127.0.0.1\r\nNETRELAYPORT={relay.tcp_port}\r\n")
    peer = None
    try:
        st, info = card.net(0x95, nout=16)
        check(info[3] & 0x08, f"1 INFO byte 3 has NET (08h) ({info[3]:02X}h)")
        s = card.netstatus()
        check(s[0] == 1, f"1 NETSTATUS state 1 with link and relay ({s.hex()})")
        st, _ = card.net(0xA5, bytes(6))
        check(st[0] & 0x80 and st[2] == 8, f"1 NETSEND outside a room: error 8 ({st})")

        card.cmd(0xA1, create_params())
        st = card.status()
        check(st[0] & 0x40 and not st[0] & 0x80, f"1 NETCREATE waits for the relay (status bit 6) ({st[0]:02X}h)")
        st = card.wait("1 NETCREATE")
        check(st[0] & 0x02 and st[2] == 6, f"1 NETCREATE done with 6 output bytes ({st})")
        out = card.read(6)
        check(out == b"QX01\r\x00", f"1 NETCREATE output: code, 0Dh, slot 0 ({out!r})")
        cl = card_clients(relay)
        check(len(cl) == 1 and cl[0].transport == "tcp", "1 the card opened one JSON-lines connection")
        c = cl[0]
        check(c.lines[0] == {"op": "create", "game": GAME, "build": BUILD, "slots": 2, "bytes": 2,
                             "settings": "010203"}, f"1 create line as the card sends it ({c.lines[0]})")

        peer = Peer(relay.tcp_port)
        peer.send({"op": "join", "game": GAME, "build": BUILD, "code": "QX01"})
        check(peer.expect("room") is not None, "1 the second player joined the room")
        card.frames(5)
        s = card.netstatus()
        check(s[0] == 2 and s[1] == 0 and s[2] == 2 and s[3] == 0,
              f"1 NETSTATUS: in room, slot 0, 2 members, nobody ready ({s.hex()})")

        st, out = card.net(0xA4, b"\x01", nout=4)
        check(out == b"\xff" * 4, f"1 NETREADY before start returns FFh ({out.hex()})")
        check(relay.wait(lambda: {"op": "ready", "ready": 1} in c.lines), "1 ready line reached the relay")
        peer.send({"op": "ready", "ready": 1})
        check(peer.expect("start") is not None, "1 the relay started the game")
        card.frames(5)
        s = card.netstatus()
        check(s[0] == 3 and s[3] == 3, f"1 NETSTATUS: running, ready mask 3 ({s.hex()})")
        st, out = card.net(0xA4, b"\x01", nout=4)
        check(out == bytes((0xEF, 0xBE, 5, 0)), f"1 NETREADY after start: seed BEEFh, frame 5 ({out.hex()})")

        st, _ = card.net(0xA5, bytes((5, 0, 0x11, 0x22, 0x33, 0x44)))
        check(not st[0] & 0x80, f"1 NETSEND frame 5 ok ({st})")
        check(relay.wait(lambda: {"op": "input", "frame": 5, "data": "1122"} in c.lines),
              "1 input line with 2 bytes (room bytes) reached the relay")
        check((peer.expect("input") or {}).get("data") == "1122", "1 the second player got the input")
        st, out = card.net(0xA6, bytes((5, 0)), nout=6)
        check(out == bytes((4, 0, 0, 0, 0, 0)),
              f"1 NETPOLL before the other input: last complete frame 4 (start - 1), no data ({out.hex()})")
        peer.send({"op": "input", "frame": 5, "data": "aabb"})
        card.settle()
        st, out = card.net(0xA6, bytes((5, 0)), nout=6)
        check(out == bytes((5, 0, 0x11, 0x22, 0xAA, 0xBB)), f"1 NETPOLL frame 5: both inputs ({out.hex()})")
        s = card.netstatus()
        check(s[5] == 1, f"1 NETSTATUS byte 5: one frame available since start ({s.hex()})")

        st, _ = card.net(0xA8, bytes((1, 3)) + b"hi!".ljust(32, b"\0"))
        m = peer.expect("msg")
        check(m is not None and m.get("data") == "686921" and m.get("from") == 0,
              f"1 NETMSG to slot 1 reached the second player ({m})")
        peer.send({"op": "msg", "to": 0, "data": "4142"})
        card.settle()
        s = card.netstatus()
        check(s[6] == 1, f"1 NETSTATUS byte 6: one message waiting ({s.hex()})")
        st, out = card.net(0xA9, nout=34)
        check(out[:4] == bytes((1, 2, 0x41, 0x42)) and out[4:] == bytes(30),
              f"1 NETRECV: from slot 1, 2 bytes ({out[:6].hex()})")
        st, out = card.net(0xA9, nout=34)
        check(out[0] == 0xFF, f"1 NETRECV with an empty queue: FFh ({out[:2].hex()})")

        card.net(0xA7, bytes((5, 0, 0x34, 0x12)))
        check(relay.wait(lambda: {"op": "hash", "frame": 5, "hash": 0x1234} in c.lines), "1 hash line reached the relay")
        c.send({"op": "desync"})
        card.settle()
        check(card.netstatus()[0] == 4, "1 desync from the relay: state 4")

        st, _ = card.net(0xA3)
        check(not st[0] & 0x80, f"1 NETLEAVE ok ({st})")
        check(relay.wait(lambda: {"op": "leave"} in c.lines and c.closed), "1 leave line sent and connection closed")
        check(card.netstatus()[0] == 1, "1 after NETLEAVE state 1")

        card.cmd(0xA2, join_params("ZZ99"))
        st = card.wait("1 NETJOIN unknown code")
        check(st[0] & 0x80 and st[2] == 7, f"1 NETJOIN with an unknown code: error 7 from the relay ({st})")
        st, _ = card.net(0xA2, join_params("AB-1"))
        check(st[0] & 0x80 and st[2] == 10 and not st[0] & 0x40,
              f"1 NETJOIN with an invalid character: error 10 at once ({st})")
    finally:
        if peer:
            peer.close()
        emu.close()


def test_timeout_and_drop(exe, tmp, relay):
    print("2 the relay does not answer: 15 s timeout, cancel by a new command")
    emu, card = start(exe, tmp, "mute", f"NETRELAYADDR=127.0.0.1\r\nNETRELAYPORT={relay.tcp_port}\r\n")
    try:
        before = len(card_clients(relay))
        relay.mute = True
        card.cmd(0xA1, create_params())
        card.frames(740)
        st = card.status()
        check(st[0] & 0x40, f"2 after 14.8 s the card still waits ({st[0]:02X}h)")
        card.frames(20)
        st = card.status()
        check(not st[0] & 0x40 and st[0] & 0x80 and st[2] == 9, f"2 after 15.2 s: error 9 ({st})")
        c = card_clients(relay)[before]
        check(relay.wait(lambda: c.closed), "2 the card closed the relay connection after the timeout")

        card.cmd(0xA1, create_params())
        card.frames(10)
        s = card.netstatus()
        st = card.status()
        check(not st[0] & 0x40 and s[0] == 1, f"2 a new command cancels the wait (state {s[0]})")
        # Druhé create musí k relay dojít, dokud mlčí: jinak by na něj relay po
        # zrušení mute odpověděla sama (místnost se slotem 0) a spojení [-1] by
        # ještě bylo to staré.
        check(relay.wait(lambda: len(card_clients(relay)) > before + 1 and card_clients(relay)[-1].lines),
              "2 the second create reached the muted relay")
        c = card_clients(relay)[-1]
        relay.mute = False
        c.send({"op": "room", "code": "LATE", "slot": 1, "slots": 2, "bytes": 1, "settings": ""})
        card.settle()
        s = card.netstatus()
        check(s[0] == 2 and s[1] == 1, f"2 a late room reply still sets the room (state {s[0]}, slot {s[1]})")

        print("3 the relay closes the connection in a room: state 5")
        c.close()
        card.frames(10)
        s = card.netstatus()
        check(s[0] == 5, f"3 state 5 (dropped) ({s.hex()})")
    finally:
        relay.mute = False
        emu.close()


def test_ws(exe, tmp, relay):
    print("4 WebSocket: Upgrade, masked frames, ping, mixed room, close, rejected Upgrade")
    emu, card = start(exe, tmp, "ws", f"NETRELAY=ws://relay.test:{relay.ws_port}/whatever\r\n")
    peer = None
    try:
        before = len(card_clients(relay))
        card.cmd(0xA1, create_params(slots=3, nbytes=1, settings=b""))
        st = card.wait("4 NETCREATE over WebSocket")
        out = card.read(6) if st[0] & 0x02 else b""
        check(out[4:] == b"\r\x00" and out[:2] == b"QX", f"4 NETCREATE over WebSocket done ({st}, {out!r})")
        c = card_clients(relay)[before]
        req = (c.request or "").split("\r\n")
        hdr = {k.strip().lower(): v.strip() for k, _, v in (ln.partition(":") for ln in req[1:])}
        check(req[0] == f"GET /net?game={GAME}&create=1 HTTP/1.1", f"4 request line ({req[0]!r})")
        check(hdr.get("host") == f"relay.test:{relay.ws_port}", f"4 Host with the port ({hdr.get('host')})")
        check(hdr.get("user-agent") == "Unicard (mz800emu)", f"4 User-Agent ({hdr.get('user-agent')})")
        check(hdr.get("upgrade") == "websocket" and hdr.get("connection") == "Upgrade"
              and hdr.get("sec-websocket-version") == "13", "4 Upgrade, Connection, version 13")
        key = hdr.get("sec-websocket-key", "")
        check(len(key) == 24 and len(base64.b64decode(key)) == 16, f"4 key is 16 bytes in base64 ({key})")
        check(c.lines and c.lines[0] == {"op": "create", "game": GAME, "build": BUILD, "slots": 3, "bytes": 1,
                                         "settings": ""}, f"4 create in the first text frame ({c.lines[:1]})")

        c.send_frame(9, b"pq")
        card.settle()
        check(relay.wait(lambda: c.pongs == [b"pq"]), f"4 ping -> pong with the same data ({c.pongs})")

        code = out[:4].decode()
        peer = Peer(relay.tcp_port)
        peer.send({"op": "join", "game": GAME, "build": BUILD, "code": code})
        check(peer.expect("room") is not None, "4 the second player (JSON lines) joined the WebSocket room")
        card.net(0xA8, bytes((0xFF, 2)) + b"ok".ljust(32, b"\0"))
        m = peer.expect("msg")
        check(m is not None and m.get("data") == "6f6b", f"4 NETMSG to all over WebSocket ({m})")
        check(relay.wait(lambda: {"op": "msg", "to": -1, "data": "6f6b"} in c.lines), "4 msg line with to -1")
        check(c.masked and all(c.masked), f"4 all frames from the card are masked ({len(c.masked)} frames)")

        relay.ws_close(c, 1001)
        card.settle()
        check(relay.wait(lambda: c.closes == [b"\x03\xe9"]), f"4 the card answered close with code 1001 ({c.closes})")
        s = card.netstatus()
        check(s[0] == 5, f"4 state 5 after close from the relay ({s.hex()})")

        relay.reject_upgrade = True
        card.cmd(0xA1, create_params())
        st = card.wait("4 rejected Upgrade")
        check(st[0] & 0x80 and st[2] == 9, f"4 rejected Upgrade (403): error 9 ({st})")

        print("6 loading a snapshot live in a WebSocket room: the relay connection fails (state 5)")
        relay.reject_upgrade = False
        card.cmd(0xA1, create_params())
        st = card.wait("6 NETCREATE")
        out = card.read(6) if st[0] & 0x02 else b""
        c = card_clients(relay)[-1]
        s = card.netstatus()
        check(s[0] == 2 and not c.closed, f"6 in a room with an open connection before the snapshot ({s.hex()})")
        snap = emu.call("snapshot_save_buffer", {"description": "netgame"})["bytes_b64"]
        emu.call("snapshot_load_buffer", {"bytes_b64": snap})
        card.frames(3)
        s2 = card.netstatus()
        check(s2[0] == 5 and s2[1:4] == s[1:4], f"6 after the load: state 5, room kept from the snapshot ({s2.hex()})")
        check(relay.wait(lambda: c.closed), "6 the old relay connection is closed")

        print("7 NETLEAVE over WebSocket: leave in a text frame, then close 1000")
        card.cmd(0xA1, create_params())
        card.wait("7 NETCREATE")
        c = card_clients(relay)[-1]
        st, _ = card.net(0xA3)
        check(not st[0] & 0x80, f"7 NETLEAVE ok ({st})")
        check(relay.wait(lambda: {"op": "leave"} in c.lines and c.closes == [b"\x03\xe8"]),
              f"7 leave frame, then close with code 1000 ({c.lines[-1:]}, {c.closes})")
        check(card.netstatus()[0] == 1, "7 after NETLEAVE state 1")
    finally:
        relay.reject_upgrade = False
        if peer:
            peer.close()
        emu.close()


def test_default_offline(exe, tmp, relay):
    print("5 the default relay api.mzpico.com in offline mode: name not resolved, error 9")
    emu, card = start(exe, tmp, "default")
    try:
        before = len(relay.clients)
        _, info = card.net(0x95, nout=16)
        check(info[3] & 0x08, f"5 INFO byte 3 has NET with the default relay ({info[3]:02X}h)")
        card.cmd(0xA1, create_params())
        st = card.wait("5 NETCREATE default relay")
        check(st[0] & 0x80 and st[2] == 9, f"5 NETCREATE: error 9 ({st})")
        check(len(relay.clients) == before, "5 no connection was opened")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    relay = Relay()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-netgame-") as td:
            tmp = Path(td)
            test_tcp(exe, tmp, relay)
            test_timeout_and_drop(exe, tmp, relay)
            test_ws(exe, tmp, relay)
            test_default_offline(exe, tmp, relay)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        relay.close()
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
