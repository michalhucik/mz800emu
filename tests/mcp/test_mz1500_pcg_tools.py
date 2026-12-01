#!/usr/bin/env python3
"""E2E test nástrojů MCP pro PCG MZ-1500 (MCP pipe).

Test zapíše přes MCP do VRAM a rovin PCG pevnou sadu buněk a znaků (tutéž jako test skládání
barvy bodu `test_mz1500_pcg_colors.py`), nastaví porty 0F0h a 0F1h a ověří příkazy:

  pcg_chars_read  bajty tří rovin, indexy bodů, příznaky defined / used, počty a seznam buněk,
                  rozsah s filtrem, chyby parametrů, čtení za běhu emulace, palette_stable
                  false a warning, když program mění paletu za běhu
  pcg_screen_map  řádky mapy (kód PCG, znak textu, atribut), formát cells, port 0F0h a paleta,
                  obdélník přes okraj obrazovky; obraz mapy proti snímku obrazovky emulátoru
                  (každý bod plochy obrazu, dvě nastavení portů), vrstva PCG s průhledností
  pcg_sheet_png   obrázek archu s rozsahem kódů a kódy pozic, úseky s pravidlem bloku, pohled
                  na jednu rovinu, průhlednost, mřížka, zápis do souboru, chyby parametrů
  pcg_suggest_layout  návrh pravidla bloku z objektů 2 x 2 na obrazovce a hotové úseky archu
                  (ověřené přes pcg_sheet_png), rozsah přes víc úseků (oříznutí na úsek
                  s first, range_clamped, vzestupné úseky), rozsah a obrazovka, ze kterých
                  se návrh neodečte, chyby parametrů
  pcg_chars_write zápis znaků zadaných body i rovinami (kontrola přes region_read a
                  pcg_chars_read), podmínka revize stavu, vše nebo nic při chybné položce,
                  chyby parametrů, překreslení obrazu v pauze

Očekávané hodnoty se počítají v testu z definice znaků a buněk (PCG_DEFS, _cells()).
PNG dekóduje vlastní malý dekodér (zlib, typ barvy 6, 8 bitů, filtry 0 až 4, bez prokládání);
SHA-256 dekódovaného RGBA se porovná s `image_sha256` odpovědi.
Procesor stojí v RAM na JR $ s DI; IPL obraz nepřepisuje. Na konci (T21) běží na téže adrese
smyčka INC A; OUT (0F1h),A, která paletu mění pořád.

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import hashlib
import json
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_pcg_colors import (PCG_DEFS, PAL_INV, PAL_ROT, _CANVAS_X, _CANVAS_Y, _LOOP, _cells,  # noqa: E402
                                    _frame, _load_screen, _park_cpu, _pcg_index, _region_read, _region_write,
                                    _regions, _set_ports)

#: Barva stroje 0 až 7 -> položka tabulky barev displeje (mapa vykreslovače).
_IGRB = (0, 9, 10, 11, 12, 13, 14, 15)
#: Signatura PNG.
_PNG_SIG = b"\x89PNG\r\n\x1a\n"


def _png_decode(data):
    """Dekóduje PNG RGBA 8 bitů bez prokládání: (šířka, výška, bajty RGBA po řádcích)."""
    if data[:8] != _PNG_SIG:
        raise TestFailure("PNG signature missing")
    pos, idat, w = 8, b"", None
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if typ == b"IHDR":
            w, h, depth, ctype, _comp, _filt, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or ctype != 6 or interlace != 0:
                raise TestFailure(f"PNG is not RGBA 8 bit without interlace (depth {depth}, "
                                  f"color type {ctype}, interlace {interlace})")
        elif typ == b"IDAT":
            idat += body
        elif typ == b"IEND":
            break
    if w is None:
        raise TestFailure("PNG without IHDR")
    raw = zlib.decompress(idat)
    stride = w * 4
    out = bytearray()
    prev = bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xFF
            elif f == 2:
                line[i] = (line[i] + b) & 0xFF
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xFF
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
            elif f != 0:
                raise TestFailure(f"PNG filter {f} unknown")
        out += line
        prev = line
    return w, h, bytes(out)


def _image_of(resp):
    """Dekóduje `data_b64` odpovědi a ověří rozměr a `image_sha256`; vrací (w, h, rgba)."""
    w, h, rgba = _png_decode(base64.b64decode(resp["data_b64"]))
    check((w, h) == (resp["width"], resp["height"]), f"PNG size {w} x {h} equals width and height")
    check(hashlib.sha256(rgba).hexdigest() == resp["image_sha256"], "SHA-256 of the decoded RGBA equals image_sha256")
    return w, h, rgba


def _call_raw(emu, cmd, data=None, timeout=30.0):
    """Pošle request a vrátí celou response (i neúspěšnou)."""
    emu.rid += 1
    rid = emu.rid
    req = {"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}
    emu.proc.stdin.write(json.dumps(req) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(timeout, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
    if resp is None:
        emu.dead = True
        raise TestFailure(f"no response to {cmd} within {timeout:.0f} s")
    return resp


def _expect_error(emu, cmd, data, text):
    """Ověří, že příkaz selže a chyba obsahuje text."""
    r = _call_raw(emu, cmd, data)
    err = r.get("error") or ""
    check(not r.get("success") and text in err, f"{cmd} {json.dumps(data)} fails with '{text}' ({err})")


def _planes_of(code):
    """Bajty znaku ve třech rovinách (modrá, červená, zelená) podle PCG_DEFS; neznámý kód = nuly."""
    if code not in PCG_DEFS:
        return [bytes(8)] * 3
    idx, pat = PCG_DEFS[code]
    return [bytes(pat) if idx >> j & 1 else bytes(8) for j in range(3)]


def _pixels_of(code):
    """Osm řádků číslic indexů bodů (levý bod = bit 7)."""
    pl = _planes_of(code)
    return ["".join(str((pl[0][y] >> (7 - x) & 1) | (pl[1][y] >> (7 - x) & 1) << 1
                        | (pl[2][y] >> (7 - x) & 1) << 2) for x in range(8)) for y in range(8)]


def _cells_of(cells, code):
    """Indexy buněk 0 až 999 s povoleným PCG a tímto kódem, vzestupně."""
    return sorted(r * 40 + c for c, r, _ch, _fg, _bg, pcg in cells if pcg == code)


def _check_char(item, code, cells):
    pl = _planes_of(code)
    check(item["code"] == code and item["code_hex"] == f"0x{code:03X}",
          f"char {code:03X}h: code and code_hex ({item.get('code')}, {item.get('code_hex')})")
    check([item["blue"], item["red"], item["green"]] == [p.hex().upper() for p in pl],
          f"char {code:03X}h: plane bytes ({item['blue']} {item['red']} {item['green']})")
    check(item["pixels"] == _pixels_of(code), f"char {code:03X}h: pixel indexes ({item['pixels']})")
    want_cells = _cells_of(cells, code)
    check(item["defined"] == any(any(p) for p in pl), f"char {code:03X}h: defined = {item['defined']}")
    check(item["used"] == bool(want_cells) and item["use_count"] == len(want_cells)
          and item["cells"] == want_cells,
          f"char {code:03X}h: used, use_count and cells ({item['used']}, {item['use_count']}, {item['cells']})")


def _grid(cells):
    return {(c, r): (ch, fg, bg, pcg) for c, r, ch, fg, bg, pcg in cells}


def _load_objects(emu, reg, objs):
    """Obrazovka jen s objekty PCG 2 x 2 po řádcích: (sloupec, řádek, n) = kódy n, n+1 / n+2, n+3.

    Ostatní buňky nemají PCG povolené; znak textu i atribut jsou 0. Roviny PCG se nemění.
    """
    pcglo, pcghi = bytearray(1024), bytearray(1024)
    for x, y, n in objs:
        for dx, dy, k in ((0, 0, 0), (1, 0, 1), (0, 1, 2), (1, 1, 3)):
            pos = (y + dy) * 40 + x + dx
            pcglo[pos] = (n + k) & 0xFF
            pcghi[pos] = 0x08 | ((n + k) >> 2 & 0xC0)
    _region_write(emu, reg[("vram_700_char", 0)], 0, bytes(1024) + bytes(pcglo))
    _region_write(emu, reg[("vram_700_attr", 0)], 0, bytes(1024) + bytes(pcghi))


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_tools_"))
    emu = None
    ok = False
    try:
        emu = PipeEmu(exe, tmp)
        emu.call("reset")
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        reg = _regions(emu)
        cells = _cells()
        grid = _grid(cells)
        _park_cpu(emu)
        _load_screen(emu, reg, cells)
        _set_ports(emu, 0x03, PAL_ROT)
        emu.call("run", {"frames": 3})
        emu.call("pause")

        # T1 vybrané znaky
        codes = [0x10, 0x12, 0x19, 0x119, 0x3FF, 0x3FE]
        d = emu.call("pcg_chars_read", {"codes": codes})
        check([c["code"] for c in d["chars"]] == codes, "T1 chars come in the order of 'codes'")
        for item, code in zip(d["chars"], codes):
            _check_char(item, code, cells)
        check(not d["chars"][-1]["defined"], "T1 3FEh is not defined")
        check(not d["chars"][0]["defined"] and d["chars"][0]["used"],
              "T1 10h (index 0 everywhere) is used but not defined")
        check(d["count"] == 6 and d["defined_count"] == sum(c["defined"] for c in d["chars"])
              and d["used_count"] == sum(c["used"] for c in d["chars"]),
              f"T1 counts ({d['count']}, {d['defined_count']}, {d['used_count']})")
        check(d["port_f0"] == 3 and d["palette"] == list(PAL_ROT) and d["palette_stable"] is True
              and d["running"] is False and "warning" not in d and isinstance(d["frame"], int),
              f"T1 common fields ({d['port_f0']}, {d['palette']}, {d['palette_stable']}, {d['running']})")

        # T2 rozsah s filtrem
        d = emu.call("pcg_chars_read", {"first": 0x10, "last": 0x1F, "filter": "used",
                                        "want_bytes": False, "want_pixels": False})
        want = sorted({pcg for *_x, pcg in cells if pcg is not None and 0x10 <= pcg <= 0x1F})
        check([c["code"] for c in d["chars"]] == want and d["count"] == len(want),
              f"T2 used codes 10h..1Fh ({[c['code'] for c in d['chars']]}, want {want})")
        check(all("blue" not in c and "pixels" not in c and "cells" in c for c in d["chars"]),
              "T2 want_bytes and want_pixels false leave the bytes and pixels out")
        d = emu.call("pcg_chars_read", {"first": 0x3FE, "last": 0x3FF, "want_cells": False})
        check([c["code"] for c in d["chars"]] == [0x3FE, 0x3FF] and "cells" not in d["chars"][1]
              and d["chars"][1]["use_count"] == 1, "T2 range 3FEh..3FFh without cells keeps use_count")
        d = emu.call("pcg_chars_read", {"first": 0x3FE, "last": 0x3FF, "filter": "defined"})
        check([c["code"] for c in d["chars"]] == [0x3FF], "T2 filter 'defined' leaves 3FFh only")

        # T3 chyby
        _expect_error(emu, "pcg_chars_read", {"codes": [1], "first": 0, "last": 1}, "give either 'codes' or 'first' and 'last'")
        _expect_error(emu, "pcg_chars_read", {"first": 0}, "give either 'codes' or 'first' and 'last'")
        _expect_error(emu, "pcg_chars_read", {"codes": []}, "'codes' must be an array of 1 to 1024 codes 0 to 1023 without repeats")
        _expect_error(emu, "pcg_chars_read", {"codes": [5, 5]}, "'codes' must be an array of 1 to 1024 codes 0 to 1023 without repeats")
        _expect_error(emu, "pcg_chars_read", {"codes": [1024]}, "'codes' must be an array of 1 to 1024 codes 0 to 1023 without repeats")
        _expect_error(emu, "pcg_chars_read", {"codes": ["5"]}, "'codes' must be an array of 1 to 1024 codes 0 to 1023 without repeats")
        _expect_error(emu, "pcg_chars_read", {"first": 5, "last": 4}, "'first' and 'last' must be 0 to 1023 with first <= last")
        _expect_error(emu, "pcg_chars_read", {"first": 0, "last": 1024}, "'first' and 'last' must be 0 to 1023 with first <= last")
        _expect_error(emu, "pcg_chars_read", {"codes": [1], "filter": "x"}, "'filter' must be 'all', 'defined' or 'used'")
        _expect_error(emu, "pcg_chars_read", {"codes": [1], "want_bytes": 1}, "want_bytes must be a boolean")

        # T4 mapa jako text
        d = emu.call("pcg_screen_map")
        check((d["col"], d["row"], d["cols"], d["rows"], d["format"]) == (0, 0, 40, 25, "text"),
              "T4 default rectangle and format")
        check(len(d["pcg_rows"]) == 25 and len(d["text_rows"]) == 25 and len(d["attr_rows"]) == 25,
              "T4 25 rows of each kind")
        for r in (0, 2, 6, 8, 24):
            want_p = " ".join(f"{grid[(c, r)][3]:03X}" if (c, r) in grid and grid[(c, r)][3] is not None
                              else "---" for c in range(40))
            want_t = " ".join(f"{grid[(c, r)][0]:02X}" if (c, r) in grid else "00" for c in range(40))
            want_a = " ".join(f"{grid[(c, r)][1] << 4 | grid[(c, r)][2]:02X}" if (c, r) in grid else "00"
                              for c in range(40))
            check(d["pcg_rows"][r] == want_p, f"T4 pcg_rows[{r}] ({d['pcg_rows'][r][:47]}...)")
            check(d["text_rows"][r] == want_t, f"T4 text_rows[{r}]")
            check(d["attr_rows"][r] == want_a, f"T4 attr_rows[{r}]")
        pcg_cells = [p for *_x, p in cells if p is not None]
        check(d["pcg_cells"] == len(pcg_cells) and d["distinct_codes"] == len(set(pcg_cells)),
              f"T4 pcg_cells {d['pcg_cells']} and distinct_codes {d['distinct_codes']}")
        check(d["priority"] == "pcg_over_text" and d["pcg_layer"] is True and d["port_f0"] == 3
              and d["palette"] == list(PAL_ROT) and d["palette_stable"] is True and d["running"] is False,
              "T4 priority, PCG layer, port 0F0h, palette, palette_stable, running")

        # T5 formát cells
        d = emu.call("pcg_screen_map", {"format": "cells", "col": 8, "row": 2, "cols": 2, "rows": 1})
        check("pcg_rows" not in d and len(d["cells"]) == 2, "T5 two cells, no text rows")
        for item, c in zip(d["cells"], (8, 9)):
            ch, fg, bg, pcg = grid.get((c, 2), (0, 0, 0, None))
            want = {"cell": 80 + c, "col": c, "row": 2, "text_code": ch, "attr": fg << 4 | bg, "fg": fg,
                    "bg": bg, "text_set2": False, "pcg_enabled": pcg is not None, "pcg_code": pcg or 0,
                    "pcg_code_hex": f"0x{pcg or 0:03X}"}
            check(item == want, f"T5 cell ({c}, 2) = {item}")
        check(d["pcg_cells"] == 1 and d["distinct_codes"] == 1, "T5 counts over the rectangle only")

        # T6 obdélník přes okraj a neplatný formát
        _expect_error(emu, "pcg_screen_map", {"col": 39, "cols": 2}, "the cell rectangle must lie within 40 x 25")
        _expect_error(emu, "pcg_screen_map", {"rows": 0}, "the cell rectangle must lie within 40 x 25")
        _expect_error(emu, "pcg_screen_map", {"format": "Text"}, "'format' must be 'text' or 'cells'")

        # T8 arch jako PNG: rozsah 10h..1Fh v řádku 0 archu šířky 32
        fb = emu.call("get_frame_framebuffer_info")["palette"]

        def rgb_of(color):
            v = fb[_IGRB[color & 7]]
            return (v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF)

        def idx_of(code, px, py):
            return _pcg_index(code, px, py) if code in PCG_DEFS else 0

        d = emu.call("pcg_sheet_png", {"sheet_width": 32, "first": 0x10, "last": 0x1F, "scale": 1,
                                       "want_codes": True})
        check(d["rect"] == {"col": 16, "row": 0, "cols": 16, "rows": 1} and d["width"] == 128
              and d["height"] == 8, f"T8 rect {d['rect']}, size {d['width']} x {d['height']}")
        check(d["code_rows"] == [" ".join(f"{k:03X}" for k in range(0x10, 0x20))],
              f"T8 code_rows ({d['code_rows']})")
        check((d["first"], d["first_hex"], d["last"], d["last_hex"], d["chars"]) == (16, "0x010", 31, "0x01F", 16)
              and d["format"] == "png" and d["sections"] == "000:1x1" and d["sheet_rows"] == 32
              and d["sheet_width"] == 32 and d["view"] == "color" and d["palette_mode"] == "machine"
              and d["scale"] == 1 and d["grid"] is False and d["transparent"] is False
              and d["palette"] == list(PAL_ROT) and d["palette_stable"] is True,
              "T8 echoed options, range and common fields")
        w, h, rgba = _image_of(d)
        bad = 0
        for y in range(8):
            for x in range(128):
                i = idx_of(0x10 + x // 8, x % 8, y)
                want = (0, 0, 0, 255) if i == 0 else rgb_of(PAL_ROT[i]) + (255,)
                if tuple(rgba[(y * w + x) * 4:(y * w + x) * 4 + 4]) != want:
                    bad += 1
        check(bad == 0, f"T8 every pixel equals the model ({bad} differ)")

        # T9 úseky s blokem 2 x 2, pohled na rovinu, průhlednost, mřížka
        sec = {"sections": "000:1x1;010:2x2r", "first": 0x10, "last": 0x13, "scale": 1}
        d = emu.call("pcg_sheet_png", sec)
        check(d["rect"] == {"col": 0, "row": 1, "cols": 2, "rows": 2} and d["code_rows"] == ["010 011", "012 013"]
              and d["sections"] == "000:1x1;010:2x2r" and (d["width"], d["height"]) == (16, 16),
              f"T9 2x2 rows block: rect {d['rect']}, code_rows {d['code_rows']}")
        d = emu.call("pcg_sheet_png", dict(sec, view="red"))
        w, h, rgba = _image_of(d)
        bad = 0
        for y in range(16):
            for x in range(16):
                code = 0x10 + (x // 8) + 2 * (y // 8)
                lit = idx_of(code, x % 8, y % 8) & 2
                want = rgb_of(2) + (255,) if lit else (0, 0, 0, 255)
                if tuple(rgba[(y * w + x) * 4:(y * w + x) * 4 + 4]) != want:
                    bad += 1
        check(bad == 0, f"T9 view red lights only plane 2 bits ({bad} pixels differ)")
        d = emu.call("pcg_sheet_png", dict(sec, transparent=True))
        w, h, rgba = _image_of(d)
        bad = 0
        for y in range(16):
            for x in range(16):
                code = 0x10 + (x // 8) + 2 * (y // 8)
                a = rgba[(y * w + x) * 4 + 3]
                if a != (0 if idx_of(code, x % 8, y % 8) == 0 else 255):
                    bad += 1
        check(bad == 0, f"T9 transparent: index 0 has alpha 0 ({bad} pixels differ)")
        d = emu.call("pcg_sheet_png", dict(sec, grid=True, scale=2))
        check((d["width"], d["height"]) == (2 * 16 + 1, 2 * 16 + 1), f"T9 grid scale 2 size {d['width']} x {d['height']}")
        w, h, rgba = _image_of(d)
        check(tuple(rgba[(5 * w + 16) * 4:(5 * w + 16) * 4 + 4]) == (0x36, 0x3A, 0x3F, 255),
              "T9 grid line between the characters")

        # T10 soubor a want_data
        png_path = tmp / "sheet.png"
        d = emu.call("pcg_sheet_png", {"first": 0x10, "last": 0x1F, "path": str(png_path)})
        check(png_path.is_file() and png_path.read_bytes()[:8] == _PNG_SIG and "data_b64" not in d
              and d["path"] == str(png_path) and d["byte_size"] == png_path.stat().st_size,
              "T10 path: PNG file written, no data_b64, path in the response")
        d = emu.call("pcg_sheet_png", {"first": 0x10, "last": 0x1F, "want_data": False})
        check("data_b64" not in d and "path" not in d and len(d["image_sha256"]) == 64,
              "T10 want_data false: no data_b64, the hash stays")

        # T11 chyby
        _expect_error(emu, "pcg_sheet_png", {"sheet_width": 1}, "'sheet_width' must be 2 to 128")
        _expect_error(emu, "pcg_sheet_png", {"sections": "000:c64,1,1,1"},
                      "'sections' is not a valid layout for this sheet width (see emulator://docs/pcg)")
        _expect_error(emu, "pcg_sheet_png", {"sections": "x"},
                      "'sections' is not a valid layout for this sheet width (see emulator://docs/pcg)")
        _expect_error(emu, "pcg_sheet_png", {"view": "Color"}, "'view' must be 'color', 'blue', 'red' or 'green'")
        _expect_error(emu, "pcg_sheet_png", {"palette_mode": "rgb"}, "'palette_mode' must be 'machine' or 'identity'")
        _expect_error(emu, "pcg_sheet_png", {"scale": 9}, "'scale' must be 1 to 8")
        _expect_error(emu, "pcg_sheet_png", {"first": 0x20, "last": 0x10},
                      "'first' and 'last' must be 0 to 1023 with first <= last")
        _expect_error(emu, "pcg_sheet_png", {"grid": 1}, "grid must be a boolean")
        _expect_error(emu, "pcg_sheet_png", {"sheet_width": 128, "sections": "000:c64,32,1023,1023"},
                      "the layout needs more than 512 sheet rows")
        _expect_error(emu, "pcg_sheet_png", {"sheet_width": 128, "scale": 8, "sections": "000:1x1;3F0:c1,32,1,1"},
                      "image too large (more than 8388608 dots); lower 'scale' or narrow the range")
        # plán: c1,32,1,1 při šířce 128 a zvětšení 8 - kódy zaberou jen 32 x 32 pozic, obrázek je pod mezí
        d = emu.call("pcg_sheet_png", {"sheet_width": 128, "scale": 8, "sections": "000:c1,32,1,1", "want_data": False})
        check((d["width"], d["height"]) == (2048, 2048) and d["rect"] == {"col": 0, "row": 0, "cols": 32, "rows": 32},
              f"T11 c1,32,1,1 at width 128 and scale 8 fits ({d['width']} x {d['height']})")

        # T12 obraz mapy proti snímku obrazovky (každý bod plochy obrazu)
        for f0, pal in ((0x03, PAL_ROT), (0x01, PAL_INV)):
            _set_ports(emu, f0, pal)
            _w, _h, px = _frame(emu)
            d = emu.call("pcg_screen_map", {"image": True, "scale": 1, "layers": "all", "palette_mode": "machine"})
            im = d["image"]
            check((im["width"], im["height"], im["layers"], im["palette_mode"], im["scale"], im["transparent"])
                  == (320, 200, "all", "machine", 1, False), f"T12 F0={f0:02X}h image fields")
            w, h, rgba = _image_of(im)
            bad, first = 0, None
            for y in range(200):
                for x in range(320):
                    got = rgba[(y * w + x) * 4:(y * w + x) * 4 + 4]
                    want = px(_CANVAS_X + 2 * x, _CANVAS_Y + y) + b"\xff"
                    if got != want:
                        bad += 1
                        if first is None:
                            first = (x, y, got.hex(), want.hex())
            check(bad == 0, f"T12 F0={f0:02X}h every map pixel equals the screenshot ({bad} differ; first {first})")

        # T13 vrstva PCG s průhledností, výřez se zvětšením
        _set_ports(emu, 0x03, PAL_ROT)
        d = emu.call("pcg_screen_map", {"image": True, "scale": 1, "layers": "pcg", "transparent": True})
        w, h, rgba = _image_of(d["image"])
        bad = 0
        for r in range(25):
            for c in range(40):
                if (c, r) in grid and grid[(c, r)][3] is not None:
                    continue
                for y in range(8):
                    for x in range(8):
                        if rgba[((r * 8 + y) * w + c * 8 + x) * 4 + 3] != 0:
                            bad += 1
        check(bad == 0, f"T13 cells without PCG are transparent ({bad} pixels not)")
        d = emu.call("pcg_screen_map", {"image": True, "col": 8, "row": 2, "cols": 2, "rows": 1, "scale": 2})
        check((d["image"]["width"], d["image"]["height"]) == (32, 16) and len(d["pcg_rows"]) == 1,
              f"T13 cut 2 x 1 cells at scale 2 is 32 x 16 ({d['image']['width']} x {d['image']['height']})")
        d = emu.call("pcg_screen_map", {"path": str(tmp / "map.png")})
        check((tmp / "map.png").is_file() and d["image"]["path"] == str(tmp / "map.png")
              and "data_b64" not in d["image"], "T13 path alone makes the image and writes the file")
        d = emu.call("pcg_screen_map")
        check("image" not in d, "T13 no image by default")
        _expect_error(emu, "pcg_screen_map", {"image": True, "layers": "PCG"}, "'layers' must be 'all', 'pcg' or 'text'")

        # T14 návrh rozvržení: čtyři objekty 2 x 2 po řádcích (n, n+1 / n+2, n+3) od 040h
        _load_objects(emu, reg, ((2, 2, 0x40), (10, 5, 0x44), (20, 10, 0x48), (30, 15, 0x4C)))
        d = emu.call("pcg_suggest_layout")
        want = {"suggested": True, "first": 0, "first_hex": "0x000", "last": 1023, "last_hex": "0x3FF",
                "gw": 2, "gh": 2, "step_x": 1, "step_y": 2, "samples_x": 8, "samples_y": 8, "pairs": 16,
                "code_min": 0x40, "code_min_hex": "0x040", "code_max": 0x4F, "code_max_hex": "0x04F",
                "rule": "2x2r", "section": 1, "no_room": False, "range_clamped": False,
                "sheet_width": 32, "sections": "000:1x1;040:2x2r;050:1x1"}
        got = {k: d.get(k) for k in want}
        check(got == want, f"T14 suggestion for four 2 x 2 row objects ({got})")
        check(d["palette_stable"] is True and d["running"] is False and d["port_f0"] == 3,
              "T14 common fields")
        s = emu.call("pcg_sheet_png", {"sheet_width": d["sheet_width"], "sections": d["sections"],
                                       "scale": 1, "want_data": False})
        check(s["code_rows"][2].startswith("040 041 044 045 048 049 04C 04D ---")
              and s["code_rows"][3].startswith("042 043 046 047 04A 04B 04E 04F ---"),
              f"T14 the suggested sections give 2 x 2 blocks on sheet rows 2 and 3 ({s['code_rows'][2][:40]})")
        s = emu.call("pcg_sheet_png", {"sheet_width": d["sheet_width"], "sections": d["sections"],
                                       "first": 0x40, "last": 0x43, "scale": 1, "want_data": False})
        check(s["code_rows"] == ["040 041", "042 043"] and s["rect"] == {"col": 0, "row": 2, "cols": 2, "rows": 2},
              f"T14 first block of the section ({s['code_rows']}, {s['rect']})")
        # rozsah, ve kterém na obrazovce nic není: hranice rozsahu zůstanou v úsecích
        d = emu.call("pcg_suggest_layout", {"first": 0x100, "last": 0x1FF})
        check(d["suggested"] is False and d["reason"] == "nothing on the screen to learn from in this range"
              and d["sections"] == "000:1x1;100:1x1;200:1x1" and d["sheet_width"] == 32
              and (d["first_hex"], d["last_hex"]) == ("0x100", "0x1FF") and "rule" not in d
              and d["range_clamped"] is False,
              f"T14 empty range: suggested false, sections split at the range ({d.get('sections')})")

        # T14b rozsah přes víc úseků: návrh jen nad úsekem s first (jako okno), last oříznutý na
        # konec úseku, úseky zůstanou vzestupné a žádná nepravdivá chyba
        def ascending(sections):
            starts = [int(t.split(":")[0], 16) for t in sections.split(";")]
            return starts == sorted(set(starts)) and starts[0] == 0
        d = _call_raw(emu, "pcg_suggest_layout", {"sections": "000:1x1;040:2x2r;050:1x1"})
        check(d.get("success"), f"T14b range 000h..3FFh over three sections succeeds ({d.get('error')})")
        d = d["data"]
        check(d["suggested"] is False and d["range_clamped"] is True and (d["last"], d["last_hex"]) == (0x3F, "0x03F")
              and d["sections"] == "000:1x1;040:2x2r;050:1x1" and d["sheet_width"] == 32,
              f"T14b range clamped to the section 000h..03Fh, nothing there to learn from ({d})")
        d = emu.call("pcg_suggest_layout", {"first": 0x40, "sections": "000:1x1;040:1x1;050:1x1"})
        want = {"suggested": True, "range_clamped": True, "last": 0x4F, "last_hex": "0x04F", "code_min": 0x40,
                "code_max": 0x4F, "rule": "2x2r", "section": 1, "no_room": False, "sections": "000:1x1;040:2x2r;050:1x1"}
        got = {k: d.get(k) for k in want}
        check(got == want and ascending(d["sections"]), f"T14b range 040h..3FFh clamped to the section 040h..04Fh ({got})")
        # hranice 04Eh dělí poslední objekt: struktura jen z kódů úseku, nepřesáhne jeho konec
        d = emu.call("pcg_suggest_layout", {"first": 0x40, "sections": "000:1x1;04E:1x1"})
        want = {"suggested": True, "range_clamped": True, "last": 0x4D, "code_min": 0x40, "code_max": 0x4D,
                "rule": "2x2r", "section": 1, "sections": "000:1x1;040:2x2r;04E:1x1"}
        got = {k: d.get(k) for k in want}
        check(got == want and ascending(d["sections"]),
              f"T14b structure cut by the section end stays inside the section ({got})")

        # T15 obrazovka bez PCG
        _load_objects(emu, reg, ())
        d = emu.call("pcg_suggest_layout")
        check(d["suggested"] is False and d["reason"] == "nothing on the screen to learn from in this range"
              and d["sections"] == "000:1x1" and "gw" not in d,
              f"T15 screen without PCG: suggested false ({d.get('reason')}, {d.get('sections')})")

        # T16 chyby
        sixteen = ";".join(f"{k * 16:03X}:1x1" for k in range(16))
        _expect_error(emu, "pcg_suggest_layout", {"first": 0x100, "last": 0x1FF, "sections": sixteen},
                      "'first' and 'last' need more than 16 sections")
        _expect_error(emu, "pcg_suggest_layout", {"first": 5, "last": 4},
                      "'first' and 'last' must be 0 to 1023 with first <= last")
        _expect_error(emu, "pcg_suggest_layout", {"sections": "x"},
                      "'sections' is not a valid layout for this sheet width (see emulator://docs/pcg)")
        _expect_error(emu, "pcg_suggest_layout", {"sheet_width": 129}, "'sheet_width' must be 2 to 128")

        # zpět výchozí obrazovka pro zápis znaků
        _load_screen(emu, reg, cells)
        _set_ports(emu, 0x03, PAL_ROT)
        emu.call("run", {"frames": 3})
        emu.call("pause")

        # T17 zápis dvou znaků (body a roviny), kontrola přes region_read a pcg_chars_read
        pix60 = ["01234567", "76543210", "00000000", "77777777", "12121212", "34343434", "56565656", "70707070"]
        hex61 = ("0102040810204080", "FF00FF00FF00FF00", "8001800180018001")
        d = emu.call("pcg_chars_write", {"chars": [{"code": 0x61, "blue": hex61[0].lower(), "red": hex61[1],
                                                    "green": hex61[2]},
                                                   {"code": 0x60, "pixels": pix60}]})
        check((d["written"], d["bytes"], d["items"], d["refresh"], d["codes"]) == (2, 48, 3, True, [0x60, 0x61])
              and isinstance(d.get("state_rev"), int),
              f"T17 write result ({d})")
        want60 = [bytes(sum(((int(r[x]) >> j) & 1) << (7 - x) for x in range(8)) for r in pix60) for j in range(3)]
        for j in range(3):
            got = _region_read(emu, reg[("pcg_1500", j)], 0x60 * 8, 16)
            check(got == want60[j] + bytes.fromhex(hex61[j]), f"T17 plane {j + 1} bytes of 60h and 61h ({got.hex()})")
        d = emu.call("pcg_chars_read", {"codes": [0x60, 0x61]})
        check(d["chars"][0]["pixels"] == pix60 and [d["chars"][1][k] for k in ("blue", "red", "green")] == list(hex61),
              "T17 pcg_chars_read returns what was written")

        # T18 podmínka revize
        rev = emu.call("get_state")["state_rev"]
        before = _region_read(emu, reg[("pcg_1500", 0)], 0x62 * 8, 8)
        r = _call_raw(emu, "pcg_chars_write", {"chars": [{"code": 0x62, "pixels": ["7" * 8] * 8}],
                                               "expected_state_rev": rev - 1})
        check(not r.get("success") and (r.get("error") or "").startswith("Precondition failed: state changed"),
              f"T18 stale expected_state_rev refused ({r.get('error')})")
        check(_region_read(emu, reg[("pcg_1500", 0)], 0x62 * 8, 8) == before, "T18 planes unchanged after the refusal")
        d = emu.call("pcg_chars_write", {"chars": [{"code": 0x62, "pixels": ["7" * 8] * 8}],
                                         "expected_state_rev": rev, "refresh": False})
        check(d["codes"] == [0x62] and d["refresh"] is False and d["state_rev"] != rev,
              "T18 current expected_state_rev writes")

        # T19 neplatná druhá položka: nezapíše se nic
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 0x63, "pixels": ["1" * 8] * 8},
                                                         {"code": 0x64, "pixels": ["1" * 7 + "8"] + ["0" * 8] * 7}]},
                      "chars[1]: invalid pixels")
        d = emu.call("pcg_chars_read", {"codes": [0x63]})
        check(not d["chars"][0]["defined"], "T19 the first character was not written")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 0x63, "blue": "00", "red": "0" * 16,
                                                          "green": "0" * 16}]},
                      "chars[0]: invalid plane hex")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 0x63, "pixels": ["0" * 8] * 8, "blue": "0" * 16}]},
                      "chars[0]: give 'code' and either 'pixels' or 'blue', 'red' and 'green'")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 0x63, "blue": "0" * 16, "red": "0" * 16}]},
                      "chars[0]: give 'code' and either 'pixels' or 'blue', 'red' and 'green'")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"pixels": ["0" * 8] * 8}]},
                      "chars[0]: give 'code' and either 'pixels' or 'blue', 'red' and 'green'")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 0x63, "pixels": ["0" * 8] * 8, "hex": "00"}]},
                      "chars[0]: give 'code' and either 'pixels' or 'blue', 'red' and 'green'")
        for bad in ({"chars": []}, {"chars": [{"code": 5, "pixels": ["0" * 8] * 8}] * 2}, {"chars": "x"}, {}):
            _expect_error(emu, "pcg_chars_write", bad,
                          "'chars' must be an array of 1 to 1024 characters with distinct codes")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 1024, "pixels": ["0" * 8] * 8}]},
                      "chars[0].code must be 0 to 1023")
        _expect_error(emu, "pcg_chars_write", {"chars": [{"code": 1, "pixels": ["0" * 8] * 8}], "refresh": 1},
                      "refresh must be a boolean")

        # T20 refresh v pauze: snímek bez běhu ukáže nový znak (buňka (8, 2) nese znak 12h)
        check(grid[(8, 2)][3] == 0x12, "T20 cell (8, 2) shows character 12h")
        x, y = _CANVAS_X + 2 * 8 * 8, _CANVAS_Y + 2 * 8

        def shot_px():
            s = emu.call("get_frame_screenshot_raw")
            raw = base64.b64decode(s["data_b64"])
            o = (y * s["width"] + x) * s["bytes_per_pixel"]
            return tuple(raw[o:o + 3])
        check(shot_px() == rgb_of(PAL_ROT[2]), f"T20 before: the dot has colour of index 2 ({shot_px()})")
        emu.call("pcg_chars_write", {"chars": [{"code": 0x12, "pixels": ["5" * 8] * 8}]})
        check(shot_px() == rgb_of(PAL_ROT[5]),
              f"T20 after the write with refresh in pause: the dot has colour of index 5 ({shot_px()})")
        # bez refresh zůstane v pauze starý obraz (změnu ukáže až další snímek)
        emu.call("pcg_chars_write", {"chars": [{"code": 0x12, "pixels": ["1" * 8] * 8}], "refresh": False})
        check(shot_px() == rgb_of(PAL_ROT[5]), f"T20 refresh false in pause keeps the old picture ({shot_px()})")

        # T7 za běhu
        emu.call("run", {})
        d = emu.call("pcg_chars_read", {"codes": [0x12]})
        check(d["running"] is True and d["chars"][0]["code"] == 0x12, "T7 read while running: running true")
        emu.call("pause")

        # T21 paleta měněná programem za běhu: obě čtení palety se liší -> palette_stable false a warning;
        # v pauze zase true. Program: INC A; OUT (0F1h),A; JR zpět (s DI, mimo IPL obraz).
        emu.call("mem_write", {"addr": _LOOP, "data_hex": "3cd3f118fb"})
        emu.call("set_register", {"reg": "PC", "value": _LOOP})
        emu.call("run", {})
        stable = []
        for _ in range(8):
            d = emu.call("pcg_chars_read", {"codes": [0x12], "want_bytes": False, "want_pixels": False})
            check(d["running"] is True, "T21 read while the program changes the palette: running true")
            if d["palette_stable"]:
                check("warning" not in d, "T21 palette_stable true comes without warning")
            else:
                check(d.get("warning") == "palette or port 0F0h changed during the read; pause the emulator "
                                          "for a consistent result",
                      f"T21 palette_stable false comes with the warning ({d.get('warning')})")
            stable.append(d["palette_stable"])
        emu.call("pause")
        check(False in stable, f"T21 a palette changed during the read gives palette_stable false ({stable})")
        d = emu.call("pcg_chars_read", {"codes": [0x12]})
        check(d["palette_stable"] is True and "warning" not in d and d["running"] is False,
              "T21 paused again: palette_stable true, no warning")
        ok = True
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
