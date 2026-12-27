#!/usr/bin/env python3
"""E2E test nástroje vram_view_png (obraz VRAM MZ-800 jako PNG) přes MCP pipe bez okna emulátoru.

Test naplní čtyři roviny pseudonáhodnými bajty, procesor stojí na JR $, a ověří:

  1  každý režim DMD 00h až 07h: pohled screen podle stroje = snímek obrazovky, bod po bodu
     (scroll vypnutý i zapnutý);
  2  cizí režim (mode) stroj nezmění a dá stejný obraz, jako když režim nastaví stroj;
  3  planes a raw: body = bity bajtů regionů vram_phys_plane (bit 0 vlevo);
  4  vlastní paleta, plane_mask a scale podle bodů a barev základního obrazu;
  5  text režimu MZ-700 (stroj po startu v monitoru) = snímek obrazovky;
  6  path zapíše soubor se stejným obrazem, image_sha256 sedí;
  7  za běhu: running true, obraz vznikne;
  8  MZ-700 a MZ-1500: chyba o nedostupnosti před kontrolou parametrů.

Geometrie snímku get_frame_screenshot_raw: 928 x 288, plocha obrazu 640 x 200 od (154, 46),
viz test_cg_text_screen.py. Proces běží izolovaně (dočasný --cfg-dir a --work-dir,
--no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import base64
import hashlib
import random
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_pcg_tools import _png_decode, _expect_error  # noqa: E402
from test_cg_text_screen import _regions, _region_write, _region_read, _park_cpu, _touch_screen  # noqa: E402

#: Levý horní roh plochy obrazu ve snímku obrazovky.
_CX, _CY = 154, 46
#: O kolik bodů dřív začíná obraz režimů 640x200 (DMD 04h až 07h), stejně jako na stroji.
_SHIFT_640 = 2


def _picture(emu, args=None, timeout=30.0):
    """Zavolá nástroj; vrátí odpověď, šířku, výšku a body RGBA."""
    d = emu.call("vram_view_png", args or {}, timeout=timeout)
    w, h, px = _decode(base64.b64decode(d["data_b64"]))
    check((w, h) == (d["width"], d["height"]) and hashlib.sha256(px).hexdigest() == d["image_sha256"],
          f"{args or {}}: PNG size {w} x {h} and image_sha256 match the answer")
    return d, w, h, px


def _decode(png):
    """Dekóduje PNG RGBA; vrátí šířku, výšku a bajty bodů."""
    w, h, px = _png_decode(png)
    return w, h, bytes(px)


def _screenshot(emu, dmd):
    """Plocha obrazu snímku obrazovky v režimu `dmd`: 200 řádků po 640 bodech RGB."""
    cx = _CX - (_SHIFT_640 if dmd & 0x0C == 4 else 0)
    r = emu.call("get_frame_screenshot_raw")
    check(r.get("available"), "the framebuffer is available")
    w, bpp, data = r["width"], r["bytes_per_pixel"], base64.b64decode(r["data_b64"])
    rows = []
    for y in range(200):
        o = ((_CY + y) * w + cx) * bpp
        line = data[o:o + 640 * bpp]
        rows.append(b"".join(line[x * bpp:x * bpp + 3] for x in range(640)))
    return rows


def _rgb_rows(w, h, px, step=1):
    """Řádky obrazu RGB bez průhlednosti (každý `step`-tý řádek)."""
    return [b"".join(px[(y * w + x) * 4:(y * w + x) * 4 + 3] for x in range(w)) for y in range(0, h, step)]


def _same_as_screen(emu, label, args=None):
    """Pohled screen musí být snímek obrazovky, řádky zdvojené."""
    d, w, h, px = _picture(emu, args)
    shot = _screenshot(emu, d["dmd"])
    check((w, h) == (640, 400), f"{label}: 640 x 400")
    even, odd = _rgb_rows(w, h, px, 2), _rgb_rows(w, h, px[w * 4:] + px[-w * 4:], 2)
    bad = sum(1 for y in range(200) for x in range(640) if even[y][x * 3:x * 3 + 3] != shot[y][x * 3:x * 3 + 3])
    check(bad == 0, f"{label}: every dot equals the screenshot ({bad} differ)")
    check(even == odd, f"{label}: lines are doubled")
    return d, px


def _out(emu, port, value):
    emu.call("io_write", {"port": port, "value": value})


def _frame(emu):
    emu.call("run", {"frames": 3})
    emu.call("pause")


def _part_modes(emu, planes):
    """Úkoly 1, 2 a 4."""
    pics = {}
    for dmd in range(8):
        _out(emu, 0xCE, dmd)
        _frame(emu)
        d, px = _same_as_screen(emu, f"mode {dmd:02X}h")
        check(d["dmd"] == dmd and d["mode_from_machine"] is True and d["machine"]["dmd"] == dmd
              and d["palette"]["plt"] == [1, 6, 10, 15], f"mode {dmd:02X}h: registers in the answer")
        pics[dmd] = px
    _out(emu, 0xCE, 0)
    _frame(emu)
    for dmd in range(1, 8):
        d, _w, _h, px = _picture(emu, {"mode": dmd})
        check(px == pics[dmd] and d["mode_from_machine"] is False and d["machine"]["dmd"] == 0,
              f"mode {dmd:02X}h forced on a machine in mode 00h gives the same picture")
    check(emu.call("get_periph_gdg")["regDMD"] == 0, "the tool did not change the display mode")

    # vlastní paleta: obraz identity nese kódy, barvy přes tabulku displeje
    table = emu.call("get_frame_framebuffer_info")["palette"]
    rgb = [bytes((c >> 16 & 0xFF, c >> 8 & 0xFF, c & 0xFF)) for c in table]
    p1, p2 = planes[0], planes[1]
    d, w, h, px = _picture(emu, {"palette": "custom", "plt": [3, 0, 12, 7], "plane_mask": 2})
    bad = 0
    for y in range(200):
        for x in range(320):
            code = (p2[y * 40 + (x >> 3)] >> (x & 7) & 1) << 1
            o = (2 * y * w + 2 * x) * 4
            bad += px[o:o + 3] != rgb[(3, 0, 12, 7)[code]]
    check(bad == 0 and d["planes_used"] == 2, f"custom palette with plane II only ({bad} dots differ)")
    d, w, h, px = _picture(emu, {"palette": "identity", "scale": 2})
    bad = 0
    for y in range(200):
        for x in range(320):
            i = y * 40 + (x >> 3)
            code = (p1[i] >> (x & 7) & 1) | (p2[i] >> (x & 7) & 1) << 1
            o = (4 * y * w + 4 * x) * 4
            bad += px[o:o + 3] != rgb[code]
    check((w, h) == (1280, 800) and bad == 0, f"identity palette, scale 2 ({bad} dots differ)")
    d, w, h, px = _picture(emu, {"view": "frames"})
    check(len(d["tiles"]) == 2 and [t["dmd"] for t in d["tiles"]] == [0, 1], "frames: tiles of modes 00h and 01h")
    check((w, h) == (640, 808) and [t["y"] for t in d["tiles"]] == [0, 408], "frames: 640 x 808, frame B from line 408")
    for t in d["tiles"]:
        tile = b"".join(px[((t["y"] + y) * w + t["x"]) * 4:((t["y"] + y) * w + t["x"] + 640) * 4] for y in range(400))
        check(tile == pics[t["dmd"]], f"frames: tile of mode {t['dmd']:02X}h equals its own picture")


def _part_planes(emu, planes):
    """Úkol 3."""
    d, w, h, px = _picture(emu, {"view": "planes"})
    check([t["plane_name"] for t in d["tiles"]] == ["I", "II", "III", "IV"] and "dmd" not in d, "planes: four tiles")
    for t in d["tiles"]:
        data, bad = planes[t["plane"]], 0
        for y in range(200):
            for x in range(320):
                on = data[y * 40 + (x >> 3)] >> (x & 7) & 1
                o = ((t["y"] + y) * w + t["x"] + x) * 4
                bad += px[o:o + 4] != (b"\xff\xff\xff\xff" if on else b"\x00\x00\x00\xff")
        check(bad == 0, f"planes: tile {t['plane_name']} = bits of the plane ({bad} dots differ)")
    d, w, h, px = _picture(emu, {"view": "raw", "raw_plane": 3, "raw_width": 33})
    check(w == 264 and d["planes_used"] == 8, f"raw: width 33 bytes = 264 dots ({w})")
    bad = 0
    for i in range(w // 8 * h):
        for b in range(8):
            o = ((i // 33) * w + (i % 33) * 8 + b) * 4
            want = b"\x00\x00\x00\x00"
            if i < 8192:
                want = b"\xff\xff\xff\xff" if planes[3][i] >> b & 1 else b"\x00\x00\x00\xff"
            bad += px[o:o + 4] != want
    check(bad == 0, f"raw: all bytes of plane IV, transparent after the end ({bad} dots differ)")


def _part_mz800(exe, tmp):
    print(f"\n=== {exe.name} ===")
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("set_speed", {"mode": "max"})
        for _ in range(8):
            emu.call("run", {"frames": 25})
            emu.call("pause")
            if emu.call("get_periph_gdg").get("regDMD") == 0x08:
                break
        d, _px = _same_as_screen(emu, "MZ-700 text")
        check(d["mode_name"] == "MZ-700 text" and "palette" not in d, "MZ-700 text: mode name, no palette")
        d, _w, _h, _px = _picture(emu, {"mode": 0})
        check("MZ-700 mode" in d.get("warning", ""), "graphics mode with the machine palette in MZ-700 mode: warning")

        _park_cpu(emu)
        reg = _regions(emu)
        rnd = random.Random(800)
        _region_write(emu, reg[("vram_phys_plane", 0)], 0, bytes(rnd.randrange(256) for _ in range(8192)))
        _touch_screen(emu, reg)  # zápis do regionu sám obraz nepřekreslí
        _frame(emu)
        _d, text = _same_as_screen(emu, "MZ-700 text, random characters")
        _out(emu, 0xCE, 0)
        _frame(emu)
        d, _w, _h, px = _picture(emu, {"mode": 8})
        check(px == text and d["machine"]["dmd"] == 0, "MZ-700 text forced on a machine in mode 00h gives the same picture")
        d = emu.call("vram_view_png", {"mode": 12, "want_data": False})
        check("draws the cells differently" in d.get("warning", ""), "mode 0Ch: warning about the cells")
        for i, c in enumerate((1, 6, 10, 15)):
            _out(emu, 0xF0, i << 4 | c)
        _out(emu, 0xF0, 0x41)  # PALGRP 1
        planes = [bytes(rnd.randrange(256) for _ in range(8192)) for _ in range(4)]
        for i in range(4):
            _region_write(emu, reg[("vram_phys_plane", i)], 0, planes[i])
            check(_region_read(emu, reg[("vram_phys_plane", i)], 0, 4096) == planes[i][:4096], f"plane {i} filled")
        _part_modes(emu, planes)
        _part_planes(emu, planes)

        # HW scroll: SSA 0, SEA 7Dh, SW 7Dh, SOF 0A5h (jednotky portů)
        for port, value in ((0x04CF, 0x00), (0x05CF, 0x7D), (0x03CF, 0x7D), (0x01CF, 0xA5), (0x02CF, 0x00)):
            _out(emu, port, value)
        for dmd in (0, 2, 6):
            _out(emu, 0xCE, dmd)
            _frame(emu)
            d, px = _same_as_screen(emu, f"mode {dmd:02X}h with HW scroll")
            check(d["machine"]["scroll_enabled"] is True, "scroll_enabled is true")
            _d, _w, _h, off = _picture(emu, {"scroll": "off"})
            check(off != px, "scroll off gives another picture")

        out = tmp / "vram.png"
        d = emu.call("vram_view_png", {"path": str(out)})
        w, h, px = _decode(out.read_bytes())
        check(d["path"] == str(out) and "data_b64" not in d and hashlib.sha256(px).hexdigest() == d["image_sha256"],
              "path: the file holds the picture of the answer")
        emu.call("set_speed", {"mode": "normal"})
        emu.call("run")
        d, _w, _h, running = _picture(emu)
        check(d["running"] is True and running == px, "running: same picture of a parked machine")
        emu.call("pause")
        _expect_error(emu, "vram_view_png", {"expected_state_rev": 1}, "expected_state_rev")
    finally:
        emu.close()


def _part_other_machine(exe, tmp):
    print(f"\n=== {exe.name} ===")
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("get_periph_gdg")
        _expect_error(emu, "vram_view_png", {"mode": 99}, "VRAM view tools are not available on this platform (MZ-800 only)")
    finally:
        emu.close()


def main():
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz_vram_view_") as td:
            _part_mz800(exe, Path(td))
        for name in ("mz700emu-pal", "mz1500emu"):
            exe = _find_exe(name)
            if exe is not None:
                with tempfile.TemporaryDirectory(prefix="mz_vram_view_") as td:
                    _part_other_machine(exe, Path(td))
    except TestFailure as e:
        print(f"FAILED: {e}")
        return 1
    print("\nAll checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
