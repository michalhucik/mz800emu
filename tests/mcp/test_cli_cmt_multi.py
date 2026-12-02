#!/usr/bin/env python3
"""E2E test páska z více souborů z příkazové řádky (krok S28): ``--cmt`` víckrát,
``--cmt <adresář>``, ``--cmt-recursive``, ``--cmt-order name|time``.

Jen binárka mz800emu v kořeni repa (logika je společná všem platformám;
platformy pokrývá ``mcp_cli_cmt``). Izolovaný dočasný ``--cfg-dir`` /
``--work-dir``, vlastní INI. Pořadí bloků se čte z ``cmt_tape_list`` (jména
MZF), stav pásky z ``get_periph_cmt``.

  A  dva soubory: páska v pořadí zadání, nová páska bez jména (jako New tape);
     ``--cmt a --cmt a``: soubor je na pásce dvakrát; ``--cmt-play-pause``
     platí pro výslednou pásku; jeden soubor se dál otevírá jako dřív
     (jméno pásky = soubor);
  B  adresář: jen .mzf / .m12 / .mzt (i velkými písmeny), podle jména s čísly
     jako čísly; ``--cmt-recursive`` přidá podadresáře (do hloubky, nejdřív
     soubory adresáře); soubor a adresář smíchané v ``--cmt`` v pořadí
     zadání. Diakritika v adresáři i ve jménech souborů (adresář
     ``pásky-ř``, ``--cmt`` s adresářem i s jedním souborem; do kroku S29
     soubor s diakritikou jádro na Windows neotevřelo, generic_driver
     převáděl cestu do kódové stránky ANSI); pořadí jmen s písmeny mimo ASCII
     (azbuka, é, velké písmeno) nezávislé na kódové stránce Windows;
  C  pořadí podle času: INI ``[CMT] dir_order = time``; ``--cmt-order time``
     přepíše INI ``name`` jen pro běh (INI po ukončení s ukládáním dál
     ``name``), ``--cmt-order name`` přepíše INI ``time``;
  D  vadný obsah druhého souboru: emulátor běží, páska má první soubor,
     hlášení obsahuje "The remaining files were not imported." a důvod bez
     tečky ji před touto větou dostane (od kroku S30; headless MCP TCP,
     výpis procesu);
  E  chyby s ukončením (headless i ``--mcp-pipe``): chybějící adresář,
     adresář bez vhodného souboru, nepodporovaná přípona souboru,
     ``--cmt-order`` a ``--cmt-recursive`` bez ``--cmt``, ``--cmt-order foo``;
  F  MCP: ``settings_get`` / ``settings_set`` klíče ``CMT/dir_order`` (``time``
     projde, ``foo`` se odmítne a nic nezmění), hodnota se uloží do INI.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, check  # noqa: E402
from test_run_mzf_state import TcpEmu, TestFailure  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _make_mzf(path, name, mtime=None):
    """MZF s jménem ``name`` (ASCII) a krátkým tělem; volitelně čas změny ``mtime``."""
    path.parent.mkdir(parents=True, exist_ok=True)
    body = bytes([0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    raw = name.encode("ascii") + b"\r"
    hdr[1:1 + len(raw)] = raw
    hdr[0x12:0x14] = len(body).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def _names(emu):
    """Jména bloků vložené pásky v pořadí pásky."""
    return [b.get("name") for b in emu.call("cmt_tape_list").get("blocks") or []]


def _pipe(tmp, tag, cmt_args, ini_text="", save_ini=False):
    """Spustí emulátor v --mcp-pipe s vlastním INI; vrátí (emu, ini)."""
    d = tmp / tag
    d.mkdir()
    ini = d / "emu.ini"
    ini.write_text(ini_text, encoding="utf-8")
    exe = _find_exe("mz800emu")
    return PipeEmu(exe, d, ini, tuple(str(a) for a in cmt_args), save_ini=save_ini), ini


def _expect_tape(tmp, tag, cmt_args, exp_names, ini_text="", basename=None):
    """Spustí emulátor s ``cmt_args`` a ověří jména bloků (a jméno pásky)."""
    emu, _ = _pipe(tmp, tag, cmt_args, ini_text)
    try:
        emu.call("pause")
        st = emu.call("get_periph_cmt")
        names = _names(emu)
        check(st["filled"] and names == exp_names, f"{tag}: blocks {names} (expected {exp_names})")
        if basename is not None:
            check(st["image_basename"] == basename,
                  f"{tag}: tape name {st['image_basename']!r} (expected {basename!r})")
        return st
    finally:
        emu.close()


def _phase_files(tmp):
    """A: --cmt víckrát."""
    src = tmp / "src_a"
    _make_mzf(src / "a.mzf", "ALPHA")
    _make_mzf(src / "b.mzf", "BETA")
    _make_mzf(src / "HRA.MZF", "HRA")
    _expect_tape(tmp, "a1", ["--cmt", src / "b.mzf", "--cmt", src / "a.mzf"], ["BETA", "ALPHA"], basename="")
    _expect_tape(tmp, "a2", ["--cmt", src / "a.mzf", "--cmt", src / "a.mzf"], ["ALPHA", "ALPHA"])
    _expect_tape(tmp, "a3", ["--cmt", src / "HRA.MZF", "--cmt", src / "b.mzf"], ["HRA", "BETA"])
    _expect_tape(tmp, "a4", ["--cmt", src / "a.mzf"], ["ALPHA"], basename="a.mzf")
    emu, _ = _pipe(tmp, "a5", ["--cmt", src / "a.mzf", "--cmt", src / "b.mzf", "--cmt-play-pause"])
    try:
        emu.call("pause")
        st = emu.call("get_periph_cmt")
        check(st["state"] == "play" and st["paused"] and _names(emu) == ["ALPHA", "BETA"],
              f"a5: --cmt-play-pause applies to the tape from two files ({st['state']}, paused={st['paused']})")
    finally:
        emu.close()


def _phase_dir(tmp):
    """B: adresář, podadresáře, smíchání se souborem."""
    d = tmp / "sada"
    _make_mzf(d / "hra10.mzf", "HRA10")
    _make_mzf(d / "hra2.MZF", "HRA2")
    _make_mzf(d / "dil-c.mzf", "DIL")
    (d / "a.txt").write_text("x", encoding="utf-8")
    (d / "b.tmz").write_bytes(b"x")
    _make_mzf(d / "pod" / "x.mzf", "SUBX")
    _make_mzf(d / "pod" / "hlub" / "y.m12", "SUBY")
    _make_mzf(d / "pod" / "a.mzf", "SUBA")
    _expect_tape(tmp, "b1", ["--cmt", d], ["DIL", "HRA2", "HRA10"], basename="")
    _expect_tape(tmp, "b2", ["--cmt", d, "--cmt-recursive"],
                 ["DIL", "HRA2", "HRA10", "SUBA", "SUBX", "SUBY"])
    one = tmp / "one"
    _make_mzf(one / "first.mzf", "FIRST")
    _make_mzf(one / "last.mzf", "LAST")
    _expect_tape(tmp, "b3", ["--cmt", one / "first.mzf", "--cmt", d / "pod", "--cmt", one / "last.mzf"],
                 ["FIRST", "SUBA", "SUBX", "LAST"])
    # adresář s jediným vhodným souborem: otevře se jako soubor (jméno pásky)
    _expect_tape(tmp, "b4", ["--cmt", d / "pod" / "hlub"], ["SUBY"], basename="y.m12")
    # diakritika v adresáři i ve jménech souborů (S29): adresář i soubor
    u = tmp / "pásky-ř"
    _make_mzf(u / "díl-č.mzf", "DIL")
    _make_mzf(u / "hra-ž.mzf", "HRA")
    _expect_tape(tmp, "b5", ["--cmt", u], ["DIL", "HRA"], basename="")
    _expect_tape(tmp, "b6", ["--cmt", u / "díl-č.mzf"], ["DIL"], basename="díl-č.mzf")
    # pořadí jmen s písmeny mimo ASCII nezávisí na kódové stránce Windows:
    # aж (azbuka, mimo CP1250 i CP1252) a aé šly dřív v české Windows za b
    v = tmp / "order"
    _make_mzf(v / "b.mzf", "B")
    _make_mzf(v / "aж.mzf", "AZH")
    _make_mzf(v / "aé.mzf", "AE")
    _make_mzf(v / "C.mzf", "C")
    _expect_tape(tmp, "b7", ["--cmt", v], ["AE", "AZH", "B", "C"], basename="")


def _ini_dir_order(ini):
    """Hodnota [CMT] dir_order v INI (seznam výskytů)."""
    text = ini.read_text(encoding="utf-8", errors="replace")
    section = text.split("[CMT]", 1)[1].split("\n[", 1)[0] if "[CMT]" in text else ""
    return [ln.split("=", 1)[1].strip() for ln in section.splitlines()
            if ln.split("=", 1)[0].strip() == "dir_order"]


def _phase_time(tmp):
    """C: pořadí podle času z INI a z --cmt-order."""
    d = tmp / "time"
    t0 = 1700000000
    _make_mzf(d / "a.mzf", "A3", t0 + 300)
    _make_mzf(d / "b.mzf", "B1", t0 + 100)
    _make_mzf(d / "sub" / "c.mzf", "C2", t0 + 200)
    _expect_tape(tmp, "c1", ["--cmt", d, "--cmt-recursive"], ["B1", "C2", "A3"],
                 ini_text="[CMT]\ndir_order = time\n")
    _expect_tape(tmp, "c2", ["--cmt", d, "--cmt-recursive", "--cmt-order", "name"], ["A3", "B1", "C2"],
                 ini_text="[CMT]\ndir_order = time\n")
    emu, ini = _pipe(tmp, "c3", ["--cmt", d, "--cmt-recursive", "--cmt-order", "time"],
                     "[CMT]\ndir_order = name\n", save_ini=True)
    try:
        emu.call("pause")
        names = _names(emu)
        check(names == ["B1", "C2", "A3"], f"c3: --cmt-order time overrides the INI ({names})")
        got = emu.call("settings_get", {"key": "CMT/dir_order"})
        check(got.get("value") == "name", f"c3: settings_get CMT/dir_order stays name ({got})")
    finally:
        emu.close()
    order = _ini_dir_order(ini)
    check(order == ["name"], f"c3: INI keeps [CMT] dir_order = name after the run ({order})")


def _phase_bad_content(tmp):
    """D: vadný obsah druhého souboru - páska z prvního, hlášení, emulátor běží."""
    d = tmp / "d"
    d.mkdir()
    _make_mzf(d / "good.mzf", "GOOD")
    (d / "bad.mzf").write_bytes(b"\x01\x02\x03")
    _make_mzf(d / "never.mzf", "NEVER")
    ini = d / "emu.ini"
    ini.write_text("", encoding="utf-8")
    port = emu_test_proc.free_tcp_port()
    exe = _find_exe("mz800emu")
    args = [str(exe), "--headless", "--no-save-ini", "--no-version-check",
            f"--cfg-dir={d}", f"--work-dir={d}", f"--config={ini}", f"--mcp-tcp-port={port}",
            "--cmt", str(d / "good.mzf"), "--cmt", str(d / "bad.mzf"), "--cmt", str(d / "never.mzf")]
    emu = TcpEmu(args, d, port)
    try:
        emu.call("pause")
        names = _names(emu)
        check(names == ["GOOD"], f"D: the tape has the files before the bad one ({names})")
        check(emu.proc.poll() is None, "D: the emulator keeps running")
    finally:
        emu.close()
    log = (d / "emu.log").read_text(encoding="utf-8", errors="replace")
    line = next((ln for ln in log.splitlines() if "bad.mzf" in ln and "CLI --cmt" in ln), "")
    print(f"  D: report line: {line!r}")
    check("The remaining files were not imported." in line, "D: the report names the bad file and the rest")
    # S30: důvod jádra je bez tečky ("MZF file is shorter than MZF header"),
    # před větou o zbytku musí stát tečka (jako v okně kazety), ne dvě.
    check("header. The remaining files were not imported." in line and ".. The remaining" not in line,
          f"D: a full stop ends the reason before the rest ({line!r})")


def _run_invalid(tmp, args, expect, pipe=False):
    """E: spuštění s chybnými volbami musí skončit chybou se zprávou."""
    d = tmp / "e"
    d.mkdir(exist_ok=True)
    ini = d / "emu.ini"
    ini.write_text("", encoding="utf-8")
    exe = _find_exe("mz800emu")
    cmd = [str(exe), "--mcp-pipe" if pipe else "--headless", "--no-save-ini", "--no-version-check",
           f"--cfg-dir={d}", f"--work-dir={d}", f"--config={ini}", *[str(a) for a in args]]
    try:
        r = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, encoding="utf-8", errors="replace", timeout=20, cwd=str(_REPO_ROOT))
    except subprocess.TimeoutExpired:
        raise TestFailure(f"E: {args}: emulator did not exit")
    shown = " ".join(Path(str(a)).name if os.sep in str(a) or "/" in str(a) else str(a) for a in args)
    check(r.returncode != 0 and expect in r.stdout,
          f"E{' (pipe)' if pipe else ''}: {shown} -> exit {r.returncode}, message {expect!r}")


def _phase_invalid(tmp):
    """E: chybové kombinace."""
    d = tmp / "e_src"
    _make_mzf(d / "ok.mzf", "OK")
    empty = tmp / "e_empty"
    empty.mkdir()
    (empty / "tape.tmz").write_bytes(b"x")
    _make_mzf(empty / "sub" / "deep.mzf", "DEEP")
    bad = d / "prog.xyz"
    bad.write_bytes(b"x")
    missing = tmp / "e_missing_dir"
    _run_invalid(tmp, ["--cmt", missing], "--cmt: file not found")
    _run_invalid(tmp, ["--cmt", d / "ok.mzf", "--cmt", missing], "--cmt: file not found")
    _run_invalid(tmp, ["--cmt", empty], "--cmt: no tape file (.mzf, .m12, .mzt) in directory")
    _run_invalid(tmp, ["--cmt", d / "ok.mzf", "--cmt", bad], "--cmt: unsupported tape file extension")
    _run_invalid(tmp, ["--cmt-order", "time"], "--cmt-order requires --cmt")
    _run_invalid(tmp, ["--cmt-recursive"], "--cmt-recursive requires --cmt")
    _run_invalid(tmp, ["--cmt", d, "--cmt-order", "foo"], "Invalid value for --cmt-order: 'foo'")
    _run_invalid(tmp, ["--cmt", empty], "--cmt: no tape file (.mzf, .m12, .mzt) in directory", pipe=True)
    _run_invalid(tmp, ["--cmt-recursive"], "--cmt-recursive requires --cmt", pipe=True)
    # se --cmt-recursive adresář s vhodným souborem v podadresáři projde
    _expect_tape(tmp, "e_rec_ok", ["--cmt", empty, "--cmt-recursive"], ["DEEP"])


def _call_raw(emu, cmd, data):
    """Pošle request přes PipeEmu a vrátí celou response (i neúspěšnou)."""
    emu.rid += 1
    rid = emu.rid
    emu.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data}) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(30.0, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
    if resp is None:
        raise TestFailure(f"no response to {cmd}")
    return resp


def _phase_settings(tmp):
    """F: [CMT] dir_order přes MCP settings_get / settings_set, zápis do INI."""
    emu, ini = _pipe(tmp, "f", [], "[CMT]\ndir_order = name\n", save_ini=True)
    try:
        got = emu.call("settings_get", {"key": "CMT/dir_order"})
        check(got.get("value") == "name" and got.get("type") == "keyword", f"F: settings_get CMT/dir_order ({got})")
        res = _call_raw(emu, "settings_set", {"key": "CMT/dir_order", "value": "time"})
        check(res.get("success") and (res.get("data") or {}).get("new_value") == "time"
              and (res.get("data") or {}).get("previous_value") == "name",
              f"F: settings_set CMT/dir_order time is accepted ({res.get('data') or res.get('error')})")
        got = emu.call("settings_get", {"key": "CMT/dir_order"})
        check(got.get("value") == "time" and got.get("live") == "time", f"F: settings_get after the change ({got})")
        res = _call_raw(emu, "settings_set", {"key": "CMT/dir_order", "value": "foo"})
        check(not res.get("success"), f"F: settings_set CMT/dir_order foo is refused ({res.get('error')})")
        got = emu.call("settings_get", {"key": "CMT/dir_order"})
        check(got.get("value") == "time", f"F: a refused value changes nothing ({got})")
    finally:
        emu.close()
    order = _ini_dir_order(ini)
    check(order == ["time"], f"F: INI [CMT] dir_order = time after the run ({order})")


def main():
    emu_test_proc.install(deadline_s=290)
    if _find_exe("mz800emu") is None:
        print("SKIP: no mz800emu binary in repository root")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="cli_cmt_multi_"))
    ok = False
    try:
        _phase_files(tmp)
        _phase_dir(tmp)
        _phase_time(tmp)
        _phase_bad_content(tmp)
        _phase_invalid(tmp)
        _phase_settings(tmp)
        ok = True
    except TestFailure as e:
        print(f"  FAILED: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
