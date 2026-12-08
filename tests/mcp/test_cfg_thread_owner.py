#!/usr/bin/env python3
"""E2E test: háčky konfigurace modulů UI volá jen hlavní vlákno (krok S47).

Emulátor s proměnnou prostředí ``MZ800EMU_CFG_THREAD_AUDIT=<soubor>``
(``CFGMAIN_THREAD_AUDIT_ENV``, ``src/emulator/cfgmain.h``) zapíše pro každý
háček konfigurace řádek::

    <main|other> <prop|save|modprop|modsave> <ui|core> <SEKCE>[/<klíč>]

``main`` je vlákno, které volalo ``cfgmain_init()`` (hlavní vlákno, v běhu
s oknem vlákno UI), ``other`` jiné vlákno (vlákno emulátoru). Vlastníka
háčku (``ui`` / ``core``) určuje registrace (``en_CFGOWNER``, knihovna
cfgfile).

Test spustí start a ukončení (MCP pipe: ``pause``, ``shutdown``; a běh
``--headless --exit-after-frames 1``), každý s vlastním ``--cfg-dir``
a ukládáním INI, a požaduje:

  1. žádný háček vlastníka ``ui`` na vlákně ``other``;
  2. žádný háček vlastníka ``core`` na vlákně ``main`` poté, co se objevil
     první háček na vlákně ``other`` (vlákno emulátoru už běží; do té doby
     registruje a načítá hlavní vlákno samo);
  3. záznam není prázdný: háčky ``ui`` typu prop i save a háčky ``core``
     typu save v něm jsou (jinak by body 1 a 2 nic nehlídaly).

Krok S48 přidal běhy s nastavením za běhu (MCP pipe a ``--headless`` s MCP
TCP, tedy bez okna a bez snímků; požadavky na hlavní vlákno tam vyřizuje
smyčka ``sdlapp_run()`` při zpracování událostí SDL):

  4. ``settings_get`` klíčů UI i jádra a ``settings_set`` klíčů jádra:
     záznam nese i přístupy k hodnotám prvků (druh ``get`` / ``set``,
     ``cfgmain_audit_access()``), platí pro ně pravidla 1 a 2; hodnotu prvku
     UI tedy čte hlavní vlákno, prvku jádra vlákno emulátoru. Odpovědi mají
     stejný tvar pro oba vlastníky; ``settings_set`` klíče UI odmítne
     whitelist jako dřív.
  5. uložení INI za běhu: testovací hák ``MZ800EMU_TEST_CFG_SAVE_MCP_CMD=ping``
     po příkazu ``ping`` zavolá na hlavním vlákně
     ``dbgapi_ui_cfg_save_runtime()`` (totéž co tlačítko Save dialogu
     nastavení MCP). Háčky save jádra musí proběhnout na vlákně emulátoru,
     háčky UI na hlavním vlákně, INI musí být zapsané ještě za běhu
     a obsahovat hodnotu změněnou přes ``settings_set``.

``KNOWN`` je seznam dosud neopravených porušení (pravidlo, druh); test selže
i tehdy, když porušení ze seznamu zmizí (seznam se musí zmenšit s opravou).
Volba ``--strict`` seznam ignoruje (doklad stavu před opravou).

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import os
import subprocess
import sys
import tempfile
import time
from collections import OrderedDict
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, _REPO_ROOT  # noqa: E402
from test_media_insert_ini import _find_exe, _INI_HEAD  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402
from test_media_run_mzf import TcpEmu, TestFailure as TcpTestFailure  # noqa: E402

#: Neúspěšné volání MCP: PipeEmu a TcpEmu hlásí každý svou třídou výjimky.
CALL_FAILED = (TestFailure, TcpTestFailure)

#: Proměnná prostředí kontrolního záznamu (CFGMAIN_THREAD_AUDIT_ENV).
AUDIT_ENV = "MZ800EMU_CFG_THREAD_AUDIT"
#: Testovací hák: po příkazu toho jména uloží emulátor INI za běhu z hlavního vlákna.
SAVE_ENV = "MZ800EMU_TEST_CFG_SAVE_MCP_CMD"


def _hooks_missing():
    """True = binárka je sestavená bez testovacích háčků (MZ_TEST_HOOKS=OFF, ctest předá 0)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"

#: Klíče prvků vlastníka UI pro settings_get: (klíč, typ v odpovědi, výchozí hodnota).
UI_KEYS = (
    ("EVENT_VIEWER_WINDOW/window_open", "bool", "false"),
    ("STACK_PANEL/show_regions_window", "bool", "false"),
    ("UI/ui_scale_percent", "unsigned", "100"),
    ("FILECHOOSER/last_dir", "text", ""),
    ("EVENT_LOG_FILTERS/preset_00_name", "text", ""),
)
#: Klíče prvků jádra pro settings_get (poslední je klíč jádra ve smíšené sekci).
CORE_KEYS = (
    ("AUDIO/volume_8253", "unsigned"),
    ("DISPLAY/custom_fps", "unsigned"),
    ("DEBUGGER/auto_save_breakpoints", "bool"),
)

#: Dosud neopravená porušení: (pravidlo, druh háčku), platí pro všechny sekce.
#: Prázdné = vše opraveno (od W2 kroku S47: sekce UI sbírá hlavní vlákno
#: v cfgmain_exit_finish()).
KNOWN = frozenset()


def _parse(audit):
    """Řádky záznamu jako seznam (vlákno, druh, vlastník, sekce, klíč)."""
    out = []
    for line in audit.read_text(encoding="utf-8", errors="replace").splitlines():
        parts = line.split(" ", 3)
        if len(parts) != 4:
            raise TestFailure(f"malformed audit line {line!r}")
        section, _, key = parts[3].partition("/")
        out.append((parts[0], parts[1], parts[2], section, key))
    return out


def _violations(rows):
    """Porušení jako OrderedDict {(pravidlo, druh, sekce): počet háčků}."""
    found = OrderedDict()
    emu_started = False
    for thread, kind, owner, section, _key in rows:
        if thread == "other":
            emu_started = True
        rule = None
        if owner == "ui" and thread == "other":
            rule = "ui-hook-on-emu-thread"
        elif owner == "core" and thread == "main" and emu_started:
            rule = "core-hook-on-main-thread"
        if rule:
            k = (rule, kind, section)
            found[k] = found.get(k, 0) + 1
    return found


def _count(rows, thread, kinds, owner):
    return sum(1 for r in rows if r[0] == thread and r[1] in kinds and r[2] == owner)


def _check(name, audit, strict, failed, need_save=True):
    """Vyhodnotí jeden běh; nálezy vypíše a selhání přidá do failed.

    need_save False = běh nemusí obsahovat uložení (zabitý proces, který
    by ukládal jen testovacím hákem, a binárka bez háčků).
    """
    if not audit.is_file():
        failed.append(f"{name}: no audit file (the binary ignores {AUDIT_ENV})")
        return
    rows = _parse(audit)
    found = _violations(rows)
    ui_prop = _count(rows, "main", ("prop", "modprop"), "ui")
    ui_save = _count(rows, "main", ("save", "modsave"), "ui")
    core_save = sum(1 for r in rows if r[1] in ("save", "modsave") and r[2] == "core")
    print(f"  {name}: {len(rows)} hooks; on main thread: ui prop {ui_prop}, ui save {ui_save}; core save {core_save}")
    for (rule, kind, section), n in found.items():
        known = (rule, kind) in KNOWN and not strict
        print(f"    {rule}: {kind} [{section}] x{n}{' (known)' if known else ''}")
    new = [k for k in found if strict or (k[0], k[1]) not in KNOWN]
    if new:
        failed.append(f"{name}: {len(new)} violation group(s), {sum(found[k] for k in new)} hook(s), listed above")
    if not strict:
        seen = {(k[0], k[1]) for k in found}
        stale = sorted(k for k in KNOWN if k not in seen)
        if stale:
            failed.append(f"{name}: {len(stale)} known violation(s) no longer occur, remove them from KNOWN: {stale!r}")
    # bod 3: záznam musí háčky obou vlastníků obsahovat (po opravě na správných vláknech)
    if not found:
        if ui_prop == 0 or (need_save and (ui_save == 0 or core_save == 0)):
            failed.append(f"{name}: audit is vacuous (ui prop {ui_prop}, ui save {ui_save}, core save {core_save})")


def _prepare(tmp, name):
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    return cfg, ini, cfg / "cfg-audit.log"


def _settings_session(name, emu, ini, audit, strict, failed):
    """Body 4 a 5: settings_get / settings_set a uložení INI za běhu na běžícím emulátoru.

    Vyhodnotí záznam z okamžiku po uložení za běhu (před ukončením): proces
    může potom skončit i bez uložení (MCP TCP).
    """
    bad = []
    emu.call("pause")
    worst = 0.0
    for key, typ, default in UI_KEYS:
        t0 = time.perf_counter()
        d = emu.call("settings_get", {"key": key})
        worst = max(worst, time.perf_counter() - t0)
        if d.get("key") != key or d.get("type") != typ or d.get("value") != default:
            bad.append(f"settings_get {key}: {d!r}, expected type {typ!r}, value {default!r}")
    for key, typ in CORE_KEYS:
        d = emu.call("settings_get", {"key": key})
        if d.get("key") != key or d.get("type") != typ or "value" not in d:
            bad.append(f"settings_get {key}: {d!r}, expected type {typ!r}")
    d = emu.call("settings_set", {"key": "DISPLAY/custom_fps", "value": "60"})
    if d.get("previous_value") != "100" or d.get("new_value") != "60":
        bad.append(f"settings_set DISPLAY/custom_fps: {d!r}")
    d = emu.call("settings_get", {"key": "DISPLAY/custom_fps"})
    if d.get("value") != "60" or d.get("live") != "60":
        bad.append(f"settings_get DISPLAY/custom_fps after set: {d!r}")
    try:
        emu.call("settings_set", {"key": "UI/ui_scale_percent", "value": "150"})
        bad.append("settings_set UI/ui_scale_percent accepted (a UI key must not be live-settable)")
    except CALL_FAILED as e:
        if "not live-settable" not in str(e):
            bad.append(f"settings_set UI/ui_scale_percent: unexpected error {e}")
    try:
        emu.call("settings_get", {"key": "UI/no_such_key"})
        bad.append("settings_get UI/no_such_key succeeded")
    except CALL_FAILED as e:
        if "Element not found" not in str(e):
            bad.append(f"settings_get UI/no_such_key: unexpected error {e}")

    # bod 5: uložení za běhu (hák po ping), INI musí být zapsané hned
    before = _parse(audit) if audit.is_file() else []
    emu.call("ping")
    rows = _parse(audit) if audit.is_file() else []
    saved = rows[len(before):]
    core_other = _count(saved, "other", ("save", "modsave"), "core")
    ui_main = _count(saved, "main", ("save", "modsave"), "ui")
    wrong = len([r for r in saved if r[1] in ("save", "modsave")]) - core_other - ui_main
    text = ini.read_text(encoding="utf-8", errors="replace") if ini.is_file() else ""
    print(f"  {name}: UI key settings_get worst {worst * 1000:.1f} ms; runtime save: core save on emu thread "
          f"{core_other}, ui save on main thread {ui_main}, on a wrong thread {wrong}, INI {ini.stat().st_size if ini.is_file() else 0} B")
    if _hooks_missing():
        # hák MZ800EMU_TEST_CFG_SAVE_MCP_CMD v binárce bez háčků není
        print(f"  {name}: SKIP point 5 (runtime save), built without test hooks (MZ_TEST_HOOKS=OFF)")
    elif core_other == 0 or ui_main == 0:
        bad.append(f"runtime save did not run both phases (core {core_other}, ui {ui_main})")
    if not _hooks_missing() and "custom_fps = 0x3c" not in text.lower():
        bad.append("INI written at runtime does not hold DISPLAY/custom_fps = 60")
    if not _hooks_missing() and ("[EVENT_VIEWER_WINDOW]" not in text or "[CFGMAIN]" not in text):
        bad.append("INI written at runtime lacks UI or core sections")

    # bod 4: přístupy k hodnotám na vlákně vlastníka (pravidla 1 a 2 hlídá _check)
    for key, _typ, _default in UI_KEYS:
        section, _, k = key.partition("/")
        if ("main", "get", "ui", section, k) not in rows:
            bad.append(f"no 'main get ui {key}' in the audit")
    for key, _typ in CORE_KEYS:
        section, _, k = key.partition("/")
        if ("other", "get", "core", section, k) not in rows:
            bad.append(f"no 'other get core {key}' in the audit")
    if ("other", "set", "core", "DISPLAY", "custom_fps") not in rows:
        bad.append("no 'other set core DISPLAY/custom_fps' in the audit")
    if any(r[1] == "set" and r[2] == "ui" for r in rows):
        bad.append("a UI element was written by settings_set")
    failed.extend(f"{name}: {b}" for b in bad)


def run(exe, tmp, strict):
    failed = []
    old = os.environ.get(AUDIT_ENV)
    old_save = os.environ.get(SAVE_ENV)
    try:
        # 1. MCP pipe: pause, shutdown
        cfg, ini, audit = _prepare(tmp, "pipe")
        os.environ[AUDIT_ENV] = str(audit)
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
        try:
            emu.call("pause")
        finally:
            emu.close()
        if emu.proc.returncode != 0:
            failed.append(f"pipe: exit code {emu.proc.returncode}")
        _check("pipe (pause, shutdown)", audit, strict, failed)

        # 2. headless bez MCP, konec automatizací po 1 snímku
        cfg, ini, audit = _prepare(tmp, "headless")
        os.environ[AUDIT_ENV] = str(audit)
        p = subprocess.Popen([str(exe), "--headless", "--no-version-check", "--exit-after-frames", "1",
                              f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}"],
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, cwd=str(_REPO_ROOT))
        try:
            rc = p.wait(timeout=30)
        except subprocess.TimeoutExpired:
            p.kill()  # vlastní PID
            p.wait()
            rc = "killed"
        if rc != 0:
            failed.append(f"headless: exit code {rc}")
        _check("headless --exit-after-frames 1", audit, strict, failed)

        # 3. MCP pipe: settings_get / settings_set, uložení INI za běhu, shutdown
        os.environ[SAVE_ENV] = "ping"
        cfg, ini, audit = _prepare(tmp, "pipe-settings")
        os.environ[AUDIT_ENV] = str(audit)
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
        try:
            _settings_session("pipe (settings, runtime save)", emu, ini, audit, strict, failed)
        except CALL_FAILED as e:
            failed.append(f"pipe (settings, runtime save): {e}")
        finally:
            emu.close()
        if emu.proc.returncode != 0:
            failed.append(f"pipe (settings, runtime save): exit code {emu.proc.returncode}")
        _check("pipe (settings, runtime save, shutdown)", audit, strict, failed)

        # 4. headless s MCP TCP (hlavní smyčka čeká na události SDL s limitem):
        #    totéž; proces se pak ukončí zabitím vlastního PID (TCP shutdown nemá)
        cfg, ini, audit = _prepare(tmp, "tcp-settings")
        os.environ[AUDIT_ENV] = str(audit)
        port = emu_test_proc.free_tcp_port()
        emu = TcpEmu([str(exe), "--headless", "--no-version-check", f"--cfg-dir={cfg}", f"--work-dir={cfg}",
                      f"--config={ini}", f"--mcp-tcp-port={port}"], cfg, port)
        try:
            _settings_session("headless tcp (settings, runtime save)", emu, ini, audit, strict, failed)
        except CALL_FAILED as e:
            failed.append(f"headless tcp (settings, runtime save): {e}")
        finally:
            emu.close()
        # zabitý proces ukládá jen hákem MZ800EMU_TEST_CFG_SAVE_MCP_CMD (bez háčků žádné uložení)
        _check("headless tcp (settings, runtime save, killed)", audit, strict, failed,
               need_save=not _hooks_missing())
    finally:
        if old is None:
            os.environ.pop(AUDIT_ENV, None)
        else:
            os.environ[AUDIT_ENV] = old
        if old_save is None:
            os.environ.pop(SAVE_ENV, None)
        else:
            os.environ[SAVE_ENV] = old_save
    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=100)
    strict = "--strict" in sys.argv[1:]
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}{' (strict: KNOWN ignored)' if strict else ''}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_cfg_thread_owner_"))
    ok = False
    try:
        run(exe, tmp, strict)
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
