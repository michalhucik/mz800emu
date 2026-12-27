#!/usr/bin/env python3
"""E2E test: MCP ``media_insert`` s ``bytes_b64`` nemění INI (krok S35).

``media_insert`` s ``bytes_b64`` dekóduje obsah do dočasného souboru
``mcp-media-XXXXXX`` (``_b64_to_tempfile()`` v ``mcp/dispatch.c``) a vloží
ho. Ten soubor po skončení příkazu nebo běhu zmizí (nebo zůstane ležet
v adresáři pro dočasné soubory), proto se jeho cesta nesmí dostat do
nastavení: INI má dál obraz vložený předtím s cestou (``path``) a příští
start ho otevře. Dřív (2.0.7 u diskety a Quick Disku, větev ui-redesign
od S34 i u IDE8) dostalo INI cestu dočasného souboru a po restartu
mechanika zůstala prázdná (disketa: soubor smazán) nebo otevřela osiřelý
dočasný soubor (IDE8).

Každý případ má vlastní ``--cfg-dir`` a ``--config``, emulátor běží
v režimu MCP pipe **bez** ``--no-save-ini``:

  1. běh: ``media_insert`` s cestou (``path``), ukončení - INI má cestu;
  2. běh (proměnné ``TEMP`` a ``TMP`` ukazují do složky případu):
     ``media_insert`` s ``bytes_b64`` jiného obrazu, ``media_state`` ukáže
     vložený dočasný soubor, ukončení - INI má dál cestu z 1. běhu a nikde
     v něm (ani v ``[RECENT_MEDIA]``) není ``mcp-media``; co je ve složce
     pro dočasné soubory hned po vložení, test jen vypíše, po ukončení tam
     žádný soubor ``mcp-media-*`` nesmí zůstat (S37: IDE8 dočasný soubor
     převezme a smaže, do S36 zůstával);
  3. běh (s ``--no-save-ini``): ``media_state`` - vložený obraz z 1. běhu;
  4. běh (s ``--no-save-ini``): ``media_eject`` a ukončení - soubor obrazu
     vloženého cestou v 1. běhu zůstane (hlídač S36: emulátor smí mazat
     jen dočasný soubor, který sám vytvořil).

Případy: ``fdc0_fd0``; ``fdc0_fd0`` s obsahem, který není obraz DSK
(``media_insert`` selže a INI se nevyčistí); ``qd`` (Unicard v INI
odpojený, jinak by se Quick Disk při startu přepnul na zavaděč Unicard;
``ro`` u ``bytes_b64`` platí jen pro vložený obraz, ``mz1f11_write_protected``
zůstane); ``qd`` s výchozím INI (Unicard připojený: vložení přepne mechaniku
ze zavaděče Unicard na MZ-1F11, cesta v nastavení musí zůstat - do S35
přepnutí cestu mazalo, od S36 ji nemění; další start se nekontroluje, je
v něm zavaděč);
``ide8``; ``cmt``: ``bytes_b64`` se odmítne chybou, která slot a parametr
jmenuje (S36; ``cmt_open_file()`` pozná formát pásky jen podle přípony
a dočasný soubor ji nemá, takže vložení dřív vždy selhalo obecnou chybou
``media_insert failed``, i ve 2.0.7), a INI dočasný soubor nezná (páska
v INI není nikdy). Případ ``6-ide8-temp`` (``_ide8_temp_case()``): dočasný
soubor IDE8 zmizí po vysunutí, po vložení jiného obrazu a po ukončení.
Případ ``7-temp-error`` (``_temp_error_case()``): chyba dočasného souboru
se nehlásí jako neplatná data.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import base64
import os
import shutil
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_insert_ini import _find_exe, _ini_value, _same, _slot, _hdd, _INI_HEAD  # noqa: E402
from test_media_qd import QD_IMAGE_SIZE  # noqa: E402
from test_replay_media import make_dsk, make_mzf  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Předpona dočasného souboru z _b64_to_tempfile() (mcp/dispatch.c).
_TMP_PREFIX = "mcp-media-"
#: Začátek chyby media_insert s bytes_b64 do slotu cmt (_handle_media_insert()).
_CMT_B64_ERROR = "bytes_b64 is not supported for the cmt slot"


def _with_temp(tmpdir, fn):
    """Zavolá ``fn()`` s proměnnými TEMP, TMP a TMPDIR nastavenými na ``tmpdir``.

    Spuštěný emulátor proměnné zdědí (subprocess bez ``env``), takže
    dočasný soubor ``mcp-media-*`` vznikne ve složce případu. Adresář pro
    dočasné soubory (``g_get_tmp_dir()``) určuje ve Windows TEMP a TMP,
    v Linuxu TMPDIR.
    """
    names = ("TEMP", "TMP", "TMPDIR")
    saved = {k: os.environ.get(k) for k in names}
    for k in names:
        os.environ[k] = str(tmpdir)
    try:
        return fn()
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def _temp_files(tmpdir):
    """Seznam souborů ``mcp-media-*`` ve složce ``tmpdir`` (jméno a velikost)."""
    return sorted(p.name + ("" if p.is_file() else "/") + f" ({p.stat().st_size} B)"
                  for p in tmpdir.iterdir() if p.name.startswith(_TMP_PREFIX))


def _ide8_temp_case(exe, tmp):
    """IDE8 převezme dočasný soubor ``bytes_b64`` a smaže ho sám (S37 J1).

    Jeden běh (``--no-save-ini``, TEMP a TMP do složky případu): po vložení
    s ``bytes_b64`` dočasný soubor existuje (IDE8 ho drží otevřený); smaže
    se po ``media_eject``, po vložení jiného obrazu cestou a po ukončení.
    Obraz vložený cestou po vysunutí a ukončení zůstane. Do S36 soubor
    zůstával v adresáři pro dočasné soubory (dispatch ho smazat nemohl,
    IDE8 ho nemazal). Vrací seznam selhání.
    """
    name = "6-ide8-temp"
    cfg = tmp / name
    cfg.mkdir()
    tmpdir = cfg / "tmp"
    tmpdir.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + "[IDE8]\nhdd0_connected = 1\n", encoding="utf-8")
    user_img = _hdd(cfg, "hdd-user.img")
    payload = base64.b64encode(bytes(1024 * 1024)).decode("ascii")
    failed = []

    def check(what, want_count):
        """Ve složce pro dočasné soubory je právě ``want_count`` souborů ``mcp-media-*``."""
        files = _temp_files(tmpdir)
        good = len(files) == want_count
        print(f"  {name}: temporary files {what} (expected {want_count}): {files!r}: "
              f"{'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: temporary files {what}: {files!r}")

    def run():
        emu = PipeEmu(exe, cfg, ini)
        try:
            emu.call("pause")
            emu.call("media_insert", {"slot": "ide8", "bytes_b64": payload})
            check("after the bytes_b64 insert", 1)
            emu.call("media_eject", {"slot": "ide8"})
            check("after media_eject", 0)
            emu.call("media_insert", {"slot": "ide8", "bytes_b64": payload})
            check("after the second bytes_b64 insert", 1)
            emu.call("media_insert", {"slot": "ide8", "path": str(user_img)})
            check("after inserting another image with path", 0)
            emu.call("media_insert", {"slot": "ide8", "bytes_b64": payload})
            check("after the third bytes_b64 insert", 1)
            emu.call("media_insert", {"slot": "ide8", "bytes_b64": payload})
            check("after a fourth bytes_b64 insert over the third", 1)
        finally:
            emu.close()
        check("after exit", 0)
    _with_temp(tmpdir, run)
    good = user_img.is_file()
    print(f"  {name}: image inserted with path exists after exit: {'ok' if good else 'FAIL'}")
    if not good:
        failed.append(f"{name}: {str(user_img)!r} was deleted")
    return failed


def _temp_error_case(exe, tmp):
    """Chybějící složka pro dočasné soubory má vlastní chybu, ne "Invalid base64 payload".

    Emulátor běží s TEMP a TMP ve složce případu; ta se za běhu smaže a
    ``media_insert`` i ``media_load_mzf`` s platným ``bytes_b64`` musí
    ohlásit dočasný soubor. Neplatná data dál hlásí neplatná data.
    Vrací seznam selhání.
    """
    name = "7-temp-error"
    cfg = tmp / name
    cfg.mkdir()
    tmpdir = cfg / "tmp"
    tmpdir.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    dsk, mzf = cfg / "a.dsk", cfg / "a.mzf"
    make_dsk(dsk)
    make_mzf(mzf)
    good_dsk = base64.b64encode(dsk.read_bytes()).decode("ascii")
    good_mzf = base64.b64encode(mzf.read_bytes()).decode("ascii")
    failed = []

    def expect(emu, cmd, args, want):
        """Příkaz ``cmd`` musí selhat s textem ``want``."""
        try:
            emu.call(cmd, args)
            err = "(no error)"
        except TestFailure as e:
            err = str(e)
        good = want in err
        print(f"  {name}: {cmd}: {err!r}: {'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: {cmd}: {err!r} does not contain {want!r}")

    def run():
        emu = PipeEmu(exe, cfg, ini)
        try:
            emu.call("pause")
            expect(emu, "media_insert", {"slot": "fdc0_fd0", "bytes_b64": "!!!!"}, "Invalid base64 payload")
            shutil.rmtree(tmpdir)
            want = "Cannot create a temporary file for bytes_b64"
            expect(emu, "media_insert", {"slot": "fdc0_fd0", "bytes_b64": good_dsk}, want)
            expect(emu, "media_load_mzf", {"bytes_b64": good_mzf}, want)
        finally:
            emu.close()
    _with_temp(tmpdir, run)
    return failed


def _case(exe, tmp, name, slot, ini_extra, first, second, keys,
          ro=False, b64_ok=True, check_restart=True, b64_err=None):
    """Jeden případ (tři běhy, viz popis souboru); vrací seznam selhání.

    @param first  Funkce (složka případu) -> cesta obrazu pro 1. běh.
    @param second Funkce (složka případu) -> bajty obsahu pro ``bytes_b64``.
    @param keys   Seznam (sekce, klíč, očekávaná hodnota) po 2. běhu:
                  ``None`` = cesta z 1. běhu, jiný text doslova.
    @param ro     Parametr ``ro`` vložení s ``bytes_b64``.
    @param b64_ok Očekávaný výsledek vložení s ``bytes_b64`` (True / False);
                  None = výsledek se jen vypíše.
    @param b64_err Text, který musí obsahovat chyba neúspěšného vložení
                  s ``bytes_b64`` (None = text se nekontroluje).
    """
    cfg = tmp / name
    cfg.mkdir()
    tmpdir = cfg / "tmp"
    tmpdir.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + ini_extra(cfg), encoding="utf-8")
    first_path = first(cfg)
    failed = []

    # 1. běh: vložení s cestou
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        emu.call("media_insert", {"slot": slot, "path": str(first_path), "ro": False})
    finally:
        emu.close()
    before = {(s, k): _ini_value(ini, s, k) for s, k, _ in keys}
    for (s, k), v in before.items():
        print(f"  {name}: INI after the path insert [{s}] {k} = {v!r}")

    # 2. běh: vložení s bytes_b64
    payload = base64.b64encode(second(cfg)).decode("ascii")

    def run2():
        emu2 = PipeEmu(exe, cfg, ini, save_ini=True)
        try:
            emu2.call("pause")
            err = ""
            try:
                emu2.call("media_insert", {"slot": slot, "bytes_b64": payload, "ro": ro})
                ok = True
            except TestFailure as e:
                ok = False
                err = str(e)
                print(f"  {name}: media_insert bytes_b64 failed: {e}")
            now = sorted(p.name for p in tmpdir.iterdir() if p.name.startswith(_TMP_PREFIX))
            print(f"  {name}: temporary files right after the insertion: {now!r}")
            st = _slot(emu2, slot)
            print(f"  {name}: media_state after the bytes_b64 insert: inserted "
                  f"{st and st.get('inserted')}, ro {st and st.get('ro')}, path {st and st.get('path')!r}")
            return ok, st, err
        finally:
            emu2.close()
    ok, st, err = _with_temp(tmpdir, run2)
    if b64_ok is not None and ok != b64_ok:
        failed.append(f"{name}: media_insert bytes_b64 {'succeeded' if ok else 'failed'}")
    if b64_err is not None and not ok:
        good = b64_err in err
        print(f"  {name}: error names {b64_err!r}: {'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: error {err!r} does not contain {b64_err!r}")
    if b64_ok:
        if not (st and st.get("inserted") and _TMP_PREFIX in (st.get("path") or "")):
            failed.append(f"{name}: media_state after bytes_b64 shows {st!r}, expected the temporary file")
        if ro and not (st and st.get("ro") is True):
            failed.append(f"{name}: media_state after bytes_b64 with ro shows {st!r}, expected ro true")

    for section, key, want in keys:
        got = _ini_value(ini, section, key)
        if want is None:
            good = _same(got, first_path)
            want = str(first_path)
        else:
            good = (got == want)
        print(f"  {name}: INI after the bytes_b64 insert [{section}] {key} = {got!r}: {'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: INI [{section}] {key} = {got!r}, expected {want!r}")
    text = ini.read_text(encoding="utf-8", errors="replace")
    hits = [ln.strip() for ln in text.splitlines() if _TMP_PREFIX in ln]
    print(f"  {name}: INI lines with {_TMP_PREFIX!r}: {hits!r}: {'ok' if not hits else 'FAIL'}")
    if hits:
        failed.append(f"{name}: INI contains {hits!r}")
    left = _temp_files(tmpdir)
    print(f"  {name}: temporary files left after exit: {left!r}: {'ok' if not left else 'FAIL'}")
    if left:
        failed.append(f"{name}: temporary files left after exit: {left!r}")

    # 3. běh: obraz z INI
    if check_restart:
        emu3 = PipeEmu(exe, cfg, ini)
        try:
            emu3.call("pause")
            s = _slot(emu3, slot)
        finally:
            emu3.close()
        good = bool(s and s.get("inserted") and _same(s.get("path"), first_path))
        print(f"  {name}: next start media_state inserted {s and s.get('inserted')}, "
              f"path {s and s.get('path')!r}: {'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: after the next start {slot} has {s and s.get('path')!r}, "
                          f"expected {str(first_path)!r}")
    # obraz vložený cestou (od uživatele) se nesmí smazat ani po vysunutí
    # a ukončení (S36 I4: maže se jen dočasný soubor emulátoru)
    emu4 = PipeEmu(exe, cfg, ini)
    try:
        emu4.call("pause")
        emu4.call("media_eject", {"slot": slot})
    finally:
        emu4.close()
    good = first_path.is_file()
    print(f"  {name}: image inserted with path exists after eject and exit: {'ok' if good else 'FAIL'}")
    if not good:
        failed.append(f"{name}: {str(first_path)!r} was deleted")
    return failed


def run(exe, tmp):
    """Všechny případy; selhání sbírá a ohlásí najednou."""
    def dsk(cfg, name):
        p = cfg / name
        make_dsk(p)
        return p

    def dsk_bytes(cfg):
        p = cfg / "b64-src.dsk"
        make_dsk(p, tracks=3)
        return p.read_bytes()

    def mzq(cfg, name):
        p = cfg / name
        p.write_bytes(bytes(QD_IMAGE_SIZE))
        return p

    def mzf(cfg, name):
        p = cfg / name
        make_mzf(p)
        return p

    failed = []
    failed += _case(exe, tmp, "1-fdc", "fdc0_fd0",
                    lambda c: "",
                    lambda c: dsk(c, "disk-path.dsk"),
                    dsk_bytes,
                    [("FDC", "wd279x_fdd0_dskpath", None)])
    failed += _case(exe, tmp, "2-fdc-bad-image", "fdc0_fd0",
                    lambda c: "",
                    lambda c: dsk(c, "disk-path.dsk"),
                    # jeden bajt: dsk_get_geometry() ho odmítne (delší text
                    # nebo 256 x 0FFh se vloží jako obraz, sonda S35)
                    lambda c: b"X",
                    [("FDC", "wd279x_fdd0_dskpath", None)], b64_ok=False, check_restart=False)
    failed += _case(exe, tmp, "3-qd", "qd",
                    lambda c: "[UNICARD]\nconnected = 0\n",
                    lambda c: mzq(c, "qd-path.mzq"),
                    lambda c: bytes(QD_IMAGE_SIZE),
                    [("QDISK", "mz1f11_std_filepath", None), ("QDISK", "mz1f11_type", "STANDARD"),
                     ("QDISK", "mz1f11_write_protected", "0")], ro=True)
    # výchozí INI (Unicard připojený): start přepne Quick Disk na zavaděč
    # Unicard a vložení ho přepne zpět na MZ-1F11; cesta v CFGELM musí
    # zůstat (S36: qdisk_deactivate_unicard_boot_loader() ji už nemaže).
    # Další start se nekontroluje: s Unicardem je v mechanice zavaděč.
    failed += _case(exe, tmp, "3b-qd-unicard", "qd",
                    lambda c: "",
                    lambda c: mzq(c, "qd-path.mzq"),
                    lambda c: bytes(QD_IMAGE_SIZE),
                    [("QDISK", "mz1f11_std_filepath", None), ("QDISK", "mz1f11_type", "STANDARD"),
                     ("QDISK", "mz1f11_write_protected", "0")], ro=True, check_restart=False)
    failed += _case(exe, tmp, "4-ide8", "ide8",
                    lambda c: "[IDE8]\nhdd0_connected = 1\n",
                    lambda c: _hdd(c, "hdd-path.img"),
                    lambda c: bytes(1024 * 1024),
                    [("IDE8", "hdd0_filepath", None), ("IDE8", "hdd0_connected", "1")])
    # páska: bytes_b64 se odmítne s chybou, která slot a parametr jmenuje
    # (S36; dřív obecné "media_insert failed")
    failed += _case(exe, tmp, "5-cmt", "cmt",
                    lambda c: "",
                    lambda c: mzf(c, "tape-path.mzf"),
                    lambda c: mzf(c, "b64-src.mzf").read_bytes(),
                    [], b64_ok=False, check_restart=False,
                    b64_err=_CMT_B64_ERROR)
    failed += _ide8_temp_case(exe, tmp)
    failed += _temp_error_case(exe, tmp)
    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_media_insert_b64_ini_"))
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
