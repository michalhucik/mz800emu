#!/usr/bin/env python3
"""Zavedení manažeru karty Unicard (uc3-0.37) po resetu přes zavaděč SROM a přes Quick Disk.

Firmware 0.37 podává na portech F8h/F9h "ROM disk" se zavaděčem (``SROM_code``,
unicard-mk3b ``2feaff1`` emu_RAMDISC.c). IPL ROM MZ-800 ho po resetu bez klávesy
přečte jako RAM disk (``IPLRD``: ``@???RD``, ``@RDLOAD``), spustí na 1200h a kód
zavede MZF podle ``/unicard/mzfloader.cfg``. Karta k tomu potřebuje obraz RAM
disku (v emulátoru RAM disk MZ-1R18, výchozí připojený) a řadič FDC karty při
prázdné mechanice A nehlásí disketu (``emu_FDC.c`` 1335-1358).

Emulátor to dělá jen s ROM diskem ve stavu Unicard (plán R1; dřív volba
``[UNICARD] boot_srom = 1``, E18, výchozí 0: karta zavaděč SROM nepodává
a manažer se zavádí z Quick Disku jako u ostatních firmwarů, RESET + Q)
a disketu před IPL skrývá jen s volbou ``[UNICARD] fdc_hide_empty``. Běhy
1 až 6 používají starší INI s ``boot_srom``, které se při startu převede na
ROM Disk Unicard a ``fdc_hide_empty = 1`` (chování jako dřív). Běhy přes MCP
pipe (vlastní INI, ``--no-save-ini``, dočasný kořen SD):

  1. ``boot_srom = 1``, MZ-1R18 a FDC0 připojené, mechanika prázdná:
     reset bez klávesy -> zastavení na 1200h s kódem ``SROM_code`` v paměti,
     pak na adrese spuštění manažeru 3000h s tělem ``mgr800.mzf`` v paměti;
  2. bez ``/unicard/mzfloader.cfg``: zavaděč se spustí (1200h), OPEN selže a kód
     skočí do monitoru (``JP 0E804h``), manažer se nezavede;
  3. bez MZ-1R18 (karta bez obrazu RAM disku): karta F8h nemá, IPL zavaděč
     nenajde, na 1200h nedojde;
  4. výchozí ``boot_srom = 0`` (MZ-1R18 připojený): reset bez klávesy na 1200h
     nedojde, manažer se nezavede (IPL skončí v menu);
  5. výchozí 0, RESET + Q: IPL zavede z Quick Disku zavaděč karty
     ``mzfloader.mzq`` (``SROM_code`` na 1200h) a ten manažer na 3000h;
  6. ``boot_srom = 1`` bez MZ-1R18 s Quick Diskem přepnutým na zavaděč karty
     (``periph_attach qd unicard``): IPL zavede manažer z Quick Disku;
  7. MCP ``settings_set`` / ``settings_get`` klíče ``UNICARD/boot_srom``
     (alias stavu ROM Disk Unicard) a ``UNICARD/fdc_hide_empty``: výchozí
     false, true platí až resetem MZ (pak IPL spustí zavaděč na 1200h);
     jen s aliasem bez ``fdc_hide_empty`` IPL najde FDC0 a zavaděč nespustí;
     neplatná hodnota a změna za záznamu vstupů se odmítnou.

Na kódu před E6 (zavádění jen přes Quick Disk a RESET + Q) selže běh 1. Na
kódu před E18 (``95efb2c1a``) selže běh 4 (karta zavaděč SROM podávala vždy)
a běh 5 (0.37 zavaděč pro Quick Disk neměla).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_unicard_net_rules import _call_raw  # noqa: E402

#: Začátek ``SROM_code``: hlavička pro @RDLOAD a první instrukce (DI, XOR A, OUT (50h),A).
SROM_HEAD = bytes.fromhex("a5 00 00 12 00 12 32 02 0c f3 af d3 50")
#: Kód ``SROM_code`` je zaveden na MGBASE 1200h (bez 9 bajtů hlavičky).
SROM_ENTRY = 0x1200
#: ``]PRMPT`` monitoru, kam kód skočí při chybě.
MONITOR_PROMPT = 0xE804
#: Snímků na zastavení na breakpointu.
FRAMES = 300
#: Vstup do menu IPL (`]IPL`, báze rom-deep/04-boot-sequence.md, krok 16): smaže obrazovku,
#: vypíše menu a čeká na klávesu. (`IPLKEY` 0E909h nejde: projde se i před pokusem o disketu.)
IPL_MENU = 0xEA34
#: Snímků na vypsání menu po vstupu do `]IPL`.
IPL_MENU_FRAMES = 30


def _ini(tmp, name, ramdisk=True, boot_srom=1):
    """INI s připojenou kartou uc3-0.37 nad vlastním kořenem SD (volba zavaděče SROM)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    text = ("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
            f"connected = 1\nfirmware = uc3-0.37\nsd_root = {tmp / ('sd-' + name)}\n"
            f"runtime_check_on_connect = 0\nboot_srom = {boot_srom}\n")
    if not ramdisk:
        text += "[RAMDISK]\nmr1r18_pluged = 0\n"
    ini.write_text(text, encoding="utf-8")
    return cfg, ini


def _mem(emu, addr, n):
    """Obsah paměti CPU."""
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


def _mgr(tmp, name):
    """Adresa zavedení, spuštění a začátek těla ``mgr800.mzf`` z kořene SD běhu."""
    mgr = (tmp / f"sd-{name}" / "unicard" / "mgr800.mzf").read_bytes()
    return mgr[0x14] | (mgr[0x15] << 8), mgr[0x16] | (mgr[0x17] << 8), mgr[128:128 + 512]


def boot_default(exe, tmp):
    """Běh 1: s volbou boot_srom se manažer po resetu zavede přes SROM."""
    cfg, ini = _ini(tmp, "default")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        mgr = (tmp / "sd-default" / "unicard" / "mgr800.mzf").read_bytes()
        load = mgr[0x14] | (mgr[0x15] << 8)
        exe_addr = mgr[0x16] | (mgr[0x17] << 8)
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc == SROM_ENTRY, f"default: IPL started the card loader at 1200h (PC {pc:04X}h)")
        check(_mem(emu, SROM_ENTRY, 4) == SROM_HEAD[9:13], "default: SROM_code in memory at 1200h")
        pc = _run_to(emu, exe_addr)
        check(pc == exe_addr, f"default: the loader started the manager at {exe_addr:04X}h (PC {pc:04X}h)")
        body = mgr[128:128 + 512]
        check(_mem(emu, load, len(body)) == body, "default: mgr800.mzf body in memory")
    finally:
        emu.close()


def boot_no_cfg(exe, tmp):
    """Běh 2: bez mzfloader.cfg skončí zavaděč v monitoru."""
    cfg, ini = _ini(tmp, "nocfg")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        (tmp / "sd-nocfg" / "unicard" / "mzfloader.cfg").unlink()
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc == SROM_ENTRY, f"no cfg: IPL started the card loader at 1200h (PC {pc:04X}h)")
        pc = _run_to(emu, MONITOR_PROMPT)
        check(pc == MONITOR_PROMPT, f"no cfg: the loader jumped to the monitor 0E804h (PC {pc:04X}h)")
    finally:
        emu.close()


def boot_no_ramdisk(exe, tmp):
    """Běh 3: bez MZ-1R18 karta F8h nemá a IPL zavaděč nenajde."""
    cfg, ini = _ini(tmp, "noramdisk", ramdisk=False)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc != SROM_ENTRY, f"no RAM disk: IPL did not find the card loader on 0F8h (PC {pc:04X}h)")
    finally:
        emu.close()


def boot_off(exe, tmp):
    """Běh 4: výchozí boot_srom = 0, reset bez klávesy manažer nezavede."""
    cfg, ini = _ini(tmp, "off", boot_srom=0)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        _load, exe_addr, _body = _mgr(tmp, "off")
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc != SROM_ENTRY, f"off: no card loader at 1200h after a reset without a key (PC {pc:04X}h)")
        pc = _run_to(emu, exe_addr)
        check(pc != exe_addr, f"off: the manager did not start (PC {pc:04X}h)")
    finally:
        emu.close()


def _boot_qd(emu, tmp, name):
    """Reset, klávesa Q a zavedení přes zavaděč karty na Quick Disku až po manažer."""
    load, exe_addr, body = _mgr(tmp, name)
    emu.call("reset")
    # Bez zavádění kartou karta řadič FDC neskrývá (jako uc1): IPL nejdřív
    # zkusí disketu ("Make ready FD") a menu ukáže až potom. Klávesa Q až
    # v menu (vstup ]IPL a vypsání menu, rom-deep/04-boot-sequence.md).
    pc = _run_to(emu, IPL_MENU)
    check(pc == IPL_MENU, f"{name}: the IPL shows its menu (PC {pc:04X}h)")
    emu.call("run", {"frames": IPL_MENU_FRAMES}, timeout=60)
    emu.call("input_send_keys", {"text": '["Q"]', "encoding": "key_names", "frame_per_key": 10}, timeout=60)
    pc = _run_to(emu, SROM_ENTRY)
    check(pc == SROM_ENTRY, f"{name}: the Quick Disk loader started at 1200h (PC {pc:04X}h)")
    check(_mem(emu, SROM_ENTRY, 4) == SROM_HEAD[9:13], f"{name}: SROM_code from mzfloader.mzq in memory at 1200h")
    pc = _run_to(emu, exe_addr)
    check(pc == exe_addr, f"{name}: the loader started the manager at {exe_addr:04X}h (PC {pc:04X}h)")
    check(_mem(emu, load, len(body)) == body, f"{name}: mgr800.mzf body in memory")


def boot_off_qd(exe, tmp):
    """Běh 5: výchozí boot_srom = 0, RESET + Q zavede manažer z Quick Disku."""
    cfg, ini = _ini(tmp, "offq", boot_srom=0)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        qd = emu.call("get_periph_qd")
        check(qd.get("type") == "unicard", f"offq: the Quick Disk is the card loader ({qd.get('type')})")
        _boot_qd(emu, tmp, "offq")
    finally:
        emu.close()


def boot_srom_qd(exe, tmp):
    """Běh 6: boot_srom = 1 bez MZ-1R18, Quick Disk přepnutý na zavaděč karty."""
    cfg, ini = _ini(tmp, "sromqd", ramdisk=False)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        r = emu.call("periph_attach", {"kind": "qd", "options": {"type": "unicard"}})
        check(r.get("type") == "unicard", f"sromqd: periph_attach qd unicard ({r})")
        load, exe_addr, body = _mgr(tmp, "sromqd")
        emu.call("reset")
        pc = _run_to(emu, exe_addr)
        check(pc == exe_addr, f"sromqd: IPL booted the manager from the Quick Disk at {exe_addr:04X}h (PC {pc:04X}h)")
        check(_mem(emu, load, len(body)) == body, "sromqd: mgr800.mzf body in memory")
    finally:
        emu.close()


def boot_settings(exe, tmp):
    """Běh 7: volba přes MCP settings_set, platnost od resetu, odmítnutí."""
    cfg, ini = _ini(tmp, "settings", boot_srom=0)
    emu = PipeEmu(exe, cfg, ini)
    key = "UNICARD/boot_srom"
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        check(emu.call("settings_get", {"key": key}).get("value") == "false", "settings: default false")
        emu.call("settings_set", {"key": key, "value": "true"})
        check(emu.call("settings_get", {"key": key}).get("value") == "true", "settings: set to true")
        check(emu.call("settings_get", {"key": "ROMDISK/state"}).get("value") == "UNICARD",
              "settings: the alias sets ROMDISK/state = UNICARD")
        resp = _call_raw(emu, "settings_set", {"key": key, "value": "maybe"})
        check(not resp.get("success"), f"settings: an invalid value is refused ({resp.get('error')})")
        # bez fdc_hide_empty IPL najde FDC0 (prázdná mechanika) a zavaděč karty nespustí
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc != SROM_ENTRY, f"settings: without fdc_hide_empty the IPL tries the floppy (PC {pc:04X}h)")
        check(emu.call("settings_get", {"key": "UNICARD/fdc_hide_empty"}).get("value") == "false",
              "settings: fdc_hide_empty default false")
        emu.call("settings_set", {"key": "UNICARD/fdc_hide_empty", "value": "true"})
        emu.call("reset")
        pc = _run_to(emu, SROM_ENTRY)
        check(pc == SROM_ENTRY, f"settings: after the reset IPL started the card loader at 1200h (PC {pc:04X}h)")
        rec = tmp / "settings.mzr"
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10})
        check(st.get("mode") == "recording", "settings: recording started")
        resp = _call_raw(emu, "settings_set", {"key": key, "value": "false"})
        check(not resp.get("success"), f"settings: refused while recording ({resp.get('error')})")
        emu.call("replay_record_stop")
        check(emu.call("settings_get", {"key": key}).get("value") == "true", "settings: the value stayed true")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-srom-") as td:
            tmp = Path(td)
            boot_default(exe, tmp)
            boot_no_cfg(exe, tmp)
            boot_no_ramdisk(exe, tmp)
            boot_off(exe, tmp)
            boot_off_qd(exe, tmp)
            boot_srom_qd(exe, tmp)
            boot_settings(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
