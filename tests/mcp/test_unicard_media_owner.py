#!/usr/bin/env python3
"""Mechaniky FDD 0 až 3 a Quick Disk: vlastnictví médií karty a uživatele (E24).

Karta Unicard vkládá své obrazy do zařízení emulátoru (FDD podle `fdN.cfg`
do řadiče Managed FDC, Quick Disk podle `qd.cfg`); INI drží jen volby
uživatele. Vlastnictví mechaniky je vázané na konkrétní řadič a mechaniku,
zásah uživatele (vložení, vysunutí, volba Quick Disku) je výslovný přechod
a mechanika pak patří uživateli, dokud ji karta znovu nevezme (MOUNT,
zapnutí karty).

Jeden běh projde pevnou posloupnost přechodů nad procesem emulátoru (MCP
pipe, vlastní INI se zápisem při ukončení, dočasný kořen SD, kopie obrazů
s různou výplní): zapnutí a vypnutí karty, MOUNT 0 až 3 a 5 kartou,
vložení a vysunutí přes MCP (stejná cesta jako menu), reset MZ, uložení
a načtení snapshotu, změna Managed FDC a Read-only SD (mezi procesy, MCP
je za běhu nemění; za běhu je zkouší C test unicard_uc3_037), restart.

Po každém kroku: sloty `fdc0_fd0..3`, `fdc1_fd0..3` a `qd` (cesta, typ
mechaniky) podle modelu, délka a SHA-256 všech obrazů beze změny (program
MZ nezapisuje, karta ani emulátor obraz nesmí přepsat). Po každém ukončení
procesu: totéž a INI drží jen volby uživatele (`wd279x_fdd<n>_dskpath`
a `fdc1_fdd<n>_dskpath`, `mz1f11_type`, `mz1f11_std_filepath`).

Na 80a055b7c selže odpojení karty po vložení obrazu přes MCP `bytes_b64`
do mechaniky karty (F3: karta "vrátí" mechaniku obrazem z INI a kopii
uživatele vysune) a po vypuštění tohoto kroku (`--no-f3`) reset MZ po
volbě Quick Disku uživatelem (F4: karta mechaniku vezme zpět). Změnu Managed FDC za běhu (F1)
a snapshot s jiným typem Quick Disku (F5) MCP nastavit neumí, zkouší je
C testy (unicard_uc3_037, snapshot-qdisk-media).

E24b: uživatel vloží tutéž cestu jako karta (G1, na d33ff671a odpojení karty
vrátí starý obraz z INI) a obráceně karta vloží obraz uživatele; MOUNT
souboru, který na SD chybí, i zapnutí karty s takovým `fdN.cfg` vrátí
mechaniku uživateli (G2, na d33ff671a zůstane prázdná). Dále snapshot
uložený bez karty načtený s kartou a obráceně (karta s kartou ze snapshotu
dostane obraz Quick Disku i do prázdné mechaniky) a krok zpět historií po
MOUNT. Případ owner37l (zavádění přes Quick Disk) na d33ff671a selže na MOUNT 5,
když Quick Disk drží uživatel (karta hlásila úspěch).

Případy: owner37 (MZ-800, uc3-0.37, boot_srom = 1, zavaděč SROM) a owner37l
(boot_srom = 0, zavádění přes Quick Disk). Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import base64
import hashlib
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_units import ini_value, same, slots  # noqa: E402
from test_unicard_cloud import Card  # noqa: E402
from test_unicard_ramdisk_media import _find_exe, save  # noqa: E402

#: Velikost obrazu MZQ (QDISK_FORMAT_SIZE).
MZQ_SIZE = 82958

#: Obrazy: jméno -> (soubor relativně k základu, výplň). C* jsou na SD (karta), U* u uživatele.
IMAGES = {
    "C0": ("sd/C0.DSK", 0x10), "C1": ("sd/C1.DSK", 0x11), "C2": ("sd/C2.DSK", 0x12), "C3": ("sd/C3.DSK", 0x13),
    "CX": ("sd/CX.DSK", 0x1F),
    "U0": ("user/U0.DSK", 0xA0), "U1": ("user/U1.DSK", 0xA1), "U2": ("user/U2.DSK", 0xA2), "U3": ("user/U3.DSK", 0xA3),
    "UT": ("user/UT.DSK", 0xAF),
    "QC": ("sd/QC.MZQ", 0x7C), "QC2": ("sd/QC2.MZQ", 0x7D), "UQ": ("user/UQ.MZQ", 0xC3), "UQ2": ("user/UQ2.MZQ", 0xC4),
}


def make_dsk_fill(path, fill, tracks=2, sectors=16):
    """Extended CPC DSK: 1 strana, `tracks` stop po `sectors` x 256 B s výplní `fill`."""
    track_size = 256 + sectors * 256
    info = bytearray(256)
    magic = b"EXTENDED CPC DSK File\r\nDisk-Info\r\n"
    info[0:len(magic)] = magic
    info[0x22:0x22 + 14] = b"mz800emu test "
    info[0x30] = tracks
    info[0x31] = 1
    for t in range(tracks):
        info[0x34 + t] = track_size // 256
    out = bytearray(info)
    for t in range(tracks):
        ti = bytearray(256)
        ti[0:12] = b"Track-Info\r\n"
        ti[0x10] = t
        ti[0x14] = 1
        ti[0x15] = sectors
        ti[0x16] = 0x4E
        ti[0x17] = fill
        for s in range(sectors):
            o = 0x18 + s * 8
            ti[o:o + 8] = bytes([t, 0, s + 1, 1, 0, 0]) + (256).to_bytes(2, "little")
        out += ti + bytes([fill]) * (sectors * 256)
    path.write_bytes(bytes(out))


def file_digest(path):
    """(délka, SHA-256) souboru, (0, '') když chybí."""
    if not path.is_file():
        return 0, ""
    data = path.read_bytes()
    return len(data), hashlib.sha256(data).hexdigest()


class Owner:
    """Proces emulátoru s kartou, model mechanik a kontrola po krocích."""

    def __init__(self, exe, base, fw, boot_srom=1):
        self.exe, self.base, self.fw = exe, base, fw
        self.sd = base / "sd"
        (self.sd / "unicard").mkdir(parents=True)
        (base / "user").mkdir()
        (self.sd / "unicard" / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")
        for name, (rel, fill) in IMAGES.items():
            if rel.endswith(".DSK"):
                make_dsk_fill(base / rel, fill)
            else:
                (base / rel).write_bytes(bytes([fill]) * MZQ_SIZE)
        for d in range(4):
            (self.sd / "unicard" / f"fd{d}.cfg").write_bytes(f"/C{d}.DSK".encode())
        (self.sd / "unicard" / "qd.cfg").write_bytes(b"/QC.MZQ")
        self.digests = {n: file_digest(base / IMAGES[n][0]) for n in IMAGES}
        self.ini = base / "test.ini"
        fdc = "".join(f"wd279x_fdd{d}_dskpath = {self.p(f'U{d}').as_posix()}\n" for d in range(4))
        self.ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                            f"[FDC]\n{fdc}"
                            f"[QDISK]\nmz1f11_connected = 1\nmz1f11_type = STANDARD\n"
                            f"mz1f11_std_filepath = {self.p('UQ').as_posix()}\n"
                            f"[UNICARD]\nsd_min_free_mb = 0\nconnected = 1\nfirmware = {fw}\nsd_root = {self.sd.as_posix()}\n"
                            f"runtime_check_on_connect = 0\nnet_cable = 0\nboot_srom = {boot_srom}\n"
                            "managed_fdc = 1\nreadonly = 0\n[REPLAY]\nhistory = ALWAYS\n", encoding="utf-8")
        # model: uživatelská volba (INI) a obsah mechanik
        self.user = {(0, d): f"U{d}" for d in range(4)}
        self.user.update({(1, d): None for d in range(4)})
        self.user_qd = "UQ"
        self.managed = 0                       # managed_fdc = 1 -> FDC0
        self.card = True
        self.card_cfg = {d: f"C{d}" for d in range(4)}
        self.card_qd = "QC"
        self.drive = {}
        self.qd = None                         # ("unicard"|"image", jméno)
        self.qd_user_took = False
        self.snaps = []
        self.n = 0
        self.step = ""
        self.emu = None
        self.start()

    def p(self, name):
        """Cesta obrazu."""
        return self.base / IMAGES[name][0]

    # --- proces a model připojení ----------------------------------------

    def card_on(self):
        """Model: zapnutí karty (power on) - FDD podle fdN.cfg, Quick Disk podle qd.cfg."""
        self.card = True
        for d in range(4):
            # fdN.cfg na chybějící soubor: mechanika zůstane uživateli (E24b G2)
            if self.card_cfg[d] is not None:
                self.drive[(self.managed, d)] = self.card_cfg[d]
        self.qd = ("unicard", self.card_qd)
        self.qd_user_took = False

    def card_off(self):
        """Model: vypnutí karty - mechaniky karty a Quick Disk zpět uživateli."""
        self.card = False
        for key in list(self.drive):
            if isinstance(self.drive[key], str) and self.drive[key].startswith("C"):
                self.drive[key] = self.user[key]
        if self.qd and self.qd[0] == "unicard":
            self.qd = ("image", self.user_qd)

    def start(self):
        """Spustí proces; mechaniky z INI, karta (je-li v INI připojená) je převezme."""
        self.emu = PipeEmu(self.exe, self.base, self.ini, save_ini=True)
        self.emu.call("pause")
        self.drive = {k: v for k, v in self.user.items()}
        self.qd = ("image", self.user_qd)
        if self.card:
            self.card_on()

    def stop(self):
        """Ukončí proces a ověří obrazy a INI."""
        self.emu.close()
        self.emu = None
        self.verify_files()
        for c in range(2):
            sec, pre = ("FDC", "wd279x") if c == 0 else ("FDC1", "fdc1")
            for d in range(4):
                got = ini_value(self.ini, sec, f"{pre}_fdd{d}_dskpath") or ""
                want = self.user[(c, d)]
                ok = (got == "") if want is None else (got != "" and same(got, self.p(want)))
                check(ok, f"{self.step}: INI [{sec}] fdd{d} = '{got}', expected {want}")
        t = ini_value(self.ini, "QDISK", "mz1f11_type")
        check(t == "STANDARD", f"{self.step}: INI mz1f11_type = {t}, expected STANDARD")
        q = ini_value(self.ini, "QDISK", "mz1f11_std_filepath") or ""
        check(q and same(q, self.p(self.user_qd)), f"{self.step}: INI mz1f11_std_filepath = '{q}', "
                                                   f"expected {self.user_qd}")

    def set_ini(self, section, key, value):
        """Změní klíč v INI mezi procesy."""
        out, cur, done = [], None, False
        for line in self.ini.read_text(encoding="utf-8").splitlines():
            s = line.strip()
            if s.startswith("[") and s.endswith("]"):
                cur = s[1:-1]
            elif cur == section and "=" in s and s.split("=", 1)[0].strip() == key:
                line, done = f"{key} = {value}", True
            out.append(line)
        check(done, f"INI key [{section}] {key} exists")
        self.ini.write_text("\n".join(out) + "\n", encoding="utf-8")

    # --- kontrola -----------------------------------------------------------

    def verify_files(self):
        for n in IMAGES:
            got = file_digest(self.p(n))
            check(got == self.digests[n], f"{self.step}: {n} changed ({got[0]} B {got[1][:12]})")

    def verify(self):
        self.verify_files()
        s = slots(self.emu)
        for c in range(2):
            for d in range(4):
                slot = s[f"fdc{c}_fd{d}"]
                want = self.drive.get((c, d))
                if want is None:
                    check(not slot["inserted"], f"{self.step}: fdc{c}_fd{d} holds {slot['path']}, expected empty")
                elif isinstance(want, tuple):
                    # obraz z bytes_b64: dočasný soubor emulátoru, ne žádný z obrazů testu
                    check(slot["inserted"] and not any(same(slot["path"], self.p(n)) for n in IMAGES),
                          f"{self.step}: fdc{c}_fd{d} holds '{slot['path']}', expected the bytes_b64 copy of {want[1]}")
                else:
                    check(slot["inserted"] and same(slot["path"], self.p(want)),
                          f"{self.step}: fdc{c}_fd{d} holds '{slot['path']}', expected {want}")
        qtype = self.emu.call("get_periph_qd").get("type")
        want_t, want_n = self.qd
        check(qtype == want_t, f"{self.step}: Quick Disk type {qtype}, expected {want_t}")
        check(s["qd"]["inserted"] and same(s["qd"]["path"], self.p(want_n)),
              f"{self.step}: Quick Disk holds '{s['qd']['path']}', expected {want_n}")

    # --- operace --------------------------------------------------------------

    def card_mount(self, unit, name, ok=True):
        card = Card(self.emu)
        card.cmd(0x10, bytes([unit]) + b"/" + Path(IMAGES[name][0]).name.encode() + b"\r")
        err = (card.status()[0] & 0x80) != 0
        check(err != ok, f"{self.step}: MOUNT {unit} {name} {'failed' if err else 'succeeded'}")

    def op(self, name, *args, **kw):
        self.n += 1
        self.step = f"{self.n}:{name}{args}{kw or ''}"
        getattr(self, "op_" + name)(*args, **kw)
        if self.emu is not None:
            self.verify()

    def op_user_insert(self, c, d, img):
        r = self.emu.call("media_insert", {"slot": f"fdc{c}_fd{d}", "path": str(self.p(img))})
        check(not r.get("error"), f"{self.step}: media_insert {r}")
        self.drive[(c, d)] = self.user[(c, d)] = img

    def op_user_insert_b64(self, c, d, img):
        """Vložení obsahu přes MCP `bytes_b64` (dočasný soubor, INI beze změny)."""
        payload = base64.b64encode(self.p(img).read_bytes()).decode()
        r = self.emu.call("media_insert", {"slot": f"fdc{c}_fd{d}", "bytes_b64": payload})
        check(not r.get("error"), f"{self.step}: media_insert bytes_b64 {r}")
        self.drive[(c, d)] = ("b64", img)

    def op_user_eject(self, c, d):
        self.emu.call("media_eject", {"slot": f"fdc{c}_fd{d}"})
        self.drive[(c, d)] = self.user[(c, d)] = None

    def op_user_qd(self, img):
        r = self.emu.call("media_insert", {"slot": "qd", "path": str(self.p(img))})
        check(not r.get("error"), f"{self.step}: media_insert qd {r}")
        self.qd = ("image", img)
        self.user_qd = img
        if self.card:
            self.qd_user_took = True

    def op_card_mount(self, d, img):
        if not self.card:
            return
        for c in range(2):
            if c != self.managed and isinstance(self.drive.get((c, d)), str) \
                    and self.drive[(c, d)].startswith("C") and self.card_owner.get(d) == c:
                self.drive[(c, d)] = self.user[(c, d)]
        self.card_mount(d, img)
        self.card_cfg[d] = img                 # MOUNT zapíše fdN.cfg
        self.drive[(self.managed, d)] = img
        self.card_owner[d] = self.managed

    def op_card_mount_missing(self, d):
        """MOUNT d se souborem, který na SD není: chyba, mechanika zpět uživateli (E24b G2)."""
        if not self.card:
            return
        card = Card(self.emu)
        card.cmd(0x10, bytes([d]) + b"/NOFILE.DSK" + bytes([13]))
        err = (card.status()[0] & 0x80) != 0
        check(err, f"{self.step}: MOUNT {d} of a missing file succeeded")
        self.card_cfg[d] = None                # MOUNT zapíše fdN.cfg i s chybějícím souborem
        if self.card_owner.get(d) is not None:
            c = self.card_owner[d]
            if isinstance(self.drive.get((c, d)), str) and self.drive[(c, d)].startswith("C"):
                self.drive[(c, d)] = self.user[(c, d)]
        self.drive[(self.managed, d)] = self.user[(self.managed, d)]
        self.card_owner[d] = None

    def op_user_insert_card_path(self, c, d):
        """Uživatel vloží do mechaniky karty přesně cestu obrazu, který tam je (E24b G1)."""
        img = self.drive[(c, d)]
        check(isinstance(img, str) and img.startswith("C"), f"{self.step}: fdc{c}_fd{d} holds a card image")
        # přesně řetězec, který vložila karta (jak ho ukáže okno i MCP)
        path = slots(self.emu)[f"fdc{c}_fd{d}"]["path"]
        r = self.emu.call("media_insert", {"slot": f"fdc{c}_fd{d}", "path": path})
        check(not r.get("error"), f"{self.step}: media_insert {r}")
        self.drive[(c, d)] = self.user[(c, d)] = img

    def op_card_qd(self, img):
        if not self.card:
            return
        # Quick Disk, který si uživatel vzal, karta nevezme: MOUNT 5 hlásí
        # chybu (obraz karty v mechanice není), `qd.cfg` je už zapsaný
        self.card_mount(5, img, ok=not self.qd_user_took)
        self.card_qd = img
        if not self.qd_user_took:
            self.qd = ("unicard", img)

    def op_detach(self):
        if self.card:
            r = self.emu.call("periph_detach", {"kind": "unicard"})
            check(r.get("changed") is True, f"{self.step}: detach changes the card ({r})")
            self.card_off()

    def op_attach(self):
        if not self.card:
            self.emu.call("periph_attach", {"kind": "unicard"})
            self.card_on()
            self.card_owner = {d: self.managed for d in range(4)}

    def op_reset(self):
        self.emu.call("reset")
        self.emu.call("pause")

    def op_snap_save(self):
        self.snaps.append((save(self.emu), self.card, self.qd, self.card_qd))

    def op_snap_load(self):
        snap = next((b for b, card, _q, _c in reversed(self.snaps) if card == self.card), None)
        if snap:
            self.emu.call("snapshot_load_buffer", snap)

    def op_snap_load_other(self):
        """Načte poslední snapshot s opačným stavem karty (bez karty s kartou a obráceně).

        Snapshot média FDD nemění; připojení karty a typ Quick Disku jsou stav
        stroje ze snapshotu. Quick Disk typu MZ-1F11 dostane obraz z nastavení,
        typu UNICARD obraz karty ze stavu karty ve snapshotu (F5).
        """
        snap = next((x for x in reversed(self.snaps) if x[1] != self.card), None)
        check(snap is not None, f"{self.step}: a snapshot with the other card state exists")
        blob, card, qd, card_qd = snap
        self.emu.call("snapshot_load_buffer", blob)
        self.card = card
        self.qd_user_took = False
        if qd[0] == "unicard":
            self.qd = ("unicard", card_qd)
        else:
            self.qd = ("image", self.user_qd)

    def op_step_back_after_mount(self, d, img):
        """Běh, MOUNT d img, běh a krok zpět historií až na její začátek.

        MOUNT z MCP v pauze historii kroku zpět přeruší (nová začne po něm,
        `state_changed`). Krok zpět vrací stav stroje jako snapshot: médium
        v mechanice zůstává, karta ho drží dál a odpojení ho vrátí uživateli.
        """
        if not self.card:
            return
        self.emu.call("run", {"frames": 5}, timeout=60)
        self.op_card_mount(d, img)
        self.emu.call("run", {"frames": 5}, timeout=60)
        r = self.emu.call("step_back", {"count": 1000000, "timeout_ms": 20000}, timeout=40)
        check(r.get("moved") is True and r.get("stop_reason") == "history_begin",
              f"{self.step}: step back to the history begin ({r.get('stop_reason')}, moved {r.get('moved')})")
        # další zásah (odpojení karty) v minulosti historie: historii za sebou zahodit
        self.emu.call("history_config", {"truncate_here": True})

    def op_restart(self, managed=None, readonly=None):
        self.stop()
        if managed is not None:
            self.set_ini("UNICARD", "managed_fdc", managed + 1)
            self.managed = managed
        if readonly is not None:
            self.set_ini("UNICARD", "readonly", readonly)
        self.start()
        self.card_owner = {d: self.managed for d in range(4)} if self.card else {}

    def run(self, no_f3=False):
        self.card_owner = {d: self.managed for d in range(4)}
        self.step = "start"
        self.verify()
        self.op("user_insert", 0, 1, "UT")         # uživatel do mechaniky karty (F3)
        self.op("user_eject", 0, 2)                # vysunutí uživatelem (F3)
        self.op("reset")
        self.op("snap_save")
        self.op("card_mount", 3, "CX")
        self.op("snap_load")
        self.op("detach")                          # UT zůstane, U0 a U3 zpět, 2 prázdná
        self.op("attach")
        self.op("card_mount", 1, "CX")             # karta mechaniku zase bere
        self.op("user_insert", 0, 0, "U1")
        if not no_f3:
            self.op("user_insert_b64", 0, 3, "UT")  # uživatel bez cesty v INI (F3)
            self.op("reset")
            self.op("detach")                       # kopie z bytes_b64 zůstane
            self.op("attach")
        self.op("restart")
        self.op("detach")
        self.op("restart", managed=1)              # Managed FDC = FDC1 (mezi procesy)
        self.op("attach")                          # karta v FDC1, FDC0 uživatele
        self.op("user_insert", 1, 3, "U3")
        self.op("snap_save")
        self.op("card_mount", 2, "CX")
        self.op("snap_load")
        self.op("reset")
        self.op("detach")
        self.op("restart", managed=0, readonly=1)  # Read-only SD
        self.op("attach")                          # obrazy karty jen v paměti
        self.op("snap_save")                       # (MOUNT s Read-only SD neprojde: zápis fdN.cfg)
        self.op("user_eject", 0, 0)
        self.op("user_insert", 0, 1, "U2")
        self.op("snap_load")
        self.op("detach")
        self.op("restart", readonly=0)
        # Quick Disk (F4): volba uživatele po převzetí kartou
        self.op("attach")
        self.op("card_qd", "QC2")
        self.op("user_qd", "UQ2")
        self.op("reset")
        self.op("card_qd", "QC")                   # MOUNT 5 mechaniku nevezme
        self.op("snap_save")
        self.op("reset")
        self.op("snap_load")
        self.op("restart")                         # zapnutí karty: Quick Disk zase kartě
        self.op("user_qd", "UQ")
        self.op("detach")
        self.op("attach")
        self.op("reset")
        self.op("detach")
        # E24b G1: uživatel vloží tutéž cestu jako karta; karta vloží obraz uživatele
        self.op("attach")
        self.op("user_insert_card_path", 0, 1)
        self.op("reset")
        self.op("detach")                          # volba uživatele zůstane i v INI
        self.op("user_insert", 0, 2, "CX")
        self.op("attach")                          # karta vloží týž soubor (fd2.cfg)
        self.op("detach")
        # E24b G2: neúspěšný MOUNT vrátí mechaniku uživateli, i při zapnutí karty
        self.op("attach")
        self.op("card_mount_missing", 3)
        self.op("card_mount_missing", 0)
        self.op("reset")
        self.op("restart")
        self.op("card_mount", 0, "C0")
        self.op("detach")
        # snapshot bez karty načtený s kartou a obráceně
        self.op("snap_save")
        self.op("attach")
        self.op("snap_save")
        self.op("card_mount", 1, "C1")
        self.op("snap_load_other")                 # karta odpojená snapshotem, média beze změny
        self.op("attach")
        self.op("detach")
        self.op("snap_load_other")                 # karta připojená snapshotem, mechaniky uživatele
        self.op("reset")
        self.op("detach")
        # krok zpět historií přes MOUNT karty
        self.op("attach")
        self.op("step_back_after_mount", 2, "C2")
        self.op("detach")
        self.step = "exit"
        self.stop()
        return self.n


#: Případy: jméno -> (firmware, binárka, boot_srom).
CASES = {
    "owner37": ("uc3-0.37", "mz800emu", 1),
    "owner37l": ("uc3-0.37", "mz800emu", 0),
}


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    case = sys.argv[1] if len(sys.argv) > 1 else ""
    no_f3 = sys.argv[2:] == ["--no-f3"]
    if case not in CASES or (len(sys.argv) > 2 and not no_f3):
        print("usage: test_unicard_media_owner.py " + "|".join(CASES) + " [--no-f3]", file=sys.stderr)
        return 2
    fw, name, boot_srom = CASES[case]
    exe = _find_exe(name)
    if exe is None:
        print("SKIP: emulator binary not found")
        return 77
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-owner-") as td:
            o = Owner(exe.resolve(), Path(td), fw, boot_srom)
            try:
                steps = o.run(no_f3)
            finally:
                if o.emu is not None:
                    o.emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print(f"PASS ({steps} steps)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
