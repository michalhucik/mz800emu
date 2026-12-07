#!/usr/bin/env python3
"""E2E test: MCP ``media_eject`` a ``media_insert`` s neuložitelnými změnami a ``discard_unsaved``.

media-unsaved M1 (U1, U2). Vysunutí nebo výměna obrazu diskety, jehož
změny nejde uložit, se odmítne a obraz i změny zůstanou; argument
``discard_unsaved`` = true je zahodí. Dřív (master ``dd61bfc0f`` i 2.0.7)
se obraz vysunul a změny se ztratily.

Změna bez programu: DSK s chybnou délkou stopy v hlavičce (bajt 34h + 1).
Emulátor hlavičku při vložení opraví v kopii v paměti (režim cached) a tu
pak ukládá jako změnu (fdc_repair_dsk_header(), `memspec.updated`). Soubor
se pak nastaví jen pro čtení, takže uložení selže.

Případy (každý vlastní ``--cfg-dir``, emulátor v režimu MCP pipe):

  1  ``media_eject`` bez ``discard_unsaved`` se odmítne chybou
     ``Unsaved changes:`` se jménem souboru, mechanika drží obraz;
     ``media_insert`` jiného obrazu se odmítne stejně; po zpřístupnění
     souboru a ukončení emulátoru má soubor opravenou hlavičku (změna se
     neztratila);
  2  ``media_eject`` s ``discard_unsaved`` = true vysune a odpověď má
     ``discarded_unsaved: ["FDD 0"]``; soubor po ukončení beze změny;
  3  ``media_insert`` s ``discard_unsaved`` = true vymění obraz
     (``discarded_unsaved: ["FDD 0"]``), původní soubor po ukončení beze změny;
  4  ``media_eject`` s ``discard_unsaved`` = true a zapisovatelným
     souborem změnu uloží (``discarded_unsaved: []``);
  5  ``discard_unsaved`` jiného typu než bool = chyba parametru, nic se nemění;
  6  ``media_insert`` přes vložený obraz, nový soubor existuje, ale nejde
     otevřít (adresář místo souboru): chyba ``cannot be opened``, mechanika
     drží dosavadní obraz;
  7  přímý příkaz MCP s ``discard_unsaved`` se váže k médiu v okamžiku
     provedení (generace média, media_unsaved.h): po výměně A -> B se
     zahozením a vysunutí B se zahozením se obojí provede, i když B
     vložila předchozí výměna; A i B po ukončení beze změny.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import json
import os
import stat
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_insert_ini import _find_exe, _same, _INI_HEAD  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Offset délky stopy 0 v hlavičce DSK (Disk-Info, 34h).
_TSIZE0 = 0x34
#: Začátek chyby odmítnutí (dbgapi_unsaved_refusal()).
_REFUSED = "Unsaved changes:"


def call_raw(emu, cmd, data=None, timeout=30.0):
    """Pošle request a vrátí celou response (i neúspěšnou)."""
    emu.rid += 1
    rid = emu.rid
    req = {"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}
    emu.proc.stdin.write(json.dumps(req) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(timeout, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
    if resp is None:
        raise TestFailure(f"no response to {cmd} (emulator exit code: {emu.proc.poll()})")
    return resp


def slot(emu, name):
    """Položka slotu z ``media_state``."""
    st = emu.call("media_state")
    return next((s for s in st.get("slots") or [] if s.get("slot") == name), None)


def make_dirty_dsk(path):
    """DSK s chybnou délkou stopy 0: emulátor ji při vložení opraví a má co ukládat."""
    make_dsk(path)
    data = bytearray(path.read_bytes())
    data[_TSIZE0] = (data[_TSIZE0] + 1) & 0xFF
    path.write_bytes(bytes(data))
    return bytes(data)


def set_ro(path, ro):
    """Soubor jen pro čtení (Windows: atribut), nebo zpět zapisovatelný."""
    os.chmod(path, stat.S_IREAD if ro else (stat.S_IREAD | stat.S_IWRITE))


def start(exe, tmp, name):
    """Emulátor nad prázdným INI případu (bez ukládání INI)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "mz800emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    return cfg, PipeEmu(exe, cfg, ini)


def expect(cond, msg, fails):
    """Zapíše selhání, když podmínka neplatí."""
    if not cond:
        fails.append(msg)
        print(f"  FAIL: {msg}")


def case_refuse(exe, tmp, fails):
    print("Case 1: refused eject and replace, the change is saved at exit")
    cfg, emu = start(exe, tmp, "1-refuse")
    a = cfg / "a.dsk"
    b = cfg / "b.dsk"
    orig = make_dirty_dsk(a)
    make_dsk(b)
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        set_ro(a, True)
        r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0"})
        err = r.get("error") or ""
        expect(not r.get("success"), "eject is refused", fails)
        expect(err.startswith(_REFUSED) and "a.dsk" in err, f"eject error names the file: {err!r}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and s.get("inserted") and _same(s.get("path") or s.get("filepath"), str(a)),
               f"the image stays inserted: {s}", fails)
        r = call_raw(emu, "media_insert", {"slot": "fdc0_fd0", "path": str(b)})
        err = r.get("error") or ""
        expect(not r.get("success") and err.startswith(_REFUSED), f"replace is refused: {err!r}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and _same(s.get("path") or s.get("filepath"), str(a)), f"A stays inserted: {s}", fails)
        set_ro(a, False)
    finally:
        set_ro(a, False)
        emu.close()
    now = a.read_bytes()
    expect(len(now) == len(orig) and now[_TSIZE0] == (orig[_TSIZE0] - 1) & 0xFF,
           "after exit the file has the repaired header (the change was not lost)", fails)


def case_eject_discard(exe, tmp, fails):
    print("Case 2: eject with discard_unsaved")
    cfg, emu = start(exe, tmp, "2-eject-discard")
    a = cfg / "a.dsk"
    orig = make_dirty_dsk(a)
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        set_ro(a, True)
        d = emu.call("media_eject", {"slot": "fdc0_fd0", "discard_unsaved": True})
        expect(d.get("discarded_unsaved") == ["FDD 0"], f"discarded_unsaved: {d}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s is not None and not s.get("inserted"), f"ejected: {s}", fails)
    finally:
        set_ro(a, False)
        emu.close()
    expect(a.read_bytes() == orig, "after exit the file is unchanged", fails)


def case_insert_discard(exe, tmp, fails):
    print("Case 3: replace with discard_unsaved")
    cfg, emu = start(exe, tmp, "3-insert-discard")
    a = cfg / "a.dsk"
    b = cfg / "b.dsk"
    orig = make_dirty_dsk(a)
    make_dsk(b)
    b0 = b.read_bytes()
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        set_ro(a, True)
        d = emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(b), "discard_unsaved": True})
        expect(d.get("discarded_unsaved") == ["FDD 0"], f"discarded_unsaved: {d}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and _same(s.get("path") or s.get("filepath"), str(b)), f"B is inserted: {s}", fails)
        emu.call("media_eject", {"slot": "fdc0_fd0"})
    finally:
        set_ro(a, False)
        emu.close()
    expect(a.read_bytes() == orig, "after exit A is unchanged", fails)
    expect(b.read_bytes() == b0, "after exit B is unchanged", fails)


def case_discard_writable(exe, tmp, fails):
    print("Case 4: discard_unsaved with a writable file saves the change")
    cfg, emu = start(exe, tmp, "4-discard-writable")
    a = cfg / "a.dsk"
    orig = make_dirty_dsk(a)
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        d = emu.call("media_eject", {"slot": "fdc0_fd0", "discard_unsaved": True})
        expect(d.get("discarded_unsaved") == [], f"discarded_unsaved: {d}", fails)
    finally:
        emu.close()
    now = a.read_bytes()
    expect(now[_TSIZE0] == (orig[_TSIZE0] - 1) & 0xFF, "the change is saved", fails)


def case_bad_type(exe, tmp, fails):
    print("Case 5: discard_unsaved must be a boolean")
    cfg, emu = start(exe, tmp, "5-bad-type")
    a = cfg / "a.dsk"
    make_dsk(a)
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0", "discard_unsaved": "yes"})
        expect(not r.get("success") and "discard_unsaved" in (r.get("error") or ""),
               f"invalid type is an error: {r.get('error')!r}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and s.get("inserted"), "the image stays inserted", fails)
    finally:
        emu.close()


def case_unreadable_new(exe, tmp, fails):
    print("Case 6: replacing with a file that cannot be opened keeps the image")
    cfg, emu = start(exe, tmp, "6-unreadable")
    a = cfg / "a.dsk"
    make_dsk(a)
    bad = cfg / "dir.dsk"
    bad.mkdir()
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        r = call_raw(emu, "media_insert", {"slot": "fdc0_fd0", "path": str(bad)})
        expect(not r.get("success") and "cannot be opened" in (r.get("error") or ""),
               f"error: {r.get('error')!r}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and _same(s.get("path") or s.get("filepath"), str(a)), f"A stays inserted: {s}", fails)
    finally:
        emu.close()


def case_explicit_after_swap(exe, tmp, fails):
    print("Case 7: explicit discard_unsaved binds to the medium inserted at that time")
    cfg, emu = start(exe, tmp, "7-explicit-after-swap")
    a = cfg / "a.dsk"
    b = cfg / "b.dsk"
    orig_a = make_dirty_dsk(a)
    orig_b = make_dirty_dsk(b)
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        set_ro(a, True)
        d = emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(b), "discard_unsaved": True})
        expect(d.get("discarded_unsaved") == ["FDD 0"], f"replace: discarded_unsaved: {d}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and _same(s.get("path") or s.get("filepath"), str(b)), f"B is inserted: {s}", fails)
        # B vložené zapisovatelné (s opravenou hlavičkou jako změnou), pak jen pro čtení
        set_ro(b, True)
        r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0"})
        expect(not r.get("success") and (r.get("error") or "").startswith(_REFUSED),
               f"eject of B without discard is refused: {r.get('error')!r}", fails)
        d = emu.call("media_eject", {"slot": "fdc0_fd0", "discard_unsaved": True})
        expect(d.get("discarded_unsaved") == ["FDD 0"], f"eject: discarded_unsaved: {d}", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s is not None and not s.get("inserted"), f"ejected: {s}", fails)
    finally:
        set_ro(a, False)
        set_ro(b, False)
        emu.close()
    expect(a.read_bytes() == orig_a, "after exit A is unchanged", fails)
    expect(b.read_bytes() == orig_b, "after exit B is unchanged", fails)


def main():
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    fails = []
    with tempfile.TemporaryDirectory(prefix="mz-discard-") as td:
        tmp = Path(td)
        for fn in (case_refuse, case_eject_discard, case_insert_discard, case_discard_writable,
                   case_bad_type, case_unreadable_new, case_explicit_after_swap):
            try:
                fn(exe, tmp, fails)
            except TestFailure as e:
                fails.append(f"{fn.__name__}: {e}")
                print(f"  FAIL: {e}")
    if fails:
        print(f"FAIL: {len(fails)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
