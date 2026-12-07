#!/usr/bin/env python3
"""E2E test: média v záznamu vstupů (kazeta a disk, replay_*, --replay-verify).

Ověřuje:

  - záznam, který začne uprostřed bloku hrající kazety (MZ-800 boot z CMT),
    obsahuje pásku (``media`` slot ``cmt``, vložený obsah), aktuální blok
    a nastavení kazety (``cmt`` v manifestu) a DSK obraz v mechanice
    (slot ``fdc0.0``),
  - ovládání kazety přes MCP během záznamu (``cmt_transport`` pause / play)
    se zapíše jako události ``cmt`` (ne ``dbg``),
  - ``--replay ... --replay-verify`` v novém procesu bez vložené pásky
    a bez disku skončí kódem 0: přehrání pásku i disk nasadí z kopií,
    kazeta pokračuje ve stejném bloku a stavu,
  - záznam bez pásky (upravený manifest a archiv) se při přehrání rozjede
    (kód 4): obsah pásky do záznamu opravdu patří,
  - přehrání v pipe režimu nezmění originální soubory pásky a disku.

ROM disk (etapa 4 předvydávací revize, fáze 5 až 7, samostatně
``--romdisk-only``):

  - záznam s připojeným ROM diskem (obraz SRAM, fáze 5; MZF s naším
    zavaděčem, fáze 6) má verzi formátu 2 a položku ``romdisk`` (délka,
    SHA-256, obsah v ``media/romdisk.bin``); program z ROM disku do
    záznamu zapíše značku,
  - ``--replay-verify`` v čerstvém procesu po smazání zdroje doběhne do
    konce bez rozjetí (kód 0),
  - přehrání v profilu s jiným obrazem na 0A8h a ukazatelem 5 nasadí obraz
    záznamu; návrat na kontrolní bod i restart přehrání (bez kontrolních
    bodů) obraz záznamu drží; po konci je ROM disk hostitele (stav, báze,
    cesta, délka, ukazatel, rozbor IPL), nastavení a soubor beze změny,
    INI zapsané při ukončení (běh bez ``--no-save-ini``) má klíče ROM disku
    a ``[UNICARD] boot_srom`` jako referenční běh téhož profilu bez
    přehrání a čtení pokračuje v obrazu hostitele,
  - poškozená položka, verze 2 bez položky a verze 1 s položkou se odmítnou
    před prvním snímkem (fáze 7).

Na ``0f17cae85`` selže fáze 5 (``rd-fresh``: kód 4, rozjetí na snímku 20
v ``cpu``, ``memext``, ``periph``, ``time``): záznam obraz nenesl.

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import configparser
import hashlib
import json
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Délka těla MZF (bajty): páska hraje po celý záznam.
MZF_BODY = 8192
#: Interval hashů záznamu (snímky).
HASH_INTERVAL = 25
#: Snímky záznamu po pauze pásky (asi 30 s emulace: ROM už čte hlavičku a tělo).
LOAD_FRAMES = 1000
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000


def _ini(tmp, name):
    """Vlastní INI a cfg adresář pro jeden proces (CMT hack vypnutý)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[CMTHACK]\nenable = 0\n", encoding="utf-8")
    return cfg, ini


def make_mzf(path):
    """MZF (atribut 01h, 1200h, tělo MZF_BODY bajtů)."""
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"REPLAY TAPE\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = MZF_BODY.to_bytes(2, "little")
    hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
    body = bytes(((i * 53) + 7) & 0xFF for i in range(MZF_BODY))
    path.write_bytes(bytes(hdr) + body)


def make_dsk(path, tracks=2, sectors=16):
    """Extended CPC DSK: 1 strana, `tracks` stop po `sectors` x 256 B (vyplněno E5h)."""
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
        ti[0x11] = 0
        ti[0x14] = 1          # 256 B sektory
        ti[0x15] = sectors
        ti[0x16] = 0x4E
        ti[0x17] = 0xE5
        for s in range(sectors):
            o = 0x18 + s * 8
            ti[o:o + 8] = bytes([t, 0, s + 1, 1, 0, 0]) + (256).to_bytes(2, "little")
        out += ti + bytes([0xE5]) * (sectors * 256)
    path.write_bytes(bytes(out))


def sha(path):
    """SHA-256 souboru (hex)."""
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def record(exe, tmp, rec, mzf, dsk):
    """Záznam přes MCP pipe: start uprostřed hrající pásky, pauza a play pásky."""
    print("Phase 1: recording with a playing tape and a disk")
    cfg, ini = _ini(tmp, "rec")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        emu.call("run", {"frames": 350})
        emu.call("cmt_open", {"path": str(mzf), "play_immediately": False})
        emu.call("input_send_key", {"key": "C", "frames": 5})
        emu.call("cmt_transport", {"action": "play"})
        emu.call("run", {"frames": 120})
        # Disk až po volbě C v boot menu (s disketou by ROM bootovala z ní).
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(dsk)})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL})
        check(st.get("mode") == "recording", f"recording started with the tape playing ({st})")
        emu.call("run", {"frames": 100})
        emu.call("cmt_transport", {"action": "pause", "pause": 1})
        emu.call("run", {"frames": 40})
        emu.call("cmt_transport", {"action": "pause", "pause": 0})
        # Dost dlouho, aby ROM po úvodním tónu načítala hlavičku a tělo do RAM
        # (bez pásky by se pak přehrání rozjelo).
        for _ in range(LOAD_FRAMES // 500):
            emu.call("run", {"frames": 500})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
    finally:
        emu.close()


def inspect(rec, mzf, dsk):
    """Média a události v souboru."""
    with zipfile.ZipFile(rec) as z:
        manifest = json.loads(z.read("manifest.json"))
        names = z.namelist()
        events = [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]
        media = {m["slot"]: m for m in manifest.get("media", [])}
        check("cmt" in media and media["cmt"]["embedded"] and media["cmt"]["sha256"] == sha(mzf)
              and "media/cmt.bin" in names, f"tape stored in the replay ({sorted(media)})")
        check("fdc0.0" in media and media["fdc0.0"]["embedded"] and media["fdc0.0"]["sha256"] == sha(dsk)
              and "media/fdc0.0.bin" in names, "disk image stored in the replay")
    cmt = manifest.get("cmt") or {}
    check(cmt.get("hack") is False and cmt.get("block", -1) >= 0, f"tape state in the manifest ({cmt})")
    ops = [(e.get("op"), e.get("v")) for e in events if e.get("k") == "cmt"]
    check(ops == [("pause", 1), ("pause", 0)], f"tape control recorded as cmt events ({ops})")
    check(not any(e.get("k") == "dbg" for e in events), "no dbg events for tape control")
    return manifest


def cli(exe, tmp, name, args, timeout=90):
    """Headless běh do konce procesu; vrátí (kód, result.json)."""
    d = tmp / name
    d.mkdir()
    cfg, ini = _ini(d, "cfg")
    res = d / "result.json"
    cmd = [str(exe), "--headless", "--no-save-ini", "--no-version-check", f"--cfg-dir={cfg}",
           f"--work-dir={d}", f"--config={ini}", f"--result-json={res}"] + [str(a) for a in args]
    with open(d / "emu.log", "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=str(d))
        try:
            code = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise TestFailure(f"{name}: emulator did not exit within {timeout} s")
    result = json.loads(res.read_text(encoding="utf-8")) if res.is_file() else None
    return code, result


def without_tape(rec, out):
    """Kopie záznamu bez pásky (manifest bez slotu cmt, bez media/cmt.bin)."""
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            if it.filename == "media/cmt.bin":
                continue
            data = zi.read(it.filename)
            if it.filename == "manifest.json":
                m = json.loads(data)
                m["media"] = [x for x in m["media"] if x["slot"] != "cmt"]
                data = json.dumps(m).encode()
            zo.writestr(it.filename, data)


def verify(exe, tmp, rec):
    """--replay-verify v novém procesu bez pásky a disku; bez pásky v záznamu = rozjetí."""
    print("Phase 2: --replay-verify in a new process without tape and disk")
    code, res = cli(exe, tmp, "verify", ["--replay", rec, "--replay-verify"])
    check(code == 0 and res and res.get("reason") == "replay_end",
          f"verify: exit code 0, replay_end ({code}, {res and res.get('replay')})")

    print("Phase 3: replay without the tape must differ")
    bad = tmp / "notape.mzr"
    without_tape(rec, bad)
    code, res = cli(exe, tmp, "notape", ["--replay", bad, "--replay-verify"])
    check(code == 4 and res and res.get("reason") == "replay_desync",
          f"replay without the tape: exit code 4 ({code}, {res and res.get('replay')})")


def play_pipe(exe, tmp, rec, mzf, dsk):
    """Přehrání v pipe režimu: originály se nezmění, po konci zpátky podle INI."""
    print("Phase 4: playback leaves the original files untouched")
    before = (sha(mzf), sha(dsk))
    cfg, ini = _ini(tmp, "play")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        # Přehrání je další běh po pauze; wait_stop bez run_seq by před jeho
        # rozběhem vrátil zastavení z pause (N108).
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", "playback started")
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": WAIT_MS},
                     timeout=WAIT_MS / 1000 + 10)
        check((w.get("record") or {}).get("reason") == "replay_end",
              f"playback ended ({(w.get('record') or {}).get('reason')})")
        st = emu.call("replay_status")
        check(st.get("outcome") == "ended" and st.get("deviated") is False, f"outcome ended ({st.get('outcome_message')})")
    finally:
        emu.close()
    check((sha(mzf), sha(dsk)) == before, "original tape and disk files are unchanged")


# ---- ROM Disk v záznamu vstupů (etapa 4) ----

#: Snímků záznamu s ROM diskem (reset, IPL zavede program, program zapíše značku).
RD_FRAMES = 220
#: Snímků záznamu s naším zavaděčem MZF (IPL zavede zavaděč, ten MZF).
RD_LOADER_FRAMES = 300
#: Adresa značky, kterou zapíše program z ROM disku.
RD_MARK = 0x3000
#: FSIZE programu obrazu SRAM (dolní bajt musí být 0A5h: IPL čte bajt 0 = 0A5h).
RD_FSIZE = 0x07A5


def _popcount(data):
    return sum(bin(b).count("1") for b in data)


def make_romdisk_image(path):
    """Obraz ROM disku: hlavička SRAM (FSIZE RD_FSIZE, 1200h, 1200h, součty) a program.

    Program: LD A,55h; LD (RD_MARK),A; JR $; zbytek těla proměnná data
    (obsah má vliv na stav RAM po zavedení, ne jen první bajt).
    """
    code = bytes([0x3E, 0x55, 0x32, RD_MARK & 0xFF, RD_MARK >> 8, 0x18, 0xFE])
    data = code + bytes(((i * 29) + 11) & 0xFF for i in range(RD_FSIZE - len(code)))
    csum = _popcount(data)
    hdr = bytes([RD_FSIZE & 0xFF, RD_FSIZE >> 8, 0x00, 0x12, 0x00, 0x12, csum & 0xFF, (csum >> 8) & 0xFF])
    hdr += bytes([_popcount(hdr) & 0xFF])
    path.write_bytes(hdr + data)


def make_loader_mzf(path, size=0x3000, fstrt=0x2000):
    """MZF pro náš zavaděč: kód v hlavičce (FEXEC 1109h) přečte poslední bajt těla a zapíše ho na RD_MARK."""
    last = fstrt + size - 1
    code = bytes([0x3A, last & 0xFF, last >> 8, 0x32, RD_MARK & 0xFF, RD_MARK >> 8, 0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"RD LOADER\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = size.to_bytes(2, "little")
    hdr[0x14:0x16] = fstrt.to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1109).to_bytes(2, "little")
    hdr[0x19:0x19 + len(code)] = code
    body = bytearray(((i * 7) + 3) & 0xFF for i in range(size))
    body[-1] = 0xC3
    path.write_bytes(bytes(hdr) + bytes(body))


def _ini_values(path, keys):
    """Hodnoty klíčů (sekce, klíč) z INI souboru; chybějící = None."""
    cp = configparser.ConfigParser(strict=False, interpolation=None)
    cp.read(path, encoding="utf-8")
    return tuple(cp.get(sec, key, fallback=None) for sec, key in keys)


def _rd_ini(tmp, name, rd_lines):
    """Profil s ROM diskem: FDC odpojený (IPL dojde k ROM disku), CMT hack vypnutý."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[CMTHACK]\nenable = 0\n[FDC]\nconnected = 0\n"
                   "[ROMDISK]\n" + rd_lines, encoding="utf-8")
    return cfg, ini


def rd_record(exe, tmp, name, rd_lines, image, frames, rec, mark):
    """Záznam s resetem: IPL zavede program z ROM disku, program zapíše značku."""
    cfg, ini = _rd_ini(tmp, name, rd_lines)
    for src in image:
        (cfg / src.name).write_bytes(src.read_bytes())
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "CONNECTED" and rd.get("image_size", 0) > 0, f"{name}: ROM Disk connected ({rd})")
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10})
        check(st.get("mode") == "recording", f"{name}: recording started")
        emu.call("reset")
        emu.call("run", {"frames": frames}, timeout=60)
        got = base64.b64decode(emu.call("mem_read", {"addr": RD_MARK, "len": 1})["data_b64"])
        check(got == bytes([mark]), f"{name}: the program from the ROM disk wrote {mark:02X}h ({got.hex()})")
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
    finally:
        emu.close()
    return cfg, rd


def rd_manifest(rec, size, sha256):
    """Manifest: verze 2, položka romdisk s délkou a otiskem obrazu, obsah v archivu."""
    with zipfile.ZipFile(rec) as z:
        manifest = json.loads(z.read("manifest.json"))
        media = {m["slot"]: m for m in manifest.get("media", [])}
        item = media.get("romdisk") or {}
        data = z.read("media/romdisk.bin") if "media/romdisk.bin" in z.namelist() else b""
    check(manifest.get("version") == 2, f"replay with a ROM disk has format version 2 ({manifest.get('version')})")
    check(item.get("embedded") is True and item.get("size") == size and item.get("sha256") == sha256,
          f"ROM disk image stored ({item})")
    check(len(data) == size and hashlib.sha256(data).hexdigest() == sha256, "ROM disk bytes in the archive")
    return manifest


def rd_verify_fresh(exe, tmp, name, rec, frames):
    """--replay-verify v novém procesu, čistý profil, bez zdrojového souboru."""
    code, res = cli(exe, tmp, name, ["--replay", rec, "--replay-verify"])
    rep = (res or {}).get("replay") or {}
    print(f"  {name}: exit {code}, {rep.get('outcome')} at frame {rep.get('outcome_frame')} {rep.get('desync_parts')}")
    check(code == 0 and res and res.get("reason") == "replay_end" and rep.get("outcome_frame") == frames,
          f"{name}: replay_end at frame {frames}, exit 0 ({code}, {rep})")


def _goto(emu, frame):
    """replay_goto na hranici snímku; vrátí odkud se jelo (checkpoint / restart / none)."""
    r = emu.call("replay_goto", {"frame": frame, "frame_ticks": 0, "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
    check(r.get("reached") is True, f"goto {frame}: reached ({r})")
    return r.get("seek_from")


def _rd_run_to_end(emu, name, frames):
    """Rozjede přehrání do konce a ověří konec bez rozjetí na snímku @p frames."""
    r = emu.call("run")
    w = emu.call("wait_stop", {"run_seq": r.get("run_seq"), "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
    check((w.get("record") or {}).get("reason") == "replay_end", f"{name}: playback ended ({w.get('record')})")
    st = emu.call("replay_status")
    check(st.get("outcome") == "ended" and st.get("deviated") is False and st.get("outcome_frame") == frames,
          f"{name}: no desync to frame {frames} ({st.get('outcome_message')})")


def _rd_host_back(emu, name, before, keys, settings, other, ptr):
    """Po konci přehrání: ROM disk a nastavení hostitele jako @p before, čtení pokračuje bajtem @p ptr."""
    after = emu.call("media_state").get("romdisk") or {}
    check(after == before, f"{name}: host ROM disk restored ({after} != {before})")
    now = {k: emu.call("settings_get", {"key": k}).get("value") for k in keys}
    check(now == settings, f"{name}: settings unchanged ({now} != {settings})")
    v = emu.call("io_read", {"port": 0xA9}).get("value")
    check(v == other[ptr], f"{name}: reading continues in the host image ({v} != {other[ptr]})")


def rd_play_other_profile(exe, tmp, rec, frames, size, name, mzf_loader):
    """Přehrání v profilu s jiným místním obrazem a nenulovým ukazatelem.

    Během přehrání: obraz záznamu (délka, jméno), skok zpět na kontrolní
    bod a restart od začátku; konec bez rozjetí. Po konci: ROM disk hostitele
    beze změny (stav, báze, cesta, délka, ukazatel, MZF, rozbor IPL),
    nastavení i soubor hostitele beze změny.
    """
    other = bytes(((i * 101) + 17) & 0xFF for i in range(777))
    cfg, ini = _rd_ini(tmp, f"host-{name}", "state = CONNECTED\nfilepath = other.rom\nbase = A8\n")
    (cfg / "other.rom").write_bytes(other)
    # referenční INI: týž profil bez přehrání, zapsaný při ukončení
    ini_ref = cfg / "ref.ini"
    ini_ref.write_text(ini.read_text(encoding="utf-8"), encoding="utf-8")
    PipeEmu(exe, cfg, ini_ref, save_ini=True).close()
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("io_read", {"port": 0xA8})
        for _ in range(5):
            emu.call("io_read", {"port": 0xA9})
        before = emu.call("media_state").get("romdisk") or {}
        check(before.get("pointer") == 5 and before.get("image_size") == len(other) and before.get("base") == "A8",
              f"{name}: host ROM disk with pointer 5 ({before})")
        keys = ("ROMDISK/state", "ROMDISK/base", "ROMDISK/filepath", "ROMDISK/mzf_loader", "UNICARD/boot_srom")
        settings = {k: emu.call("settings_get", {"key": k}).get("value") for k in keys}
        st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True,
                                      "checkpoint_interval": 10, "checkpoint_count": 3})
        check(st.get("mode") == "playing", f"{name}: playback loaded ({st})")
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "CONNECTED" and rd.get("image_size") == size and rd.get("base") == "F8"
              and rd.get("pointer") == 0 and (rd.get("ipl") or {}).get("boots") is True,
              f"{name}: the replay image is mounted ({rd})")
        rd0 = rd
        check(_goto(emu, 40) in ("none", "checkpoint"), f"{name}: forward to frame 40")
        sf = _goto(emu, 33)
        check(sf == "checkpoint", f"{name}: back to frame 33 from a checkpoint ({sf})")
        check(_goto(emu, frames - 5) in ("none", "checkpoint"), f"{name}: forward near the end")
        # první kontrolní bod (snímek 0) se při ředění drží: návrat na 5 jde z něj
        sf = _goto(emu, 5)
        check(sf in ("checkpoint", "restart"), f"{name}: back to frame 5 ({sf})")
        _rd_run_to_end(emu, name, frames)
        _rd_host_back(emu, name, before, keys, settings, other, 5)

        # bez kontrolních bodů: návrat = restart přehrání, obraz záznamu znovu nasazený
        st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True, "checkpoint_interval": 0})
        check(st.get("mode") == "playing", f"{name}: playback without checkpoints loaded ({st})")
        check(_goto(emu, 40) in ("none", "checkpoint"), f"{name}: forward to frame 40 again")
        sf = _goto(emu, 5)
        check(sf == "restart", f"{name}: back to frame 5 restarts the playback ({sf})")
        rd = emu.call("media_state").get("romdisk") or {}
        check(rd.get("state") == "CONNECTED" and rd.get("image_size") == size and rd.get("base") == "F8"
              and rd.get("path") == rd0.get("path") and (rd.get("ipl") or {}).get("boots") is True,
              f"{name}: after the restart the replay image is mounted ({rd})")
        _rd_run_to_end(emu, name, frames)
        # ukazatel hostitele pokračuje: po 5 a 1 přečteném bajtu sedmý bajt jeho obrazu
        _rd_host_back(emu, name, dict(before, pointer=6), keys, settings, other, 6)
    finally:
        emu.close()
    check((cfg / "other.rom").read_bytes() == other, f"{name}: host image file unchanged")
    # INI zapsané při ukončení (bez --no-save-ini) jako u profilu bez přehrání
    keys = (("ROMDISK", "state"), ("ROMDISK", "filepath"), ("ROMDISK", "base"), ("ROMDISK", "mzf_loader"),
            ("UNICARD", "boot_srom"))
    got, ref = _ini_values(ini, keys), _ini_values(ini_ref, keys)
    check(got == ref and ref[0] == "CONNECTED" and ref[2] == "A8",
          f"{name}: INI saved at exit as without the playback ({got} != {ref})")


def romdisk_phase(exe, tmp):
    """ROM Disk v záznamu: přenositelnost bez zdrojového souboru a profilu, návrat obrazu hostitele."""
    print("Phase 5: ROM disk image in the replay (SRAM image)")
    src = tmp / "rd.rom"
    make_romdisk_image(src)
    rec = tmp / "romdisk.mzr"
    cfg, _ = rd_record(exe, tmp, "rd-rec", "state = CONNECTED\nfilepath = rd.rom\n", [src], RD_FRAMES, rec, 0x55)
    (cfg / "rd.rom").unlink()
    rd_verify_fresh(exe, tmp, "rd-fresh", rec, RD_FRAMES)
    rd_manifest(rec, src.stat().st_size, sha(src))
    rd_play_other_profile(exe, tmp, rec, RD_FRAMES, src.stat().st_size, "rd", False)

    print("Phase 6: ROM disk with our MZF loader")
    mzf = tmp / "prog.mzf"
    make_loader_mzf(mzf)
    rec2 = tmp / "romdisk-loader.mzr"
    cfg2, rd = rd_record(exe, tmp, "rdl-rec", "state = CONNECTED\nfilepath = prog.mzf\nmzf_loader = 1\n", [mzf],
                         RD_LOADER_FRAMES, rec2, 0xC3)
    check((rd.get("mzf") or {}).get("loader") is True, f"rdl-rec: image with our loader ({rd.get('mzf')})")
    size2 = rd.get("image_size")
    (cfg2 / "prog.mzf").unlink()
    rd_verify_fresh(exe, tmp, "rdl-fresh", rec2, RD_LOADER_FRAMES)
    with zipfile.ZipFile(rec2) as z:
        img = z.read("media/romdisk.bin")
    rd_manifest(rec2, size2, hashlib.sha256(img).hexdigest())
    check(img[9 + 0xA5:] == mzf.read_bytes(), "rdl: the stored image carries the whole MZF after the loader")
    rd_play_other_profile(exe, tmp, rec2, RD_LOADER_FRAMES, size2, "rdl", True)

    print("Phase 7: damaged ROM disk item is refused before the first frame")
    bad = tmp / "romdisk-bad.mzr"
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(bad, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            data = zi.read(it.filename)
            if it.filename == "media/romdisk.bin":
                data = data[:100] + bytes([data[100] ^ 0x01]) + data[101:]
            zo.writestr(it.filename, data)
    code, res = cli(exe, tmp, "rd-bad", ["--replay", bad, "--replay-verify"])
    log = (tmp / "rd-bad" / "emu.log").read_text(encoding="utf-8", errors="replace")
    check(code != 0 and "media/romdisk.bin" in log and (res or {}).get("reason") != "replay_end",
          f"damaged ROM disk image refused ({code}, {res})")
    nodep = tmp / "romdisk-noitem.mzr"
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(nodep, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            if it.filename == "media/romdisk.bin":
                continue
            data = zi.read(it.filename)
            if it.filename == "manifest.json":
                m = json.loads(data)
                m["media"] = [x for x in m["media"] if x["slot"] != "romdisk"]
                data = json.dumps(m).encode()
            zo.writestr(it.filename, data)
    code, res = cli(exe, tmp, "rd-noitem", ["--replay", nodep, "--replay-verify"])
    log = (tmp / "rd-noitem" / "emu.log").read_text(encoding="utf-8", errors="replace")
    check(code != 0 and "romdisk" in log and (res or {}).get("reason") != "replay_end",
          f"version 2 without the ROM disk item refused ({code}, {res})")
    v1 = tmp / "romdisk-v1.mzr"
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(v1, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            data = zi.read(it.filename)
            if it.filename == "manifest.json":
                m = json.loads(data)
                m["version"] = 1
                data = json.dumps(m).encode()
            zo.writestr(it.filename, data)
    code, res = cli(exe, tmp, "rd-v1", ["--replay", v1, "--replay-verify"])
    log = (tmp / "rd-v1" / "emu.log").read_text(encoding="utf-8", errors="replace")
    check(code != 0 and "romdisk" in log and (res or {}).get("reason") != "replay_end",
          f"version 1 with the ROM disk item refused ({code}, {res})")


def main():
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe()
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_replay_media_"))
    ok = False
    try:
        # --romdisk-only: jen fáze ROM disku (ladění)
        if "--romdisk-only" not in sys.argv[1:]:
            mzf = tmp / "tape.mzf"
            dsk = tmp / "disk.dsk"
            make_mzf(mzf)
            make_dsk(dsk)
            rec = tmp / "media.mzr"
            record(exe, tmp, rec, mzf, dsk)
            inspect(rec, mzf, dsk)
            verify(exe, tmp, rec)
            play_pipe(exe, tmp, rec, mzf, dsk)
        romdisk_phase(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
