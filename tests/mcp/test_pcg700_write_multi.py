#!/usr/bin/env python3
"""E2E test dávkového zápisu do RAM karty PCG-700 na MZ-700 (regions_write_multi).

Okno Character Generator zapisuje upravené znaky RAM karty PCG-700 jedním příkazem fronty
(DBGAPI_CMD_REGIONS_WRITE_MULTI, "refresh":1) do regionu druhu device. Okno se přes MCP řídit
nedá, proto test prověří příkaz přes záznam vstupů (replay):

  1  mz700emu-pal: pauza, periph_attach pcg700, reset, 30 snímků (monitor čeká na vstup);
     záznam; region_write do regionu device karty (RAM karty, 2 KB, pořadí bitů CG-ROM) na
     offset kódu 81h sady 1 s vlastním vzorem; 10 snímků; konec záznamu
  2  původní záznam: --replay-verify skončí kódem 0
  3  kopie záznamu, kde je událost regions_write nahrazená událostí regions_write_multi
     s jednou položkou (druh device, sub_id karty) a "refresh":0: --replay-verify kód 0;
     přehrání v novém procesu (karta se připojí ze snímku záznamu) a region_read = vzor
  4  totéž s "refresh":1 (vynucené překreslení obrazu MZ-700 nesmí změnit otisk stavu): kód 0
  5  kopie s jedním změněným bajtem dávky: --replay-verify kód 4 (rozdíl v otisku)

Procesy běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz700emu-pal).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
# kód --replay-verify jako v testu dávkového zápisu PCG MZ-1500
from test_mz1500_pcg_write_multi import verify_code  # noqa: E402
# přepis záznamu na jednu událost regions_write_multi jako v testu CG-RAM MZ-800
from test_cgram_write_multi import rewrite  # noqa: E402

#: Vlastní vzor znaku (levý bod v bitu 0 jako CG-ROM).
_PATTERN = bytes([0x3C, 0x42, 0x81, 0xA5, 0x81, 0x99, 0x42, 0x3C])
#: Offset kódu 81h sady 1 v RAM karty (adresa (kód - 80h) * 8).
_OFFSET = (0x81 - 0x80) * 8
#: Nejdelší čekání na konec přehrávání [ms].
_WAIT_MS = 20000


def _device_region(emu):
    """Region RAM karty (druh device), nebo None."""
    dev = [r for r in emu.call("regions_list").get("regions") or [] if r["kind"] == "device"]
    return dev[0] if dev else None


def _read(emu, reg):
    """Bajty znaku vzoru v RAM karty."""
    return base64.b64decode(emu.call("region_read", {"region_id": reg["id"], "offset": _OFFSET, "length": 8})["data_b64"])


def record(exe, tmp, rec):
    """Záznam s jedním zápisem debuggeru do RAM karty."""
    print("Recording one region_write event to the PCG-700 RAM")
    d = tmp / "rec"
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("periph_attach", {"kind": "pcg700"})
        emu.call("reset")
        emu.call("run", {"frames": 30})
        emu.call("pause")
        reg = _device_region(emu)
        check(reg is not None and reg["size"] == 2048 and reg.get("writable") in (True, 1), f"device region of the card ({reg})")
        check(_read(emu, reg) != _PATTERN, "the character differs from the pattern before the write")
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10, "description": "pcg700 write multi"})
        check(st.get("mode") == "recording", f"recording started on MZ-700 ({st})")
        emu.call("region_write", {"region_id": reg["id"], "offset": _OFFSET, "data_b64": base64.b64encode(_PATTERN).decode()})
        emu.call("run", {"frames": 10})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
        check(_read(emu, reg) == _PATTERN, "the card RAM holds the pattern at the end of the recording")
    finally:
        emu.close()


def play(exe, tmp, rec):
    """Přehrání v novém procesu; vrátí bajty znaku v RAM karty (None = region karty není)."""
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
        reg = _device_region(emu)
        return _read(emu, reg) if reg else None
    finally:
        emu.close()


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="pcg700_wm_"))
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
        check(play(exe, tmp, multi0) == _PATTERN, "playback of the batch writes the pattern to the card RAM")

        multi1 = tmp / "multi1.mzr"
        rewrite(rec, multi1, 1)
        code, reason = verify_code(exe, tmp, multi1)
        check(code == 0, f"batch with refresh 1 verifies, the forced redraw keeps the state hash (exit {code}, {reason})")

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
    exe = _find_exe("mz700emu-pal")
    if exe is None:
        print("SKIP: no mz700emu-pal binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
