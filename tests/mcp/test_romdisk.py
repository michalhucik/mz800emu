#!/usr/bin/env python3
"""ROM Disk (plán R1): zavedení programu IPL, převod starších INI a snapshotů, MCP.

ROM Disk je kazeta SRAM/ROM na portech 0F8h až 0FAh nebo 0A8h až 0AAh
(``romdisk.h``). IPL ROM MZ-800 ji po resetu najde jen na 0F8h a jen s bajtem
0 = 0A5h (``@???RD`` zapíše 0A5h a čte ho zpět; báze ``hw/22-ramdisk.md``)
a program zavede, když nenajde disketovou jednotku. Běhy přes MCP pipe
(vlastní INI, dočasný adresář):

  1. ``ini_rom``: starší INI s MZ-1R18 typu ROM -> ROM Disk CONNECTED se
     stejným souborem na 0F8h, MZ-1R18 = STANDARD; bez řadiče FDC IPL po
     resetu zavede program z obrazu (1200h, zápis 55h na 1300h); uložené INI
     nese ``[ROMDISK] state = CONNECTED`` a ``mr1r18_type = STANDARD``;
  2. ``ini_boot_srom``: starší INI s ``[UNICARD] boot_srom = 1`` (uc3-0.37) ->
     ROM Disk UNICARD a ``fdc_hide_empty`` = true; s FDC0 a prázdnou
     mechanikou A IPL po resetu spustí zavaděč karty na 1200h; uložené INI
     nese ``state = UNICARD``, ``boot_srom = 1`` a ``fdc_hide_empty = 1``;
  3. ``mcp``: ``settings_set`` ROMDISK/filepath, state, base; zavedení z 0F8h;
     báze 0A8h -> IPL program nezavede; neplatné hodnoty,
     UNICARD bez karty, změna za záznamu vstupů se odmítnou; ``media_state``
     ukazuje ROM Disk; alias ``UNICARD/boot_srom``;
  4. ``old_snapshot``: snapshot uložený s ROM diskem Unicard a skrýváním
     mechaniky A, přepsaný do starší podoby (bez ``devices/romdisk.xml``
     a bez prvků ``fdc_hide_empty``), se načte do emulátoru bez ROM disku:
     ROM Disk UNICARD a po resetu zavaděč karty na 1200h i s FDC0 (dřívější
     ``boot_srom`` = 1 zahrnoval i skrývání mechaniky); INI se nezmění;
  5. ``old_snapshot_srom0`` (R1b): snapshot v podobě mz800new do ``4604bd8c6``
     (bez ``devices/romdisk.xml``, bez ``fdc_hide_empty*``) s kartou 0.37
     a ``boot_srom`` = 0, načtený do emulátoru s ``fdc_hide_empty = 0``:
     karta prázdnou mechaniku A dál skrývá (tehdejší verze skrývaly vždy),
     IPL po resetu s FDC0 a prázdnou mechanikou dojde k ``@???RD`` (0E7BAh);
     ROM Disk zůstane DISCONNECTED;
  6. ``mz1500_rom`` (R1b): MZ-1500 nemá ROM Disk, INI s MZ-1R18 typu ROM se
     zachová (``settings_get``, uložené INI) a porty 0F8h / 0F9h vracejí
     obsah souboru, zápis na 0FAh ho nemění.

Na ``8e587acbc`` (před ROM diskem) selžou běhy 1 až 4 (``media_state`` bez
``romdisk``, klíče ROMDISK neexistují, starší INI s typem ROM zůstane
u MZ-1R18). Na ``7e095bc4f`` selže běh 5 (skrývání se vzalo z ``boot_srom``)
a běh 6 (typ ROM se převedl na STANDARD i na MZ-1500).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import configparser
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_cli_cmt import _find_exe as _find_named_exe  # noqa: E402
from test_unicard_net_rules import _call_raw  # noqa: E402

#: Adresa zavedení a spuštění programu z ROM disku (MGBASE).
ENTRY = 0x1200
#: Adresa, kam program zapíše značku.
MARK = 0x1300
#: Snímků na zastavení na breakpointu.
FRAMES = 300
#: ``@???RD`` (0E7BAh): IPL ho volá jen tehdy, když disketu nenašel (rom-deep/04-boot-sequence.md, krok 15).
RD_DETECT = 0xE7BA
#: Začátek kódu zavaděče karty uc3-0.37 na 1200h (DI, XOR A, OUT (50h),A).
SROM_CODE = bytes.fromhex("f3 af d3 50")


def _popcount(data):
    return sum(bin(b).count("1") for b in data)


def make_image(path):
    """Obraz ROM disku: hlavička SRAM 9 B (FSIZE 00A5h, 1200h, 1200h, součty) a 165 B kódu.

    Kód: LD A,55h; LD (1300h),A; JR $ (zbytek nuly). Bajt 0 = 0A5h (FSIZE LO),
    jak to IPL u ROM disku vyžaduje.
    """
    code = bytes([0x3E, 0x55, 0x32, MARK & 0xFF, MARK >> 8, 0x18, 0xFE])
    data = code + bytes(0xA5 - len(code))
    csum = _popcount(data)
    hdr = bytes([0xA5, 0x00, ENTRY & 0xFF, ENTRY >> 8, ENTRY & 0xFF, ENTRY >> 8, csum & 0xFF, csum >> 8])
    hdr += bytes([_popcount(hdr)])
    path.write_bytes(hdr + data)
    return path


def _mem(emu, addr, n):
    r = emu.call("mem_read", {"addr": addr, "len": n})
    return base64.b64decode(r["data_b64"])


def _run_to(emu, addr):
    """Běh nejvýš FRAMES snímků s breakpointem na `addr`; vrátí PC."""
    bp = emu.call("bp_add", {"addr": addr})["id"]
    try:
        emu.call("run", {"frames": FRAMES}, timeout=60)
        return int(emu.call("get_registers")["PC"])
    finally:
        emu.call("bp_remove", {"id": bp})


def _ini_read(path):
    cp = configparser.ConfigParser(strict=False, interpolation=None)
    cp.read(path, encoding="utf-8")
    return cp


def _get(emu, key):
    return emu.call("settings_get", {"key": key}).get("value")


def _start(cfg, ini, save=False, exe=None):
    emu = PipeEmu(exe or _find_exe(), cfg, ini, save_ini=save)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu


def _boot_program(emu, name):
    """Reset a zavedení programu z ROM disku až po značku v paměti."""
    emu.call("reset")
    pc = _run_to(emu, ENTRY)
    check(pc == ENTRY, f"{name}: the IPL started the ROM disk program at 1200h (PC {pc:04X}h)")
    emu.call("run", {"frames": 2}, timeout=60)
    check(_mem(emu, MARK, 1) == b"\x55", f"{name}: the program wrote 55h to 1300h")


def ini_rom(tmp):
    """Běh 1: starší INI s MZ-1R18 typu ROM."""
    cfg = tmp / "inirom"
    cfg.mkdir()
    img = make_image(cfg / "rd.rom")
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                   f"[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = ROM\nmr1r18_size = 64K\nmr1r18_filepath = {img.as_posix()}\n",
                   encoding="utf-8")
    emu = _start(cfg, ini, save=True)
    try:
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "CONNECTED" and rd.get("base") == "F8", f"ini_rom: ROM Disk connected on F8 ({rd})")
        check(Path(rd.get("path", "")).resolve() == img.resolve(), f"ini_rom: ROM Disk file from MZ-1R18 ({rd.get('path')})")
        check(rd.get("image_size") == img.stat().st_size, f"ini_rom: image loaded ({rd.get('image_size')})")
        check(_get(emu, "RAMDISK/mr1r18_type") == "STANDARD", "ini_rom: MZ-1R18 converted to STANDARD")
        _boot_program(emu, "ini_rom")
    finally:
        emu.close()
    cp = _ini_read(ini)
    check(cp.get("ROMDISK", "state", fallback="") == "CONNECTED", "ini_rom: saved [ROMDISK] state = CONNECTED")
    check(cp.get("RAMDISK", "mr1r18_type", fallback="") == "STANDARD", "ini_rom: saved mr1r18_type = STANDARD")


def ini_boot_srom(tmp):
    """Běh 2: starší INI s [UNICARD] boot_srom = 1."""
    cfg = tmp / "inisrom"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = 1\nfirmware = uc3-0.37\nsd_root = {(tmp / 'sd-inisrom').as_posix()}\n"
                   "runtime_check_on_connect = 0\nboot_srom = 1\n", encoding="utf-8")
    emu = _start(cfg, ini, save=True)
    try:
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "UNICARD", f"ini_boot_srom: ROM Disk = Unicard ({rd})")
        check(_get(emu, "UNICARD/fdc_hide_empty") == "true", "ini_boot_srom: fdc_hide_empty switched on")
        check(_get(emu, "ROMDISK/state") == "UNICARD", "ini_boot_srom: settings ROMDISK/state")
        emu.call("reset")
        pc = _run_to(emu, ENTRY)
        check(pc == ENTRY, f"ini_boot_srom: the card loader started at 1200h with FDC0 connected (PC {pc:04X}h)")
        check(_mem(emu, ENTRY, 4) == SROM_CODE, "ini_boot_srom: SROM_code at 1200h")
    finally:
        emu.close()
    cp = _ini_read(ini)
    check(cp.get("ROMDISK", "state", fallback="") == "UNICARD", "ini_boot_srom: saved [ROMDISK] state = UNICARD")
    check(cp.get("UNICARD", "boot_srom", fallback="") == "1", "ini_boot_srom: saved boot_srom = 1 for older versions")
    check(cp.get("UNICARD", "fdc_hide_empty", fallback="") == "1", "ini_boot_srom: saved fdc_hide_empty = 1")


def mcp(tmp):
    """Běh 3: nastavení přes MCP, zavedení, báze 0A8h, odmítnutí."""
    cfg = tmp / "mcp"
    cfg.mkdir()
    img = make_image(cfg / "prog.rom")
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "DISCONNECTED", f"mcp: default DISCONNECTED ({rd})")
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp: settings_get ROMDISK/state")
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": str(img)})
        emu.call("settings_set", {"key": "ROMDISK/state", "value": "connected"})
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "CONNECTED" and rd.get("image_size") == img.stat().st_size, f"mcp: connected ({rd})")
        _boot_program(emu, "mcp")
        # báze 0A8h: IPL zkouší jen 0F8h
        emu.call("settings_set", {"key": "ROMDISK/base", "value": "A8"})
        check(_get(emu, "ROMDISK/base") == "A8", "mcp: base A8")
        emu.call("mem_write", {"addr": MARK, "data_hex": "00"})
        emu.call("reset")
        pc = _run_to(emu, ENTRY)
        check(pc != ENTRY, f"mcp: base A8 - the IPL does not boot by itself (PC {pc:04X}h)")
        # neplatné hodnoty a stav UNICARD bez karty
        for key, val in (("ROMDISK/state", "ROM"), ("ROMDISK/base", "B8"), ("ROMDISK/state", "UNICARD")):
            r = _call_raw(emu, "settings_set", {"key": key, "value": val})
            check(not r.get("success"), f"mcp: {key} = {val} refused ({r.get('error')})")
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/filepath", "value": str(cfg / "missing.rom")})
        check(not r.get("success"), f"mcp: unreadable file reported ({r.get('error')})")
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": str(img)})
        # alias UNICARD/boot_srom
        emu.call("settings_set", {"key": "UNICARD/boot_srom", "value": "true"})
        check(_get(emu, "ROMDISK/state") == "UNICARD", "mcp: alias boot_srom = true -> UNICARD")
        emu.call("settings_set", {"key": "UNICARD/boot_srom", "value": "false"})
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp: alias boot_srom = false -> DISCONNECTED")
        # za záznamu vstupů nejde
        rec = tmp / "mcp.mzr"
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10})
        check(st.get("mode") == "recording", "mcp: recording started")
        for key, val in (("ROMDISK/state", "CONNECTED"), ("UNICARD/fdc_hide_empty", "true")):
            r = _call_raw(emu, "settings_set", {"key": key, "value": val})
            check(not r.get("success"), f"mcp: {key} refused while recording ({r.get('error')})")
        emu.call("replay_record_stop")
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp: the state stayed DISCONNECTED")
    finally:
        emu.close()


def _make_old_snapshot(src, dst):
    """Kopie snapshotu ve starší podobě: bez devices/romdisk.xml, bez fdc_hide_empty a bez kontrolního součtu."""
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
        names = [i.filename for i in zin.infolist()]
        check("devices/romdisk.xml" in names, "old_snapshot: a new snapshot has devices/romdisk.xml")
        for item in zin.infolist():
            if item.filename == "devices/romdisk.xml":
                continue
            data = zin.read(item.filename)
            if item.filename == "devices/unicard.xml":
                text, n = re.subn(r"\s*<fdc_hide_empty(_active)?(?:\s[^>]*)?>[^<]*</fdc_hide_empty(_active)?>", "",
                                  data.decode("utf-8"))
                check(n == 2, f"old_snapshot: removed fdc_hide_empty elements ({n})")
                data = text.encode("utf-8")
            elif item.filename == "manifest.xml":
                data = re.sub(r"\s*<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"), flags=re.S).encode("utf-8")
            zout.writestr(item.filename, data)


def old_snapshot(tmp):
    """Běh 4: starší snapshot (bez ROM disku) se zapnutým boot_srom se chová jako dřív."""
    cfg = tmp / "oldsnap"
    cfg.mkdir()
    ini = cfg / "test.ini"
    base = ("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
            f"connected = 1\nfirmware = uc3-0.37\nsd_root = {(tmp / 'sd-oldsnap').as_posix()}\n"
            "runtime_check_on_connect = 0\n")
    ini.write_text(base + "fdc_hide_empty = 1\n[ROMDISK]\nstate = UNICARD\n", encoding="utf-8")
    snap = tmp / "new.mzs"
    emu = _start(cfg, ini)
    try:
        emu.call("snapshot_save", {"path": str(snap), "description": "romdisk unicard"})
    finally:
        emu.close()
    old = tmp / "old.mzs"
    _make_old_snapshot(snap, old)
    ini.write_text(base + "[ROMDISK]\nstate = DISCONNECTED\n", encoding="utf-8")
    emu = _start(cfg, ini, save=True)
    try:
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "old_snapshot: INI without ROM disk")
        emu.call("snapshot_load", {"path": str(old)})
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "UNICARD", f"old_snapshot: ROM Disk = Unicard from boot_srom ({rd})")
        emu.call("reset")
        pc = _run_to(emu, ENTRY)
        check(pc == ENTRY, f"old_snapshot: the card loader started at 1200h with FDC0 connected (PC {pc:04X}h)")
        check(_mem(emu, ENTRY, 4) == SROM_CODE, "old_snapshot: SROM_code at 1200h")
    finally:
        emu.close()
    cp = _ini_read(ini)
    check(cp.get("ROMDISK", "state", fallback="") == "DISCONNECTED", "old_snapshot: INI keeps [ROMDISK] state")
    check(cp.get("UNICARD", "boot_srom", fallback="0") == "0", "old_snapshot: INI keeps boot_srom = 0")
    check(cp.get("UNICARD", "fdc_hide_empty", fallback="0") == "0", "old_snapshot: INI keeps fdc_hide_empty = 0")


def _make_master_snapshot(src, dst):
    """Kopie snapshotu v podobě mz800new do 4604bd8c6: bez devices/romdisk.xml a bez fdc_hide_empty*."""
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            if item.filename == "devices/romdisk.xml":
                continue
            data = zin.read(item.filename)
            if item.filename == "devices/unicard.xml":
                text = data.decode("utf-8")
                check(re.search(r"<boot_srom(?:\s[^>]*)?>0</boot_srom>", text) is not None,
                      "old_snapshot_srom0: snapshot with boot_srom = 0")
                text, n = re.subn(r"\s*<fdc_hide_empty(_active)?(?:\s[^>]*)?>[^<]*</fdc_hide_empty(_active)?>", "", text)
                check(n == 2, f"old_snapshot_srom0: removed fdc_hide_empty elements ({n})")
                data = text.encode("utf-8")
            elif item.filename == "manifest.xml":
                data = re.sub(r"\s*<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"), flags=re.S).encode("utf-8")
            zout.writestr(item.filename, data)


def old_snapshot_srom0(tmp):
    """Běh 5: snapshot z doby, kdy karta 0.37 skrývala mechaniku A vždy, s boot_srom = 0."""
    cfg = tmp / "oldsrom0"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = 1\nfirmware = uc3-0.37\nsd_root = {(tmp / 'sd-oldsrom0').as_posix()}\n"
                   "runtime_check_on_connect = 0\nfdc_hide_empty = 0\n[ROMDISK]\nstate = DISCONNECTED\n",
                   encoding="utf-8")
    snap = tmp / "srom0-new.mzs"
    old = tmp / "srom0-master.mzs"
    emu = _start(cfg, ini)
    try:
        emu.call("snapshot_save", {"path": str(snap), "description": "uc3-0.37 boot_srom 0"})
        _make_master_snapshot(snap, old)
        # bez snapshotu: volba vypnutá, IPL najde FDC0 a @???RD nevolá
        emu.call("reset")
        pc = _run_to(emu, RD_DETECT)
        check(pc != RD_DETECT, f"old_snapshot_srom0: without the option the IPL tries the floppy (PC {pc:04X}h)")
        emu.call("snapshot_load", {"path": str(old)})
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "DISCONNECTED", f"old_snapshot_srom0: ROM Disk stays DISCONNECTED ({rd})")
        emu.call("reset")
        pc = _run_to(emu, RD_DETECT)
        check(pc == RD_DETECT, f"old_snapshot_srom0: the card hides empty drive A, the IPL goes on to @???RD (PC {pc:04X}h)")
        check(_get(emu, "UNICARD/fdc_hide_empty") == "false", "old_snapshot_srom0: INI value of fdc_hide_empty unchanged")
    finally:
        emu.close()


def mz1500_rom(tmp):
    """Běh 6: MZ-1500 bez ROM disku si typ ROM u MZ-1R18 nechá."""
    exe = _find_named_exe("mz1500emu")
    check(exe is not None, "mz1500_rom: mz1500emu binary found")
    cfg = tmp / "mz1500rom"
    cfg.mkdir()
    img = cfg / "rd1500.rom"
    pattern = bytes([0x5A, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77])
    img.write_bytes(pattern + bytes(64 * 1024 - len(pattern)))
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = ROM\nmr1r18_size = 64K\nmr1r18_filepath = {img.as_posix()}\n",
                   encoding="utf-8")
    emu = _start(cfg, ini, save=True, exe=exe)
    try:
        check(_get(emu, "RAMDISK/mr1r18_type") == "ROM", "mz1500_rom: MZ-1R18 keeps the type ROM")
        check("romdisk" not in emu.call("media_state"), "mz1500_rom: no ROM Disk on the MZ-1500")
        emu.call("io_read", {"port": 0xF8})
        got = bytes(int(emu.call("io_read", {"port": 0xF9})["value"]) for _ in range(len(pattern)))
        check(got == pattern, f"mz1500_rom: ports 0F8h / 0F9h read the file ({got.hex()})")
        emu.call("io_read", {"port": 0xF8})
        emu.call("io_write", {"port": 0xFA, "value": 0xEE})
        emu.call("io_read", {"port": 0xF8})
        b0 = int(emu.call("io_read", {"port": 0xF9})["value"])
        check(b0 == pattern[0], f"mz1500_rom: a write to 0FAh does not change the ROM ({b0:02X}h)")
    finally:
        emu.close()
    cp = _ini_read(ini)
    check(cp.get("RAMDISK", "mr1r18_type", fallback="") == "ROM", "mz1500_rom: saved mr1r18_type = ROM")
    check(not cp.has_section("ROMDISK"), "mz1500_rom: no [ROMDISK] section")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        with tempfile.TemporaryDirectory(prefix="mz-romdisk-") as td:
            tmp = Path(td)
            ini_rom(tmp)
            ini_boot_srom(tmp)
            mcp(tmp)
            old_snapshot(tmp)
            old_snapshot_srom0(tmp)
            mz1500_rom(tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
