#!/usr/bin/env python3
"""E2E test: média s diakritikou v cestě (krok S29).

Všechny soubory leží v adresáři ``pásky-ř`` a mají jména s diakritikou.
Cesty z UI, příkazové řádky, INI i MCP jsou v UTF-8; emulátor po
``i18n_init()`` (``setlocale(LC_ALL, "")`` z libintl) má na Windows locale
CRT podle prostředí: s ``LANG=...UTF-8`` (shell MSYS2, ``make test``)
v UTF-8, bez ``LANG`` / ``LC_*`` v kódové stránce ANSI (změřeno v krocích
S31 a S32). Dřív knihovna generic_driver, kazeta, Quick Disk a RAM disk
převáděly cestu do kódové stránky ANSI (``baseui_tools_file_open()``,
``baseui_tools_file_access()``), takže se soubor s locale CRT v UTF-8
(nebo se znaky mimo kódovou stránku) neotevřel nebo se tvářil jako
chráněný proti zápisu.

  A  ``--cmt díl-č.mzf``: páska vložená (jméno pásky ``díl-č.mzf``, blok DIL);
  B  MCP ``cmt_tape_import`` souboru s diakritikou do vložené pásky;
  C  MCP ``cmt_record`` do souboru s diakritikou (zkouška zapisovatelnosti
     cesty), pak STOP;
  D  MCP ``media_insert`` disketa ``disk-č.dsk`` (FDC0, uložení CACHED):
     vložená, zapisovatelná;
  E  MCP ``media_insert`` Quick Disk ``qd-č.mzq``: vložený, ``ro=False``
     platí (dřív zkouška W_OK selhala a obraz byl chráněný proti zápisu);
  F  MCP ``snapshot_save`` / ``snapshot_load`` do ``stav-č.mzs`` (minizip-ng
     převádí UTF-8 sám; hlídá, že to platí i dál);
  G  MCP ``media_run_mzf`` souboru ``díl-č.mzf`` (načtení přes CMT hack).

RAM disk pokrývá ``ramdisk-backup-path`` (C test), import v okně kazety
``ui-cmt-dialogs``. Proces běží izolovaně (dočasný ``--cfg-dir``,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, check  # noqa: E402
from test_media_qd import QD_IMAGE_SIZE  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402
from test_state_rev import call_any  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _make_mzf(path, name):
    """MZF s jménem ``name`` (ASCII) a krátkým tělem."""
    body = bytes([0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    raw = name.encode("ascii") + b"\r"
    hdr[1:1 + len(raw)] = raw
    hdr[0x12:0x14] = len(body).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)


def _names(emu):
    """Jména bloků vložené pásky v pořadí pásky."""
    return [b.get("name") for b in emu.call("cmt_tape_list").get("blocks") or []]


def _slot(emu, name):
    """Stav slotu ``name`` z media_state."""
    return next(s for s in emu.call("media_state")["slots"] if s["slot"] == name)


def _sc_a(emu, d):
    """A: --cmt (páska vložená při startu)."""
    tape = d / "díl-č.mzf"
    st = emu.call("get_periph_cmt")
    check(st["filled"] and _names(emu) == ["DIL"],
          f"A: tape inserted from {tape.name} (filled={st['filled']}, blocks {_names(emu)})")
    check(st["image_basename"] == tape.name, f"A: tape name {st['image_basename']!r}")


def _sc_b(emu, d):
    """B: cmt_tape_import na konec pásky (bez pásky do nové pásky)."""
    before = _names(emu)
    resp = call_any(emu, "cmt_tape_import", {"path": str(d / "druhý-ž.mzf")})
    check(resp.get("success"), f"B: import accepted ({resp.get('error')})")
    check(_names(emu) == before + ["DRUHY"], f"B: blocks {_names(emu)}")


def _sc_c(emu, d):
    """C: cmt_record do souboru (zkouška zapisovatelnosti cesty), pak STOP."""
    emu.call("cmt_transport", {"action": "eject"})
    rec = d / "nahrávka-č.wav"
    resp = call_any(emu, "cmt_record", {"path": str(rec)})
    check(resp.get("success") and "error" not in (resp.get("data") or {}),
          f"C: recording to {rec.name} armed ({resp.get('error') or resp.get('data')})")
    check(emu.call("get_periph_cmt").get("state") == "record", "C: CMT is recording")
    emu.call("cmt_transport", {"action": "stop"})


def _sc_d(emu, d):
    """D: media_insert diskety (FDC0, výchozí uložení CACHED)."""
    dsk = d / "disk-č.dsk"
    make_dsk(dsk)
    resp = call_any(emu, "media_insert", {"slot": "fdc0_fd0", "path": str(dsk), "ro": False})
    check(resp.get("success"), f"D: floppy inserted ({resp.get('error')})")
    s = _slot(emu, "fdc0_fd0")
    check(s["inserted"] and Path(s["path"]) == dsk and s["ro"] is False, f"D: floppy slot {s}")


def _sc_e(emu, d):
    """E: media_insert obrazu Quick Disku, zapisovatelný."""
    qd = d / "qd-č.mzq"
    qd.write_bytes(bytes(QD_IMAGE_SIZE))
    resp = call_any(emu, "media_insert", {"slot": "qd", "path": str(qd), "ro": False})
    check(resp.get("success"), f"E: Quick Disk inserted ({resp.get('error')})")
    s = _slot(emu, "qd")
    check(s["inserted"] and Path(s["path"]) == qd, f"E: Quick Disk slot {s}")
    check(s["ro"] is False, f"E: the image is writable (ro={s['ro']})")


def _sc_f(emu, d):
    """F: snapshot_save a snapshot_load."""
    snap = d / "stav-č.mzs"
    resp = call_any(emu, "snapshot_save", {"path": str(snap), "description": "S29"})
    check(resp.get("success") and snap.is_file(), f"F: snapshot saved ({resp.get('error')})")
    resp = call_any(emu, "snapshot_load", {"path": str(snap)})
    check(resp.get("success"), f"F: snapshot loaded ({resp.get('error')})")


def _sc_g(emu, d):
    """G: media_run_mzf (reset a start programu)."""
    tape = d / "díl-č.mzf"
    resp = call_any(emu, "media_run_mzf", {"path": str(tape)})
    data = resp.get("data") or {}
    check(resp.get("success") and data.get("size") == 2 and data.get("load_addr") == 0x1200,
          f"G: program started from {tape.name} ({resp.get('error') or data})")


#: Scénáře v pořadí běhu (G resetuje stroj, proto poslední).
_SCENARIOS = [
    ("A: --cmt with a path with diacritics", _sc_a),
    ("B: cmt_tape_import of a file with diacritics", _sc_b),
    ("C: cmt_record to a file with diacritics", _sc_c),
    ("D: media_insert of a floppy with diacritics (FDC0, cached)", _sc_d),
    ("E: media_insert of a Quick Disk image with diacritics", _sc_e),
    ("F: snapshot_save / snapshot_load with diacritics", _sc_f),
    ("G: media_run_mzf of an MZF file with diacritics", _sc_g),
]


def run(exe, tmp):
    """Scénáře A až G v jednom procesu (--cmt při startu); selhání sbírá, aby byl vidět každý scénář."""
    d = tmp / "pásky-ř"
    d.mkdir()
    _make_mzf(d / "díl-č.mzf", "DIL")
    _make_mzf(d / "druhý-ž.mzf", "DRUHY")
    cfg = tmp / "cfg"
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    failed = []
    emu = PipeEmu(exe, cfg, ini, ("--cmt", str(d / "díl-č.mzf")))
    try:
        emu.call("pause")
        for title, fn in _SCENARIOS:
            print(title)
            try:
                fn(emu, d)
                print("  ok")
            except TestFailure as e:
                print(f"  FAIL: {e}")
                failed.append(str(e))
    finally:
        emu.close()
    check(not failed, f"{len(failed)} scenario(s) failed: {'; '.join(failed)}")


def main():
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_utf8_media_"))
    ok = False
    try:
        run(exe, tmp)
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
