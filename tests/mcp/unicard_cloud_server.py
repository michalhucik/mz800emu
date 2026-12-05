#!/usr/bin/env python3
"""Malý HTTP server cloudu pro testy karty Unicard 0.37 (svazek ``cloud:``, E7b-5).

Server poslouchá jen na 127.0.0.1 (náhodný port) a odpovídá na požadavky,
které posílá karta (``emu_CLOUD.c`` firmwaru ``2feaff1``):

* ``GET /list?path=/adresar`` - JSON
  ``{"path":"..","folders":["a",..],"files":[{"name":"x.mzf","size":123},..]}``,
* ``GET /download?path=/adresar/soubor`` - obsah souboru.

Chování jednotlivých cest je volba testu (``modes``), ne popis skutečného
serveru ``api.mzpico.com``:

* ``chunked`` - ``Transfer-Encoding: chunked`` (kusy po 1000 B, rozšíření kusu),
* ``length`` - ``Content-Length``,
* ``close`` - bez délky, tělo do konce spojení,
* ``short`` - ``Content-Length`` větší než poslaná data, pak konec spojení,
* ``slow`` - hlavička a prvních 1000 B, pak čeká na ``release`` (nebo konec
  spojení od klienta), pak zbytek s ``Content-Length``,
* ``mute`` - požadavek přečte a neodpoví (spojení drží do ``release``),
* ``big`` - výpis větší než 8 KB,
* ``404`` - ``404 Not Found``.

Všechny požadavky (řádek, hlavičky, čas) jsou v ``requests``; spojení, která
zavřel klient dřív, než server doposlal tělo, jsou v ``aborted``.
"""

import json
import select
import socket
import threading
import time
import urllib.parse


def make_mzf(name, body_len, ftype=1, load=0x1200):
    """Syntetický MZF: hlavička 128 B (typ, jméno, velikost, adresy) a tělo se vzorem."""
    hdr = bytearray(128)
    hdr[0] = ftype
    nm = name.encode("ascii")[:16]
    hdr[1:1 + len(nm)] = nm
    hdr[1 + len(nm)] = 0x0D
    hdr[18] = body_len & 0xFF
    hdr[19] = body_len >> 8
    hdr[20] = load & 0xFF
    hdr[21] = load >> 8
    hdr[22] = load & 0xFF
    hdr[23] = load >> 8
    return bytes(hdr) + bytes((i * 13 + 7) & 0xFF for i in range(body_len))


class CloudServer:
    """HTTP server cloudu na 127.0.0.1 (vlákno na spojení)."""

    def __init__(self):
        self.lock = threading.RLock()   # wait() volá predikát pod zámkem a ten smí volat count()
        self.requests = []
        self.aborted = []
        self.release = threading.Event()
        #: adresář -> (složky, {soubor: data})
        self.tree = {}
        #: cesta (bez dotazu, např. "/download?path=/x" -> "/x") -> režim
        self.modes = {}
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.running = True
        self.thread = threading.Thread(target=self._accept, daemon=True)
        self.thread.start()

    def add_dir(self, path, folders=(), files=None):
        self.tree[path] = (list(folders), dict(files or {}))

    def file(self, path):
        d, _, n = path.rpartition("/")
        entry = self.tree.get(d or "/")
        return entry[1].get(n) if entry else None

    def close(self):
        self.running = False
        self.release.set()
        try:
            self.sock.close()
        except OSError:
            pass

    def count(self, kind, path=None):
        """Počet požadavků na ``/list`` nebo ``/download`` (volitelně s cestou)."""
        with self.lock:
            return sum(1 for r in self.requests if r["kind"] == kind and (path is None or r["path"] == path))

    def wait(self, pred, timeout=10.0):
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                if pred():
                    return True
            time.sleep(0.02)
        with self.lock:
            return pred()

    # --- obsluha spojení ---

    def _accept(self):
        while self.running:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self._conn, args=(c,), daemon=True).start()

    def _conn(self, c):
        try:
            self._handle(c)
        except OSError:
            pass
        finally:
            try:
                c.close()
            except OSError:
                pass

    def _read_request(self, c):
        data = b""
        while b"\r\n\r\n" not in data:
            r, _, _ = select.select([c], [], [], 30)
            if not r:
                return None
            b = c.recv(4096)
            if not b:
                return None
            data += b
        head = data.split(b"\r\n\r\n", 1)[0].decode("latin-1").split("\r\n")
        hdrs = []
        for ln in head[1:]:
            k, _, v = ln.partition(":")
            hdrs.append((k.strip(), v.strip()))
        return head[0], hdrs, data

    def _client_closed(self, c, wait_s):
        """Čeká až ``wait_s`` na ``release``; vrátí True, když klient spojení zavřel."""
        end = time.time() + wait_s
        while time.time() < end and not self.release.is_set():
            r, _, _ = select.select([c], [], [], 0.02)
            if r:
                try:
                    if not c.recv(4096):
                        return True
                except OSError:
                    return True
        return False

    def _handle(self, c):
        req = self._read_request(c)
        if req is None:
            return
        line, hdrs, raw = req
        parts = line.split(" ")
        target = parts[1] if len(parts) > 1 else ""
        u = urllib.parse.urlsplit(target)
        q = urllib.parse.parse_qs(u.query)
        path = q.get("path", [""])[0]
        kind = u.path.lstrip("/")
        rec = {"line": line, "headers": hdrs, "raw": raw, "kind": kind, "path": path, "t": time.time()}
        with self.lock:
            self.requests.append(rec)
        mode = self.modes.get(path, "length" if kind == "list" else "chunked")

        if mode == "mute":
            self._client_closed(c, 60)
            return
        if mode == "404":
            c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: 9\r\n"
                      b"Connection: close\r\n\r\nnot found")
            return
        if kind == "list":
            if mode == "big":
                files = [{"name": f"file_with_a_long_name_{i:04d}.mzf", "size": 1000 + i} for i in range(400)]
                body = json.dumps({"path": path, "folders": [], "files": files}).encode()
            else:
                entry = self.tree.get(path.rstrip("/") or "/")
                if entry is None:
                    c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                    return
                body = json.dumps({"path": path, "folders": entry[0],
                                   "files": [{"name": n, "size": len(d)} for n, d in entry[1].items()]}).encode()
            self._send(c, body, mode)
            return
        if kind == "download":
            data = self.file(path)
            if data is None:
                c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                return
            self._send(c, data, mode, rec)
            return
        c.sendall(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")

    def _send(self, c, body, mode, rec=None):
        base = b"HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nConnection: close\r\n"
        if mode == "chunked":
            c.sendall(base + b"Transfer-Encoding: chunked\r\n\r\n")
            for i in range(0, len(body), 1000):
                part = body[i:i + 1000]
                c.sendall(b"%x;n=%d\r\n" % (len(part), i // 1000) + part + b"\r\n")
            c.sendall(b"0\r\n\r\n")
        elif mode == "close":
            c.sendall(base + b"\r\n" + body)
        elif mode == "short":
            c.sendall(base + b"Content-Length: %d\r\n\r\n" % (len(body) + 100) + body)
        elif mode == "slow":
            c.sendall(base + b"Content-Length: %d\r\n\r\n" % len(body) + body[:1000])
            if self._client_closed(c, 60):
                with self.lock:
                    self.aborted.append(rec)
                return
            c.sendall(body[1000:])
        else:
            c.sendall(base + b"Content-Length: %d\r\n\r\n" % len(body) + body)
        # Connection: close - server zavře po těle (karta zavírá taky)
        try:
            c.shutdown(socket.SHUT_WR)
        except OSError:
            pass
        self._client_closed(c, 5)
