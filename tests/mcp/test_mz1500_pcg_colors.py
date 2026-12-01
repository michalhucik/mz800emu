#!/usr/bin/env python3
"""E2E test skládání barvy bodu na MZ-1500: text, vrstva PCG, paleta 0F1h (MCP pipe).

Pravidlo změřené na stroji 2026-11-30 (analyzátor na konektoru T-6, program mz1500_meas4,
všech 23 stránek):

  t = bod znaku svítí ? popředí atributu : pozadí atributu
  p = (bit 0 portu 0F0h a bit 3 bajtu na 0DC00h) ? index PCG : 0
  bit 1 portu 0F0h = 0:  i = bod znaku svítí ? popředí : (p != 0 ? p : pozadí)
  bit 1 portu 0F0h = 1:  i = p != 0 ? p : t
  barva = paleta[i]      (uvnitř obrazu; okraj je černý a paleta na něj nepůsobí)

Test zapíše přes MCP do VRAM a rovin PCG pevnou sadu buněk (text mezera / plný / levá
polovina, PCG vypnuté / index 0 / 2 / 5 / smíšený znak, pozadí 0 / 1, popředí 0 nad PCG)
a pro několik hodnot portů 0F0h a 0F1h porovná každý bod plochy obrazu 640 x 200 se
stejným pravidlem v Pythonu. Pokrývá:

  R1  paleta působí na popředí a pozadí textu, ne jen na PCG
  R2  index 0 PCG je průhledný i při bitu 1 portu 0F0h = 0 (pod ním pozadí atributu)
  R3  paleta působí i při bitu 0 portu 0F0h = 0 (vrstva PCG vypnutá)
      priorita v obou polohách bitu 1, popředí s barvou 0 nad PCG,
      okraj černý s paletou, kde položka 0 není černá,
      po resetu paleta identita (položka i = barva i; na stroji neměřeno, volba emulátoru)

Barvy RGB snímku se neberou z tabulky: první stránka (paleta identita, bez PCG s indexem 0
na pozadí, takže ji staré i nové vykreslování dává stejně) určí RGB barev 0 až 7 z pruhu
buněk s pozadím 0 až 7. Ty se navíc porovnají s pevnými literály standardního schématu
(STD_RGB, tytéž má jednotkový test tests/devices/pcg1500/test_pcg1500_view.c). Řádek 8
obsahuje znaky se stejnými dolními bity kódu a různými bity 9 a 8 (19h, 119h, 219h, 3FFh).
Procesor stojí v RAM na JR $ s DI; IPL obraz nepřepisuje.

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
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
#: Levý horní bod plochy obrazu ve snímku get_frame_screenshot_raw (MZ-1500).
_CANVAS_X, _CANVAS_Y = 32, 16
#: Display kódy znaků CG-ROM: mezera, plný znak, levá polovina (body 0 až 3).
CH_SPACE, CH_FULL, CH_LEFT = 0x00, 0x43, 0x7B

#: Znaky PCG: kód -> (index barvy bodů s jedničkou, 8 bajtů vzoru, levý bod = bit 7).
PCG_DEFS = {0x10 + k: (k, (0xFF,) * 8) for k in range(8)}
PCG_DEFS[0x18] = (2, (0xFF,) * 4 + (0,) * 4)   # horní polovina index 2, dolní index 0
PCG_DEFS[0x19] = (7, (0xF0,) * 8)              # levá polovina index 7, pravá index 0
# bity 9 a 8 kódu znaku (bajt na 0DC00h, bity 7 a 6): plné znaky v horních třetinách rovin
PCG_DEFS[0x119] = (1, (0xFF,) * 8)
PCG_DEFS[0x219] = (4, (0xFF,) * 8)
PCG_DEFS[0x3FF] = (6, (0xFF,) * 8)

#: Barvy 0 až 7 ve snímku při standardním barevném schématu (Normal; tabulka displeje přes
#: mapu {0, 9..15}). Tytéž literály má jednotkový test modulu prohlížeče PCG
#: (tests/devices/pcg1500/test_pcg1500_view.c, k_std_rgb); kdo změní barvy nebo mapu,
#: musí změnit oba testy.
STD_RGB = ("000000", "008ce8", "ff0000", "f054cc", "54ff54", "80ffff", "ffff28", "ffffff")

PAL_ID = tuple(range(8))
PAL_ROT = tuple((i + 1) & 7 for i in range(8))
PAL_INV = tuple(7 - i for i in range(8))
PAL_M0 = (3, 1, 2, 3, 4, 5, 6, 7)


def _cells():
    """Sada buněk: seznam (sloupec, řádek, znak, popředí, pozadí, kód PCG nebo None)."""
    out = []
    # řádek 0: pruh pozadí 0 až 7 bez PCG (kalibrace barev RGB)
    for k in range(8):
        out.append((k, 0, CH_SPACE, 7, k, None))
    # řádky 2 až 4: text x PCG x pozadí, popředí 6
    col = 0
    for row, ch in ((2, CH_SPACE), (3, CH_FULL), (4, CH_LEFT)):
        col = 0
        for pcg in (None, 0x10, 0x12, 0x15, 0x18, 0x19):
            for bg in (0, 1):
                out.append((col, row, ch, 6, bg, pcg))
                col += 2
    # řádek 6: popředí s barvou 0 nad PCG, další pozadí pod indexem 0
    extra = ((CH_FULL, 0, 1, 0x12), (CH_FULL, 0, 1, 0x10), (CH_LEFT, 0, 3, 0x15),
             (CH_SPACE, 6, 4, 0x10), (CH_SPACE, 6, 7, 0x19), (CH_LEFT, 5, 2, 0x18),
             (CH_FULL, 3, 0, None), (CH_LEFT, 1, 6, None))
    for i, (ch, fg, bg, pcg) in enumerate(extra):
        out.append((2 * i, 6, ch, fg, bg, pcg))
    # řádek 8: stejné dolní bity kódu (19h), různé bity 9 a 8
    for i, pcg in enumerate((0x19, 0x119, 0x219, 0x3FF)):
        out.append((2 * i, 8, CH_SPACE, 6, 0, pcg))
    return out


def _pcg_index(code, px, py):
    """Index barvy bodu (px, py) znaku PCG; levý bod = bit 7."""
    idx, pat = PCG_DEFS[code]
    return idx if pat[py] >> (7 - px) & 1 else 0


def _model(cgrom, cells, f0, pal):
    """Očekávaná plocha obrazu: 200 řádků po 320 indexech barvy 0 až 7 (po paletě).

    Opis tohoto pravidla je v jednotkovém testu mapy obrazovky okna PCG Editor
    (tests/devices/pcg1500/test_pcg1500_screen.c, ref_model()); kdo pravidlo změní,
    musí změnit obě místa.
    """
    grid = {(c, r): (ch, fg, bg, pcg) for c, r, ch, fg, bg, pcg in cells}
    rows = []
    for y in range(200):
        r, py = divmod(y, 8)
        line = bytearray()
        for c in range(40):
            ch, fg, bg, pcg = grid.get((c, r), (CH_SPACE, 0, 0, None))
            glyph = cgrom[ch * 8 + py]
            for px in range(8):
                tbit = glyph >> px & 1                 # pole CG-ROM: levý bod = bit 0
                p = _pcg_index(pcg, px, py) if (pcg is not None and f0 & 1) else 0
                if f0 & 2:
                    i = p if p else (fg if tbit else bg)
                else:
                    i = fg if tbit else (p if p else bg)
                line.append(pal[i])
        rows.append(bytes(line))
    return rows


def _regions(emu):
    d = emu.call("regions_list")
    return {(r["kind"], r.get("sub_id", 0)): r["id"] for r in d.get("regions", d)}


def _region_write(emu, rid, offset, data):
    for i in range(0, len(data), 4096):
        emu.call("region_write", {"region_id": rid, "offset": offset + i,
                                  "data_b64": base64.b64encode(data[i:i + 4096]).decode()})


def _region_read(emu, rid, offset, length):
    d = emu.call("region_read", {"region_id": rid, "offset": offset, "length": length})
    return base64.b64decode(d["data_b64"])


def _load_screen(emu, reg, cells):
    """Zapíše buňky do VRAM (znak, kód PCG, atribut, bajt 0DC00h) a znaky do rovin PCG."""
    chars, pcglo = bytearray(1024), bytearray(1024)
    attr, pcghi = bytearray(1024), bytearray(1024)
    for c, r, ch, fg, bg, pcg in cells:
        pos = r * 40 + c
        chars[pos] = ch
        attr[pos] = fg << 4 | bg
        if pcg is not None:
            pcglo[pos] = pcg & 0xFF
            pcghi[pos] = 0x08 | (pcg >> 2 & 0xC0)
    _region_write(emu, reg[("vram_700_char", 0)], 0, bytes(chars) + bytes(pcglo))
    _region_write(emu, reg[("vram_700_attr", 0)], 0, bytes(attr) + bytes(pcghi))
    planes = [bytearray(8192) for _ in range(3)]
    for code, (idx, pat) in PCG_DEFS.items():
        for py, b in enumerate(pat):
            for j in range(3):
                if idx >> j & 1:
                    planes[j][code * 8 + py] = b
    for j in range(3):
        _region_write(emu, reg[("pcg_1500", j)], 0, bytes(planes[j]))


def _park_cpu(emu):
    """Procesor na JR $ v RAM bez přerušení."""
    emu.call("mem_write", {"addr": _LOOP, "data_hex": "18fe"})
    emu.call("set_register", {"reg": "PC", "value": _LOOP})
    emu.call("set_cpu_flags", {"iff1": False, "iff2": False})


def _set_ports(emu, f0, pal):
    emu.call("io_write", {"port": 0xF0, "value": f0})
    for i, col in enumerate(pal):
        emu.call("io_write", {"port": 0xF1, "value": i << 4 | col})


def _frame(emu):
    """Poslední dokončený snímek: (šířka, výška, funkce bod(x, y) -> RGB)."""
    emu.call("run", {"frames": 3})
    r = emu.call("get_frame_screenshot_raw")
    if not r.get("available"):
        raise TestFailure("framebuffer is not available")
    w, h, bpp = r["width"], r["height"], r["bytes_per_pixel"]
    data = base64.b64decode(r["data_b64"])

    def px(x, y):
        o = (y * w + x) * bpp
        return bytes(data[o:o + 3])
    return w, h, px


def _canvas_rgb(px, x, y):
    """RGB bodu (x, y) plochy obrazu 320 x 200; ověří, že je zdvojený na dva sloupce."""
    a = px(_CANVAS_X + 2 * x, _CANVAS_Y + y)
    b = px(_CANVAS_X + 2 * x + 1, _CANVAS_Y + y)
    return a if a == b else None


def run(exe):
    """Všechny stránky. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_colors_"))
    emu = None
    ok = False
    fails = []

    def chk(cond, what):
        print(f"  {'PASS' if cond else 'FAIL'}: {what}")
        if not cond:
            fails.append(what)

    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        reg = _regions(emu)
        check(all(k in reg for k in (("vram_700_char", 0), ("vram_700_attr", 0), ("cgrom", 0),
                                     ("pcg_1500", 0), ("pcg_1500", 1), ("pcg_1500", 2))),
              "VRAM, CG-ROM and PCG plane regions exist")
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        check(cgrom[CH_SPACE * 8:CH_SPACE * 8 + 8] == bytes(8)
              and cgrom[CH_FULL * 8:CH_FULL * 8 + 8] == b"\xff" * 8
              and cgrom[CH_LEFT * 8:CH_LEFT * 8 + 8] == b"\x0f" * 8,
              "CG-ROM glyphs space, full and left half have the expected shape")
        cells = _cells()
        _park_cpu(emu)
        _load_screen(emu, reg, cells)

        # kalibrace: paleta identita, bit 1 = 0, pruh pozadí 0 až 7 (řádek 0)
        _set_ports(emu, 0x01, PAL_ID)
        _w, _h, px = _frame(emu)
        rgb = [_canvas_rgb(px, 8 * k + 4, 4) for k in range(8)]
        check(None not in rgb and len(set(rgb)) == 8,
              f"calibration strip gives 8 distinct colors ({[r.hex() if r else None for r in rgb]})")
        check([r.hex() for r in rgb] == list(STD_RGB),
              f"calibration colors equal the standard scheme literals {list(STD_RGB)}")
        lut = {c: i for i, c in enumerate(rgb)}

        pages = (
            ("P1 F0=01h palette 01234567 (R2: PCG index 0 over background 1)", 0x01, PAL_ID),
            ("P2 F0=03h palette 01234567 (PCG above the foreground)", 0x03, PAL_ID),
            ("P3 F0=01h palette 12345670 (R1 and R2)", 0x01, PAL_ROT),
            ("P4 F0=03h palette 76543210 (R1, PCG above the foreground)", 0x03, PAL_INV),
            ("P5 F0=00h palette 76543210 (R3: palette without the PCG layer)", 0x00, PAL_INV),
            ("P6 F0=02h palette 31234567 (bit 1 without bit 0: PCG off)", 0x02, PAL_M0),
        )
        for name, f0, pal in pages:
            _set_ports(emu, f0, pal)
            w, h, px = _frame(emu)
            want = _model(cgrom, cells, f0, pal)
            bad = 0
            first = None
            for y in range(200):
                for x in range(320):
                    got = lut.get(_canvas_rgb(px, x, y))
                    if got != want[y][x]:
                        bad += 1
                        if first is None:
                            first = (x, y, got, want[y][x])
            chk(bad == 0, f"{name}: every canvas pixel matches the rule "
                          f"({bad} differ; first {first})")
            # okraj: černý bez ohledu na paletu (vlevo nahoře a vpravo dole)
            black = rgb[0]
            borders = {px(2, 2), px(_CANVAS_X - 1, _CANVAS_Y + 50), px(w - 3, h - 3)}
            chk(borders == {black}, f"{name}: border is black (palette entry 0 = color {pal[0]})")

        # po resetu: paleta identita (na stroji neměřeno), 0F0h = 00h
        print("reset: palette after reset")
        _set_ports(emu, 0x03, PAL_INV)
        emu.call("reset")
        # IPL nesmí mezi resetem a čtením palety běžet (zapsal by identitu sám
        # a test by prošel i s jinou paletou po resetu): emulátor stojí a PC = 0.
        st = emu.call("get_registers")
        chk(st.get("PC") == 0, f"no instruction ran after the reset (PC {st.get('PC'):04X})")
        g = emu.call("get_periph_gdg")
        chk(list(g.get("palette", [])) == list(PAL_ID),
            f"after reset the palette is the identity 0..7 ({g.get('palette')})")
        chk(g.get("regDMD") == 0, f"after reset 0F0h = 00h ({g.get('regDMD')})")
        _park_cpu(emu)
        _load_screen(emu, reg, cells)
        w, h, px = _frame(emu)
        want = _model(cgrom, cells, 0x00, PAL_ID)
        bad = sum(1 for y in range(200) for x in range(320)
                  if lut.get(_canvas_rgb(px, x, y)) != want[y][x])
        chk(bad == 0, f"after reset the text shows colors 0..7 unchanged ({bad} pixels differ)")
        ok = not fails
        return ok
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=110)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
