#!/usr/bin/env python3
"""E2E test: karta GIDE přes MCP na jedné platformě (argument = jméno binárky).

Program v emulovaném počítači (gide_programs.py) pracuje s kartou přes porty,
test ji připojuje, nastavuje a pozoruje nástroji MCP:

  1  připojení a odpojení (``periph_attach`` / ``periph_detach``),
  2  základny: program přečte stav disku na každé povolené, ``get_bus_map``
     hlásí u portů základna + 4 až + 15 právě jednoho vlastníka (hlídá
     souběh s deskou i se zařízeními devbus),
  3  sektor přes INIR a OTIR, adresace LBA i CHS, zápis v souboru obrazu,
  4  hodiny: HOLD, BUSY, číslice od registru 11 k registru 0,
  5  nebuzené bity: horní půlbajt hodin a offset 4; na MZ-700 i s
     ``DEVBUS/bus_idle = const`` a s připojeným zařízením devbus,
  6  čtení debuggeru mezi dvěma bajty slova nic nezmění,
  7  ``settings_set GIDE/*`` má okamžitý účinek, neplatná hodnota žádný,
  8  média ``gide0`` a ``gide1``: cesta, ochrana, obsah v požadavku,
     odpojená karta, vysunutí,
  9  tentýž soubor v kartě a v disketové mechanice: zapisuje jen první.

Navíc seznamy povolených hodnot v ``mcp-server/mcp_server.py``.

Emulátor běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``), obrazy jsou v dočasném adresáři; zabíjí se jen vlastní
PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = binárka není
(ctest kód 77 nemapuje a ohlásí selhání: bez binárky test nic neověřil).
"""

import ast
import base64
import sys
import tempfile
import time
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from gide_programs import (  # noqa: E402
    CHS0, CMD_READ, IMG_SECTORS, LBA0, LBA1, RBUF, ST_DRQ, ST_ERROR, ST_READY, WBUF,
    image_bytes, image_sector, make_image, mem_read, mem_write, prog_split, put, read_ports, read_sector,
    refused, run_prog, run_rest, sector, setting, slot, write_sector)
from test_cli_cmt import _find_exe  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402


def make_shared_dsk(path):
    """Soubor, který je obraz diskety (80 stop po 26 sektorech 256 B) i disku GIDE (násobek 512 B)."""
    tracks, sectors = 80, 26
    tsize = 256 + sectors * 256
    info = bytearray(256)
    info[0:34] = b"EXTENDED CPC DSK File\r\nDisk-Info\r\n"
    info[0x30], info[0x31] = tracks, 1
    info[0x34:0x34 + tracks] = bytes([tsize // 256]) * tracks
    out = bytearray(info)
    for t in range(tracks):
        ti = bytearray(256)
        ti[0:12] = b"Track-Info\r\n"
        ti[0x10], ti[0x14], ti[0x15], ti[0x16], ti[0x17] = t, 1, sectors, 0x4E, 0xE5
        for s in range(sectors):
            ti[0x18 + s * 8:0x20 + s * 8] = bytes([t, 0, s + 1, 1, 0, 0, 0, 1])
        out += ti + bytes([0xE5]) * (sectors * 256)
    path.write_bytes(bytes(out) + bytes(256))   # výplň na násobek 512 B
    return path


# ---- Programy hodin ---------------------------------------------------------

def prog_rtc_read(base):
    """Přečte 12 číslic hodin od registru 11 k registru 0 do 4000h.

    3000 F3        DI
    3001 21 00 40  LD HL,4000h
    3004 01 x5 0C  LD BC,0Cx5h       ; registr hodin je v A11 až A8
    3007 05        DEC B
    3008 ED 78     IN A,(C)
    300A 77        LD (HL),A
    300B 23        INC HL
    300C 78        LD A,B
    300D B7        OR A
    300E 20 F7     JR NZ,3007h
    3010 18 FE     JR $
    """
    return bytes([0xF3, 0x21, 0x00, 0x40, 0x01, base + 5, 0x0C, 0x05, 0xED, 0x78, 0x77, 0x23, 0x78, 0xB7, 0x20, 0xF7,
                  0x18, 0xFE])


def prog_rtc_set(base):
    """Zastaví hodiny (HOLD), zapíše 12 číslic z 5000h, přečte je do 4000h a hodiny pustí.

    Registr D s HOLD = 1 je na 4020h, po uvolnění HOLD na 4021h.

    3000 F3        DI
    3001 01 x5 0D  LD BC,0Dx5h
    3004 3E 01     LD A,1
    3006 ED 79     OUT (C),A         ; HOLD = 1
    3008 ED 78     IN A,(C)
    300A 32 20 40  LD (4020h),A
    300D 21 00 50  LD HL,5000h
    3010 06 0C     LD B,0Ch
    3012 05        DEC B
    3013 7E        LD A,(HL)
    3014 23        INC HL
    3015 ED 79     OUT (C),A
    3017 78        LD A,B
    3018 B7        OR A
    3019 20 F7     JR NZ,3012h
    301B 21 00 40  LD HL,4000h
    301E 06 0C     LD B,0Ch
    3020 05        DEC B
    3021 ED 78     IN A,(C)
    3023 77        LD (HL),A
    3024 23        INC HL
    3025 78        LD A,B
    3026 B7        OR A
    3027 20 F7     JR NZ,3020h
    3029 01 x5 0D  LD BC,0Dx5h
    302C AF        XOR A
    302D ED 79     OUT (C),A         ; HOLD = 0
    302F ED 78     IN A,(C)
    3031 32 21 40  LD (4021h),A
    3034 18 FE     JR $
    """
    return bytes([0xF3, 0x01, base + 5, 0x0D, 0x3E, 0x01, 0xED, 0x79, 0xED, 0x78, 0x32, 0x20, 0x40,
                  0x21, 0x00, 0x50, 0x06, 0x0C, 0x05, 0x7E, 0x23, 0xED, 0x79, 0x78, 0xB7, 0x20, 0xF7,
                  0x21, 0x00, 0x40, 0x06, 0x0C, 0x05, 0xED, 0x78, 0x77, 0x23, 0x78, 0xB7, 0x20, 0xF7,
                  0x01, base + 5, 0x0D, 0xAF, 0xED, 0x79, 0xED, 0x78, 0x32, 0x21, 0x40, 0x18, 0xFE])


def prog_ghost(base):
    """Zapíše 5 do registru 11 hodin, přečte ho zpět (4000h) a přečte offset 4 (4001h).

    F3        DI
    01 x5 0D  LD BC,0Dx5h
    3E 01     LD A,1
    ED 79     OUT (C),A         ; HOLD = 1
    06 0B     LD B,0Bh
    3E 05     LD A,5
    ED 79     OUT (C),A
    ED 78     IN A,(C)
    32 00 40  LD (4000h),A
    DB x4     IN A,(x+4)
    32 01 40  LD (4001h),A
    18 FE     JR $
    """
    return bytes([0xF3, 0x01, base + 5, 0x0D, 0x3E, 0x01, 0xED, 0x79, 0x06, 0x0B, 0x3E, 0x05, 0xED, 0x79,
                  0xED, 0x78, 0x32, 0x00, 0x40, 0xDB, base + 4, 0x32, 0x01, 0x40, 0x18, 0xFE])


# ---- Testy ------------------------------------------------------------------

def fresh(emu, base="0x80", gide0=None):
    """Výchozí stav testu: karta se základnou ``base``, prázdné disky kromě ``gide0``, bez ochrany."""
    emu.call("pause")
    emu.call("periph_detach", {"kind": "gide"})
    for u in (0, 1):
        emu.call("media_eject", {"slot": f"gide{u}"})
        put(emu, f"hdd{u}_readonly", "0")
    put(emu, "base", base)
    emu.call("periph_attach", {"kind": "gide"})
    if gide0:
        emu.call("media_insert", {"slot": "gide0", "path": str(gide0)})


def t1_connect(emu, d):
    """Připojení a odpojení karty."""
    img = make_image(d / "connect.img", 1)
    check(read_ports(emu, 0x8F)[0] == 0x8F, "1 card not connected: IN 8Fh is the bus ghost")
    check(setting(emu, "connected") == ("false", "false"), f"1 disconnected by default ({setting(emu, 'connected')})")
    r = emu.call("periph_attach", {"kind": "gide"})
    check(r.get("kind") == "gide" and r.get("changed") is True and r.get("type") == "gide"
          and r.get("requires_restart") is False, f"1 periph_attach gide ({r})")
    emu.call("media_insert", {"slot": "gide0", "path": str(img)})
    check(read_ports(emu, 0x8F)[0] == ST_READY, "1 attached: IN 8Fh reads the drive status 50h")
    check(setting(emu, "connected")[1] == "true", "1 settings_get GIDE/connected agrees")
    check(emu.call("periph_attach", {"kind": "gide"}).get("changed") is False, "1 attaching again changes nothing")
    r = emu.call("periph_detach", {"kind": "gide"})
    check(r.get("changed") is True, "1 periph_detach gide")
    check(read_ports(emu, 0x8F)[0] == 0x8F, "1 detached: IN 8Fh is the bus ghost again")
    check(setting(emu, "connected")[1] == "false", "1 settings_get GIDE/connected after detach")
    caps = emu.call("get_platform_info")["capabilities"]
    check(caps.get("hwext_gide") is True, f"1 get_platform_info knows the card ({caps})")


def t2_bases(emu, d, platform):
    """Povolené základny a vlastníci portů."""
    img = make_image(d / "bases.img", 2)
    fresh(emu, gide0=img)
    bases = [0x10, 0x20, 0x30, 0x40, 0x80, 0x90, 0xB0] + ([0xA0] if platform == "mz700" else [])
    for base in bases:
        put(emu, "base", f"{base:X}h")
        check(setting(emu, "base")[1] == f"0x{base:02X}", f"2 base {base:02X}h set ({setting(emu, 'base')})")
        got = read_ports(emu, base + 15)[0]
        check(got == ST_READY, f"2 base {base:02X}h: the program reads the status ({got:02X}h)")
        ports = {p["port"]: [o["id"] for o in p["owners"]] for p in emu.call("get_bus_map")["ports"]}
        check(all(ports[base + o] == ["gide"] for o in range(4, 16)) and not any(ports[base + o] for o in range(4)),
              f"2 base {base:02X}h: the card is the only owner of offsets 4 to 15")
        total = sum(ids.count("gide") for ids in ports.values())
        check(total == 12, f"2 base {base:02X}h: no port is left behind ({total})")
    for bad in (["A0"] if platform != "mz700" else []) + ["C0", "85"]:
        refused(emu, "settings_set", {"key": "GIDE/base", "value": bad}, f"2 base {bad}h")


def t3_transfer(emu, d):
    """Přenos sektoru přes INIR a OTIR."""
    img = make_image(d / "sectors.img", 3)
    fresh(emu, gide0=img)
    data, st, _ = read_sector(emu, 0x80, LBA0, 0)
    check(data == sector(3, 0) and st == ST_READY, f"3 INIR reads LBA 0 (status {st:02X}h)")
    data, st, _ = read_sector(emu, 0x80, CHS0, 1)
    check(data == sector(3, 0) and st == ST_READY, "3 CHS 0/0/1 is the same sector")
    data, st, _ = read_sector(emu, 0x80, CHS0 | 2, 3)
    check(data == sector(3, 128) and st == ST_READY, "3 CHS 0/2/3 is LBA 128")
    new = sector(0x99, 5)
    st, err = write_sector(emu, 0x80, LBA0, 5, new)
    check((st, err) == (ST_READY, 0), f"3 OTIR writes sector 5 (status {st:02X}h, error {err:02X}h)")
    check(image_sector(img, 5) == new, "3 sector 5 is in the image file")
    check(image_sector(img, 4) == sector(3, 4) and image_sector(img, 6) == sector(3, 6)
          and img.stat().st_size == IMG_SECTORS * 512, "3 the neighbours and the size are unchanged")


def t4_rtc(emu):
    """Hodiny: čas hostitele, HOLD, BUSY, nastavení a přečtení číslic."""
    fresh(emu)
    run_prog(emu, prog_rtc_read(0x80))
    digits = [b & 0x0F for b in mem_read(emu, RBUF, 12)]
    yy, mo, dd, hh, mi, ss = (digits[i] * 10 + digits[i + 1] for i in range(0, 12, 2))
    diff = abs((datetime(2000 + yy, mo, dd, hh, mi, ss) - datetime.now()).total_seconds())
    check(diff < 60, f"4 the clock starts with the host time ({digits}, {diff:.0f} s away)")
    # Po číslicích od desítek roku k sekundám: 2031-10-29 23:45:58.
    want = [3, 1, 1, 0, 2, 9, 2, 3, 4, 5, 5, 8]
    mem_write(emu, WBUF, want)
    run_prog(emu, prog_rtc_set(0x80))
    got = [b & 0x0F for b in mem_read(emu, RBUF, 12)]
    check(got == want, f"4 digits written under HOLD read back ({got})")
    hold, free = mem_read(emu, RBUF + 0x20, 2)
    check(hold & 0x0F == 0x01, f"4 HOLD = 1: BUSY is 0 ({hold:02X}h)")
    check(free & 0x0F == 0x02, f"4 HOLD = 0: BUSY is 1 ({free:02X}h)")


def t5_ghost(emu, d, platform):
    """Nebuzené bity; na MZ-700 i model nebuzené sběrnice a zařízení devbus."""
    img = make_image(d / "ghost.img", 5)
    fresh(emu, gide0=img)
    run_prog(emu, prog_ghost(0x80))
    got = mem_read(emu, RBUF, 2)
    check(got[0] == 0x75, f"5 RTC register: bits 4-7 keep the last byte on the bus ({got[0]:02X}h)")
    check(got[1] == 0x84, f"5 offset 4: the whole byte is the bus ghost ({got[1]:02X}h)")
    pk = [emu.call("bus_peek", {"port": p}) for p in (0x0B85, 0x84, 0x8F)]
    check([p["driven_mask"] for p in pk] == [0x0F, 0x00, 0xFF],
          f"5 bus_peek: driven bits of offsets 5, 4 and 15 ({[p['driven_mask'] for p in pk]})")
    if platform != "mz700":
        return
    emu.call("settings_set", {"key": "DEVBUS/bus_idle_value", "value": "0xff"})
    emu.call("settings_set", {"key": "DEVBUS/bus_idle", "value": "const"})
    run_prog(emu, prog_ghost(0x80))
    got = mem_read(emu, RBUF, 2)
    check(got == b"\xF5\xFF", f"5 bus_idle const 0FFh fills the undriven bits ({got.hex()})")
    peek = emu.call("bus_peek", {"port": 0x0B85})["value"]
    check(peek == 0xF5, f"5 bus_peek shows the same RTC byte ({peek:02X}h)")
    # Připojené zařízení devbus s porty 70h-73h: karta i zařízení odpovídají.
    emu.call("periph_attach", {"kind": "kp80"})
    put(emu, "base", "90")
    data, st, _ = read_sector(emu, 0x90, LBA0, 1)
    check(data == sector(5, 1) and st == ST_READY, "5 with a devbus device attached the card works on 90h")
    run_prog(emu, prog_ghost(0x90))
    got = mem_read(emu, RBUF, 2)
    check(got == b"\xF5\xFF", f"5 undriven bits with the devbus device ({got.hex()})")
    owners = {p["port"]: [o["id"] for o in p["owners"] if o["connected"]] for p in emu.call("get_bus_map")["ports"]}
    check(owners[0x70] == ["kp80"] and owners[0x98] == ["gide"], "5 get_bus_map: both devices own their ports")
    emu.call("periph_detach", {"kind": "kp80"})
    emu.call("settings_set", {"key": "DEVBUS/bus_idle", "value": "latch"})
    run_prog(emu, prog_ghost(0x90))
    got = mem_read(emu, RBUF, 2)
    check(got == b"\x75\x94", f"5 back to the latch model ({got.hex()})")


def t6_peek(emu, d):
    """Čtení debuggeru mezi dvěma bajty slova."""
    img = make_image(d / "peek.img", 6)
    fresh(emu, gide0=img)
    want = sector(6, 2)
    run_prog(emu, prog_split(0x80, 2, CMD_READ, 1))
    check(mem_read(emu, RBUF, 2) == bytes([want[0], 0xC7]), "6 the program read one byte of the sector")
    before = emu.call("machine_hash", {})["sha256"]
    time.sleep(1.2)   # hodiny hostitele se posunou: čtení číslic nesmí uložit nový čas
    pk = emu.call("bus_peek", {"port": 0x88})
    check(pk["value"] == want[1] and pk["driven_mask"] == 0xFF and pk["source"] == "board",
          f"6 bus_peek shows the second byte ({pk})")
    ev = emu.call("watch_eval", {"expr": "port[0x88]"})
    check(int(ev["value_int"]) == want[1], f"6 expression port[0x88] shows the second byte ({ev['value_int']})")
    ev = emu.call("watch_eval", {"expr": "port[0x8F]"})
    check(int(ev["value_int"]) == ST_DRQ, f"6 expression port[0x8F] shows DRQ ({ev['value_int']})")
    for reg in range(16):
        emu.call("bus_peek", {"port": (reg << 8) | 0x85})
        emu.call("watch_eval", {"expr": f"port[0x{(reg << 8) | 0x85:04X}]"})
    for p in range(0x80, 0x90):
        emu.call("bus_peek", {"port": p})
        emu.call("watch_eval", {"expr": f"port[0x{p:02X}]"})
    emu.call("get_bus_map")
    check(emu.call("machine_hash", {})["sha256"] == before, "6 the machine state is unchanged")
    st, alt = run_rest(emu)
    check(mem_read(emu, RBUF, 512) == want, "6 the program reads the rest of the sector from the second byte on")
    check((st, alt) == (ST_READY, ST_READY), f"6 the transfer ended with the last byte ({st:02X}h)")


def t7_settings(emu, d):
    """Klíče GIDE/* v settings_set mají okamžitý účinek."""
    a, b = make_image(d / "set_a.img", 0x10), make_image(d / "set_b.img", 0x60)
    fresh(emu, gide0=a)
    r = put(emu, "connected", "false")
    check(r.get("previous_value") == "true", f"7 previous_value of GIDE/connected ({r})")
    check(read_ports(emu, 0x8F)[0] == 0x8F and not slot(emu, "gide0")["inserted"],
          "7 GIDE/connected = false: the port is free and the image closed")
    put(emu, "connected", "true")
    check(read_ports(emu, 0x8F)[0] == ST_READY and slot(emu, "gide0")["inserted"],
          "7 GIDE/connected = true: the status reads 50h and the image is open")
    check(setting(emu, "connected") == ("true", "true"), "7 value and live of GIDE/connected agree")
    for text in ("90", "0x90", "90h"):
        put(emu, "base", "80")
        put(emu, "base", text)
        got = read_ports(emu, 0x9F, 0x8F)
        check(got == bytes([ST_READY, 0x8F]), f"7 GIDE/base = {text}: the card moved to 90h ({got.hex()})")
    check(setting(emu, "base") == ("0x90", "0x90"), f"7 settings_get GIDE/base is hexadecimal ({setting(emu, 'base')})")
    check(put(emu, "base", "0x90").get("previous_value") == "0x90", "7 previous_value of GIDE/base")
    for bad in ("C0", "85", "190", "9", "", "90x", "-90", "base"):
        refused(emu, "settings_set", {"key": "GIDE/base", "value": bad}, f"7 GIDE/base = '{bad}'", "10h")
    check(read_ports(emu, 0x9F)[0] == ST_READY and setting(emu, "base") == ("0x90", "0x90"),
          "7 the base is unchanged after the errors")
    refused(emu, "settings_set", {"key": "GIDE/connected", "value": "maybe"}, "7 GIDE/connected = maybe")

    put(emu, "hdd0_filepath", str(b))
    check(read_sector(emu, 0x90, LBA0, 2)[0] == sector(0x60, 2), "7 GIDE/hdd0_filepath: the program reads the new disk")
    small = d / "small.img"
    small.write_bytes(bytes(512))
    refused(emu, "settings_set", {"key": "GIDE/hdd0_filepath", "value": str(small)}, "7 an image that is too small",
            "size")
    check(setting(emu, "hdd0_filepath") == (str(b), str(b)) and read_sector(emu, 0x90, LBA0, 2)[0] == sector(0x60, 2),
          "7 the previous disk stays after the error")
    put(emu, "hdd0_readonly", "1")
    s = slot(emu, "gide0")
    check(s["inserted"] and s["ro"] is True and s["ro_requested"] is True, f"7 GIDE/hdd0_readonly = 1 ({s})")
    st, err = write_sector(emu, 0x90, LBA0, 3, b"\xAA" * 512)
    check((st, err) == (ST_ERROR, 0x04) and image_sector(b, 3) == sector(0x60, 3),
          f"7 a write to the read-only disk fails (status {st:02X}h, error {err:02X}h)")
    put(emu, "hdd0_readonly", "0")
    st, err = write_sector(emu, 0x90, LBA0, 3, b"\xAA" * 512)
    check(st == ST_READY and image_sector(b, 3) == b"\xAA" * 512, "7 GIDE/hdd0_readonly = 0: the write goes through")
    put(emu, "hdd1_filepath", str(a))
    put(emu, "hdd1_readonly", "true")
    s1 = slot(emu, "gide1")
    check(s1["inserted"] and s1["ro"] is True and slot(emu, "gide0")["ro"] is False
          and read_sector(emu, 0x90, LBA1, 1)[0] == sector(0x10, 1), f"7 GIDE/hdd1_* set the slave only ({s1})")
    put(emu, "hdd0_filepath", "")
    s = slot(emu, "gide0")
    check(not s["inserted"] and s["path"] == "" and setting(emu, "hdd0_filepath") == ("", ""),
          "7 an empty GIDE/hdd0_filepath ejects the disk")


def t8_media(emu, d):
    """Média gide0 a gide1."""
    a, b = make_image(d / "med_a.img", 0x21), make_image(d / "med_b.img", 0x82)
    fresh(emu)
    r = emu.call("media_insert", {"slot": "gide0", "path": str(a), "ro": True})
    check(r.get("slot") == "gide0", f"8 media_insert gide0 ro true ({r})")
    s = slot(emu, "gide0")
    check(s["inserted"] and s["ro"] is True and s["ro_requested"] is True and Path(s["path"]) == a,
          f"8 media_state gide0 ({s})")
    check(setting(emu, "hdd0_readonly")[1] == "true" and setting(emu, "hdd0_filepath")[1] == str(a),
          "8 the insert is the user's setting")
    emu.call("media_insert", {"slot": "gide1", "path": str(b), "ro": False})
    s1 = slot(emu, "gide1")
    check(s1["inserted"] and s1["ro"] is False and s1["ro_requested"] is False and slot(emu, "gide0") == s,
          f"8 gide1 is independent of gide0 ({s1})")
    check(read_sector(emu, 0x80, LBA1, 4)[0] == sector(0x82, 4) and read_sector(emu, 0x80, LBA0, 4)[0] == sector(0x21, 4),
          "8 gide0 is the master, gide1 the slave")
    # Bez ro zůstane volba disku; soubor chráněný proti zápisu je ro i bez požadavku.
    emu.call("media_insert", {"slot": "gide0", "path": str(a)})
    check(slot(emu, "gide0")["ro"] is True, "8 insert without ro keeps the Read-only option")
    emu.call("media_insert", {"slot": "gide0", "path": str(a), "ro": False})
    check(slot(emu, "gide0")["ro"] is False and setting(emu, "hdd0_readonly")[1] == "false", "8 ro false clears it")
    a.chmod(0o444)
    try:
        emu.call("media_insert", {"slot": "gide0", "path": str(a)})
        s = slot(emu, "gide0")
        check(s["ro"] is True and s["ro_requested"] is False, f"8 a write-protected file: ro true, ro_requested false ({s})")
    finally:
        a.chmod(0o666)
    emu.call("media_insert", {"slot": "gide0", "path": str(a)})
    # Vadný obraz: důvod v chybě, dosavadní disk i volba zůstanou.
    odd = d / "odd.img"
    odd.write_bytes(bytes(IMG_SECTORS * 512 + 1))
    keep = slot(emu, "gide0")
    refused(emu, "media_insert", {"slot": "gide0", "path": str(odd), "ro": True},
            "8 a size that is not a multiple of 512", "512")
    refused(emu, "media_insert", {"slot": "gide0", "path": str(d / "missing.img")}, "8 a missing file", "open")
    refused(emu, "media_insert", {"slot": "gide0", "bytes_b64": base64.b64encode(bytes(1024)).decode()},
            "8 bytes that are no disk image", "size")
    check(slot(emu, "gide0") == keep and read_sector(emu, 0x80, LBA0, 7)[0] == sector(0x21, 7),
          "8 the previous disk and its option stay after the errors")
    # Obsah v požadavku: dočasný obraz, nastavení beze změny.
    raw = base64.b64encode(image_bytes(0x44)).decode()
    emu.call("media_insert", {"slot": "gide0", "bytes_b64": raw}, timeout=60)
    s = slot(emu, "gide0")
    tmp = Path(s["path"])
    check(s["inserted"] and s["ro"] is False and s["ro_requested"] is False and tmp.is_file() and tmp != a,
          f"8 bytes_b64 opens a temporary image ({s})")
    check(setting(emu, "hdd0_filepath")[1] == str(a), "8 bytes_b64 leaves the setting alone")
    check(read_sector(emu, 0x80, LBA0, 9)[0] == sector(0x44, 9), "8 the program reads the temporary image")
    st, _ = write_sector(emu, 0x80, LBA0, 9, b"\x3C" * 512)
    check(st == ST_READY and image_sector(tmp, 9) == b"\x3C" * 512 and image_sector(a, 9) == sector(0x21, 9),
          "8 a write goes to the temporary image only")
    emu.call("media_insert", {"slot": "gide0", "bytes_b64": raw, "ro": True}, timeout=60)
    s = slot(emu, "gide0")
    check(not tmp.exists(), "8 the replaced temporary image is deleted")
    check(s["ro"] is True and s["ro_requested"] is True and setting(emu, "hdd0_readonly")[1] == "false",
          f"8 bytes_b64 with ro true protects only this image ({s})")
    tmp = Path(s["path"])
    for unit in ("gide0", "gide1"):
        refused(emu, "media_insert", {"slot": unit, "path": str(tmp)}, f"8 the temporary image by its path into {unit}", "used")
    check(slot(emu, "gide0") == s and slot(emu, "gide1") == s1 and setting(emu, "hdd0_filepath")[1] == str(a),
          "8 the disks and the settings are unchanged after the refusal")
    emu.call("media_eject", {"slot": "gide0"})
    s = slot(emu, "gide0")
    check(not s["inserted"] and s["path"] == "" and s["ro"] is False and not tmp.exists(),
          f"8 eject closes and deletes the temporary image ({s})")
    check(slot(emu, "gide1") == s1, "8 gide1 is still inserted")
    # Odpojená karta: cesta se uloží a disk se otevře s připojením, obsah nejde.
    emu.call("periph_detach", {"kind": "gide"})
    emu.call("media_insert", {"slot": "gide0", "path": str(a)})
    s = slot(emu, "gide0")
    check(not s["inserted"] and Path(s["path"]) == a and s["ro"] is False, f"8 insert into a detached card keeps the path ({s})")
    refused(emu, "media_insert", {"slot": "gide0", "bytes_b64": raw}, "8 bytes_b64 into a detached card", "not connected")
    check(Path(slot(emu, "gide0")["path"]) == a, "8 the path stays after the refusal")
    emu.call("periph_attach", {"kind": "gide"})
    check(slot(emu, "gide0")["inserted"] and slot(emu, "gide1")["inserted"], "8 attaching opens both disks")
    emu.call("media_eject", {"slot": "gide1"})
    check(not slot(emu, "gide1")["inserted"] and slot(emu, "gide0")["inserted"], "8 ejecting gide1 leaves gide0")
    # Cesta s diakritikou, absolutní i relativní vůči cfg_dir.
    name = "příliš žluťoučký kůň č. 1.img"
    c = make_image(d / "cfg" / name, 0x55)
    for text in (str(c), name):
        emu.call("media_eject", {"slot": "gide0"})
        emu.call("media_insert", {"slot": "gide0", "path": text})
        s = slot(emu, "gide0")
        check(s["inserted"] and Path(s["path"]) == c and setting(emu, "hdd0_filepath")[1] == text
              and read_sector(emu, 0x80, LBA0, 3)[0] == sector(0x55, 3), f"8 an image path with diacritics: {text} ({s})")
    others = [x["slot"] for x in emu.call("media_state")["slots"] if "ro_requested" in x]
    check(others == ["gide0", "gide1"], f"8 ro_requested only in the GIDE slots ({others})")


def t9_shared_file(emu, d):
    """Jeden soubor v kartě a v disketové mechanice: první zapisuje, druhý je jen pro čtení."""
    dsk = make_shared_dsk(d / "shared.dsk")
    fresh(emu)
    emu.call("media_insert", {"slot": "gide0", "path": str(dsk)})
    emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(dsk)})
    check(slot(emu, "gide0")["ro"] is False and slot(emu, "fdc0_fd0")["inserted"] and slot(emu, "fdc0_fd0")["ro"] is True,
          "9 gide0 first: the floppy drive is read-only")
    emu.call("media_eject", {"slot": "gide0"})
    emu.call("media_eject", {"slot": "fdc0_fd0"})
    emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(dsk)})
    emu.call("media_insert", {"slot": "gide0", "path": str(dsk)})
    s = slot(emu, "gide0")
    check(slot(emu, "fdc0_fd0")["ro"] is False and s["inserted"] and s["ro"] is True and s["ro_requested"] is False,
          f"9 the floppy drive first: gide0 is read-only, not requested ({s})")
    before = image_sector(dsk, 3)
    st, _ = write_sector(emu, 0x80, LBA0, 3, b"\x11" * 512)
    check(st == ST_ERROR and image_sector(dsk, 3) == before, "9 the program cannot write to the shared file")
    emu.call("media_eject", {"slot": "fdc0_fd0"})
    emu.call("media_insert", {"slot": "gide0", "path": str(dsk)})
    check(slot(emu, "gide0")["ro"] is False, "9 inserting again after the floppy eject makes it writable")


def run_all(emu, d, platform):
    """Všechny testy v jednom procesu."""
    emu.call("set_speed", {"mode": "max"})
    emu.call("run", {"frames": 5})
    t1_connect(emu, d)
    t2_bases(emu, d, platform)
    t3_transfer(emu, d)
    t4_rtc(emu)
    t5_ghost(emu, d, platform)
    t6_peek(emu, d)
    t7_settings(emu, d)
    t8_media(emu, d)
    t9_shared_file(emu, d)


def wrapper_lists():
    """Povolené hodnoty v mcp_server.py (bez nich by kartu odmítl už wrapper, emulátor by se nezeptal)."""
    src = Path(__file__).resolve().parents[2] / "mcp-server" / "mcp_server.py"
    lists = {}
    for node in ast.walk(ast.parse(src.read_text(encoding="utf-8"))):
        target = node.target if isinstance(node, ast.AnnAssign) else node.targets[0] if isinstance(node, ast.Assign) else None
        if getattr(target, "id", "") in ("valid_slots", "_VALID_PERIPH_KINDS", "_VALID_SETTINGS_KEYS"):
            lists.setdefault(target.id, []).append(ast.literal_eval(node.value))
    check(len(lists["valid_slots"]) == 2 and all({"gide0", "gide1"} <= set(v) for v in lists["valid_slots"]),
          "wrapper: media_insert and media_eject accept gide0 and gide1")
    check("gide" in lists["_VALID_PERIPH_KINDS"][0], "wrapper: periph_attach accepts gide")
    keys = {"GIDE/" + k for k in ("connected", "base", "hdd0_filepath", "hdd0_readonly", "hdd1_filepath", "hdd1_readonly")}
    check(keys <= set(lists["_VALID_SETTINGS_KEYS"][0]), "wrapper: settings_set accepts the GIDE keys")


def main():
    """Spustí testy na platformě z argumentu (výchozí mz800emu)."""
    emu_test_proc.install(deadline_s=280)
    name = sys.argv[1] if len(sys.argv) > 1 else "mz800emu"
    exe = _find_exe(name)
    if not exe:
        print(f"SKIP: {name} binary not found")
        return 77
    platform = name.split("emu")[0]
    tmp = Path(tempfile.mkdtemp(prefix="mz_gide_"))
    emu = None
    try:
        cfg = tmp / "cfg"
        cfg.mkdir()
        ini = cfg / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
        wrapper_lists()
        emu = PipeEmu(exe, cfg, ini)
        run_all(emu, tmp, platform)
    except TestFailure as e:
        print(f"FAIL ({name}): {e}")
        return 1
    finally:
        if emu:
            emu.close()
        emu_test_proc.rmtree_retry(tmp)
    print(f"PASS: GIDE card over MCP ({name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
