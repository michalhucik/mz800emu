#!/usr/bin/env python3
"""E2E test dávkového zápisu do regionů (regions_write_multi) na rovinách PCG MZ-1500.

Okno PCG Editor zapisuje znaky do stroje jedním příkazem fronty pro všechny tři roviny
(DBGAPI_CMD_REGIONS_WRITE_MULTI). Okno se přes MCP řídit nedá, proto test prověří příkaz
přes záznam vstupů (replay), kde se přehraje stejnou obsluhou jako zápis z okna:

  1  mz1500emu: pauza, reset, 50 snímků; procesor na JR $ s DI, buňka (0, 0) obrazovky
     ukazuje znak PCG 04Ch (pozadí 1, vrstva PCG zapnutá); 5 snímků; záznam; tři region_write
     do rovin pcg_1500 (sub_id 0, 1, 2) na offset znaku 04Ch * 8 s vlastním vzorem;
     10 snímků; konec záznamu
  2  původní záznam: --replay-verify skončí kódem 0
  3  kopie záznamu, kde jsou tři události regions_write nahrazené jednou událostí
     regions_write_multi se třemi položkami a "refresh":0 (stejné f a at jako první):
     --replay-verify kód 0; přehrání v novém procesu a region_read tří rovin = vzor
  4  totéž s "refresh":1 (vynucené překreslení obrazu nesmí změnit otisk stavu): kód 0
  5  zápis za běhu emulace: přehrání obou kopií (refresh 0 a 1) při rychlosti 100 % s video
     záznamem (časová základna emulace). Událost se provede na hranici snímku za běhu, stejně
     jako příkaz okna na konci snímku. S "refresh":1: roviny = vzor, bod buňky (0, 0) má barvu
     indexu vzoru, číslo snímku emulátoru (get_raster_pos) i počet snímků videa jsou stejné
     jako bez překreslení a počítadlo zveřejněných obrazů (last_screen_id) je o jedna vyšší:
     vynucené překreslení zveřejní obraz hned (framebuffer_screen_done()), emulovaný snímek
     nepřidá. (Po skončení přehrání ukazuje bod buňky vzor i u kopie bez překreslení - čím
     se obraz obnoví, test neurčuje -, takže bod sám o překreslení za běhu nerozhoduje;
     rozhoduje zveřejněný obraz navíc.)
  6  kopie s jedním změněným bajtem dat v dávce: --replay-verify kód 4 (rozdíl v otisku)

Procesy běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import json
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_replay import cli  # noqa: E402 - bezhlavý běh --replay do konce procesu

#: Znak, do kterého se zapisuje.
_CODE = 0x04C
#: Vlastní vzor: osm bajtů pro každou rovinu (modrá, červená, zelená).
_PATTERN = [
    bytes([0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81]),
    bytes([0xFF, 0x81, 0xBD, 0xA5, 0xA5, 0xBD, 0x81, 0xFF]),
    bytes([0x0F, 0x1E, 0x3C, 0x78, 0xF0, 0xE1, 0xC3, 0x87]),
]
#: Nejdelší čekání na konec přehrávání [ms].
_WAIT_MS = 20000
#: Smyčka procesoru v RAM (JR $).
_LOOP = 0x2000
#: Levý horní bod plochy obrazu ve snímku get_frame_screenshot_raw (MZ-1500), jako test_mz1500_pcg_colors.
_CANVAS_X, _CANVAS_Y = 32, 16
#: Barva bodu (0, 0) buňky se znakem vzoru: modrá 1, červená 1, zelená 0 = index 3, paleta po resetu
#: identita, standardní schéma (STD_RGB[3] v test_mz1500_pcg_colors.py).
_RGB_PATTERN = "f054cc"
#: Barva pozadí 1 buňky (STD_RGB[1]), dokud jsou body znaku nulové (index 0 je průhledný).
_RGB_BACKGROUND = "008ce8"


def _planes(emu):
    """ID regionů rovin PCG: seznam pro sub_id 0, 1, 2."""
    reg = {(r["kind"], r.get("sub_id", 0)): r["id"] for r in emu.call("regions_list").get("regions") or []}
    for p in range(3):
        check(("pcg_1500", p) in reg, f"PCG plane region sub_id {p} exists")
    return [reg[("pcg_1500", p)] for p in range(3)]


def _read_char(emu, ids):
    """Bajty znaku _CODE ve třech rovinách."""
    out = []
    for rid in ids:
        d = emu.call("region_read", {"region_id": rid, "offset": _CODE * 8, "length": 8})
        out.append(base64.b64decode(d["data_b64"]))
    return out


def _pixel00(emu):
    """RGB (hex) bodu (0, 0) plochy obrazu v posledním zveřejněném snímku."""
    r = emu.call("get_frame_screenshot_raw")
    if not r.get("available"):
        raise TestFailure("framebuffer is not available")
    data = base64.b64decode(r["data_b64"])
    o = (_CANVAS_Y * r["width"] + _CANVAS_X) * r["bytes_per_pixel"]
    return data[o:o + 3].hex()


def _show_char(emu):
    """Procesor na JR $ bez přerušení; buňka (0, 0) ukazuje znak PCG _CODE (pozadí 1), vrstva PCG zapnutá."""
    reg = {(r["kind"], r.get("sub_id", 0)): r["id"] for r in emu.call("regions_list").get("regions") or []}
    emu.call("mem_write", {"addr": _LOOP, "data_hex": "18fe"})
    emu.call("set_register", {"reg": "PC", "value": _LOOP})
    emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
    chars = bytes(1024) + bytes([_CODE & 0xFF]) + bytes(1023)
    attr = bytes([0x71]) + bytes(1023) + bytes([0x08 | (_CODE >> 2 & 0xC0)]) + bytes(1023)
    emu.call("region_write", {"region_id": reg[("vram_700_char", 0)], "offset": 0,
                              "data_b64": base64.b64encode(chars).decode()})
    emu.call("region_write", {"region_id": reg[("vram_700_attr", 0)], "offset": 0,
                              "data_b64": base64.b64encode(attr).decode()})
    emu.call("io_write", {"port": 0xF0, "value": 0x01})


def record(exe, tmp, rec):
    """Záznam se třemi zápisy debuggeru do rovin."""
    print("Recording three region_write events")
    d = tmp / "rec"
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        emu.call("run", {"frames": 50})
        emu.call("pause")
        _show_char(emu)
        emu.call("run", {"frames": 5})
        check(_pixel00(emu) == _RGB_BACKGROUND, "before the write the cell shows the background (character dots are 0)")
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10,
                                              "description": "pcg write multi"})
        check(st.get("mode") == "recording", f"recording started on MZ-1500 ({st})")
        ids = _planes(emu)
        for p in range(3):
            emu.call("region_write", {"region_id": ids[p], "offset": _CODE * 8,
                                      "data_b64": base64.b64encode(_PATTERN[p]).decode()})
        emu.call("run", {"frames": 10})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
        check(_read_char(emu, ids) == _PATTERN, "planes hold the pattern at the end of the recording")
    finally:
        emu.close()


def events_of(rec):
    """Řádky inputs.jsonl jako slovníky."""
    with zipfile.ZipFile(rec) as z:
        return [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]


def rewrite(rec, out, refresh, flip_byte=False):
    """Kopie záznamu: tři regions_write -> jedna regions_write_multi na místě první."""
    events = events_of(rec)
    writes = [e for e in events if e.get("k") == "dbg" and e.get("cmd") == "regions_write"]
    check(len(writes) == 3, f"three regions_write events recorded ({len(writes)})")
    items = []
    for e in writes:
        a = e["args"]
        items.append({"kind": a["kind"], "sub_id": a["sub_id"], "offset": a["offset"], "data": a["data"]})
    if flip_byte:
        data = bytearray(bytes.fromhex(items[1]["data"]))
        data[0] ^= 0x01
        items[1]["data"] = data.hex()
    multi = {"f": writes[0]["f"], "at": writes[0]["at"], "k": "dbg", "cmd": "regions_write_multi",
             "args": {"items": items, "refresh": refresh}}
    lines = []
    for e in events:
        if e is writes[0]:
            lines.append(json.dumps(multi, separators=(",", ":")))
        elif e in writes[1:]:
            continue
        else:
            lines.append(json.dumps(e, separators=(",", ":")))
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            data = zi.read(it.filename)
            if it.filename == "inputs.jsonl":
                data = ("\n".join(lines) + "\n").encode()
            zo.writestr(it.filename, data)
    check(sum(1 for e in events_of(out) if e.get("cmd") == "regions_write_multi") == 1
          and not any(e.get("cmd") == "regions_write" for e in events_of(out)),
          f"{out.name}: one regions_write_multi event, no regions_write")


def play(exe, tmp, rec):
    """Přehrání v novém procesu; vrátí bajty znaku ve třech rovinách."""
    d = tmp / ("play_" + rec.stem)
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", f"playback of {rec.name} started")
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": _WAIT_MS}, timeout=_WAIT_MS / 1000 + 10)
        check((w.get("record") or {}).get("reason") == "replay_end", f"playback of {rec.name} ended")
        st = emu.call("replay_status")
        check(st.get("outcome") == "ended" and st.get("deviated") is False, f"outcome ended ({st.get('outcome_message')})")
        return _read_char(emu, _planes(emu))
    finally:
        emu.close()


def play_running(exe, tmp, rec):
    """Přehrání při 100 % s video záznamem; vrátí stav po konci přehrání.

    Slovník: planes (bajty znaku ve třech rovinách), frame (get_raster_pos frame_number),
    stop_frame (snímek konce přehrání z wait_stop), screen_id (přírůstek last_screen_id =
    počet obrazů zveřejněných od zahájení přehrání), pixel (RGB bodu (0, 0) plochy obrazu),
    video_frames (snímky videa).

    last_screen_id počítá obrazy za celý běh procesu, i ty před pause; kolik snímků
    proběhne mezi startem emulátoru a pause, závisí na reálném čase (pod zátěží
    souběžných testů víc). Proto se počítá přírůstek od pause.
    """
    d = tmp / ("run_" + rec.stem)
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("pause")
        screen_id0 = emu.call("get_frame_framebuffer_info")["last_screen_id"]
        emu.call("set_speed", {"mode": "normal"})
        play_run = emu.call("get_state")["run_seq"] + 1
        v = emu.call("videorec_start", {"path": str(d / "video.avi")})
        check(v.get("supported") is True, f"video recording is supported ({rec.name})")
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", f"playback of {rec.name} at 100 % started")
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": _WAIT_MS}, timeout=_WAIT_MS / 1000 + 10)
        rec_stop = w.get("record") or {}
        check(rec_stop.get("reason") == "replay_end", f"playback of {rec.name} at 100 % ended")
        out = {
            "planes": _read_char(emu, _planes(emu)),
            "frame": emu.call("get_raster_pos")["frame_number"],
            "stop_frame": rec_stop.get("frame"),
            "screen_id": emu.call("get_frame_framebuffer_info")["last_screen_id"] - screen_id0,
            "pixel": _pixel00(emu),
            "video_frames": emu.call("videorec_status").get("frames"),
        }
        emu.call("videorec_stop")
        print(f"  {rec.name}: {out['frame']=} {out['stop_frame']=} {out['screen_id']=} {out['pixel']=} {out['video_frames']=}")
        return out
    finally:
        emu.close()


def verify_code(exe, tmp, rec):
    """Kód --replay-verify a důvod z result.json."""
    code, res = cli(exe, tmp, "verify_" + rec.stem, ["--replay", rec, "--replay-verify"])
    return code, (res or {}).get("reason")


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_wm_"))
    ok = False
    try:
        rec = tmp / "orig.mzr"
        record(exe, tmp, rec)

        code, reason = verify_code(exe, tmp, rec)
        check(code == 0, f"original recording verifies (exit {code}, {reason})")

        multi0 = tmp / "multi0.mzr"
        rewrite(rec, multi0, 0)
        code, reason = verify_code(exe, tmp, multi0)
        check(code == 0, f"batch with refresh 0 verifies (exit {code}, {reason})")
        check(play(exe, tmp, multi0) == _PATTERN, "playback of the batch writes the pattern to all three planes")

        multi1 = tmp / "multi1.mzr"
        rewrite(rec, multi1, 1)
        code, reason = verify_code(exe, tmp, multi1)
        check(code == 0, f"batch with refresh 1 verifies, the forced redraw keeps the state hash (exit {code}, {reason})")

        # zápis za běhu: událost se provede na hranici snímku běžící emulace
        r0 = play_running(exe, tmp, multi0)
        r1 = play_running(exe, tmp, multi1)
        check(r1["planes"] == _PATTERN, "write while running: the planes hold the pattern")
        check(r1["pixel"] == _RGB_PATTERN, f"write while running: the cell shows the pattern color ({r1['pixel']})")
        check(r1["frame"] == r0["frame"] and r1["stop_frame"] == r0["stop_frame"],
              f"the forced redraw adds no emulated frame (frame {r0['frame']} / {r1['frame']}, "
              f"stop {r0['stop_frame']} / {r1['stop_frame']})")
        check(r1["video_frames"] == r0["video_frames"] and r0["video_frames"],
              f"the forced redraw adds no video frame ({r0['video_frames']} / {r1['video_frames']})")
        check(r1["screen_id"] == r0["screen_id"] + 1,
              f"the forced redraw publishes exactly one image while running "
              f"(last_screen_id increase since pause {r0['screen_id']} / {r1['screen_id']})")

        bad = tmp / "multibad.mzr"
        rewrite(rec, bad, 0, flip_byte=True)
        code, reason = verify_code(exe, tmp, bad)
        check(code == 4 and reason == "replay_desync", f"batch with one changed byte desyncs (exit {code}, {reason})")
        ok = True
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=110)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
