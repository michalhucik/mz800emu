#!/usr/bin/env python3
"""RAM disk karty Unicard: matice přechodů uživatelského média a overlay karty (E23).

Jeden proces (a jeho restarty) projde posloupnost operací, ve které je každá
uspořádaná dvojice operací za sebou (Eulerův tah úplného grafu se smyčkami,
16 operací, 257 kroků). Média: uživatelský MZ-1R18 SRAM 1 MiB (`user.dat`,
16 bank, bajt 0 = 00h), obraz karty A 128 KiB s výplní 42h (`RD.MZR`, 2 banky)
a obraz B 256 KiB s výplní 58h (`ALT.MZR`, 4 banky). Model drží připojení
karty, obsah `ramdisc.cfg`, který overlay je aktivní, poslední zapsaný bajt
každého média a jeho historii.

Operace: write (zápis programu MZ na adresu 0 aktivního média), mount_same,
mount_other, mount_missing (MOUNT 4 na neexistující obraz), mount_swap_err
(MOUNT 4 na jiný obraz, když dosavadní nejde uložit), detach_card,
detach_card_err (odpojení karty, obraz dočasně nedostupný), detach_err_snap
(totéž a během čekání snapshot uložit a načíst, N09), attach_card,
snap_save, snap_load, snap_load_legacy (archiv bez prvků E23: ve formátu
master, s overlay ve formátu vývojové větve před E23), reset, restart,
restart_nocfg (restart bez `ramdisc.cfg`, N07), cfg_restore.

Po každém kroku invarianty:
  1. záloha uživatele má délku 1 MiB a SHA-256 některého obsahu, který do
     uživatelského média zapsal program MZ;
  2. obraz A i B má svou délku a SHA-256 některého obsahu, který do něj
     (jako do overlay) zapsal program MZ;
  3. počet bank a bajt 0 odpovídají aktivnímu médiu modelu (bez overlay
     16 bank uživatele);
  4. neúspěšný MOUNT 4 aktivní médium nezmění (N04).
Po každém ukončení procesu mají všechny tři soubory přesně poslední obsah
svého média (délka i SHA-256).

Na 9fada9358 selže mount_missing a mount_swap_err (N04: po chybě 16 bank
uživatele), detach_err_snap (N09: zůstanou 2 banky karty) a snap_load po
restart_nocfg (N07: 2 banky, záloha uživatele po ukončení 131072 B).
Menu (N08) prochází C test ramdisk-menu-matrix (MCP nástroj pro nastavení
RAM disku nemá).

Případy user64k37 a userrom37 (E23b) projdou Eulerův tah s uživatelským
médiem SRAM 64 KiB (záloha 64 KiB, 1 banka) a typu ROM 1 MiB (zápis
programu bez účinku, záloha se nezapisuje).

Případy gaps37 a gaps26 (E23b) projdou pevnou posloupnost s doplňkovými
operacemi mimo tah: mount_short (MOUNT 4 obrazu 32 KiB `SHORT.MZR`, který
firmware odmítne: aktivní médium ani soubor se nezmění), exit_pending
(ukončení procesu během čekajícího odpojení), exit_dirty (zápis a hned
ukončení) a pending_snap_swap (snapshot s čekajícím odpojením, karta znovu
s jiným obrazem, načtení snapshotu: čekání nad cizím obrazem se zahodí,
karta se odpojí a obraz uloží). Druhý argument `--seq op,op,...` projde místo matice danou
posloupnost (ukázka jednoho nálezu). Výstup anglicky. Exit code: 0 = PASS,
1 = FAIL, 77 = SKIP.
"""

import base64
import hashlib
import io
import os
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_units import ramdisk_head  # noqa: E402
from test_unicard_ramdisk_snapshot import write_byte  # noqa: E402
from test_unicard_cloud import Card  # noqa: E402
from test_unicard_ramdisk_media import _find_exe, _ramdisk_banks, save  # noqa: E402

#: Operace matice (pořadí určuje posloupnost kroků).
OPS = ["write", "mount_same", "mount_other", "mount_missing", "mount_swap_err",
       "detach_card", "detach_card_err", "detach_err_snap", "attach_card",
       "snap_save", "snap_load", "snap_load_legacy", "reset", "restart",
       "restart_nocfg", "cfg_restore"]

#: Doplňkové operace E23b (mimo Eulerův tah, případy gaps37 a gaps26).
EXTRA_OPS = ["mount_short", "exit_pending", "exit_dirty", "pending_snap_swap"]

#: Všechny operace (indexy OPS se shodují).
ALL_OPS = OPS + EXTRA_OPS

#: Posloupnost případů gaps (E23b): obraz kratší než 64 KiB (odmítnutý), ukončení během čekání a se
#: změněným blokem, snapshot s čekajícím odpojením načtený po výměně obrazu.
GAPS_SEQ = ["write", "mount_short", "write", "restart", "write", "mount_other", "mount_short",
            "exit_dirty", "exit_pending", "write", "pending_snap_swap", "attach_card", "mount_short",
            "write", "exit_pending", "write", "detach_card", "attach_card", "exit_dirty",
            "mount_swap_err", "write", "snap_save", "mount_short", "snap_load", "write",
            "pending_snap_swap", "write", "restart"]

#: Média: jméno -> (soubor, délka, výchozí bajt 0, počet bank, cesta na SD).
MEDIA = {
    "user": ("user.dat", 1024 * 1024, 0x00, 16, None),
    "A": ("sd/RD.MZR", 128 * 1024, 0x42, 2, b"/RD.MZR"),
    "B": ("sd/ALT.MZR", 256 * 1024, 0x58, 4, b"/ALT.MZR"),
    "S": ("sd/SHORT.MZR", 32 * 1024, 0x5A, 1, b"/SHORT.MZR"),
}

#: Obrazy, které karta připojí (S je kratší než 64 KiB: firmware ho odmítne).
CARD_IMAGES = ("A", "B")


def euler_pairs(n):
    """Posloupnost indexů délky n * n + 1, ve které je každá uspořádaná dvojice (i, j) za sebou právě jednou."""
    used = {i: list(range(n)) for i in range(n)}
    stack, path = [0], []
    while stack:
        v = stack[-1]
        if used[v]:
            stack.append(used[v].pop())
        else:
            path.append(stack.pop())
    return path[::-1]


def base_content(name):
    """Výchozí obsah média `name` (uživatel: bajty 00h až FFh dokola)."""
    _, size, first, _, _ = MEDIA[name]
    if name == "user":
        return bytearray(bytes(range(256)) * (size // 256))
    return bytearray([first]) * size


def digest_of(name, first):
    """(délka, SHA-256) obsahu média `name` s bajtem 0 = `first`."""
    data = base_content(name)
    data[0] = first
    return len(data), hashlib.sha256(bytes(data)).hexdigest()


def file_digest(path):
    """(délka, SHA-256) souboru, (0, '') když chybí."""
    if not path.is_file():
        return 0, ""
    data = path.read_bytes()
    return len(data), hashlib.sha256(data).hexdigest()


class Matrix:
    """Proces emulátoru s kartou, model médií a kontrola invariantů."""

    def __init__(self, exe, base, fw, include, user_type="SRAM", user_size="1M"):
        self.exe, self.base, self.fw = exe, base, fw
        sd = base / "sd"
        (sd / "unicard").mkdir(parents=True)
        (sd / "unicard" / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")
        for name in MEDIA:
            (base / MEDIA[name][0]).write_bytes(bytes(base_content(name)))
        self.cfg_file = sd / "unicard" / "ramdisc.cfg"
        self.cfg_file.write_bytes(MEDIA["A"][4])
        self.ini = base / "test.ini"
        self.ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                            f"[SNAPSHOT]\ninclude_ramdisk = {1 if include else 0}\n"
                            f"[UNICARD]\nconnected = 1\nfirmware = {fw}\n"
                            f"sd_root = {sd.as_posix()}\n"
                            "runtime_check_on_connect = 0\nnet_cable = 0\n"
                            f"[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = {user_type}\nmr1r18_size = {user_size}\n"
                            f"mr1r18_filepath = {(base / MEDIA['user'][0]).as_posix()}\n",
                            encoding="utf-8")
        self.include = include
        self.user_rom = user_type == "ROM"
        self.card = True
        self.cfg = "A"
        self.overlay = "A"
        self.val = {n: MEDIA[n][2] for n in MEDIA}
        self.hist = {n: {MEDIA[n][2]} for n in MEDIA}
        self.snaps = []
        self.next_value = 0x60
        self.step = ""
        self.emu = None
        self.start()

    # --- proces ---------------------------------------------------------

    def start(self):
        """Spustí proces; overlay podle `ramdisc.cfg` (karta je v INI připojená)."""
        self.emu = PipeEmu(self.exe, self.base, self.ini)
        self.emu.call("pause")
        self.card = True
        self.overlay = self.cfg if self.cfg in CARD_IMAGES else None

    def stop(self):
        """Ukončí proces a ověří přesný obsah všech tří souborů."""
        self.emu.close()
        self.emu = None
        for name in MEDIA:
            got = file_digest(self.base / MEDIA[name][0])
            want = digest_of(name, self.val[name])
            check(got == want, f"{self.step}: {name} after exit {got[0]} B {got[1][:12]}, "
                               f"expected {want[0]} B {want[1][:12]} (byte 0 {self.val[name]:02X}h)")

    # --- model ----------------------------------------------------------

    def active(self):
        """Aktivní médium modelu."""
        return self.overlay or "user"

    def verify(self):
        """Invarianty 1 až 4 po kroku."""
        for name in MEDIA:
            got = file_digest(self.base / MEDIA[name][0])
            allowed = {digest_of(name, v) for v in self.hist[name]}
            check(got in allowed, f"{self.step}: {name} file {got[0]} B {got[1][:12]} is not a content "
                                  f"written to this medium (expected {MEDIA[name][1]} B)")
        act = self.active()
        banks = _ramdisk_banks(self.emu)
        check(banks == MEDIA[act][3], f"{self.step}: visible banks {banks}, expected {MEDIA[act][3]} ({act})")
        head = ramdisk_head(self.emu, 1)[0]
        check(head == self.val[act], f"{self.step}: byte 0 of the active medium {head:02X}h, "
                                     f"expected {self.val[act]:02X}h ({act})")

    def mount(self, target):
        """MOUNT 4 (cesta `target`: jméno média nebo bajty); vrátí True při úspěchu."""
        path = MEDIA[target][4] if target in MEDIA else target
        card = Card(self.emu)
        card.cmd(0x10, b"\x04" + path + b"\r")
        return (card.status()[0] & 0x80) == 0

    def other(self):
        """Druhý obraz karty k aktivnímu overlay (bez overlay A)."""
        return "B" if self.overlay == "A" else "A"

    def park(self, name):
        """Dočasně znepřístupní soubor média; vrátí funkci, která ho vrátí."""
        path = self.base / MEDIA[name][0]
        parked = path.with_suffix(".offline")
        path.rename(parked)
        return lambda: parked.rename(path)

    # --- operace --------------------------------------------------------

    def op_write(self):
        v = self.next_value
        self.next_value = 0x60 + ((self.next_value - 0x60 + 1) % 0x90)
        write_byte(self.emu, v)
        act = self.active()
        if act == "user" and self.user_rom:
            return  # typ ROM: zápis programu bez účinku, záloha se nezapisuje
        self.val[act] = v
        self.hist[act].add(v)

    def op_mount_same(self):
        if self.card and self.overlay:
            check(self.mount(self.overlay), f"{self.step}: MOUNT 4 of the same image failed")

    def op_mount_other(self):
        if self.card:
            target = self.other()
            check(self.mount(target), f"{self.step}: MOUNT 4 of image {target} failed")
            self.overlay = self.cfg = target

    def op_mount_missing(self):
        if self.card:
            check(not self.mount(b"/NONE.MZR"), f"{self.step}: MOUNT 4 of a missing image reports success")
            self.cfg = "NONE"

    def op_mount_swap_err(self):
        if self.card and self.overlay:
            target = self.other()
            back = self.park(self.overlay)
            try:
                ok = self.mount(target)
            finally:
                back()
            check(not ok, f"{self.step}: MOUNT 4 while the old image cannot be saved reports success")
            self.cfg = target
            self.emu.call("run", {"frames": 160})

    def op_detach_card(self):
        if self.card:
            r = self.emu.call("periph_detach", {"kind": "unicard"})
            check(r.get("changed") is True, f"{self.step}: detach changes the card ({r})")
            self.card, self.overlay = False, None

    def op_detach_card_err(self, snap=False):
        if not (self.card and self.overlay):
            return self.op_detach_card()
        back = self.park(self.overlay)
        try:
            r = self.emu.call("periph_detach", {"kind": "unicard"})
            if snap:
                self.emu.call("snapshot_load_buffer", save(self.emu))
        finally:
            back()
        check(r.get("changed") is True, f"{self.step}: detach changes the card ({r})")
        self.emu.call("run", {"frames": 160})
        self.card, self.overlay = False, None

    def op_detach_err_snap(self):
        self.op_detach_card_err(snap=True)

    def op_attach_card(self):
        if not self.card:
            self.emu.call("periph_attach", {"kind": "unicard"})
            self.card = True
            self.overlay = self.cfg if self.cfg in CARD_IMAGES else None

    def op_snap_save(self):
        self.snaps.append({"buf": save(self.emu), "card": self.card, "overlay": self.overlay,
                           "val": dict(self.val)})

    def _snap_pick(self):
        return next((s for s in reversed(self.snaps) if s["card"] == self.card), None)

    def _snap_apply(self, snap, buf):
        self.emu.call("snapshot_load_buffer", buf)
        # obsah overlay se obnoví jen do overlay téhož obrazu (s include_ramdisk)
        if self.include and snap["overlay"] and snap["overlay"] == self.overlay:
            self.val[self.overlay] = snap["val"][self.overlay]

    def op_snap_load(self):
        snap = self._snap_pick()
        if snap:
            self._snap_apply(snap, snap["buf"])

    def op_snap_load_legacy(self):
        snap = self._snap_pick()
        if snap:
            self._snap_apply(snap, legacy(snap["buf"], snap["overlay"]))

    def op_reset(self):
        self.emu.call("reset")
        self.emu.call("pause")

    def op_restart(self):
        self.stop()
        self.start()

    def op_restart_nocfg(self):
        self.stop()
        if self.cfg_file.exists():
            self.cfg_file.unlink()
        self.cfg = None
        self.start()

    def op_cfg_restore(self):
        self.cfg_file.write_bytes(MEDIA["A"][4])
        self.cfg = "A"

    def op_mount_short(self):
        """MOUNT 4 obrazu kratšího než 64 KiB: firmware ho odmítne (emu_RAMDISC.c, aspoň 64 KB),
        `ramdisc.cfg` už jméno nese, aktivní médium se nezmění (N04) a soubor zůstane beze změny."""
        if self.card:
            check(not self.mount("S"), f"{self.step}: MOUNT 4 of an image shorter than 64 KiB reports success")
            self.cfg = "S"

    def op_exit_pending(self):
        """Ukončení procesu během čekajícího odpojení (obraz zase dostupný, žádný snímek mezi)."""
        if not (self.card and self.overlay):
            return
        back = self.park(self.overlay)
        try:
            r = self.emu.call("periph_detach", {"kind": "unicard"})
        finally:
            back()
        check(r.get("changed") is True, f"{self.step}: detach changes the card ({r})")
        self.card, self.overlay = False, None
        self.stop()
        self.start()

    def op_exit_dirty(self):
        """Zápis a hned ukončení procesu (změněný blok ještě není na SD)."""
        self.op_write()
        self.stop()
        self.start()

    def op_pending_snap_swap(self):
        """Snapshot s čekajícím odpojením, pak karta znovu s jiným obrazem a načtení snapshotu."""
        if not (self.card and self.overlay):
            return
        first = self.overlay
        back = self.park(first)
        try:
            self.emu.call("periph_detach", {"kind": "unicard"})
            buf = save(self.emu)
        finally:
            back()
        self.emu.call("run", {"frames": 160})
        self.card, self.overlay = False, None
        self.op_attach_card()
        self.op_mount_other()
        # snapshot: karta odpojená, čekání nad obrazem `first`, který už není připojený
        self.emu.call("snapshot_load_buffer", buf)
        self.emu.call("run", {"frames": 160})
        self.card, self.overlay = False, None

    def run(self, label, seq=None):
        """Projde posloupnost indexů operací (výchozí: všechny dvojice) a na konci ukončí proces."""
        seq = euler_pairs(len(OPS)) if seq is None else seq
        self.verify()
        for i, k in enumerate(seq):
            prev = ALL_OPS[seq[i - 1]] if i else "-"
            self.step = f"{label} step {i} ({prev} -> {ALL_OPS[k]})"
            getattr(self, "op_" + ALL_OPS[k])()
            self.verify()
        self.step = f"{label} final exit"
        self.stop()
        return len(seq)


def legacy(buf, overlay):
    """Snapshot bez prvků E23: formát master, s overlay a jeho obsahem formát větve před E23 (geometrie overlay v `std`)."""
    key = next(iter(buf))
    src = zipfile.ZipFile(io.BytesIO(base64.b64decode(buf[key])))
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for item in src.infolist():
            data = src.read(item.filename)
            if item.filename == "devices/ramdisk.xml":
                text = data.decode("utf-8")
                text = re.sub(r"\s*<(overlay|overlay_path|detach_pending)>[^<]*</\1>", "", text)
                if overlay and "devices/ramdisk_ext.xml" in src.namelist():
                    text = re.sub(r"<type>[^<]*</type>", "<type>1</type>", text, count=1)
                    text = re.sub(r"<size>[^<]*</size>", f"<size>{MEDIA[overlay][3] - 1}</size>", text, count=1)
                data = text.encode("utf-8")
            dst.writestr(item, data)
    return {key: base64.b64encode(out.getvalue()).decode("ascii")}


#: Případy: jméno -> (firmware, binárka, include_ramdisk, posloupnost nebo None = Eulerův tah).
CASES = {
    "matrix37": ("uc3-0.37", "mz800emu", True, None),
    "matrix26": ("uc3-0.26", "mz1500emu", True, None),
    "matrix37-noinc": ("uc3-0.37", "mz800emu", False, None),
    "matrix26-noinc": ("uc3-0.26", "mz1500emu", False, None),
    "gaps37": ("uc3-0.37", "mz800emu", True, GAPS_SEQ),
    "gaps26": ("uc3-0.26", "mz1500emu", True, GAPS_SEQ),
    "user64k37": ("uc3-0.37", "mz800emu", True, None),
    "userrom37": ("uc3-0.37", "mz800emu", True, None),
}

#: Uživatelské médium případů s jiným nastavením než SRAM 1 MiB (E23b):
#: jméno -> (mr1r18_type, mr1r18_size, délka zálohy, počet bank).
USER_VARIANTS = {
    "user64k37": ("SRAM", "64K", 64 * 1024, 1),
    "userrom37": ("ROM", "1M", 1024 * 1024, 16),
}


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    case = sys.argv[1] if len(sys.argv) > 1 else ""
    seq = None
    if len(sys.argv) == 4 and sys.argv[2] == "--seq":
        names = sys.argv[3].split(",")
        if any(n not in ALL_OPS for n in names):
            print("unknown operation; known: " + ",".join(ALL_OPS), file=sys.stderr)
            return 2
        seq = [ALL_OPS.index(n) for n in names]
    if case not in CASES or (len(sys.argv) > 2 and seq is None):
        print("usage: test_unicard_ramdisk_matrix.py " + "|".join(CASES) + " [--seq op,op,...]",
              file=sys.stderr)
        return 2
    fw, name, include, case_seq = CASES[case]
    user_type, user_size = "SRAM", "1M"
    if case in USER_VARIANTS:
        user_type, user_size, user_len, user_banks = USER_VARIANTS[case]
        MEDIA["user"] = (MEDIA["user"][0], user_len, MEDIA["user"][2], user_banks, None)
    if seq is None and case_seq is not None:
        seq = [ALL_OPS.index(n) for n in case_seq]
    exe = _find_exe(name)
    if exe is None:
        print("SKIP: emulator binary not found")
        return 77
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    m = None
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rdmatrix-") as td:
            m = Matrix(exe.resolve(), Path(td), fw, include, user_type, user_size)
            try:
                steps = m.run(case, seq)
            finally:
                if m.emu is not None:
                    m.emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print(f"PASS ({steps} steps)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
