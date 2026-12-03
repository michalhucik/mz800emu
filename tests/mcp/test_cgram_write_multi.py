#!/usr/bin/env python3
"""E2E test dávkového zápisu do CG-RAM MZ-800 (regions_write_multi) s překreslením obrazu.

Okno Character Generator zapisuje upravené znaky do CG-RAM jedním příkazem fronty
(DBGAPI_CMD_REGIONS_WRITE_MULTI, "refresh":1). Okno se přes MCP řídit nedá, proto test
prověří příkaz přes záznam vstupů (replay), kde se přehraje stejnou obsluhou jako zápis z okna:

  1  mz800emu: pauza, reset, běh, dokud ROM nezkopíruje CG-ROM do CG-RAM (asi 16. snímek
     po resetu; region_read cgram_700 = cgrom), ještě 5 snímků; monitor stojí v režimu
     MZ-700 (DMD 08h). Znak buňky (0, 0) obrazovky (get_video_text_dump, sada podle bitu 7
     atributu); záznam; region_write do cgram_700 na offset toho znaku s vlastním vzorem;
     10 snímků; konec záznamu
  2  původní záznam: --replay-verify skončí kódem 0
  3  kopie záznamu, kde je událost regions_write nahrazená událostí regions_write_multi
     s jednou položkou a "refresh":0 (stejné f a at): --replay-verify kód 0; přehrání v novém
     procesu a region_read = vzor
  4  totéž s "refresh":1 (vynucené překreslení obrazu MZ-800 nesmí změnit otisk stavu): kód 0
  5  zápis za běhu emulace: přehrání obou kopií při rychlosti 100 % s video záznamem.
     S "refresh":1: CG-RAM = vzor, body (0, 0) a (1, 0) znaku v buňce (0, 0) mají barvu
     popředí a pozadí podle vzoru, číslo snímku i počet snímků videa jsou stejné jako bez
     překreslení a počítadlo zveřejněných obrazů (last_screen_id) je o jedna vyšší. (Po skončení
     přehrání ukazují body vzor i u kopie bez překreslení - čím se obraz obnoví, test neurčuje -,
     takže body samy o překreslení za běhu nerozhodují; rozhoduje zveřejněný obraz navíc.)
  6  kopie s jedním změněným bajtem dávky: --replay-verify kód 4 (rozdíl v otisku)

Geometrie snímku get_frame_screenshot_raw na MZ-800 (změřeno v prvním běhu testu): snímek
928 x 288 bodů, plocha obrazu začíná bodem (154, 46) (VIDEO_BORDER_LEFT_WIDTH,
VIDEO_BEAM_CANVAS_FIRST_ROW v mz800_video.h); v režimu MZ-700 má bod znaku dva body snímku
na šířku a jeden na výšku. Barvy standardního schématu: popředí 7 -> ffffff, pozadí 1 -> 008ce8
(atribut buňky 71h po startu).

Procesy běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz800emu).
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
# události záznamu a kód --replay-verify jako v testu dávkového zápisu PCG MZ-1500
from test_mz1500_pcg_write_multi import events_of, verify_code  # noqa: E402

#: Vlastní vzor znaku: bod (0, 0) svítí, bod (1, 0) ne (levý bod je bit 0).
_PATTERN = bytes([0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81])
#: Nejdelší čekání na konec přehrávání [ms].
_WAIT_MS = 20000
#: Levý horní bod plochy obrazu MZ-800 ve snímku get_frame_screenshot_raw.
_CANVAS_X, _CANVAS_Y = 154, 46
#: Barva popředí (atribut 71h: barva 7) a pozadí (barva 1) ve standardním schématu.
_RGB_INK, _RGB_PAPER = "ffffff", "008ce8"
#: Nejvíc snímků po resetu, než ROM zkopíruje CG-ROM do CG-RAM.
_COPY_FRAMES_MAX = 60


def _regions(emu):
    """ID regionů podle (druh, sub_id)."""
    return {(r["kind"], r.get("sub_id", 0)): r["id"] for r in emu.call("regions_list").get("regions") or []}


def _read(emu, rid, offset, length):
    """Bajty regionu."""
    return base64.b64decode(emu.call("region_read", {"region_id": rid, "offset": offset, "length": length})["data_b64"])


def _pixel(emu, x, y):
    """RGB (hex) bodu snímku v posledním zveřejněném obrazu."""
    r = emu.call("get_frame_screenshot_raw")
    if not r.get("available"):
        raise TestFailure("framebuffer is not available")
    data = base64.b64decode(r["data_b64"])
    o = (y * r["width"] + x) * r["bytes_per_pixel"]
    return data[o:o + 3].hex()


def _dots(emu):
    """Barvy bodů (0, 0) a (1, 0) znaku v buňce (0, 0) obrazovky."""
    return _pixel(emu, _CANVAS_X, _CANVAS_Y), _pixel(emu, _CANVAS_X + 2, _CANVAS_Y)


def _cell0_offset(emu):
    """Offset znaku buňky (0, 0) v CG-RAM: sada podle bitu 7 atributu, kód z textové VRAM."""
    d = emu.call("get_video_text_dump")
    code = base64.b64decode(d["chars_b64"])[0]
    attr = base64.b64decode(d["attributes_b64"])[0]
    return (attr >> 7) * 0x800 + code * 8


def record(exe, tmp, rec):
    """Záznam s jedním zápisem debuggeru do CG-RAM; vrátí offset zapsaného znaku."""
    print("Recording one region_write event to the CG-RAM")
    d = tmp / "rec"
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        reg = _regions(emu)
        check(("cgram_700", 0) in reg and ("cgrom", 0) in reg, "regions cgram_700 and cgrom exist")
        rom = _read(emu, reg[("cgrom", 0)], 0, 0x1000)
        for _ in range(_COPY_FRAMES_MAX):
            emu.call("run", {"frames": 1})
            if _read(emu, reg[("cgram_700", 0)], 0, 0x1000) == rom:
                break
        check(_read(emu, reg[("cgram_700", 0)], 0, 0x1000) == rom, "the ROM copied the CG-ROM to the CG-RAM")
        emu.call("run", {"frames": 5})
        check(emu.call("get_periph_gdg").get("regDMD") == 0x08, "the monitor waits in the MZ-700 mode (DMD 08h)")
        off = _cell0_offset(emu)
        check(_read(emu, reg[("cgram_700", 0)], off, 8) != _PATTERN, "the character of cell (0, 0) differs from the pattern")
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10, "description": "cgram write multi"})
        check(st.get("mode") == "recording", f"recording started on MZ-800 ({st})")
        emu.call("region_write", {"region_id": reg[("cgram_700", 0)], "offset": off,
                                  "data_b64": base64.b64encode(_PATTERN).decode()})
        emu.call("run", {"frames": 10})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
        check(_read(emu, reg[("cgram_700", 0)], off, 8) == _PATTERN, "the CG-RAM holds the pattern at the end of the recording")
        return off
    finally:
        emu.close()


def rewrite(rec, out, refresh, flip_byte=False):
    """Kopie záznamu: regions_write -> regions_write_multi s jednou položkou na tomtéž místě."""
    events = events_of(rec)
    writes = [e for e in events if e.get("k") == "dbg" and e.get("cmd") == "regions_write"]
    check(len(writes) == 1, f"one regions_write event recorded ({len(writes)})")
    a = writes[0]["args"]
    item = {"kind": a["kind"], "sub_id": a["sub_id"], "offset": a["offset"], "data": a["data"]}
    if flip_byte:
        data = bytearray(bytes.fromhex(item["data"]))
        data[3] ^= 0x01
        item["data"] = data.hex()
    multi = {"f": writes[0]["f"], "at": writes[0]["at"], "k": "dbg", "cmd": "regions_write_multi",
             "args": {"items": [item], "refresh": refresh}}
    lines = [json.dumps(multi if e is writes[0] else e, separators=(",", ":")) for e in events]
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            data = zi.read(it.filename)
            if it.filename == "inputs.jsonl":
                data = ("\n".join(lines) + "\n").encode()
            zo.writestr(it.filename, data)
    check(sum(1 for e in events_of(out) if e.get("cmd") == "regions_write_multi") == 1
          and not any(e.get("cmd") == "regions_write" for e in events_of(out)),
          f"{out.name}: one regions_write_multi event, no regions_write")


def play(exe, tmp, rec, off):
    """Přehrání v novém procesu; vrátí bajty znaku v CG-RAM."""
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
        return _read(emu, _regions(emu)[("cgram_700", 0)], off, 8)
    finally:
        emu.close()


def play_running(exe, tmp, rec, off):
    """Přehrání při 100 % s video záznamem; vrátí stav po konci přehrání.

    Slovník: char (bajty znaku v CG-RAM), frame (get_raster_pos frame_number), stop_frame
    (snímek konce přehrání z wait_stop), screen_id (přírůstek last_screen_id od pause), dots
    (barvy bodů (0, 0) a (1, 0) buňky (0, 0)), video_frames (snímky videa). Přírůstek
    last_screen_id se počítá od pause, protože počet snímků před pause závisí na reálném čase.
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
            "char": _read(emu, _regions(emu)[("cgram_700", 0)], off, 8),
            "frame": emu.call("get_raster_pos")["frame_number"],
            "stop_frame": rec_stop.get("frame"),
            "screen_id": emu.call("get_frame_framebuffer_info")["last_screen_id"] - screen_id0,
            "dots": _dots(emu),
            "video_frames": emu.call("videorec_status").get("frames"),
        }
        emu.call("videorec_stop")
        print(f"  {rec.name}: {out['frame']=} {out['stop_frame']=} {out['screen_id']=} {out['dots']=} {out['video_frames']=}")
        return out
    finally:
        emu.close()


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="cgram_wm_"))
    ok = False
    try:
        rec = tmp / "orig.mzr"
        off = record(exe, tmp, rec)

        code, reason = verify_code(exe, tmp, rec)
        check(code == 0, f"original recording verifies (exit {code}, {reason})")

        multi0 = tmp / "multi0.mzr"
        rewrite(rec, multi0, 0)
        code, reason = verify_code(exe, tmp, multi0)
        check(code == 0, f"batch with refresh 0 verifies (exit {code}, {reason})")
        check(play(exe, tmp, multi0, off) == _PATTERN, "playback of the batch writes the pattern to the CG-RAM")

        multi1 = tmp / "multi1.mzr"
        rewrite(rec, multi1, 1)
        code, reason = verify_code(exe, tmp, multi1)
        check(code == 0, f"batch with refresh 1 verifies, the forced redraw keeps the state hash (exit {code}, {reason})")

        # zápis za běhu: událost se provede na hranici snímku běžící emulace
        r0 = play_running(exe, tmp, multi0, off)
        r1 = play_running(exe, tmp, multi1, off)
        check(r1["char"] == _PATTERN, "write while running: the CG-RAM holds the pattern")
        check(r1["dots"] == (_RGB_INK, _RGB_PAPER), f"write while running: the screen shows the pattern ({r1['dots']})")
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
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: no mz800emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
