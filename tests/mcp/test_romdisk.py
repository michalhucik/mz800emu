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
     obsah souboru, zápis na 0FAh ho nemění;
  7. ``ini_connected_nofile`` (R2): INI se ``state = CONNECTED`` bez souboru
     i s chybějícím souborem -> DISCONNECTED, uložené INI nese DISCONNECTED;
  8. ``mcp_connected_nofile`` (R2): ``settings_set`` ROMDISK/state =
     CONNECTED bez souboru a s chybějícím souborem odmítnut, stav beze změny;
     soubor, který nejde použít, Connected odpojí;
  9. ``mzf_boot`` (R2): MZF připojené jako ROM disk na 0F8h, FDC odpojený:
     IPL program po resetu zavede, přesune na FSTRT a spustí na FEXEC
     (přepínač MZ-700: FSTRT 2000h s výpisem textu přes RST 18h, 1250h =
     přesun LDDR přes 1200h, 1100h = přesun pod 1200h, 0000h s FEXEC 0000h
     = dolní RAM; přepínač MZ-800: 9000h a 0000h / 0000h);
     ``media_state`` ukazuje ``mzf`` a ``ipl.boots`` (``fdc`` = ``none``);
     MZF delší než 80A5h odmítnuto;
 10. ``fdc_first`` (R3): pořadí IPL - s připojeným FDC0 bez diskety
     ``media_state`` hlásí ``ipl.reason`` = ``fdc_first`` (``fdc`` = ``seen``,
     ``image_reason`` = ``boots``) a IPL po resetu k ROM disku opravdu
     nedojde (``@???RD`` 0E7BAh se nezavolá, program neběží, CPU zůstane
     v ROM); s kartou uc3-0.37 a volbou ``fdc_hide_empty`` karta prázdnou
     mechaniku A skryje (``fdc`` = ``hidden``, ``boots``) a IPL program
     zavede; bez volby (``settings_set``) opět ``fdc_first``.
 11. ``mzf_loader`` (R4): MZF s naším zavaděčem (viz funkce);
 12. ``base_change`` (etapa 3): změna báze jako jediná operace - obraz se
     zavaděčem na 0F8h s přejmenovaným zdrojem nebo s neplatným MZF změnu
     na 0A8h odmítne (``success`` false) a ``media_state`` i nastavení
     zůstanou stejné; se zdrojem zpět uspěje (ukazatel 0, zavaděč čte
     z 0A9h, součty SRAM sedí); surový obraz jen přemapuje porty.
 13. ``base_ini_states`` (oprava A1, A2): báze ze snapshotu jiná než INI,
     volba téže báze ji uloží do INI (čte se INI zapsané po ukončení);
     mimo stav CONNECTED se báze obrazu se zavaděčem změní i bez zdroje
     a obraz se sestaví pro novou bázi při připojení.

Na ``8e587acbc`` (před ROM diskem) selžou běhy 1 až 4 (``media_state`` bez
``romdisk``, klíče ROMDISK neexistují, starší INI s typem ROM zůstane
u MZ-1R18). Na ``7e095bc4f`` selže běh 5 (skrývání se vzalo z ``boot_srom``)
a běh 6 (typ ROM se převedl na STANDARD i na MZ-1500). Na ``55f27e9cd`` selžou
běhy 7 až 9 (stav CONNECTED bez souboru projde, MZF se nepřevede, IPL ho
nezavede). Na ``25058904e`` selžou běhy 9 a 10 (``media_state`` nemá
``ipl.fdc`` a s FDC0 hlásí ``boots``). Na ``0f17cae85`` selže běh 12
(změna na 0A8h bez zdroje vrátí ``success`` true, CONNECTED a délku 0).
Na ``72b61e132`` selže běh 13 (INI zůstane F8; mimo CONNECTED bez zdroje
``success`` false).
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


#: Kam program z MZF zapíše značku AAh (mimo všechny zaváděcí adresy testu).
MZF_MARK = 0x3000


def make_mzf(path, fstrt, fexec=None, ftype=0x01, with_msg=False):
    """MZF s malým programem: (volitelně režim MZ-700 a text přes RST 18h), zápis AAh na 3000h, JR $.

    Vrátí (cesta, adresa JR $, kód programu).
    """
    fexec = fstrt if fexec is None else fexec
    code = b""
    if with_msg:
        msg_addr = fstrt + 0x10
        code += bytes([0x3E, 0x08, 0xD3, 0xCE,                # LD A,08h; OUT (0CEh),A - režim MZ-700
                       0x11, msg_addr & 0xFF, msg_addr >> 8,   # LD DE,text
                       0xDF])                                  # RST 18h (@MSG)
    code += bytes([0x3E, 0xAA, 0x32, MZF_MARK & 0xFF, MZF_MARK >> 8])
    jr = fstrt + len(code)
    code += bytes([0x18, 0xFE])
    if with_msg:
        code += bytes(0x10 - len(code)) + b"ROM DISK MZF OK\r"
    hdr = bytearray(128)
    hdr[0] = ftype
    name = b"ROMDISK TEST"
    hdr[1:1 + len(name)] = name
    hdr[1 + len(name)] = 0x0D
    hdr[0x12:0x14] = len(code).to_bytes(2, "little")
    hdr[0x14:0x16] = fstrt.to_bytes(2, "little")
    hdr[0x16:0x18] = fexec.to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + code)
    return path, jr, code


def ini_connected_nofile(tmp):
    """Běh 7: INI se stavem CONNECTED bez souboru a s chybějícím souborem -> DISCONNECTED."""
    for name, extra in (("nofile", ""), ("missing", "filepath = missing.rom\n")):
        cfg = tmp / f"ininofile-{name}"
        cfg.mkdir()
        ini = cfg / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                       f"[ROMDISK]\nstate = CONNECTED\n{extra}", encoding="utf-8")
        emu = _start(cfg, ini, save=True)
        try:
            rd = emu.call("media_state").get("romdisk") or {}
            check(rd.get("state") == "DISCONNECTED", f"ini_connected_nofile/{name}: CONNECTED without a file -> {rd.get('state')}")
            check(_get(emu, "ROMDISK/state") == "DISCONNECTED", f"ini_connected_nofile/{name}: settings ROMDISK/state")
        finally:
            emu.close()
        cp = _ini_read(ini)
        check(cp.get("ROMDISK", "state", fallback="") == "DISCONNECTED",
              f"ini_connected_nofile/{name}: saved [ROMDISK] state = DISCONNECTED")


def mcp_connected_nofile(tmp):
    """Běh 8: MCP ROMDISK/state = CONNECTED jen se souborem, který jde použít."""
    cfg = tmp / "mcpnofile"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
        check(not r.get("success") and "ROMDISK/filepath" in str(r.get("error")),
              f"mcp_connected_nofile: CONNECTED without a file refused ({r.get('error')})")
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp_connected_nofile: state stays DISCONNECTED")
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/filepath", "value": str(cfg / "missing.rom")})
        check(not r.get("success"), "mcp_connected_nofile: missing file reported")
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
        check(not r.get("success"), f"mcp_connected_nofile: CONNECTED with a missing file refused ({r.get('error')})")
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp_connected_nofile: state still DISCONNECTED")
        img = make_image(cfg / "prog.rom")
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": str(img)})
        emu.call("settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
        check(_get(emu, "ROMDISK/state") == "CONNECTED", "mcp_connected_nofile: CONNECTED with a file")
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/filepath", "value": str(cfg / "missing.rom")})
        check(not r.get("success"), "mcp_connected_nofile: missing file refused")
        check(_get(emu, "ROMDISK/state") == "DISCONNECTED", "mcp_connected_nofile: an unusable file disconnects")
    finally:
        emu.close()


def mzf_boot(tmp):
    """Běh 9: MZF jako ROM disk - IPL ho zavede, přesune na FSTRT a spustí na FEXEC.

    Přepínač v poloze MZ-700 (výchozí) i MZ-800 (``]GOPGM`` pak přepne DMD na 0
    a zavolá ``@BLACK``; FSTRT 9000h ověří RAM v 8000h až 0BFFFh).
    """
    _mzf_boot_mode(tmp, "MZ700", ((0x2000, None, True), (0x1250, None, False), (0x1100, None, False),
                                  (0x0000, 0x0000, False)), refuse=True)
    _mzf_boot_mode(tmp, "MZ800", ((0x9000, None, False), (0x0000, 0x0000, False)), refuse=False)


def _mzf_boot_mode(tmp, mode, cases, refuse):
    """Běh 9 pro jednu polohu přepínače: zavedení MZF z `cases` (FSTRT, FEXEC, text), volitelně odmítnutí."""
    cfg = tmp / f"mzfboot-{mode}"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                   f"[MZ800]\nmode_switch = {mode}\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        for fstrt, fexec, msg in cases:
            name = f"mzf_boot/{mode}/{fstrt:04X}h"
            path, jr, code = make_mzf(cfg / f"p{fstrt:04X}.mzf", fstrt, fexec, with_msg=msg)
            emu.call("settings_set", {"key": "ROMDISK/filepath", "value": str(path)})
            emu.call("settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
            rd = emu.call("media_state").get("romdisk") or {}
            mz = rd.get("mzf") or {}
            ipl = rd.get("ipl") or {}
            check(mz.get("fstrt") == fstrt and mz.get("size") == len(code) and mz.get("fsize") == 0xA5
                  and mz.get("padding") == 0xA5 - len(code) and mz.get("name") == "ROMDISK TEST",
                  f"{name}: media_state mzf ({mz})")
            check(ipl.get("boots") is True and ipl.get("reason") == "boots" and ipl.get("fdc") == "none"
                  and ipl.get("image_reason") == "boots", f"{name}: media_state ipl ({ipl})")
            check(rd.get("image_size") == 9 + 0xA5, f"{name}: converted image size ({rd.get('image_size')})")
            emu.call("mem_write", {"addr": MZF_MARK, "data_hex": "00"})
            emu.call("reset")
            if fstrt:
                pc = _run_to(emu, fstrt)
                check(pc == fstrt, f"{name}: the IPL started the program at FEXEC (PC {pc:04X}h)")
            emu.call("run", {"frames": FRAMES if not fstrt else 10}, timeout=60)
            pc = int(emu.call("get_registers")["PC"])
            check(pc == jr, f"{name}: the program runs its JR $ (PC {pc:04X}h, expected {jr:04X}h)")
            check(_mem(emu, MZF_MARK, 1) == b"\xaa", f"{name}: the program wrote AAh to {MZF_MARK:04X}h")
            check(_mem(emu, fstrt, len(code)) == code, f"{name}: the program is at FSTRT")
            if not msg:
                # ]GOPGM: přepínač MZ-800 -> DMD 0, MZ-700 -> DMD zůstane 08h z IPL
                dmd = int(emu.call("get_periph_gdg")["regDMD"])
                check(dmd == (0x00 if mode == "MZ800" else 0x08), f"{name}: DMD after ]GOPGM ({dmd:02X}h)")
        if not refuse:
            return
        # MZF, které IPL celé nenačte, se odmítne a Connected odpojí
        big = cfg / "big.mzf"
        hdr = bytearray(128)
        hdr[0] = 1
        hdr[1] = 0x0D
        hdr[0x12:0x14] = (0x80A6).to_bytes(2, "little")
        hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
        hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
        big.write_bytes(bytes(hdr) + bytes(0x80A6))
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/filepath", "value": str(big)})
        check(not r.get("success"), f"mzf_boot: MZF longer than 80A5h refused ({r.get('error')})")
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "DISCONNECTED" and rd.get("mzf") is None, f"mzf_boot: refused MZF disconnects ({rd})")
    finally:
        emu.close()


def _ipl(emu):
    """Rozbor ROM disku pro IPL z ``media_state`` (``romdisk.ipl``)."""
    return (emu.call("media_state").get("romdisk") or {}).get("ipl") or {}


def _boot_misses_romdisk(emu, name, fstrt):
    """Reset s FDC0, který IPL uvidí: @???RD se nezavolá, program neběží, CPU zůstane v ROM."""
    emu.call("mem_write", {"addr": MZF_MARK, "data_hex": "00"})
    emu.call("reset")
    bp_rd = emu.call("bp_add", {"addr": RD_DETECT})["id"]
    bp_prg = emu.call("bp_add", {"addr": fstrt})["id"]
    try:
        emu.call("run", {"frames": FRAMES}, timeout=60)
        pc = int(emu.call("get_registers")["PC"])
    finally:
        emu.call("bp_remove", {"id": bp_rd})
        emu.call("bp_remove", {"id": bp_prg})
    check(pc not in (RD_DETECT, fstrt) and pc >= 0xE000,
          f"{name}: the IPL does not get to the ROM disk and stays in the ROM (PC {pc:04X}h)")
    check(_mem(emu, MZF_MARK, 1) == b"\x00", f"{name}: the program did not run")


def fdc_first(tmp):
    """Běh 10 (R3): rozbor podle pořadí IPL - řadič FDC0 má přednost před ROM diskem."""
    cfg = tmp / "fdcfirst"
    cfg.mkdir()
    path, jr, code = make_mzf(cfg / "p.mzf", 0x2000)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 1\n"
                   f"[ROMDISK]\nstate = CONNECTED\nfilepath = {path.as_posix()}\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        ipl = _ipl(emu)
        check(ipl.get("boots") is False and ipl.get("reason") == "fdc_first" and ipl.get("fdc") == "seen"
              and ipl.get("image_reason") == "boots", f"fdc_first: FDC0 connected -> fdc_first ({ipl})")
        _boot_misses_romdisk(emu, "fdc_first", 0x2000)
    finally:
        emu.close()
    # karta 0.37 s volbou skryje prázdnou mechaniku A; bez volby ne
    cfg = tmp / "fdchidden"
    cfg.mkdir()
    path, jr, code = make_mzf(cfg / "p.mzf", 0x2000)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 1\n[UNICARD]\n"
                   f"connected = 1\nfirmware = uc3-0.37\nsd_root = {(tmp / 'sd-fdchidden').as_posix()}\n"
                   "runtime_check_on_connect = 0\nfdc_hide_empty = 1\n"
                   f"[ROMDISK]\nstate = CONNECTED\nfilepath = {path.as_posix()}\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        ipl = _ipl(emu)
        check(ipl.get("boots") is True and ipl.get("reason") == "boots" and ipl.get("fdc") == "hidden",
              f"fdc_first/hidden: the card hides the empty drive A ({ipl})")
        emu.call("mem_write", {"addr": MZF_MARK, "data_hex": "00"})
        emu.call("reset")
        pc = _run_to(emu, 0x2000)
        check(pc == 0x2000, f"fdc_first/hidden: the IPL started the program (PC {pc:04X}h)")
        emu.call("run", {"frames": 10}, timeout=60)
        check(_mem(emu, MZF_MARK, 1) == b"\xaa", "fdc_first/hidden: the program wrote AAh")
        emu.call("settings_set", {"key": "UNICARD/fdc_hide_empty", "value": "false"})
        ipl = _ipl(emu)
        check(ipl.get("reason") == "fdc_first" and ipl.get("fdc") == "seen",
              f"fdc_first/hidden: without the option -> fdc_first ({ipl})")
        _boot_misses_romdisk(emu, "fdc_first/no_option", 0x2000)
    finally:
        emu.close()


def _make_header_code_mzf(path, size, fstrt):
    """MZF jako Batman Demo: FEXEC 1109h v komentáři hlavičky (kód ve hlavičce), tělo `size` bajtů na `fstrt`.

    Kód na 1109h přečte poslední bajt těla (C3h) a zapíše ho na MZF_MARK, pak JR $.
    Vrátí (cesta, adresa JR $).
    """
    last = fstrt + size - 1
    code = bytes([0x3A, last & 0xFF, last >> 8, 0x32, MZF_MARK & 0xFF, MZF_MARK >> 8, 0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"HEADER CODE"
    hdr[1:1 + len(name)] = name
    hdr[1 + len(name)] = 0x0D
    hdr[0x12:0x14] = size.to_bytes(2, "little")
    hdr[0x14:0x16] = fstrt.to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1109).to_bytes(2, "little")
    hdr[0x19:0x19 + len(code)] = code
    body = bytearray((i * 7 + 3) & 0xFF for i in range(size))
    body[-1] = 0xC3
    path.write_bytes(bytes(hdr) + bytes(body))
    return path, 0x1109 + len(code) - 2


def mzf_loader(tmp):
    """Běh 11 (R4): MZF s naším zavaděčem - kód v hlavičce, delší než 80A5h, bez volby odmítnuto."""
    cfg = tmp / "mzfloader"
    cfg.mkdir()
    big, big_jr = _make_header_code_mzf(cfg / "big.mzf", 0x9000, 0x2000)
    low, low_jr = _make_header_code_mzf(cfg / "low.mzf", 0x0300, 0x1180)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        check(_get(emu, "ROMDISK/mzf_loader") == "false", "mzf_loader: the option is off by default")
        # bez volby: MZF delší než 80A5h odmítnuto (chování R2)
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/filepath", "value": big.as_posix()})
        check(not r.get("success"), f"mzf_loader: MZF 9000h without the option refused ({r.get('error')})")
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("mzf") is None and rd.get("image_size") == 0, f"mzf_loader: no image without the option ({rd})")
        # s volbou: obraz se zavaděčem, IPL ho zavede, zavaděč MZF jako z kazety
        emu.call("settings_set", {"key": "ROMDISK/mzf_loader", "value": "true"})
        emu.call("settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
        rd = emu.call("media_state")["romdisk"]
        mz = rd.get("mzf") or {}
        check(mz.get("loader") is True and mz.get("loader_addr") == 0x1200 and mz.get("size") == 0x9000
              and rd.get("image_size") == 9 + 0xA5 + 128 + 0x9000, f"mzf_loader: image with the loader at 1200h ({rd})")
        ipl = rd.get("ipl") or {}
        check(ipl.get("boots") is True and ipl.get("fsize") == 0xA5 and ipl.get("fstrt") == 0x1200,
              f"mzf_loader: the IPL loads the loader ({ipl})")
        emu.call("mem_write", {"addr": MZF_MARK, "data_hex": "00"})
        emu.call("reset")
        pc = _run_to(emu, 0x1109)
        check(pc == 0x1109, f"mzf_loader: the loader started FEXEC 1109h in the MZF header (PC {pc:04X}h)")
        regs = emu.call("get_registers")
        fl = emu.call("get_cpu_flags")
        check(int(regs["BC"]) == 0x0100 and int(regs["HL"]) == 0x1200 and int(regs["SP"]) == 0x10F0
              and int(regs["BC_"]) == 0 and int(regs["DE_"]) == 0x1FFF and int(regs["HL_"]) == 0x11FF
              and int(regs["IX"]) == 0x1109 and fl.get("iff1") is False and fl.get("im") == 1,
              f"mzf_loader: state as after loading from tape ({regs}, iff1 {fl.get('iff1')})")
        check(_mem(emu, 0x10F0, 128) == big.read_bytes()[:128], "mzf_loader: the MZF header is at 10F0h")
        pc = _run_to(emu, big_jr)
        check(pc == big_jr and _mem(emu, MZF_MARK, 1) == b"\xc3",
              f"mzf_loader: the program read its last byte at 0AFFFh (PC {pc:04X}h)")
        # tělo přes 1200h (za hlavičkou 10F0h-116Fh): zavaděč pod 0D000h, FSTRT pod 1200h (LDIR)
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": low.as_posix()})
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("state") == "CONNECTED" and (rd.get("mzf") or {}).get("loader_addr") == 0xCF5B,
              f"mzf_loader: program over 1200h -> loader at 0CF5Bh ({rd})")
        emu.call("mem_write", {"addr": MZF_MARK, "data_hex": "00"})
        emu.call("reset")
        pc = _run_to(emu, low_jr)
        regs = emu.call("get_registers")
        check(pc == low_jr and _mem(emu, MZF_MARK, 1) == b"\xc3" and int(regs["BC"]) == 0x0100
              and int(regs["HL"]) == 0x1200 and int(regs["HL_"]) == 0x1200 + 0x300 and int(regs["DE_"]) == 0x1180 + 0x300,
              f"mzf_loader: loaded through 0CF5Bh, FSTRT 1180h below 1200h (PC {pc:04X}h, {regs})")
        # vypnutí volby: MZF 9000h nejde použít a ROM Disk se odpojí
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": big.as_posix()})
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/mzf_loader", "value": "false"})
        check(not r.get("success"), f"mzf_loader: switching the option off refuses the long MZF ({r.get('error')})")
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("state") == "DISCONNECTED", f"mzf_loader: ROM Disk disconnected ({rd.get('state')})")
        check(_get(emu, "ROMDISK/mzf_loader") == "false", "mzf_loader: the option is off")
    finally:
        emu.close()


def _rd_settings(emu):
    return {k: _get(emu, k) for k in ("ROMDISK/state", "ROMDISK/base", "ROMDISK/filepath", "ROMDISK/mzf_loader")}


def base_change(tmp):
    """Běh 12 (etapa 3): změna báze jako jediná operace.

    MZF se zavaděčem na 0F8h, několik bajtů přečtených, zdroj přejmenovaný:
    změna na 0A8h vrátí ``success`` false a stav (obsah podle rozboru,
    délka, MZF, ukazatel, báze, nastavení) zůstane; čtení pokračuje na
    0F9h. Neplatné MZF na místě zdroje totéž. Se zdrojem zpět změna uspěje:
    ukazatel 0, obraz čte 0A9h a zavaděč v něm čte z 0A9h (obě místa),
    součty hlavičky i dat SRAM sedí. Surový obraz bez souboru: jen
    mapování portů, ukazatel beze změny. Stejná báze bez účinku.
    """
    cfg = tmp / "basechange"
    cfg.mkdir()
    mzf, _ = _make_header_code_mzf(cfg / "prog.mzf", 0x1000, 0x2000)
    away = cfg / "prog.away"
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                   f"[ROMDISK]\nstate = CONNECTED\nfilepath = {mzf.as_posix()}\nmzf_loader = 1\n", encoding="utf-8")
    emu = _start(cfg, ini)
    try:
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("state") == "CONNECTED" and (rd.get("mzf") or {}).get("loader") is True,
              f"base_change: MZF with our loader on F8 ({rd})")
        emu.call("io_read", {"port": 0xF8})
        head = bytes(emu.call("io_read", {"port": 0xF9})["value"] for _ in range(4))
        check(head[0] == 0xA5, f"base_change: reading the image ({head.hex()})")
        before = emu.call("media_state")["romdisk"]
        settings = _rd_settings(emu)
        check(before.get("pointer") == 4, f"base_change: pointer 4 ({before.get('pointer')})")

        mzf.rename(away)
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/base", "value": "A8"})
        check(not r.get("success"), f"base_change: A8 without the source refused ({r.get('error')})")
        after = emu.call("media_state")["romdisk"]
        check(after == before, f"base_change: nothing changed ({after} != {before})")
        check(_rd_settings(emu) == settings, "base_change: settings unchanged")
        v = emu.call("io_read", {"port": 0xF9})["value"]
        check(v == 0x00 and emu.call("media_state")["romdisk"].get("pointer") == 5,
              f"base_change: reading continues on F9 (byte 4 = loader address low 00h, got {v:02X}h)")

        bad = bytearray(128)
        bad[0] = 0x01
        bad[1:6] = b"BAD\r\x00"
        mzf.write_bytes(bytes(bad))
        before = emu.call("media_state")["romdisk"]
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/base", "value": "A8"})
        check(not r.get("success"), f"base_change: invalid MZF refused ({r.get('error')})")
        check(emu.call("media_state")["romdisk"] == before, "base_change: nothing changed after the invalid MZF")
        mzf.unlink()

        away.rename(mzf)
        emu.call("settings_set", {"key": "ROMDISK/base", "value": "A8"})
        rd = emu.call("media_state")["romdisk"]
        ipl = rd.get("ipl") or {}
        check(rd.get("base") == "A8" and rd.get("pointer") == 0 and rd.get("image_size") == before.get("image_size")
              and (rd.get("mzf") or {}).get("loader") is True and ipl.get("image_reason") == "base_a8",
              f"base_change: A8 with the source back ({rd})")
        check(_get(emu, "ROMDISK/base") == "A8", "base_change: settings base A8")
        emu.call("io_read", {"port": 0xA8})
        img = bytes(emu.call("io_read", {"port": 0xA9})["value"] for _ in range(9 + 0xA5))
        check(img[0] == 0xA5 and img[9 + 2] == 0xA9 and img[9 + 72] == 0xA9,
              f"base_change: the loader reads A9h at both places ({img[11]:02X}h, {img[81]:02X}h)")
        check(_popcount(img[9:]) == img[6] | (img[7] << 8) and (_popcount(img[:8]) & 0xFF) == img[8],
              "base_change: sums of the SRAM header and data valid")

        raw = bytes(((i * 13) + 5) & 0xFF for i in range(300))
        rawp = cfg / "raw.bin"
        rawp.write_bytes(raw)
        emu.call("settings_set", {"key": "ROMDISK/filepath", "value": rawp.as_posix()})
        emu.call("io_read", {"port": 0xA8})
        got = bytes(emu.call("io_read", {"port": 0xA9})["value"] for _ in range(3))
        check(got == raw[:3], "base_change: raw image on A9")
        rawp.unlink()
        before = emu.call("media_state")["romdisk"]
        emu.call("settings_set", {"key": "ROMDISK/base", "value": "F8"})
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("base") == "F8" and rd.get("pointer") == 3 and rd.get("image_size") == 300,
              f"base_change: raw image remapped without reading the file ({rd})")
        check(emu.call("io_read", {"port": 0xF9})["value"] == raw[3], "base_change: reading continues on F9")
        before = emu.call("media_state")["romdisk"]
        emu.call("settings_set", {"key": "ROMDISK/base", "value": "F8"})
        check(emu.call("media_state")["romdisk"] == before, "base_change: the same base has no side effect")
    finally:
        emu.close()


def base_ini_states(tmp):
    """Běh 13 (oprava A1 a A2): stejná báze do INI, změna báze mimo CONNECTED.

    A1: INI 0F8h, snapshot s 0A8h, ``settings_set`` 0A8h uspěje a INI zapsané
    po ukončení má 0A8h. A2: MZF se zavaděčem odpojený, zdroj pryč -> změna
    na 0A8h uspěje; po vrácení zdroje připojení sestaví obraz pro 0A9h.
    """
    cfg = tmp / "baseini"
    cfg.mkdir()
    raw = bytes(((i * 29) + 1) & 0xFF for i in range(200))
    rawp = cfg / "a1.bin"
    rawp.write_bytes(raw)
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                   f"[ROMDISK]\nstate = CONNECTED\nfilepath = {rawp.as_posix()}\nbase = F8\n", encoding="utf-8")
    snap = cfg / "a8.mzs"
    emu = _start(cfg, ini, save=True)
    try:
        check(emu.call("settings_set", {"key": "ROMDISK/base", "value": "A8"}).get("new_value") == "A8",
              "base_ini: base A8")
        emu.call("snapshot_save", {"path": str(snap), "description": "romdisk A8"})
        emu.call("settings_set", {"key": "ROMDISK/base", "value": "F8"})
        emu.call("snapshot_load", {"path": str(snap)})
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("base") == "A8", f"base_ini: the snapshot set A8 ({rd})")
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/base", "value": "A8"})
        check(r.get("success") is True, f"base_ini: the same base A8 accepted ({r})")
        check(emu.call("media_state")["romdisk"] == rd, "base_ini: image and pointer unchanged")
    finally:
        emu.close()
    base = _ini_read(ini).get("ROMDISK", "base", fallback=None)
    check(base == "A8", f"base_ini: the INI saved at exit has base A8 ({base})")

    mzf, _ = _make_header_code_mzf(cfg / "prog.mzf", 0x1000, 0x2000)
    away = cfg / "prog.away"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[FDC]\nconnected = 0\n"
                   f"[ROMDISK]\nstate = CONNECTED\nfilepath = {mzf.as_posix()}\nbase = F8\nmzf_loader = 1\n",
                   encoding="utf-8")
    emu = _start(cfg, ini, save=True)
    try:
        rd = emu.call("media_state")["romdisk"]
        check((rd.get("mzf") or {}).get("loader") is True and rd.get("base") == "F8",
              f"base_states: MZF with our loader on F8 ({rd})")
        size = rd.get("image_size")
        emu.call("settings_set", {"key": "ROMDISK/state", "value": "DISCONNECTED"})
        mzf.rename(away)
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/base", "value": "A8"})
        check(r.get("success") is True, f"base_states: A8 while disconnected without the source accepted ({r})")
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("base") == "A8" and rd.get("state") == "DISCONNECTED", f"base_states: base A8 ({rd})")
        away.rename(mzf)
        r = _call_raw(emu, "settings_set", {"key": "ROMDISK/state", "value": "CONNECTED"})
        check(r.get("success") is True, f"base_states: connected again ({r})")
        rd = emu.call("media_state")["romdisk"]
        check(rd.get("base") == "A8" and rd.get("image_size") == size and (rd.get("mzf") or {}).get("loader") is True,
              f"base_states: image with our loader rebuilt for A8 ({rd})")
        emu.call("io_read", {"port": 0xA8})
        img = bytes(emu.call("io_read", {"port": 0xA9})["value"] for _ in range(9 + 73))
        check(img[0] == 0xA5 and img[9 + 2] == 0xA9 and img[9 + 72] == 0xA9,
              f"base_states: the loader reads A9h ({img[11]:02X}h, {img[81]:02X}h)")
    finally:
        emu.close()
    base = _ini_read(ini).get("ROMDISK", "base", fallback=None)
    check(base == "A8", f"base_states: the INI saved at exit has base A8 ({base})")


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
            ini_connected_nofile(tmp)
            mcp_connected_nofile(tmp)
            mzf_boot(tmp)
            fdc_first(tmp)
            mzf_loader(tmp)
            base_change(tmp)
            base_ini_states(tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
