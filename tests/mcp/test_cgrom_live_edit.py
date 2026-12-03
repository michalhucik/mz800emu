#!/usr/bin/env python3
"""E2E test: úprava CG-ROM za běhu (zapisovatelný region ``cgrom``) na MZ-700 a MZ-800.

Region ``cgrom`` mění obě kopie CG-ROM (paměť ROM pro procesor a data, ze kterých kreslí
vykreslovač). Srovnání obrazu stojí na determinismu ze stejného snapshotu, ne na dvou snímcích
téhož běhu (kurzor monitoru bliká). Argument ``mz700`` nebo ``mz800`` vybere binárku
(``mz700emu-pal``, ``mz800emu``):

  a  pauza, reset, běh do monitoru (MZ-800: dokud ROM nezkopíruje CG-ROM do CG-RAM, pak ještě
     5 snímků); ``regions_list``: ``cgrom`` s ``writable`` true; z ``get_video_text_dump``
     znak (kód a sada), který je na obrazovce aspoň třikrát; snapshot ``S``
  b  větev A: načtení ``S``, 3 snímky, ``frame_hash`` (dvakrát; musí vyjít stejně)
  c  větev B: načtení ``S``, ``region_write`` do ``cgrom`` na offset znaku osm bajtů =
     bitová negace původních, 3 snímky, ``frame_hash``
  d  MZ-700: obraz B se liší od A (text se překreslil z upravené CG-ROM); MZ-800: obraz B je
     stejný jako A (MZ-800 kreslí z CG-RAM), region ``cgram_700`` stejný, ``cgrom`` ne, část
     ``rom`` otisku stroje (``machine_hash``) se liší
  e  snapshot: snapshot ``S1`` s úpravou; načtení ``S`` úpravu zahodí, načtení ``S1`` ji vrátí
  f  reset: úprava zůstane; MZ-800 po resetu zkopíruje upravený znak do CG-RAM (běh po 5
     snímcích, nejvýš 60)
  g  záznam vstupů začínající s neupravenou CG-ROM: zápis do ``cgrom`` (jiný znak) během
     záznamu, 10 snímků; ``--replay-verify`` kód 0; přehrání v novém procesu má zapsané bajty;
     kopie záznamu s jedním změněným bajtem zápisu: kód ``--replay-verify`` se jen vypíše
     (rozdíl v CG-ROM otisk přehrávání nemusí poznat), přehrání má změněné bajty
  h  jen MZ-700: záznam začínající s upravenou CG-ROM (bez zápisu během záznamu): přehrání
     v novém procesu má úpravu (nese ji snapshot na začátku záznamu)

Procesy běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka).
"""

import base64
import collections
import json
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_replay import cli  # noqa: E402 - bezhlavý běh --replay do konce procesu

#: Nejdelší čekání na konec přehrávání [ms].
_WAIT_MS = 20000
#: Nejvýš snímků čekání na kopii CG-ROM do CG-RAM po resetu (MZ-800).
_COPY_FRAMES_MAX = 60
#: Binárky podle argumentu.
_EXES = {"mz700": "mz700emu-pal", "mz800": "mz800emu"}


def _regions(emu):
    """ID regionů podle (druh, sub_id)."""
    return {(r["kind"], r.get("sub_id", 0)): r for r in emu.call("regions_list").get("regions") or []}


def _read(emu, kind, offset, length):
    """Bajty regionu podle druhu (sub_id 0)."""
    rid = _regions(emu)[(kind, 0)]["id"]
    return base64.b64decode(emu.call("region_read", {"region_id": rid, "offset": offset, "length": length})["data_b64"])


def _write(emu, kind, offset, data):
    """Zápis do regionu podle druhu (sub_id 0)."""
    rid = _regions(emu)[(kind, 0)]["id"]
    emu.call("region_write", {"region_id": rid, "offset": offset, "data_b64": base64.b64encode(data).decode()})


def _to_monitor(emu, is800):
    """Reset a běh do monitoru (MZ-800: až po kopii CG-ROM do CG-RAM)."""
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("reset")
    if is800:
        rom = _read(emu, "cgrom", 0, 0x1000)
        for _ in range(_COPY_FRAMES_MAX):
            emu.call("run", {"frames": 1})
            if _read(emu, "cgram_700", 0, 0x1000) == rom:
                break
        check(_read(emu, "cgram_700", 0, 0x1000) == rom, "the ROM copied the CG-ROM to the CG-RAM")
        emu.call("run", {"frames": 5})
    else:
        emu.call("run", {"frames": 30})


def _frequent_char(emu):
    """Offset v CG-ROM znaku (sada z bitu 7 atributu, kód), který je na obrazovce nejčastěji."""
    d = emu.call("get_video_text_dump")
    chars = base64.b64decode(d["chars_b64"])
    attrs = base64.b64decode(d["attributes_b64"])
    cnt = collections.Counter(((a >> 7) & 1, c) for c, a in zip(chars, attrs))
    (cset, code), n = cnt.most_common(1)[0]
    check(n >= 3, f"a character is at least three times on the screen ({cset}:{code:02X}h x {n})")
    return cset * 0x800 + code * 8


def _branch(emu, snap, write=None):
    """Načtení snapshotu, volitelný zápis do cgrom (offset, data), 3 snímky; vrátí otisk obrazu."""
    emu.call("snapshot_load_buffer", {"bytes_b64": snap})
    if write:
        _write(emu, "cgrom", write[0], write[1])
    emu.call("run", {"frames": 3})
    return emu.call("frame_hash")["image_sha256"]


def _rom_hash(emu):
    """Část rom otisku stroje."""
    return emu.call("machine_hash", {"parts": ["rom"]})["parts"]["rom"]


def _events(rec):
    """Řádky inputs.jsonl jako slovníky."""
    with zipfile.ZipFile(rec) as z:
        return [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]


def _flip_copy(rec, out):
    """Kopie záznamu s jedním změněným bajtem dat jediné události regions_write."""
    events = _events(rec)
    writes = [e for e in events if e.get("k") == "dbg" and e.get("cmd") == "regions_write"]
    check(len(writes) == 1, f"one regions_write event recorded ({len(writes)})")
    data = bytearray(bytes.fromhex(writes[0]["args"]["data"]))
    data[0] ^= 0x01
    writes[0]["args"]["data"] = data.hex()
    lines = [json.dumps(e, separators=(",", ":")) for e in events]
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            payload = zi.read(it.filename)
            if it.filename == "inputs.jsonl":
                payload = ("\n".join(lines) + "\n").encode()
            zo.writestr(it.filename, payload)
    return bytes(data)


def _play(exe, tmp, rec, offset):
    """Přehrání v novém procesu do konce; vrátí 8 bajtů cgrom na offsetu."""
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
        return _read(emu, "cgrom", offset, 8)
    finally:
        emu.close()


def _verify(exe, tmp, rec):
    """Kód --replay-verify a důvod z result.json."""
    code, res = cli(exe, tmp, "verify_" + rec.stem, ["--replay", rec, "--replay-verify"])
    return code, (res or {}).get("reason")


def run(machine):
    """Všechny kroky na jednom stroji. Vrací 0 PASS, 1 FAIL, 77 SKIP."""
    exe = _find_exe(_EXES[machine])
    if exe is None:
        print(f"SKIP: no {_EXES[machine]} binary found")
        return 77
    exe = Path(exe)
    is800 = machine == "mz800"
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix=f"cgrom_live_{machine}_"))
    ok = False
    try:
        d = tmp / "main"
        d.mkdir()
        emu = PipeEmu(exe, d)
        try:
            # a
            _to_monitor(emu, is800)
            cg = _regions(emu)[("cgrom", 0)]
            check(cg["writable"] is True, f"cgrom is writable ({cg})")
            off = _frequent_char(emu)
            orig = _read(emu, "cgrom", off, 8)
            new = bytes(b ^ 0xFF for b in orig)
            snap = emu.call("snapshot_save_buffer", {"description": "cgrom live edit"})["bytes_b64"]

            # b, c
            a1 = _branch(emu, snap)
            cgram_a = _read(emu, "cgram_700", 0, 0x1000) if is800 else None
            rom_a = _rom_hash(emu)
            a2 = _branch(emu, snap)
            check(a1 == a2, "branch A gives the same image twice (deterministic from the snapshot)")
            b = _branch(emu, snap, (off, new))
            check(_read(emu, "cgrom", off, 8) == new, "branch B: cgrom holds the written bytes")

            # d
            if is800:
                check(b == a1, "MZ-800: the image does not change (the text is drawn from the CG-RAM)")
                check(_read(emu, "cgram_700", 0, 0x1000) == cgram_a, "MZ-800: cgram_700 is unchanged")
                check(_rom_hash(emu) != rom_a, "MZ-800: the rom part of machine_hash changed")
            else:
                check(b != a1, "MZ-700: the image changed (the text is redrawn from the edited CG-ROM)")

            # e
            s1 = emu.call("snapshot_save_buffer", {"description": "cgrom edited"})["bytes_b64"]
            emu.call("snapshot_load_buffer", {"bytes_b64": snap})
            check(_read(emu, "cgrom", off, 8) == orig, "loading a snapshot without the edit restores the CG-ROM")
            emu.call("snapshot_load_buffer", {"bytes_b64": s1})
            check(_read(emu, "cgrom", off, 8) == new, "loading the snapshot with the edit brings the edit back")

            # f
            emu.call("reset")
            emu.call("run", {"frames": 5})
            check(_read(emu, "cgrom", off, 8) == new, "the edit survives a reset")
            if is800:
                for _ in range(_COPY_FRAMES_MAX // 5):
                    if _read(emu, "cgram_700", off, 8) == new:
                        break
                    emu.call("run", {"frames": 5})
                check(_read(emu, "cgram_700", off, 8) == new, "MZ-800: the ROM copied the edited character to the CG-RAM")

            # g: záznam začíná s neupravenou CG-ROM
            emu.call("snapshot_load_buffer", {"bytes_b64": snap})
            off2 = (off + 8) % 0x1000
            new2 = bytes(b ^ 0x5A for b in _read(emu, "cgrom", off2, 8))
            rec = tmp / "write.mzr"
            st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10, "description": "cgrom write"})
            check(st.get("mode") == "recording", f"recording started ({st})")
            _write(emu, "cgrom", off2, new2)
            emu.call("run", {"frames": 10})
            st = emu.call("replay_record_stop")
            check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")

            # h: záznam začíná s upravenou CG-ROM (jen MZ-700)
            rec_mod = None
            if not is800:
                emu.call("snapshot_load_buffer", {"bytes_b64": s1})
                rec_mod = tmp / "start_edited.mzr"
                st = emu.call("replay_record_start", {"path": str(rec_mod), "hash_interval": 10,
                                                      "description": "cgrom edited at start"})
                check(st.get("mode") == "recording", f"recording with the edited CG-ROM started ({st})")
                emu.call("run", {"frames": 10})
                st = emu.call("replay_record_stop")
                check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
        finally:
            emu.close()

        code, reason = _verify(exe, tmp, rec)
        check(code == 0, f"the recording with a CG-ROM write verifies (exit {code}, {reason})")
        check(_play(exe, tmp, rec, off2) == new2, "playback in a new process writes the CG-ROM")
        bad = tmp / "write_flipped.mzr"
        flipped = _flip_copy(rec, bad)
        code, reason = _verify(exe, tmp, bad)
        print(f"  --replay-verify of the copy with one changed byte: exit {code}, {reason}")
        check(_play(exe, tmp, bad, off2) == flipped, "playback of the changed copy writes the changed bytes")

        if rec_mod is not None:
            check(_play(exe, tmp, rec_mod, off) == new, "a recording that starts with the edited CG-ROM plays it back")
        ok = True
    except TestFailure as e:
        print(f"  FAIL: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main():
    emu_test_proc.install(deadline_s=110)
    if len(sys.argv) != 2 or sys.argv[1] not in _EXES:
        print("usage: test_cgrom_live_edit.py mz700|mz800")
        return 1
    return run(sys.argv[1])


if __name__ == "__main__":
    sys.exit(main())
