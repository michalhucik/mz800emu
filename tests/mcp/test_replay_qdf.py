#!/usr/bin/env python3
"""E2E: stav stopy QDF v otisku záznamu vstupů (část ``periph``).

Otisk stavu zahrnuje element ``track_io`` (čas a režim vysílače, rozpracované
CRC, pohyb hlavy) jen tehdy, když je v mechanice stopa QDF (snap_qdisk.c).

1. QDF: monitor ROM MZ-800 naformátuje disk (QF) a začne ukládat soubor (QS).
   Záznam začne uprostřed zápisu hlavičky souboru, interval otisků 1 snímek,
   a běží do konce QS a přes výpis QD.
2. Přehrání v novém procesu skončí bez rozjetí: stav stopy načtený ze
   startovního snapshotu dává v každém snímku týž otisk jako živý běh.
   Táž stopa na konci jako v záznamu.
3. Návrat přehrávání do čtení adresáře (QD, přes checkpoint) a nové dojetí
   do konce skončí také bez rozjetí.
4. Kopie záznamu se změněným rozpracovaným CRC vysílače ve startovním
   snapshotu hlásí rozjetí v části ``periph`` hned na prvním otisku.
5. MZQ: záznam QD nad obrazem MZQ. Kopie se změněným ``track_io`` se přehraje
   bez rozjetí: u MZQ se stav stopy do otisku nezapisuje, takže otisky
   záznamů z dřívějších verzí zůstávají platné.

Proces izolovaný (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se
jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import hashlib
import io
import json
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe  # noqa: E402
from test_qd_sio_qdf import _QWBYT, _SNAP_MS, qs  # noqa: E402

#: Čekání na konec přehrání: počet pokusů a délka jednoho (mez MCP je 25 s).
_WAIT_TRIES = 12
_WAIT_MS = 20000
#: Snímků záznamu, než se napíše QD (zápis QS skončí dávno předtím).
_QS_FRAMES = 1200
#: Snímek, na který se přehrání vrací: čtení adresáře příkazem QD.
_BACK_FRAME = 1232
#: Položka snapshotu se stavem Quick Disku.
_QDISK_XML = "devices/qdisk.xml"
#: Manifest snapshotu (nese součet obsahu ostatních položek).
_MANIFEST = "manifest.xml"


def start(exe, d, image=None, fmt=None, formatted=False):
    """Spustí emulátor v adresáři `d`; s `image` vloží nový obraz a vejde do monitoru."""
    d.mkdir()
    emu = Pipe(exe, d, [])
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        if image:
            emu.call("qd_new_image", {"path": str(image), "format": fmt, "formatted": formatted})
            emu.call("media_insert", {"slot": "qd", "path": str(image), "ro": False})
            emu.call("reset")
            emu.run(300)
            emu.call("input_send_key", {"key": "M"})
            emu.run(50)
    except Exception:
        emu.close()
        raise
    return emu


def track(emu, path, fmt):
    """Obsah disku v mechanice (kopie do nového souboru)."""
    emu.call("qd_save_as", {"path": str(path), "format": fmt})
    return path.read_bytes()


def wait_end(emu, run_seq):
    """Počká na zastavení běhu `run_seq` a vrátí stav záznamu.

    Rozjetí na startovním otisku skončí dřív, než se emulace rozběhne: běh
    `run_seq` pak nevznikne, proto se hlídá i režim záznamu.
    """
    for _ in range(_WAIT_TRIES):
        st = emu.call("replay_status")
        if st.get("mode") != "playing":
            return st
        w = emu.call("wait_stop", {"run_seq": run_seq, "timeout_ms": _WAIT_MS})
        if w.get("done"):
            return emu.call("replay_status")
    raise TestFailure("playback did not stop in time")


def play(exe, d, rec):
    """Přehraje záznam do konce v novém procesu; vrátí stav záznamu."""
    emu = start(exe, d)
    try:
        seq = emu.call("get_state")["run_seq"] + 1
        emu.call("replay_play", {"path": str(rec)})
        return wait_end(emu, seq)
    finally:
        emu.close()


def tamper_snapshot(data):
    """Snapshot se změněným `tx_crc` v elementu track_io a přepočteným součtem obsahu."""
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        parts = {i.filename: z.read(i.filename) for i in z.infolist()}

    def content_sum():
        # snapshot_io_compute_checksum(): obsah položek podle jména, bez manifestu
        h = hashlib.sha256()
        for name in sorted(n for n in parts if n != _MANIFEST):
            h.update(parts[name])
        return h.hexdigest().encode()

    old = content_sum()
    check(old in parts[_MANIFEST], "content checksum of the start snapshot matches the manifest")
    parts[_QDISK_XML], changed = re.subn(
        rb"(<tx_crc[^>]*>0x)([0-9A-Fa-f]{4})",
        lambda m: m.group(1) + b"%04X" % (int(m.group(2), 16) ^ 0x5A5A), parts[_QDISK_XML])
    check(changed == 1, f"start snapshot: tx_crc of track_io changed ({changed})")
    parts[_MANIFEST] = parts[_MANIFEST].replace(old, content_sum())
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for name, part in parts.items():
            z.writestr(name, part)
    return buf.getvalue()


def tamper(rec, out):
    """Kopie záznamu se změněným stavem stopy ve startovním snapshotu."""
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            data = zi.read(it.filename)
            zo.writestr(it.filename, tamper_snapshot(data) if it.filename == "start.mzs" else data)


def record_qdf(exe, tmp, rec):
    """Bod 1: záznam od prostředka zápisu hlavičky souboru; vrátí (stopa, počet snímků)."""
    print("QDF: recording from the middle of a write")
    emu = start(exe, tmp / "rec_qdf", tmp / "disk.qdf", "qdf")
    try:
        emu.type("QF\r", 100)
        emu.call("input_send_key", {"key": "Y", "frames": 10})
        emu.run(1500)
        emu.call("mem_write", {"addr": 0x2000, "data_hex": "1122334455"})
        qs(emu, "AAA", "2004", "2000", 2)
        bp = emu.call("bp_add", {"addr": _QWBYT})["id"]
        try:
            emu.call("run", {"frames": 400})
            pc = int(emu.call("get_registers")["PC"])
        finally:
            emu.call("bp_remove", {"id": bp})
        check(pc == _QWBYT, f"QS reaches the first written byte (PC {pc:04X}h)")
        emu.call("run", {"deadline": {"emulated_ms": _SNAP_MS}})
        before = emu.call("get_periph_qd")["image_position"]
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
        check(st.get("mode") == "recording", "recording started")
        emu.run(_QS_FRAMES)
        after = emu.call("get_periph_qd")["image_position"]
        print(f"  head position {before} -> {after}")
        emu.type("QD\r", 1200)
        check("AAA" in "\n".join(emu.screen()), "QD lists the recorded file")
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
        with zipfile.ZipFile(rec) as z:
            frames = int(json.loads(z.read("manifest.json"))["frames"])
        return track(emu, tmp / "rec.qdf", "qdf"), frames
    finally:
        emu.close()


def play_with_return(exe, tmp, rec, frames, want):
    """Body 2 a 3: stopa před koncem, návrat do čtení QD a znovu do konce."""
    emu = start(exe, tmp / "play_goto")
    try:
        emu.call("replay_play", {"path": str(rec), "pause_after_load": True})
        emu.run(frames - 2)
        st = emu.call("replay_status")
        check(st.get("frame") == frames - 2, f"playback at frame {st.get('frame')} of {frames}")
        check(track(emu, tmp / "play.qdf", "qdf") == want, "the replayed track equals the recorded one")
        # replay_goto bere číslo snímku stroje, ne snímek záznamu
        base = emu.call("state_observe", {"windows": []})["time"]["frame"] - st["frame"]
        emu.call("replay_goto", {"frame": base + _BACK_FRAME, "frame_ticks": 0})
        st = emu.call("replay_status")
        pos = emu.call("get_periph_qd")["image_position"]
        check(st.get("mode") == "playing" and st.get("frame") == _BACK_FRAME and pos > 0,
              f"returned to frame {st.get('frame')} inside the QD read (head {pos})")
        seq = emu.call("get_state")["run_seq"] + 1
        emu.call("run")
        st = wait_end(emu, seq)
        check(st.get("outcome") == "ended", f"after the return: {st.get('outcome_message')}")
    finally:
        emu.close()


def record_mzq(exe, tmp, rec):
    """Bod 5: záznam výpisu QD nad obrazem MZQ."""
    print("MZQ: recording")
    emu = start(exe, tmp / "rec_mzq", tmp / "disk.mzq", "mzq", True)
    try:
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
        check(st.get("mode") == "recording", "recording started")
        emu.type("QD\r", 600)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"recording saved ({st.get('outcome_message')})")
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=600)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_replay_qdf_"))
    ok = False
    try:
        rec = tmp / "qdf.mzr"
        want, frames = record_qdf(exe, tmp, rec)

        print("QDF: playback")
        st = play(exe, tmp / "play", rec)
        check(st.get("outcome") == "ended", f"playback: {st.get('outcome_message')}")
        play_with_return(exe, tmp, rec, frames, want)

        print("QDF: changed track state")
        bad = tmp / "qdf_bad.mzr"
        tamper(rec, bad)
        st = play(exe, tmp / "play_bad", bad)
        msg = st.get("outcome_message") or ""
        check(st.get("outcome") == "desync" and "frame 0 (periph)" in msg,
              f"changed CRC in progress is detected ({msg})")

        rec = tmp / "mzq.mzr"
        record_mzq(exe, tmp, rec)
        bad = tmp / "mzq_bad.mzr"
        tamper(rec, bad)
        st = play(exe, tmp / "play_mzq", bad)
        check(st.get("outcome") == "ended", f"MZQ: track state is not hashed ({st.get('outcome_message')})")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
