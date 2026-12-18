#!/usr/bin/env python3
"""Jeden zapisovatel na soubor a smíření zařízení po snapshotu (E25, E25b).

Podle zkoušek revize 7dac83fc5 (`prechody.py`, `porty.py`, `pezik.py`),
s kontrolou obsahu souborů po ukončení procesu (délka, SHA-256, první bajt):

  n12-<varianta>-<fw> (P2, N12; E25b odmítnutí)
     uživatelský MZ-1R18 SRAM 64 KiB má zálohu v témže souboru, který karta
     za běhu připojí příkazem MOUNT 4 (`same` stejná cesta, `link` pevný
     odkaz os.link, `path` jiná cesta přes `sub/..`, `control` jiný soubor).
     Tentýž soubor: MOUNT 4 skončí chybou, kterou program vidí (bit 7 stavu),
     RAM disk karty se nepřipojí a na konzoli je záznam; zápis programu 5Ah
     dojde na MZ-1R18 uživatele a po ukončení je v souboru 5Ah (záloha).
     Kontrola: MOUNT 4 projde, zápis jde na RAM disk karty, obraz 5Ah,
     záloha uživatele beze změny.
  n12-boot-<varianta>-037 (E25b ustoupení; zkoušky Codexu same-file
     a same-link v původním znění)
     karta připojí obraz už při startu z INI, MZ-1R18 uživatele na témže
     souboru ustoupí (záloha odpojená, na konzoli záznam): zápis 5Ah jde na
     RAM disk karty, obraz po odpojení i po ukončení 5Ah, MZ-1R18 po
     odpojení karty čte 42h.
  k2-attach-<varianta>-<fw> (E25c K2)
     karta se připojí za běhu (periph_attach) s obrazem RAM disku, který je
     zálohou MZ-1R18 uživatele (`same`): obraz odmítne, výsledek nese
     `warning` a media_state `unicard_ramdisk_refused`; načtení snapshotu
     (karta bez RAM disku) a odpojení záznam zruší. `control` (jiný soubor): bez varování, RAM disk karty `written`.
  k3-nofwstate-<fw> (E25c K3)
     jako k2-attach-same, ale načte se snapshot bez prvku `fw_state` (starší
     verze; větev, která nastaví jen firmware): záznam odmítnutí zruší i ten.
  k2-boot-qd-037 (E25c K2)
     Quick Disk z INI zapisuje do obrazu RAM disku karty; karta při startu
     ustoupí: media_state `unicard` = `shared_file`, periph_attach připojené
     karty nese `warning`.
  n13-off, n13-virtual (P1, N13)
     karta se připojí, uloží snapshot, odpojí; snapshot karty se načte
     a karta znovu odpojí: Quick Disk má volbu uživatele (odpojený,
     virtuální) i v INI po ukončení.
  n13-cardon-off, n13-cardon-virtual (E26 N13)
     jako n13-*, ale karta je při načtení snapshotu už připojená (bez
     `qd.cfg`, Quick Disk drží uživatel): snapshot mechaniku převezme,
     odpojení karty vrátí volbu uživatele, i v INI po ukončení.
  n14-e8, n14-68 (P1, N14)
     snapshot stroje s Pezikem a kartou bez RAM disku se načte do stroje
     s RAM diskem karty, na který program zapsal 53h (neuložený blok).
     0E8h: RAM disk karty se uloží a uvolní porty, připojený je jen Pezik
     0E8h; obraz po ukončení 53h. 068h: oba současně, zápis 5Ah dojde na
     RAM disk karty; obraz po ukončení 5Ah.
  n14-e8-fail (N14, uložení selže)
     jako n14-e8, obraz karty je při načtení dočasně pryč: Pezik 0E8h se
     nepřipojí, RAM disk karty zůstane s 53h; po vrácení obrazu a ukončení
     je na SD 53h.
  pm-e8, pm-68 (P1, P-M; chyba i v masteru a 2.0.7)
     snapshot stroje s připojeným zálohovaným Pezikem se načte do stroje,
     který ho má odpojený se zálohou 512 KiB 42h: záloha po ukončení beze
     změny (ne FFh).

Na b90ebb1ab selžou: n12-same, n12-link, n12-path, n13-* (Quick Disk
MZ-1F11 s obrazem), n14-e8 (oba připojené), n14-e8-fail (oba připojené),
pm-* (záloha FFh). Na b7615a324 (E25) selžou n12-same, n12-link, n12-path
(MOUNT 4 projde, overlay mění obsah jen v paměti) a n12-boot-* (obraz 42h).
Na 91c48474b (E25b) selžou k2-* (media_state bez `ramdisk`, periph_attach
bez `warning`). Na 769637d77 selžou k3-* (záznam odmítnutí po načtení
snapshotu bez `fw_state` zůstane). Na 796ee453a selžou n13-cardon-*
(odpojení karty nechá připojenou obrazovou mechaniku, INI `STANDARD`).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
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
from test_unicard_units import ramdisk_head, ini_value  # noqa: E402
from test_unicard_ramdisk_snapshot import write_byte  # noqa: E402
from test_unicard_ramdisk_media import _find_exe, fixture, save  # noqa: E402
from test_unicard_cloud import Card, S_ERR  # noqa: E402

#: Délka obrazu Quick Disku (jako test_unicard_media_owner.py).
MZQ_SIZE = 82958
#: Délka obrazu karty a zálohy MZ-1R18.
IMG_LEN = 64 * 1024
#: Délka zálohy Peziku.
PEZIK_LEN = 512 * 1024


def sha_of(fill, first, length):
    """SHA-256 obsahu `length` bajtů s výplní `fill` a bajtem 0 = `first`."""
    data = bytearray([fill]) * length
    data[0] = first
    return hashlib.sha256(bytes(data)).hexdigest()


def check_file(path, length, fill, first, what):
    """Soubor má délku `length`, výplň `fill` a bajt 0 `first` (SHA-256)."""
    data = path.read_bytes()
    check(len(data) == length, f"{what}: length {len(data)}, expected {length}")
    check(hashlib.sha256(data).hexdigest() == sha_of(fill, first, length),
          f"{what}: SHA-256 differs (byte 0 {data[:1].hex()}, expected {first:02x})")


def regions(emu):
    """Jména oblastí banky 0 RAM disků."""
    return [r["name"] for r in emu.call("regions_list")["regions"]
            if "Ramdisk" in r["name"] and "bank 0x00" in r["name"]]


def n12_backup(image, base, variant):
    """Cesta zálohy MZ-1R18 pro variantu N12 (`control` = jiný soubor s 'U')."""
    backup = base / "user.dat"
    if variant == "same":
        return image
    if variant == "link":
        try:
            os.link(image, backup)
        except OSError as e:
            raise SkipCase(f"hard links not supported: {e}")
        return backup
    if variant == "path":
        (image.parent / "sub").mkdir()
        return image.parent / "sub" / ".." / image.name
    backup.write_bytes(b"U" * IMG_LEN)
    return backup


def add_user_ramdisk(ini, backup):
    """Přidá do INI MZ-1R18 uživatele SRAM 64 KiB se zálohou `backup`."""
    with ini.open("a", encoding="utf-8") as f:
        f.write("\n[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = SRAM\n"
                "mr1r18_size = 64K\nmr1r18_filepath = " + backup.as_posix() + "\n")


def case_n12(exe, base, fw, variant):
    """N12 za běhu: MOUNT 4 obrazu, který je zálohou MZ-1R18, se odmítne (E25b)."""
    ini, image = fixture(base, IMG_LEN, fw, 0x42)
    (image.parent / "unicard" / "ramdisc.cfg").unlink()     # karta při startu RAM disk nepřipojí
    backup = n12_backup(image, base, variant)
    add_user_ramdisk(ini, backup)
    shared = variant != "control"
    log = base / "stderr.txt"
    e = PipeEmu(exe, base, ini, stderr_path=log)
    try:
        e.call("pause")
        check(ramdisk_head(e, 1) == (b"B" if shared else b"U"), "MZ-1R18 of the user is active")
        card = Card(e)
        card.cmd(0x10, b"\x04/RD.MZR\r")
        status = card.status()
        if shared:
            check(status[0] & S_ERR, f"MOUNT 4 of the user's backup file fails, status {bytes(status).hex()}")
            check(ramdisk_head(e, 1) == b"B", "MZ-1R18 of the user stays active")
        else:
            check(status[0] & 0xC0 == 0, f"MOUNT 4 of another file succeeds, status {bytes(status).hex()}")
            check(ramdisk_head(e, 1) == b"B", "the card RAM disk is active")
        write_byte(e, 0x5A)
        check(ramdisk_head(e, 1) == b"Z", "program write 5Ah reaches the active RAM disk")
        e.call("periph_detach", {"kind": "unicard"})
        if not shared:
            check_file(image, IMG_LEN, 0x42, 0x5A, "card image after detach")
    finally:
        e.close()
    check_file(image, IMG_LEN, 0x42, 0x5A, "file after exit" if shared else "card image after exit")
    if shared:
        text = log.read_text(encoding="utf-8", errors="replace")
        check("is written by another medium, not attached" in text, "the refusal is reported on the console")
    else:
        check(backup.read_bytes() == b"U" * IMG_LEN, "user backup unchanged after exit")


def case_n12_boot(exe, base, variant):
    """N12 při startu z INI: MZ-1R18 uživatele ustoupí obrazu karty a ohlásí to (E25b)."""
    ini, image = fixture(base, IMG_LEN, "uc3-0.37", 0x42)
    backup = n12_backup(image, base, variant)
    add_user_ramdisk(ini, backup)
    log = base / "stderr.txt"
    e = PipeEmu(exe, base, ini, stderr_path=log)
    try:
        e.call("pause")
        check(ramdisk_head(e, 1) == b"B", "card RAM disk reads 42h")
        write_byte(e, 0x5A)
        check(ramdisk_head(e, 1) == b"Z", "program write 5Ah reaches the card RAM disk")
        e.call("periph_detach", {"kind": "unicard"})
        check_file(image, IMG_LEN, 0x42, 0x5A, "card image after detach")
        got = ramdisk_head(e, 1)
        check(got == b"B", f"MZ-1R18 after card detach reads 42h (got {got.hex()})")
    finally:
        e.close()
    check_file(image, IMG_LEN, 0x42, 0x5A, "card image after exit")
    text = log.read_text(encoding="utf-8", errors="replace")
    check("is not written until the settings change" in text, "the yield is reported on the console")


def ramdisk_state(emu):
    """Stav zápisu RAM disků z media_state: ({device: file}, unicard_ramdisk_refused)."""
    st = emu.call("media_state")
    return {r["device"]: r["file"] for r in st["ramdisk"]}, st["unicard_ramdisk_refused"]


def case_k2_attach(exe, base, fw, variant):
    """E25c K2: periph_attach unicard s obrazem RAM disku, který zapisuje MZ-1R18 uživatele, varuje."""
    ini, image = fixture(base, IMG_LEN, fw, 0x42)
    ini.write_text(ini.read_text(encoding="utf-8").replace("connected = 1", "connected = 0"), encoding="utf-8")
    backup = n12_backup(image, base, variant)
    add_user_ramdisk(ini, backup)
    shared = variant != "control"
    e = PipeEmu(exe, base, ini)
    try:
        e.call("pause")
        files, refused = ramdisk_state(e)
        check(files == {"mz1r18": "written", "unicard": "none", "pezik_68": "none", "pezik_e8": "none"}
              and refused == "", f"before attach: {files}, refused {refused!r}")
        r = e.call("periph_attach", {"kind": "unicard"})
        check(r.get("changed") is True, f"the card connects: {r}")
        files, refused = ramdisk_state(e)
        if shared:
            check("did not attach its RAM disk image" in r.get("warning", ""), f"periph_attach warns: {r}")
            check(refused.endswith("RD.MZR"), f"media_state reports the refused image: {refused!r}")
            check(files["unicard"] == "none" and files["mz1r18"] == "written", f"after refusal: {files}")
            # stav karty dává snapshot (karta bez RAM disku): záznam odmítnutí neplatí
            e.call("snapshot_load_buffer", save(e))
            files, refused = ramdisk_state(e)
            check(refused == "", f"a snapshot load clears the refusal: {refused!r}")
            check(files["unicard"] == "none" and files["mz1r18"] == "written", f"after snapshot load: {files}")
        else:
            check("warning" not in r, f"no warning for another file: {r}")
            check(refused == "" and files["unicard"] == "written", f"card RAM disk attached: {files}, {refused!r}")
        e.call("periph_detach", {"kind": "unicard"})
        files, refused = ramdisk_state(e)
        check(refused == "" and files["unicard"] == "none", f"after detach: {files}, refused {refused!r}")
    finally:
        e.close()


def snap_without_fw_state(params):
    """Parametry snapshot_load_buffer bez prvku `fw_state` v devices/unicard.xml (jako starší verze)."""
    name, b64 = next(iter(params.items()))
    src = zipfile.ZipFile(io.BytesIO(base64.b64decode(b64)))
    out = io.BytesIO()
    removed = 0
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for item in src.infolist():
            data = src.read(item.filename)
            if item.filename == "devices/unicard.xml":
                text, removed = re.subn(r"<fw_state[^>]*>.*?</fw_state>", "", data.decode("utf-8"), flags=re.S)
                data = text.encode("utf-8")
            elif item.filename == "manifest.xml":
                # kontrolní součet by změnu odmítl; snapshot bez něj se načte (jako test_unicard_state_snapshot.py)
                data = re.sub(r"<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"), flags=re.S).encode("utf-8")
            z.writestr(item.filename, data, compress_type=zipfile.ZIP_DEFLATED)
    check(removed == 1, f"the snapshot carried fw_state ({removed})")
    return {name: base64.b64encode(out.getvalue()).decode()}


def case_k3_no_fw_state(exe, base, fw):
    """E25c K3: snapshot bez `fw_state` zruší záznam o odmítnutém obrazu RAM disku karty."""
    ini, image = fixture(base, IMG_LEN, fw, 0x42)
    ini.write_text(ini.read_text(encoding="utf-8").replace("connected = 1", "connected = 0"), encoding="utf-8")
    backup = n12_backup(image, base, "same")
    add_user_ramdisk(ini, backup)
    e = PipeEmu(exe, base, ini)
    try:
        e.call("pause")
        r = e.call("periph_attach", {"kind": "unicard"})
        check("did not attach its RAM disk image" in r.get("warning", ""), f"periph_attach warns: {r}")
        snap = snap_without_fw_state(save(e))
        files, refused = ramdisk_state(e)
        check(refused.endswith("RD.MZR"), f"media_state reports the refused image: {refused!r}")
        e.call("snapshot_load_buffer", snap)
        files, refused = ramdisk_state(e)
        check(refused == "", f"a snapshot without fw_state clears the refusal: {refused!r}")
        check(files["unicard"] == "none" and files["mz1r18"] == "written", f"after snapshot load: {files}")
        r = e.call("periph_attach", {"kind": "unicard"})
        check(r.get("changed") is False and "warning" not in r, f"no stale warning after the load: {r}")
    finally:
        e.close()


def case_k2_boot_qd(exe, base):
    """E25c K2: RAM disk karty při startu z INI ustoupí Quick Disku; media_state i periph_attach to ukážou."""
    ini, image = fixture(base, IMG_LEN, "uc3-0.37", 0x42)
    text = ini.read_text(encoding="utf-8").replace("net_cable = 0\n", "net_cable = 0\nboot_srom = 1\n")
    text += ("[QDISK]\nmz1f11_connected = 1\nmz1f11_type = STANDARD\n"
             f"mz1f11_std_filepath = {image.as_posix()}\nmz1f11_write_protected = 0\n")
    ini.write_text(text, encoding="utf-8")
    e = PipeEmu(exe, base, ini)
    try:
        e.call("pause")
        qd = next(s for s in e.call("media_state")["slots"] if s["slot"] == "qd")
        check(qd["inserted"] and not qd["ro"], f"the Quick Disk writes to the image: {qd}")
        files, refused = ramdisk_state(e)
        check(files["unicard"] == "shared_file" and refused == "", f"the card RAM disk yields: {files}, {refused!r}")
        r = e.call("periph_attach", {"kind": "unicard"})
        check(r.get("changed") is False, f"the card stays connected: {r}")
        check("keeps changes in memory only" in r.get("warning", ""), f"periph_attach warns: {r}")
    finally:
        e.close()


def case_n13(exe, base, choice, card_on=False):
    """N13: karta připojená snapshotem vrátí po odpojení volbu Quick Disku uživatele.

    `card_on` (E26 N13): při načtení je karta už připojená, ale Quick Disk
    dosud drží uživatel (karta se připojila bez `qd.cfg`); snapshot mechaniku
    převezme a odpojení karty ji musí vrátit uživateli.
    """
    sd = base / "sd"
    (sd / "unicard").mkdir(parents=True)
    (sd / "unicard" / "qd.cfg").write_bytes(b"/QC.MZQ")
    (sd / "unicard" / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")
    (sd / "QC.MZQ").write_bytes(bytes([0x42]) * MZQ_SIZE)
    user_qd = base / "user.mzq"
    user_qd.write_bytes(bytes([0x55]) * MZQ_SIZE)
    folder = base / "virtual"
    folder.mkdir()
    ini = base / "owner.ini"
    kind, active = ("STANDARD", 0) if choice == "off" else ("VIRTUAL", 1)
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[QDISK]\nmz1f11_connected = {active}\nmz1f11_type = {kind}\n"
                   f"mz1f11_std_filepath = {user_qd.as_posix()}\n"
                   f"mz1f11_virtual_filepath = {folder.as_posix()}\n"
                   f"[UNICARD]\nsd_min_free_mb = 0\nconnected = 0\nfirmware = uc3-0.37\nsd_root = {sd.as_posix()}\n"
                   "runtime_check_on_connect = 0\nnet_cable = 0\nboot_srom = 1\n", encoding="utf-8")

    def qd(emu):
        info = emu.call("get_periph_qd")
        return info.get("type"), info.get("available")

    e = PipeEmu(exe, base, ini, save_ini=True)
    try:
        e.call("pause")
        initial = qd(e)
        check(initial == ((None, False) if choice == "off" else ("virtual", True)), f"initial Quick Disk {initial}")
        e.call("periph_attach", {"kind": "unicard"})
        check(qd(e) == ("unicard", True), "the card takes the Quick Disk")
        snapshot = save(e)
        e.call("periph_detach", {"kind": "unicard"})
        check(qd(e) == initial, f"ordinary detach returns {initial}, got {qd(e)}")
        if card_on:
            qd_cfg = sd / "unicard" / "qd.cfg"
            qd_cfg.unlink()
            r = e.call("periph_attach", {"kind": "unicard"})
            check(r.get("changed") is True and qd(e) == initial,
                  f"the card connects without a Quick Disk image, the user keeps the drive: {r}, {qd(e)}")
            qd_cfg.write_bytes(b"/QC.MZQ")
        e.call("snapshot_load_buffer", snapshot)
        check(qd(e) == ("unicard", True), f"the snapshot connects the card with its Quick Disk, got {qd(e)}")
        r = e.call("periph_detach", {"kind": "unicard"})
        check(r.get("changed") is True, "second detach changes the card")
        check(qd(e) == initial, f"detach after snapshot returns {initial}, got {qd(e)}")
    finally:
        e.close()
    saved = (ini_value(ini, "QDISK", "mz1f11_type"), ini_value(ini, "QDISK", "mz1f11_connected"))
    check(saved == (kind, str(active)), f"INI after exit {saved}, expected {(kind, str(active))}")


def case_n14(exe, base, port, fail):
    """N14: snapshot s Pezikem nad RAM diskem karty (0E8h: jediný vlastník portů; 068h souběh)."""
    snapshot = None
    for tag in ("source", "target"):
        work = base / tag
        work.mkdir()
        ini, image = fixture(work, IMG_LEN, "uc3-0.37", 0x42)
        if tag == "source":
            (image.parent / "unicard" / "ramdisc.cfg").unlink()
        with ini.open("a", encoding="utf-8") as f:
            f.write(f"\n[RAMDISK]\nmr1r18_pluged = 0\npezik_{port}_pluged = {int(tag == 'source')}\n")
        e = PipeEmu(exe, work, ini)
        try:
            e.call("pause")
            if tag == "source":
                check(any("PEZIK" in x for x in regions(e)) and not any("STD" in x for x in regions(e)),
                      f"source has only Pezik {port}h: {regions(e)}")
                snapshot = save(e)
                continue
            check(any("STD" in x for x in regions(e)) and not any("PEZIK" in x for x in regions(e)),
                  f"target has only the card RAM disk: {regions(e)}")
            write_byte(e, 0x53)
            check(ramdisk_head(e, 1) == b"S", "program write 53h reaches the card RAM disk")
            away = image.with_name(image.name + ".away")
            if fail:
                image.rename(away)
            e.call("snapshot_load_buffer", snapshot)
            after = regions(e)
            std = any("STD" in x for x in after)
            pezik = any("PEZIK" in x for x in after)
            if port == "e8" and not fail:
                check(pezik and not std, f"after load only Pezik E8h owns the ports: {after}")
                check_file(image, IMG_LEN, 0x42, 0x53, "card image saved when the card gave the ports up")
            elif port == "e8":
                check(std and not pezik, f"after load the card RAM disk stays, Pezik E8h is not connected: {after}")
                check(ramdisk_head(e, 1) == b"S", "card RAM disk keeps 53h")
                away.rename(image)
            else:
                check(std and pezik, f"Pezik 68h and the card RAM disk coexist: {after}")
                write_byte(e, 0x5A)
                check(ramdisk_head(e, 1) == b"Z", "program write 5Ah reaches the card RAM disk")
        finally:
            e.close()
        first = 0x5A if port == "68" else 0x53
        check_file(image, IMG_LEN, 0x42, first, "card image after exit")


def case_pm(exe, base, slot):
    """P-M: snapshot se zálohovaným Pezikem nepřepíše zálohu cíle, který Pezik odpojený má."""
    snapshot = None
    for tag, active, fill in (("source", 1, 0x33), ("target", 0, 0x42)):
        disk, ini = base / f"{tag}.dat", base / f"{tag}.ini"
        disk.write_bytes(bytes([fill]) * PEZIK_LEN)
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                       "[UNICARD]\nconnected = 0\n[RAMDISK]\nmr1r18_pluged = 0\n"
                       f"pezik_{slot}_pluged = {active}\npezik_{slot}_backuped = 1\n"
                       f"pezik_{slot}_filepath = {disk.as_posix()}\n", encoding="utf-8")
        e = PipeEmu(exe, base, ini)
        try:
            e.call("pause")
            present = any(f"PEZIK {slot.upper()} bank 0x00" in x for x in regions(e))
            check(present == bool(active), f"{tag}: Pezik {slot}h connected = {bool(active)}")
            if tag == "source":
                snapshot = save(e)
            else:
                e.call("snapshot_load_buffer", snapshot)
                check(any(f"PEZIK {slot.upper()} bank 0x00" in x for x in regions(e)),
                      "the snapshot connects the Pezik")
        finally:
            e.close()
        check_file(disk, PEZIK_LEN, fill, fill, f"{tag}: Pezik backup after exit")


class SkipCase(Exception):
    """Případ nejde na tomto systému provést (77)."""


#: Případy: jméno -> (binárka, funkce s argumenty (exe, base)).
CASES = {}
for _fw, _exe in (("037", "mz800emu"), ("026", "mz1500emu")):
    for _v in (("same", "link", "path", "control") if _fw == "037" else ("same", "link")):
        CASES[f"n12-{_v}-{_fw}"] = (_exe, (lambda fw, v: lambda x, b: case_n12(x, b, f"uc3-0.{fw[1:]}", v))(_fw, _v))
for _v in ("same", "link"):
    CASES[f"n12-boot-{_v}-037"] = ("mz800emu", (lambda v: lambda x, b: case_n12_boot(x, b, v))(_v))
for _fw, _exe in (("037", "mz800emu"), ("026", "mz1500emu")):
    for _v in ("same", "control"):
        CASES[f"k2-attach-{_v}-{_fw}"] = (_exe, (lambda fw, v: lambda x, b: case_k2_attach(x, b, f"uc3-0.{fw[1:]}", v))(_fw, _v))
CASES["k2-boot-qd-037"] = ("mz800emu", case_k2_boot_qd)
for _fw, _exe in (("037", "mz800emu"), ("026", "mz1500emu")):
    CASES[f"k3-nofwstate-{_fw}"] = (_exe, (lambda fw: lambda x, b: case_k3_no_fw_state(x, b, f"uc3-0.{fw[1:]}"))(_fw))
for _c in ("off", "virtual"):
    CASES[f"n13-{_c}"] = ("mz800emu", (lambda c: lambda x, b: case_n13(x, b, c))(_c))
    CASES[f"n13-cardon-{_c}"] = ("mz800emu", (lambda c: lambda x, b: case_n13(x, b, c, True))(_c))
CASES["n14-e8"] = ("mz800emu", lambda x, b: case_n14(x, b, "e8", False))
CASES["n14-e8-fail"] = ("mz800emu", lambda x, b: case_n14(x, b, "e8", True))
CASES["n14-68"] = ("mz800emu", lambda x, b: case_n14(x, b, "68", False))
for _s in ("e8", "68"):
    CASES[f"pm-{_s}"] = ("mz800emu", (lambda s: lambda x, b: case_pm(x, b, s))(_s))


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    case = sys.argv[1] if len(sys.argv) > 1 else ""
    if case not in CASES:
        print("usage: test_unicard_single_writer.py " + "|".join(CASES), file=sys.stderr)
        return 2
    exe = _find_exe(CASES[case][0])
    if exe is None:
        print("SKIP: emulator binary not found")
        return 77
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-1writer-") as td:
            CASES[case][1](exe.resolve(), Path(td))
    except SkipCase as e:
        print(f"SKIP: {e}")
        return 77
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
