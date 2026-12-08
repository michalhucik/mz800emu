#!/usr/bin/env python3
"""Malá relay pro testy NET karty Unicard 0.37 (JSON řádky přes TCP i WebSocket).

Jen pro testy na 127.0.0.1. Formát zpráv je ten, kterému rozumí firmware
karty (`src/emu_NET.c` v unicard-mk3b `2feaff1`, `handle_line`): ploché JSON
objekty s klíčem ``op``. Chování místností (přidělení slotu, kdy přijde
``members`` a ``start``, kód chyby při neznámém kódu) je **vlastní volba
testu**, ne popis skutečné relay BomberNet ani ``api.mzpico.com`` (ty jsme
neměli k dispozici) [neověřeno proti skutečné relay].

Cesty:

- JSON řádky: klient pošle ``create`` nebo ``join`` jako první řádek,
  každý řádek končí ``\\n``.
- WebSocket: požadavek Upgrade (``GET /net?...``), odpověď 101 se
  správným ``Sec-WebSocket-Accept``, pak textové rámce s JSON (klient
  maskuje, server ne). Ping a close umí relay poslat na pokyn testu.

Spuštění samostatně (ruční zkoušky): ``python unicard_relay.py`` (porty volí systém, vypíše je).
"""

import base64
import hashlib
import json
import socket
import struct
import sys
import threading
import time

#: GUID z RFC 6455 pro Sec-WebSocket-Accept.
WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class Client:
    """Jedno spojení s relay (karta nebo pomocný hráč testu)."""

    def __init__(self, relay, sock, transport):
        self.relay = relay
        self.sock = sock
        self.transport = transport      # "tcp" nebo "ws"
        self.lines = []                 # přijaté JSON řádky (dict, nebo text, když to není JSON)
        self.request = None             # WebSocket: text požadavku Upgrade
        self.masked = []                # WebSocket: maska v každém rámci od klienta (bool)
        self.pongs = []                 # WebSocket: data přijatých pong
        self.closes = []                # WebSocket: data přijatých close
        self.room = None
        self.slot = None
        self.ready = False
        self.closed = False
        self.lock = threading.Lock()

    # --- odesílání -------------------------------------------------------

    def send_raw(self, data):
        with self.lock:
            try:
                self.sock.sendall(data)
            except OSError:
                pass

    def send_frame(self, op, payload=b""):
        """WebSocket: rámec ze serveru (bez masky)."""
        n = len(payload)
        if n < 126:
            hdr = bytes((0x80 | op, n))
        else:
            hdr = bytes((0x80 | op, 126)) + struct.pack(">H", n)
        self.send_raw(hdr + payload)

    def send(self, obj):
        """Jedna zpráva relay (dict nebo hotový text)."""
        text = obj if isinstance(obj, str) else json.dumps(obj, separators=(",", ":"))
        if self.transport == "ws":
            self.send_frame(1, text.encode())
        else:
            self.send_raw(text.encode() + b"\n")

    def close(self):
        self.closed = True
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass

    # --- příjem ----------------------------------------------------------

    def _recv_exact(self, n, buf):
        while len(buf) < n:
            d = self.sock.recv(4096)
            if not d:
                raise EOFError
            buf += d
        return buf

    def run(self):
        try:
            if self.transport == "ws":
                self._run_ws()
            else:
                self._run_tcp()
        except (EOFError, OSError):
            pass
        self.closed = True
        self.relay.gone(self)

    def _run_tcp(self):
        buf = b""
        while True:
            d = self.sock.recv(4096)
            if not d:
                return
            buf += d
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                self._line(line.decode("latin-1").rstrip("\r"))

    def _run_ws(self):
        buf = b""
        while b"\r\n\r\n" not in buf:
            d = self.sock.recv(4096)
            if not d:
                return
            buf += d
        head, buf = buf.split(b"\r\n\r\n", 1)
        self.request = head.decode("latin-1")
        key = ""
        for ln in self.request.split("\r\n")[1:]:
            k, _, v = ln.partition(":")
            if k.strip().lower() == "sec-websocket-key":
                key = v.strip()
        if self.relay.reject_upgrade:
            self.send_raw(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n")
            return
        acc = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        self.send_raw(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                       f"Connection: Upgrade\r\nSec-WebSocket-Accept: {acc}\r\n\r\n").encode())
        while True:
            buf = self._recv_exact(2, buf)
            b0, b1 = buf[0], buf[1]
            buf = buf[2:]
            op = b0 & 0x0F
            masked = bool(b1 & 0x80)
            n = b1 & 0x7F
            if n == 126:
                buf = self._recv_exact(2, buf)
                n = struct.unpack(">H", buf[:2])[0]
                buf = buf[2:]
            elif n == 127:
                buf = self._recv_exact(8, buf)
                n = struct.unpack(">Q", buf[:8])[0]
                buf = buf[8:]
            mask = b""
            if masked:
                buf = self._recv_exact(4, buf)
                mask, buf = buf[:4], buf[4:]
            buf = self._recv_exact(n, buf)
            data, buf = buf[:n], buf[n:]
            if masked:
                data = bytes(c ^ mask[i & 3] for i, c in enumerate(data))
            self.masked.append(masked)
            if op == 1:
                self._line(data.decode("latin-1"))
            elif op == 10:
                self.pongs.append(data)
            elif op == 8:
                self.closes.append(data)
                if not self.relay.close_sent.get(id(self)):
                    self.send_frame(8, data[:2])
                return

    def _line(self, text):
        try:
            obj = json.loads(text)
        except ValueError:
            obj = text
        self.lines.append(obj)
        if isinstance(obj, dict):
            self.relay.handle(self, obj)


class Relay:
    """Relay na 127.0.0.1: port JSON řádků (`tcp_port`) a WebSocketu (`ws_port`)."""

    def __init__(self):
        self.tcp = self._listen()
        self.ws = self._listen()
        self.tcp_port = self.tcp.getsockname()[1]
        self.ws_port = self.ws.getsockname()[1]
        self.clients = []
        self.rooms = {}
        self.codes = 0
        self.mute = False               # neodpovídat na create / join
        self.reject_upgrade = False     # WebSocket: odpověď 403 místo 101
        self.seed = 0xBEEF
        self.start_frame = 5
        self.close_sent = {}
        self.lock = threading.RLock()
        self.stop = False
        for s, tr in ((self.tcp, "tcp"), (self.ws, "ws")):
            threading.Thread(target=self._accept, args=(s, tr), daemon=True).start()

    @staticmethod
    def _listen():
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.bind(("127.0.0.1", 0))
        s.listen(8)
        return s

    def _accept(self, srv, transport):
        while not self.stop:
            try:
                c, _ = srv.accept()
            except OSError:
                return
            # Bez Nagleova algoritmu: druhý malý kus dat (rámec hned za rámcem)
            # by v Linuxu čekal na potvrzení prvního, které příjemce bez
            # vlastních dat zdrží až o 40 ms; test mezitím odběhne pár snímků
            # emulátoru (zlomek ms každý) a kartu zastaví dřív, než data dorazí.
            c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            cl = Client(self, c, transport)
            with self.lock:
                self.clients.append(cl)
            threading.Thread(target=cl.run, daemon=True).start()

    # --- místnosti -------------------------------------------------------

    def _members(self, room):
        mem = room["members"]
        ready = 0
        for c in mem:
            if c.ready:
                ready |= 1 << c.slot
        for c in mem:
            c.send({"op": "members", "count": len(mem), "ready": ready})
        if len(mem) >= 2 and all(c.ready for c in mem) and not room["started"]:
            room["started"] = True
            mask = 0
            for c in mem:
                mask |= 1 << c.slot
            for c in mem:
                c.send({"op": "start", "seed": self.seed, "frame": self.start_frame, "mask": mask})

    def _room_msg(self, room, c):
        return {"op": "room", "code": room["code"], "slot": c.slot, "slots": room["slots"],
                "bytes": room["bytes"], "settings": room["settings"]}

    def handle(self, c, m):
        with self.lock:
            op = m.get("op")
            if op == "create":
                if self.mute:
                    return
                self.codes += 1
                code = f"QX{self.codes:02d}"
                room = {"code": code, "slots": m.get("slots", 2), "bytes": m.get("bytes", 1),
                        "settings": m.get("settings", ""), "members": [c], "started": False}
                self.rooms[code] = room
                c.room, c.slot = room, 0
                c.send(self._room_msg(room, c))
                self._members(room)
            elif op == "join":
                if self.mute:
                    return
                room = self.rooms.get(m.get("code"))
                if room is None or len(room["members"]) >= room["slots"]:
                    c.send({"op": "error", "code": 7})
                    return
                used = {x.slot for x in room["members"]}
                c.slot = min(s for s in range(room["slots"]) if s not in used)
                c.room = room
                room["members"].append(c)
                c.send(self._room_msg(room, c))
                self._members(room)
            elif op == "ready" and c.room:
                c.ready = bool(m.get("ready"))
                self._members(c.room)
            elif op == "input" and c.room:
                for x in c.room["members"]:
                    if x is not c:
                        x.send({"op": "input", "frame": m.get("frame"), "slot": c.slot, "data": m.get("data")})
            elif op == "msg" and c.room:
                to = m.get("to", -1)
                for x in c.room["members"]:
                    if x is not c and (to == -1 or x.slot == to):
                        x.send({"op": "msg", "from": c.slot, "data": m.get("data")})
            elif op == "leave" and c.room:
                self._leave(c)

    def _leave(self, c):
        room = c.room
        if room and c in room["members"]:
            room["members"].remove(c)
            c.room = None
            self._members(room)

    def gone(self, c):
        with self.lock:
            self._leave(c)

    # --- pomůcky pro test ------------------------------------------------

    def wait(self, pred, timeout=5.0):
        """Čeká, až pred() vrátí pravdu (vlákna relay); vrací výsledek pred()."""
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                r = pred()
            if r:
                return r
            time.sleep(0.01)
        with self.lock:
            return pred()

    def ws_close(self, c, code=1001):
        """WebSocket: relay pošle close s kódem."""
        self.close_sent[id(c)] = True
        c.send_frame(8, struct.pack(">H", code))

    def close(self):
        self.stop = True
        for s in (self.tcp, self.ws):
            try:
                s.close()
            except OSError:
                pass
        with self.lock:
            for c in self.clients:
                c.close()


class Peer:
    """Druhý hráč testu: JSON řádky přes TCP přímo do relay."""

    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.sock.settimeout(5)
        self.buf = b""
        self.got = []

    def send(self, obj):
        self.sock.sendall(json.dumps(obj, separators=(",", ":")).encode() + b"\n")

    def expect(self, op, timeout=5.0):
        """Další zpráva s daným ``op`` (ostatní se uloží do ``got``)."""
        end = time.time() + timeout
        while time.time() < end:
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                m = json.loads(line)
                self.got.append(m)
                if m.get("op") == op:
                    return m
            try:
                d = self.sock.recv(4096)
            except socket.timeout:
                break
            if not d:
                break
            self.buf += d
        return None

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


if __name__ == "__main__":
    r = Relay()
    print(f"relay: JSON lines on 127.0.0.1:{r.tcp_port}, WebSocket on 127.0.0.1:{r.ws_port}")
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        r.close()
