#!/usr/bin/env python3
"""E2E test pravidla textové obrazovky 40 x 25 proti snímku obrazovky (MCP pipe).

Pravidlo bodu textu, ze kterého kreslí mapu pohled Screen okna Character Generator
(modul cg_screen):

  buňka  = (y div 8) * 40 + (x div 8)       (ustálený režim, řádky od začátku VRAM)
  bajt   = generátor[((atribut & 80h) << 4) | (kód * 8 + y mod 8)]
  bod    = bit (x mod 8) bajtu               (levý bod = bit 0, formát CG-ROM)
  barva  = bod ? bity 6 až 4 atributu : bity 2 až 0 atributu
           (MZ-1500: paleta portu 0F1h[barva], i při vypnuté vrstvě PCG)
  RGB    = get_frame_framebuffer_info.palette[{0, 9, 10, 11, 12, 13, 14, 15}[barva]]

Test zapíše přes MCP vlastní obrazovku (1000 kódů a atributů z pevného generátoru čísel:
všech 256 kódů, obě sady, všech 8 barev popředí i pozadí) a porovná každý bod plochy obrazu
320 x 200 se stejným pravidlem v Pythonu:

  A  MZ-800 v režimu MZ-700 (mz800emu): generátor = CG-RAM s osmi vlastními znaky
     (CG-RAM se liší od CG-ROM);
  B  MZ-700 (mz700emu-pal): generátor = CG-ROM; s kartou PCG-700 zapnutou je generátor
     CG-ROM, v níž kódy 80h až 0FFh obou sad nahrazuje RAM karty, s vypnutou zase CG-ROM;
  C  MZ-1500 (mz1500emu): vrstva PCG vypnutá (bit 0 portu 0F0h = 0), generátor = CG-ROM;
     paleta identita a pak paleta posunutá o 1 (barva c -> c + 1 mod 8).

Geometrie snímku get_frame_screenshot_raw (změřeno prvním během 2026-12-02, příkaz nemá
volbu výřezu): plocha obrazu 640 x 200 bodů snímku, každý bod obrazu zdvojený vodorovně,
levý horní roh MZ-800 (154, 46) ve snímku 928 x 288, MZ-700 a MZ-1500 (32, 16) ve snímku
704 x 232.

Na MZ-800 zápis do regionů vram_700_* a cgram_700 obraz nepřekreslí (region bez příznaku
změny obrazovky); test proto po zápisu přepíše jeden bajt VRAM stejnou hodnotou přes
logický prostor (zápis jako od procesoru, obraz se překreslí celý).

Procesor stojí v RAM na JR $ s DI, obrazovku nepřepisuje. Proces běží izolovaně (dočasný
--cfg-dir a --work-dir, --no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu i mz700emu-pal).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Smyčka procesoru v RAM (JR $).
_LOOP = 0x2000
#: Program zápisu bajtu do 0E012h (řízení karty PCG-700) před smyčkou.
_PROG = 0x2010
#: Levý horní bod plochy obrazu ve snímku (změřeno, viz popis modulu).
_CANVAS = {"mz800emu": (154, 46), "mz700emu-pal": (32, 16), "mz1500emu": (32, 16)}
#: Index palety displeje pro barvu stroje 0 až 7.
_MAP = (0, 9, 10, 11, 12, 13, 14, 15)

#: Vlastní znaky CG-RAM (MZ-800): (sada, kód, 8 bajtů, levý bod = bit 0).
_OWN = (
    (0, 0x41, (0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80)),
    (0, 0x00, (0x81, 0x00, 0x3C, 0x00, 0x18, 0x00, 0xFF, 0x0F)),
    (0, 0x7F, (0x0F, 0x0F, 0x0F, 0x0F, 0xF0, 0xF0, 0xF0, 0xF0)),
    (0, 0xC3, (0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x80)),
    (1, 0x41, (0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01)),
    (1, 0x10, (0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0)),
    (1, 0x80, (0x55, 0xAA, 0x55, 0xAA, 0x01, 0x03, 0x07, 0x0F)),
    (1, 0xFF, (0xFE, 0x01, 0xFE, 0x01, 0x00, 0xFF, 0x00, 0xFF)),
)


def _screen():
    """Kódy a atributy 1000 buněk: kód (i * 37 + 11) mod 256 (všech 256), atribut z LCG."""
    chars, attr = bytearray(1024), bytearray(1024)
    seed = 0x1234
    for i in range(1000):
        chars[i] = (i * 37 + 11) & 0xFF
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        attr[i] = (seed >> 16) & 0xFF
    a = attr[:1000]
    if (len({x & 0x80 for x in a}) != 2 or len({x >> 4 & 7 for x in a}) != 8
            or len({x & 7 for x in a}) != 8 or len(set(chars[:1000])) != 256):
        raise TestFailure("test screen does not cover all codes, both sets and all colors")
    return bytes(chars), bytes(attr)


def _model(chr_, attr, gen, x, y, palette=None):
    """Barva stroje 0 až 7 bodu (x, y) plochy 320 x 200 podle pravidla buňky.

    palette: MZ-1500 paleta portu 0F1h (8 barev), barva bodu je pak palette[barva];
    None = barvy atributu (MZ-800, MZ-700). Mění se spolu s ref_point() v
    tests/cg/test_cg_screen.c (jednotkový test modulu).
    """
    cell = (y >> 3) * 40 + (x >> 3)
    a = attr[cell]
    byte = gen[((a & 0x80) << 4) | (chr_[cell] * 8 + (y & 7))]
    c = (a >> 4) & 7 if byte >> (x & 7) & 1 else a & 7
    return c if palette is None else palette[c] & 7


def _regions(emu):
    d = emu.call("regions_list")
    return {(r["kind"], r.get("sub_id", 0)): r for r in d.get("regions", d)}


def _region_write(emu, reg, offset, data):
    for i in range(0, len(data), 4096):
        emu.call("region_write", {"region_id": reg["id"], "offset": offset + i,
                                  "data_b64": base64.b64encode(data[i:i + 4096]).decode()})


def _region_read(emu, reg, offset, length):
    d = emu.call("region_read", {"region_id": reg["id"], "offset": offset, "length": length})
    return base64.b64decode(d["data_b64"])


def _park_cpu(emu, prog=None):
    """Procesor na JR $ v RAM bez přerušení; volitelně nejdřív krátký program před smyčkou."""
    emu.call("mem_write", {"addr": _LOOP, "data_hex": "18fe"})
    pc = _LOOP
    if prog is not None:
        emu.call("mem_write", {"addr": _PROG, "data_hex": prog.hex()
                               + bytes([0xC3, _LOOP & 0xFF, _LOOP >> 8]).hex()})
        pc = _PROG
    emu.call("set_register", {"reg": "PC", "value": pc})
    emu.call("set_cpu_flags", {"iff1": False, "iff2": False})


def _touch_screen(emu, reg):
    """Přepíše bajt 0D000h stejnou hodnotou přes logický prostor (obraz se překreslí)."""
    b = _region_read(emu, reg[("logical", 0)], 0xD000, 1)
    _region_write(emu, reg[("logical", 0)], 0xD000, b)


def _compare(emu, name, label, chr_, attr, gen, palette=None):
    """Porovná každý bod plochy obrazu snímku s pravidlem; vrací počet lišících se bodů."""
    emu.call("run", {"frames": 3})
    emu.call("pause")
    pal = emu.call("get_frame_framebuffer_info")["palette"]
    rgb = [bytes(((pal[_MAP[c]] >> 16) & 0xFF, (pal[_MAP[c]] >> 8) & 0xFF, pal[_MAP[c]] & 0xFF))
           for c in range(8)]
    r = emu.call("get_frame_screenshot_raw")
    if not r.get("available"):
        raise TestFailure(f"{label}: framebuffer is not available")
    w, bpp = r["width"], r["bytes_per_pixel"]
    data = base64.b64decode(r["data_b64"])
    cx, cy = _CANVAS[name]
    bad = 0
    first = None
    for y in range(200):
        row = (cy + y) * w
        for x in range(320):
            want = rgb[_model(chr_, attr, gen, x, y, palette)]
            o = (row + cx + 2 * x) * bpp
            a, b = data[o:o + 3], data[o + bpp:o + bpp + 3]
            if a != want or b != want:
                bad += 1
                if first is None:
                    first = (x, y, a.hex(), b.hex(), want.hex())
    check(bad == 0, f"{label}: every canvas pixel matches the text rule "
                    f"({bad} differ; first (x, y, left, right, want) {first})")
    return bad


def _start(exe, tmp, sub):
    """Spustí emulátor s vlastním podadresářem dočasného adresáře."""
    d = tmp / sub
    d.mkdir()
    return PipeEmu(exe, d)


def _load(emu, reg, chr_, attr):
    _region_write(emu, reg[("vram_700_char", 0)], 0, chr_)
    _region_write(emu, reg[("vram_700_attr", 0)], 0, attr)


def _part_mz800(exe, tmp):
    print(f"\n=== A: {exe.name} (MZ-700 mode) ===")
    emu = _start(exe, tmp, "a")
    try:
        emu.call("set_speed", {"mode": "max"})
        reg = None
        for _ in range(8):
            emu.call("run", {"frames": 25})
            emu.call("pause")
            reg = _regions(emu)
            g = emu.call("get_periph_gdg")
            cgram = _region_read(emu, reg[("cgram_700", 0)], 0, 4096)
            cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
            if g.get("regDMD") == 0x08 and cgram == cgrom:
                break
        check(g.get("regDMD") == 0x08, f"monitor runs in MZ-700 mode (DMD {g.get('regDMD')})")
        check(cgram == cgrom, "CG-RAM holds the CG-ROM copy after the IPL")
        check(emu.call("get_video_text_dump").get("available") is True, "text dump is available")
        _park_cpu(emu)
        gen = bytearray(cgrom)
        for s, k, pat in _OWN:
            gen[s * 0x800 + k * 8:s * 0x800 + k * 8 + 8] = bytes(pat)
        gen = bytes(gen)
        _region_write(emu, reg[("cgram_700", 0)], 0, gen)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        emu.call("run", {"frames": 1})
        emu.call("pause")
        # obraz se porovnává s tím, co je ve stroji po běhu (procesor nic nepřepsal)
        gen_now = _region_read(emu, reg[("cgram_700", 0)], 0, 4096)
        chr_now = _region_read(emu, reg[("vram_700_char", 0)], 0, 1024)
        attr_now = _region_read(emu, reg[("vram_700_attr", 0)], 0, 1024)
        check(gen_now == gen and chr_now == chr_ and attr_now == attr,
              "CG-RAM and VRAM hold the written data")
        check(gen_now != cgrom, "CG-RAM differs from CG-ROM")
        _compare(emu, exe.stem, "MZ-800 CG-RAM", chr_now, attr_now, gen_now)
    finally:
        emu.close()


def _pcg_gen(cgrom, ram):
    """Generátor stroje se zapnutou kartou PCG-700: CG-ROM, kódy 80h až 0FFh z RAM karty."""
    gen = bytearray(cgrom)
    for s in range(2):
        for i in range(128):
            for r in range(8):
                gen[s * 0x800 + (0x80 + i) * 8 + r] = ram[s * 0x400 + i * 8 + r]
    return bytes(gen)


def _part_mz700(exe, tmp):
    print(f"\n=== B: {exe.name} ===")
    emu = _start(exe, tmp, "b")
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        reg = _regions(emu)
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        _park_cpu(emu)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        _compare(emu, exe.stem, "MZ-700 CG-ROM", chr_, attr, cgrom)

        # karta PCG-700: vlastní znaky v RAM karty, zapnutí zápisem 00h do 0E012h
        emu.call("periph_attach", {"kind": "pcg700"})
        reg = _regions(emu)
        dev = [v for k, v in reg.items() if k[0] == "device"]
        check(len(dev) == 1 and dev[0]["size"] == 2048, f"PCG-700 RAM region ({dev})")
        ram = bytes(((i * 73) ^ (i >> 3) * 29) & 0xFF for i in range(2048))
        _region_write(emu, dev[0], 0, ram)
        check(_region_read(emu, dev[0], 0, 2048) == ram, "PCG-700 RAM holds the written data")
        _park_cpu(emu, bytes([0x3E, 0x00, 0x32, 0x12, 0xE0]))  # LD A,00h; LD (0E012h),A
        _touch_screen(emu, reg)
        _compare(emu, exe.stem, "MZ-700 PCG-700 on", chr_, attr, _pcg_gen(cgrom, ram))
        _park_cpu(emu, bytes([0x3E, 0x08, 0x32, 0x12, 0xE0]))  # LD A,08h; LD (0E012h),A
        _touch_screen(emu, reg)
        _compare(emu, exe.stem, "MZ-700 PCG-700 off", chr_, attr, cgrom)
    finally:
        emu.close()


def _part_mz1500(exe, tmp):
    print(f"\n=== C: {exe.name} (PCG layer off) ===")
    from test_mz1500_pcg_colors import _set_ports, PAL_ID, PAL_ROT  # noqa: E402 - jen pro část C
    emu = _start(exe, tmp, "c")
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        reg = _regions(emu)
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        _park_cpu(emu)
        _set_ports(emu, 0x00, PAL_ID)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        _compare(emu, exe.stem, "MZ-1500 CG-ROM", chr_, attr, cgrom, PAL_ID)
        # paleta 0F1h působí i při vypnuté vrstvě PCG: barva bodu = paleta[barva atributu]
        _set_ports(emu, 0x00, PAL_ROT)
        _touch_screen(emu, reg)
        _compare(emu, exe.stem, "MZ-1500 CG-ROM, rotated palette", chr_, attr, cgrom, PAL_ROT)
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=170)
    parts = ((_find_exe("mz800emu"), _part_mz800), (_find_exe("mz700emu-pal"), _part_mz700))
    if all(exe is None for exe, _ in parts):
        print("SKIP: no mz800emu or mz700emu-pal binary found")
        return 77
    parts += ((_find_exe("mz1500emu"), _part_mz1500),)
    tmp = Path(tempfile.mkdtemp(prefix="cg_text_screen_"))
    ok = False
    try:
        for exe, part in parts:
            if exe is None:
                print(f"\n=== {part.__name__}: binary not found, skipped ===")
                continue
            part(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"  FAIL: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
