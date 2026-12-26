#!/usr/bin/env python3
"""Scénáře GDG s přístupy v dané poloze řádku: pomocná knihovna testů MCP (režim pipe).

Scénář je slovník:

- ``planes``  semínko obsahu VRAM (4 x 8192 B, roviny I až IV) nebo přímo 32768 bajtů,
- ``setup``   seznam (druh, adresa, data) provedený bez vazby na čas před dvěma klidovými snímky,
- ``events``  seznam skupin; skupina = (řádek, sloupec, [(druh, adresa, data, mezera), ...]),
- ``pre``     volitelně skupiny provedené ve snímku před snímkem událostí (zapnutí CKSW),
- ``line``    délka řádku ve snímku událostí (1136, s CKSW = 1 1120).

Druh je ``ow`` (OUT (C),A), ``ir`` (IN A,(C)), ``mw`` (LD (HL),A) nebo ``mr`` (LD A,(HL)).
Řádek a sloupec jsou souřadnice emulátoru (řádek 0 až 311, sloupec 0 až 1135; sloupec 0 leží 186 px
za sestupnou hranou /HSYN) a určují náběžnou hranu taktu T1 M-cyklu, který na port nebo do paměti
přistupuje. Hodiny CPU mají 5 px na takt, sloupec se zaokrouhlí nahoru na nejbližší dosažitelný.
``mezera`` je počet px navíc před další instrukcí skupiny (násobek 5, ne 5, 10, 15, 25, 45).

Knihovna vznikla v emu-experiments gdg-fuzz, kde tytéž scénáře přehrává C model netlistu GDG;
tady slouží testu test_gdg_netlist_golden.py. Výstupy pro uživatele anglicky.
"""
import base64
import random
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid dočasného adresáře
import test_gdg_cksw as h  # noqa: E402 - PipeEmu a výchozí stav stroje

#: Délka řádku a počet řádků snímku PAL.
LINE, LINES = 1136, 312
#: Sloupec 0 emulátoru v px od sestupné hrany /HSYN.
COL0 = 186
#: Rozměr snímku emulátoru.
W, H = 928, 288
#: Adresy pomocného kódu v RAM emulátoru: čekací smyčka a místo pro instrukce události.
LOOP, CODE = 0x3000, 0x5200
#: Kolik px před cílovou instrukcí se emulátor zastaví (čekací smyčka JP má 50 px).
LEAD = 100
#: Druh události -> (kód instrukce, px od začátku instrukce do T1 přístupového M-cyklu, délka bez čekání).
INSTR = {"ow": ("ed79", 40, 60), "ir": ("ed78", 40, 60), "mw": ("77", 20, 35), "mr": ("7e", 20, 35)}

#: IGRB 0 až 15 v RGB výchozího barevného schématu emulátoru.
_SCHEME = ("000000 4040ac d03400 b40c8c 406c00 24ccff e8d430 d0d0d0 "
           "848484 008ce8 ff0000 f054cc 54ff54 80ffff ffff28 ffffff").split()
_RGB = {bytes.fromhex(c): i for i, c in enumerate(_SCHEME)}


class HarnessError(Exception):
    """Chyba harnessu (ne nález): událost nejde umístit, model hlásí chybu apod."""


def make_planes(seed):
    """Obsah VRAM podle semínka: 32768 bajtů (roviny I až IV); bajty jsou přímo data."""
    if isinstance(seed, (bytes, bytearray)):
        return bytes(seed)
    return random.Random(seed).randbytes(32768)


def pad_hex(delta):
    """Instrukce bez vlivu na A, BC, HL o délce ``delta`` px: NOP 20, INC DE 30, LD E,n 35.

    Vrací (hex, počet instrukcí); ``delta`` 5, 10, 15, 25 a 45 složit nejde.
    """
    for ld in range(2):
        for inc in range(3):
            rest = delta - 35 * ld - 30 * inc
            if rest >= 0 and rest % 20 == 0:
                return "1e00" * ld + "13" * inc + "00" * (rest // 20), ld + inc + rest // 20
    raise HarnessError(f"pad {delta} px cannot be built")



class Emu:
    """Emulátor v režimu pipe; jeden proces, mezi scénáři se resetuje."""

    def __init__(self, exe):
        self.tmp = Path(tempfile.mkdtemp(prefix="gdgscn_"))
        self.e = h.PipeEmu(exe, self.tmp)
        self.regions = None
        self.f0 = None
        self.epoch = 0
        self.line = LINE
        self.pre = []

    def close(self):
        """Ukončí emulátor a smaže jeho dočasný adresář."""
        self.e.close()
        emu_test_proc.rmtree_retry(self.tmp)

    def call(self, cmd, data=None):
        return self.e.call(cmd, data)

    def pos(self):
        """Číslo snímku, čas v px od začátku snímku událostí (před jeho určením od resetu) a registr A."""
        o = self.call("state_observe", {"windows": []})
        return o["time"]["frame"], o["time"]["ticks"] - self.epoch, o["regs"]["AF"] >> 8

    def start(self, sc, want=None):
        """Reset, výchozí stav scénáře a klidové snímky; skončí na začátku snímku událostí.

        ``want`` je požadovaná fáze hodin CPU (čas hranice instrukce od začátku snímku modulo 5);
        emulátor přidá až čtyři klidové snímky, aby ji měl. Vrací skutečnou fázi.

        Má-li scénář ``pre`` (skupiny instrukcí jako ``events``), provedou se ve snímku s touto fází
        (řádek 1136 px) a snímkem událostí je až snímek následující; ``line`` scénáře je pak délka
        řádku ve snímku událostí (1120 s CKSW = 1). Časy cyklů z ``pre`` zůstanou v ``self.pre``.
        """
        self.call("pause")
        self.call("reset")
        self.call("pause")
        h._setup(self.e)
        if self.regions is None:
            self.regions = {r["sub_id"]: r["id"] for r in self.call("regions_list")["regions"]
                            if r["kind"] == "vram_phys_plane"}
        pl = make_planes(sc["planes"])
        for i in range(4):
            self.call("region_write", {"region_id": self.regions[i], "offset": 0,
                                       "data_b64": base64.b64encode(pl[i * 8192:(i + 1) * 8192]).decode()})
        for kind, addr, data in sc["setup"]:
            self.static(kind, addr, data)
        self.call("set_register", {"reg": "PC", "value": LOOP})
        self.call("run", {"frames": 2})
        for _i in range(6):
            self.call("run_until_raster", {"line": 0, "col": 0, "max_cycles": 400000})
            self.epoch = 0
            self.f0, t, _a = self.pos()
            t = self.call("state_observe", {"windows": []})["time"]["frame_ticks"]
            if t >= 50:
                raise HarnessError(f"frame start not reached (tick {t})")
            if want is None or t % 5 == want:
                break
            self.call("run", {"frames": 1})
        else:
            raise HarnessError(f"frame phase {want} not reached")
        self.epoch = self.pos()[1] - t
        self.last = t
        self.line = LINE
        self.pre = []
        if sc.get("pre"):
            for row, col, instrs in sc["pre"]:
                for (kind, addr, data, _gap), (t1, _end, _a) in zip(instrs, self.group(row, col, instrs)):
                    self.pre.append((kind, addr, data, t1))
            self.call("set_register", {"reg": "PC", "value": LOOP})
            self.call("run", {"frames": 1})
            self.epoch = 0
            f, tk, _a = self.pos()
            t1 = self.call("state_observe", {"windows": []})["time"]["frame_ticks"]
            if f != self.f0 + 1 or t1 >= 50:
                raise HarnessError(f"frame after the pre-events not reached (frame {f}, tick {t1})")
            self.f0 = f
            self.epoch = tk - t1
            self.last = t1
        self.line = sc.get("line", LINE)
        return t % 5

    def static(self, kind, addr, data):
        """Přístup bez vazby na čas (stav stroje před klidovými snímky)."""
        if kind == "ow":
            self.call("io_write", {"port": addr, "value": data})
        elif kind == "ir":
            self.call("io_read", {"port": addr})
        else:
            self.call("set_register", {"reg": "HL", "value": addr})
            self.call("set_register", {"reg": "AF", "value": data << 8})
            self.call("mem_write", {"addr": CODE, "data_hex": INSTR[kind][0] + "c3%02x%02x" % (LOOP & 255, LOOP >> 8)})
            self.call("set_register", {"reg": "PC", "value": CODE})
            self.call("step_into")
            self.call("step_into")

    def group(self, row, col, instrs):
        """Provede skupinu instrukcí; první má T1 přístupového cyklu na (row, col) nebo těsně za ním.

        Vrací seznam (t1, konec, přečtený bajt nebo -1) pro každou instrukci; časy v px od začátku snímku.
        """
        lead0 = INSTR[instrs[0][0]][1]
        target = row * self.line + col - lead0
        g = target - LEAD
        if g < self.last:
            raise HarnessError(f"event at {row}/{col} is too close to the previous one (tick {self.last})")
        self.call("set_register", {"reg": "PC", "value": LOOP})
        self.call("run_until_raster", {"line": g // self.line, "col": g % self.line, "max_cycles": 400000})
        f, p, _a = self.pos()
        if f != self.f0 or not g <= p < g + 50:
            raise HarnessError(f"raster stop at frame {f} tick {p}, expected frame {self.f0} tick {g}")
        delta = target - p
        delta += -delta % 5
        pad, n = pad_hex(delta)
        code, steps = pad, [None] * n
        for kind, addr, data, gap in instrs:
            code += INSTR[kind][0]
            steps.append((kind, addr, data))
            if gap:
                gp, gn = pad_hex(gap)
                code += gp
                steps += [None] * gn
        self.call("mem_write", {"addr": CODE, "data_hex": code + "c3%02x%02x" % (LOOP & 255, LOOP >> 8)})
        self.call("set_register", {"reg": "PC", "value": CODE})
        out = []
        for st in steps:
            if st is None:
                self.call("step_into")
                continue
            kind, addr, data = st
            self.call("set_register", {"reg": "BC" if kind in ("ow", "ir") else "HL", "value": addr})
            if kind in ("ow", "mw"):
                self.call("set_register", {"reg": "AF", "value": data << 8})
            f, t0, _a = self.pos()
            self.call("step_into")
            f1, t1, a = self.pos()
            if f != self.f0 or f1 != self.f0:
                raise HarnessError("event crossed the frame end")
            out.append((t0 + INSTR[kind][1], t1, a if kind in ("ir", "mr") else -1))
        self.last = out[-1][1]
        return out

    def finish(self):
        """Doběhne do dalšího snímku a vrátí obraz snímku událostí: seznam H řádků po W bajtech IGRB."""
        self.call("set_register", {"reg": "PC", "value": LOOP})
        self.call("run", {"frames": 1})
        f = self.pos()[0]
        if f != self.f0 + 1:
            raise HarnessError(f"frame {f} after the scenario, expected {self.f0 + 1}")
        r = self.call("get_frame_screenshot_raw")
        if not r.get("available") or (r["width"], r["height"]) != (W, H):
            raise HarnessError("framebuffer is not available or has an unexpected size")
        bpp = r["bytes_per_pixel"]
        data = base64.b64decode(r["data_b64"])
        rows = []
        for y in range(H):
            line = data[y * W * bpp:(y + 1) * W * bpp]
            rows.append(bytes(_RGB.get(line[x * bpp:x * bpp + 3], 255) for x in range(W)))
        return rows



def flatten(sc, emu_times):
    """Skupiny scénáře a výsledky z emulátoru -> seznamy (druh, adresa, data, t1), délek cyklů a čtených bajtů."""
    times, lens, rd = [], [], []
    for (_row, _col, instrs), res in zip(sc["events"], emu_times):
        for (kind, addr, data, _gap), (t1, end, a) in zip(instrs, res):
            times.append((kind, addr, data, t1))
            lens.append(end - t1)
            rd.append(a)
    return times, lens, rd


def run_emu(emu, sc, want=None):
    """Scénář v emulátoru: vrací (fáze, časy skupin, obraz, cykly z ``pre``)."""
    ph = emu.start(sc, want)
    pre = list(emu.pre)
    res = [emu.group(row, col, instrs) for row, col, instrs in sc["events"]]
    return ph, res, emu.finish(), pre
