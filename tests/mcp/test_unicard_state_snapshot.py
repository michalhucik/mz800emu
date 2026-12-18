#!/usr/bin/env python3
"""Stav karty Unicard ve snapshotu, v kroku zpět a v otisku stavu (E8).

Program v RAM od 3000h pracuje s kartou pomalu (zpožďovací smyčka po každém
bajtu), takže snapshot nebo bod kroku zpět leží uprostřed operace karty:

  read   OPEN souboru (12000 B, přes hranici stránek cache 4 KB), čtení po bajtu
         na 4000h,
  dir    READDIR adresáře se 40 soubory, 30 x (20 bajtů z 51h, NEXT), konec
         adresáře program nečte,
  copy   (jen uc3-0.37) COPY 200 KB na pozadí, program počítá čtení stavu, dokud
         nezmizí bit průběhu,
  write  (jen uc3-0.37) zápis 6000 B do nového souboru, TELL do RAM a CLOSE;
         snapshot padne do neuložené stránky cache.

Pro každý firmware a program:

  snapshot   K snímků, `snapshot_save_buffer`, M snímků (stav A, u write a copy
             i obsah souboru na SD), `snapshot_load_buffer`, M snímků (stav B):
             A == B (registry, celá RAM, soubor). Otisk stavu (část `unicard`)
             je po načtení stejný jako při uložení a za běhu se mění;
  step back  (read, dir; osa historie ALWAYS) K snímků, bod P, M snímků (stav A),
             `step_back` o tolik kroků, kolik jich od P uběhlo: bod (číslo
             kroku, čas, PC, otisk stroje) == P; M snímků: stav == A.

Snapshot s firmwarem, který v sestavení není (`fw_id` přepsané na neznámé): načte
se s výchozím firmwarem stroje (uc1-rev60 na MZ-800) bez bloku stavu.

Firmwary: uc3-0.37 a uc1-rev60 na mz800emu, uc3-0.26 na mz1500emu (argument
`mz1500emu`). Na kódu před E8 (stav karty ve snapshotu chyběl) selže porovnání
A == B: karta po načtení pokračuje z pozdější pozice souboru a adresáře.

Proces běží izolovaně (vlastní INI, `--no-save-ini`, dočasný kořen SD), zabíjí
se jen vlastní PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import hashlib
import io
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _REPO_ROOT, _find_exe, check  # noqa: E402

#: Adresa programu, pomocných rutin a jmen.
PROG = 0x3000
SENDSTR = 0x3100
DELAY = 0x3110
NAMES = 0x3200
#: Výsledek: stav po skončení (3FF0h) a počítadlo (3FF2h).
RESULT = 0x3FF0

#: SENDSTR: LD A,(HL); OR A; JR Z,+5; OUT (51h),A; INC HL; JR -9; OUT (51h),A; RET
SENDSTR_HEX = "7E" "B7" "2805" "D351" "23" "18F7" "D351" "C9"


def delay_hex(n):
    """DELAY: LD B,n; DJNZ $; RET."""
    return f"06{n:02X}" "10FE" "C9"


def w16(v):
    """Slovo little endian jako hex."""
    return f"{v & 0xFF:02X}{(v >> 8) & 0xFF:02X}"


#: Začátek: DI; LD SP,2FF0h; RESET (OUT 50h,00h).
HEAD = "F3" "31F02F" "3E00D350"
#: Konec: STSR, stav do 3FF0h; JR $.
TAIL = "3E03D350" "DB50" "32F03F" "18FE"


def prog_read():
    """OPEN /DATA.BIN (READ), 12000 x (IN 51h; LD (HL),A; INC HL; DELAY)."""
    return (HEAD + "3E50D350" "3E01D351" "21" + w16(NAMES) + "CD" + w16(SENDSTR)
            + "210040" "11" + w16(12000)
            + "DB51" "77" "23" "CD" + w16(DELAY) + "1B" "7A" "B3" "20F4" + TAIL)


def prog_dir():
    """READDIR /D, 30 x (20 x (IN 51h na 4000h..; 3 x DELAY), NEXT).

    Čte se jen 20 bajtů záznamu (méně než celý záznam): dočtení záznamu do konce
    by kartu posunulo na další položku samo a NEXT by jednu přeskočil.
    """
    d = "CD" + w16(DELAY)
    return (HEAD + "3E41D350" "21" + w16(NAMES + 0x20) + "CD" + w16(SENDSTR)
            + "210040" "0E1E"
            + "1E14" "DB51" "77" "23" + d + d + d + "1D" "20F0" "3E43D350" "0D" "20E7" + TAIL)


def prog_copy():
    """COPY /BIG.BIN /COPY.BIN, čtení stavu do zmizení bitu průběhu (počet v 3FF2h)."""
    return (HEAD + "3E9AD350" "21" + w16(NAMES + 0x40) + "CD" + w16(SENDSTR)
            + "21" + w16(NAMES + 0x60) + "CD" + w16(SENDSTR)
            + "210000"
            + "3E03D350" "DB50" "23" "E640" "20F5"      # STSR; IN A,(50h); INC HL; AND 40h; JR NZ
            + "22F23F" + TAIL)


def prog_write():
    """OPEN /OUT.BIN (WRITE, CREATE_ALWAYS), 6000 x (OUT 51h,E; DELAY), TELL do 3FF4h, CLOSE."""
    return (HEAD + "3E50D350" "3E0AD351" "21" + w16(NAMES + 0x80) + "CD" + w16(SENDSTR)
            + "11" + w16(6000)
            + "7B" "D351" "CD" + w16(DELAY) + "1B" "7A" "B3" "20F5"
            + "3E55D350" "DB51" "32F43F" "DB51" "32F53F"
            + "3E54D350" + TAIL)


def names_hex():
    """Jména od 3200h (po 20h bajtech): DATA.BIN, D, BIG.BIN, COPY.BIN, OUT.BIN."""
    out = bytearray(0xA0)
    for i, n in enumerate(("/DATA.BIN", "/D", "/BIG.BIN", "/COPY.BIN", "/OUT.BIN")):
        out[i * 0x20:i * 0x20 + len(n)] = n.encode()
    return out.hex().upper()


#: Program: (generátor, zpoždění, K, M, soubor ke srovnání, krok zpět).
#: K u kroku zpět je víc než interval checkpointů osy (50 snímků): checkpoint,
#: ze kterého krok zpět dojíždí, leží uprostřed operace karty (jinak by dojetí
#: zopakovalo i OPEN a stav karty by se srovnal sám).
PROGRAMS = {
    "read": (prog_read, 40, 60, 60, None, True),
    "dir": (prog_dir, 255, 55, 40, None, True),
    "copy": (prog_copy, 1, 6, 40, "COPY.BIN", False),
    "write": (prog_write, 60, 30, 80, "OUT.BIN", False),
}
#: Násobek M podle binárky. Program potřebuje na všech strojích stejně taktů CPU
#: (read 7 188 619 T, dir 6 044 549 T, změřeno 2026-12-03, OTAZKY E8-2), ale snímek
#: MZ-1500 (60 Hz, 262 x 228 = 59 736 T) je kratší než snímek MZ-800 (50 Hz, asi
#: 70 886 T): read potřebuje 120,3 snímku místo 101,4, dir 101,2 místo 85,3, test
#: dává K + M = 120 a 95. Dvojnásobek M stačí s rezervou (180 a 135).
M_FACTOR = {"mz800emu": 1, "mz1500emu": 2}
#: Firmwary podle binárky.
FIRMWARES = {
    "mz800emu": (("uc3-0.37", ("read", "dir", "copy", "write")), ("uc1-rev60", ("read", "dir"))),
    "mz1500emu": (("uc3-0.26", ("read", "dir")),),
}


def make_sd(sd):
    """Obsah SD: DATA.BIN 12288 B, adresář D se 40 soubory, BIG.BIN 200 KB."""
    sd.mkdir(parents=True, exist_ok=True)
    (sd / "DATA.BIN").write_bytes(bytes((i * 7 + (i >> 8)) & 0xFF for i in range(12288)))
    d = sd / "D"
    d.mkdir(exist_ok=True)
    for i in range(40):
        (d / f"F{i:02d}.TXT").write_bytes(bytes([65 + i]) * (i * 13 + 1))
    (sd / "BIG.BIN").write_bytes(bytes((i * 31 + (i >> 9)) & 0xFF for i in range(200 * 1024)))


def ini(tmp, name, fw, sd, history):
    """INI s připojenou kartou nad kořenem SD `sd`."""
    cfg = tmp / name
    cfg.mkdir()
    path = cfg / "test.ini"
    path.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                    f"[REPLAY]\nhistory = {history}\n"
                    "[UNICARD]\nsd_min_free_mb = 0\n"
                    f"connected = 1\nfirmware = {fw}\nsd_root = {sd}\n"
                    "runtime_check_on_connect = 0\n", encoding="utf-8")
    return cfg, path


def state(emu):
    """Registry a SHA-256 celé RAM po 16 KB."""
    regs = emu.call("get_registers")
    ram = [emu.call("mem_read", {"addr": a, "len": 0x4000, "want_data": False}).get("sha256")
           for a in range(0, 0x10000, 0x4000)]
    return {"regs": regs, "ram": ram}


def unicard_part(emu):
    """Část `unicard` otisku stroje (None, když ji binárka nezná: kód před E8)."""
    try:
        return emu.call("machine_hash", {"parts": ["unicard"]}).get("parts", {}).get("unicard")
    except TestFailure:
        return None


def point(emu):
    """Bod osy: číslo kroku, čas, PC, otisk stroje."""
    t = emu.call("state_observe", {"windows": []})["time"]
    pc = int(emu.call("get_registers")["PC"])
    return int(t["step"]), int(t["ticks"]), pc, emu.call("machine_hash", {})["sha256"]


def load_program(emu, prog, delay):
    """Reset, 100 snímků (zavedení), program a rutiny do RAM, PC na začátek."""
    emu.call("reset")
    emu.call("run", {"frames": 100}, timeout=60)
    emu.call("mem_write", {"addr": SENDSTR, "data_hex": SENDSTR_HEX})
    emu.call("mem_write", {"addr": DELAY, "data_hex": delay_hex(delay)})
    emu.call("mem_write", {"addr": NAMES, "data_hex": names_hex()})
    emu.call("mem_write", {"addr": PROG, "data_hex": prog()})
    emu.call("set_register", {"reg": "PC", "value": PROG})


def file_sha(sd, name):
    """SHA-256 souboru na SD (None = neexistuje)."""
    p = sd / name
    return hashlib.sha256(p.read_bytes()).hexdigest() if p.is_file() else None


def run_snapshot(exe, tmp, fw, pname, mf=1):
    """Snapshot uprostřed operace karty: běh po načtení == běh po uložení."""
    gen, delay, k, m, fname, _ = PROGRAMS[pname]
    m *= mf
    tag = f"{fw} {pname} snapshot"
    sd = tmp / f"sd-{fw}-{pname}-s"
    make_sd(sd)
    cfg, path = ini(tmp, f"cfg-{fw}-{pname}-s", fw, sd, "OFF")
    emu = PipeEmu(exe, cfg, path)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        load_program(emu, gen, delay)
        emu.call("run", {"frames": k}, timeout=60)
        u0 = unicard_part(emu)
        snap = emu.call("snapshot_save_buffer")
        key = next(x for x in ("data_b64", "bytes_b64") if x in snap)
        emu.call("run", {"frames": m}, timeout=120)
        a = state(emu)
        fa = file_sha(sd, fname) if fname else None
        u1 = unicard_part(emu)
        emu.call("snapshot_load_buffer", {key: snap[key]})
        u2 = unicard_part(emu)
        emu.call("run", {"frames": m}, timeout=120)
        b = state(emu)
        fb = file_sha(sd, fname) if fname else None
        pc = int(b["regs"]["PC"])
        at = base64.b64decode(emu.call("mem_read", {"addr": pc, "len": 2})["data_b64"])
        check(at == bytes.fromhex("18FE"), f"{tag}: the program finished (PC {pc:04X}h at JR $)")
        check(a["regs"] == b["regs"], f"{tag}: registers after load equal the run after save")
        check(a["ram"] == b["ram"], f"{tag}: RAM after load equals the run after save (data from the card)")
        if fname:
            check(fa is not None and fa == fb, f"{tag}: {fname} on the SD card is the same")
        check(u0 is not None, f"{tag}: machine_hash has the part unicard")
        check(u1 != u0, f"{tag}: the card state fingerprint changes while the program runs")
        check(u2 == u0, f"{tag}: after load the card state fingerprint equals the one at save")
    finally:
        emu.close()


def run_step_back(exe, tmp, fw, pname, mf=1):
    """Krok zpět uprostřed operace karty: bod i další běh jsou shodné s během vpřed."""
    gen, delay, k, m, _, _ = PROGRAMS[pname]
    m *= mf
    tag = f"{fw} {pname} step back"
    sd = tmp / f"sd-{fw}-{pname}-b"
    make_sd(sd)
    cfg, path = ini(tmp, f"cfg-{fw}-{pname}-b", fw, sd, "ALWAYS")
    emu = PipeEmu(exe, cfg, path)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        load_program(emu, gen, delay)
        emu.call("run", {"frames": k}, timeout=60)
        p0 = point(emu)
        emu.call("run", {"frames": m}, timeout=120)
        a = state(emu)
        steps = point(emu)[0] - p0[0]
        r = emu.call("step_back", {"count": steps, "timeout_ms": 20000}, timeout=40)
        check(r.get("done") is True and r.get("stop_reason") == "step_back",
              f"{tag}: step back over {steps} steps ({r.get('stop_reason')})")
        check(point(emu) == p0, f"{tag}: the point after step back equals the point of the forward run")
        emu.call("history_config", {"truncate_here": True})
        emu.call("run", {"frames": m}, timeout=120)
        b = state(emu)
        check(a["regs"] == b["regs"] and a["ram"] == b["ram"],
              f"{tag}: the run after step back equals the forward run (registers, RAM)")
    finally:
        emu.close()


def snap_xml(b64):
    """Obsah devices/unicard.xml ze snapshotu (base64 ZIP)."""
    with zipfile.ZipFile(io.BytesIO(base64.b64decode(b64))) as z:
        return z.read("devices/unicard.xml").decode("utf-8")


def snap_replace_fw(b64, old, new):
    """Snapshot s jiným identifikátorem firmwaru v devices/unicard.xml."""
    src = zipfile.ZipFile(io.BytesIO(base64.b64decode(b64)))
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for item in src.infolist():
            data = src.read(item.filename)
            if item.filename == "devices/unicard.xml":
                data = data.decode("utf-8").replace(f">{old}</fw_id>", f">{new}</fw_id>").encode("utf-8")
            elif item.filename == "manifest.xml":
                # kontrolní součet by změnu odmítl; snapshot bez něj se načte (snapshot_mgr.c)
                data = re.sub(r"<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"), flags=re.S).encode("utf-8")
            z.writestr(item.filename, data, compress_type=zipfile.ZIP_DEFLATED)
    return base64.b64encode(out.getvalue()).decode()


def run_unknown_fw(exe, tmp):
    """Snapshot s firmwarem, který v sestavení není: načte se s výchozím firmwarem stroje bez bloku."""
    tag = "unknown firmware"
    sd = tmp / "sd-unknown"
    make_sd(sd)
    cfg, path = ini(tmp, "cfg-unknown", "uc3-0.37", sd, "OFF")
    emu = PipeEmu(exe, cfg, path)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        load_program(emu, prog_read, 40)
        emu.call("run", {"frames": 20}, timeout=60)
        snap = emu.call("snapshot_save_buffer")
        key = next(x for x in snap if x.endswith("b64"))
        xml = snap_xml(snap[key])
        check('<fw_id type="string">uc3-0.37</fw_id>' in xml and '<fw_state type="uint">1</fw_state>' in xml,
              f"{tag}: the snapshot carries fw_id and the card state")
        bad = snap_replace_fw(snap[key], "uc3-0.37", "uc9-9.99")
        emu.call("snapshot_load_buffer", {key: bad})
        again = snap_xml(emu.call("snapshot_save_buffer")[key])
        check('<fw_id type="string">uc1-rev60</fw_id>' in again,
              f"{tag}: the machine default firmware is used after load")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    name = sys.argv[1] if len(sys.argv) > 1 else "mz800emu"
    if len(sys.argv) > 1:
        exe = next((p for p in (_REPO_ROOT / f"{name}.exe", _REPO_ROOT / name) if p.is_file()), None)
        if exe is None:
            print(f"FAIL: binary {name} not found")
            return 1
    else:
        exe = _find_exe()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-state-") as td:
            tmp = Path(td)
            for fw, progs in FIRMWARES[name]:
                for pname in progs:
                    print(f"{fw} {pname}")
                    run_snapshot(exe, tmp, fw, pname, M_FACTOR[name])
                    if PROGRAMS[pname][5]:
                        run_step_back(exe, tmp, fw, pname, M_FACTOR[name])
            if name == "mz800emu":
                print("unknown firmware")
                run_unknown_fw(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
