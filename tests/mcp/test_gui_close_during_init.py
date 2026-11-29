#!/usr/bin/env python3
"""Regresní test: zavření hlavního okna GUI během inicializace emulátoru i po ní.

Dřívější vada: myimgui_destroy_cb() při zavření hlavního okna uvolnila
strukturu MyImGui, globální g_gui na ni ale ukazoval dál, dokud hlavní
vlákno nepočkalo na konec vlákna emulátoru. Vlákno emulátoru do uvolněné
paměti zapisovalo (zavření během inicializace: háčky propagate konfigurace
UI, např. viditelnost okna Stack Regions z debugger_init()) a při uložení
INI z ní četlo viditelnost oken. Následky: občas pád procesu (kód
0xC0000005, pod gdb poškozená halda 0xC0000374) a prázdný soubor
nastavení, častěji INI s nesprávnými hodnotami (např. ``[REPLAY_UI]
window = 1``, ačkoli okno nikdy otevřené nebylo).

Postup: spustí GUI mz800emu (otevře okno!) s vlastním dočasným --cfg-dir
a INI (ukládá se). Hlavní okno (viditelné okno třídy SDL_app, ne pomocné
okno s titulkem 'SDL_app') zavírá zprávou WM_CLOSE podle HWND. Myš ani
klávesnice se nepoužívá; procesy se ukončují jen podle vlastního PID.

  - referenční běh: zavření 3 s po zviditelnění okna;
  - N běhů "early" (``MZ_CLOSE_INIT_RUNS``, výchozí 60): zavření v čase
    rovnoměrně rozloženém od 0,27 do 0,75 s po spuštění (je-li okno
    viditelné později, hned po zviditelnění) - během inicializace;
  - M běhů "late" (``MZ_CLOSE_LATE_RUNS``, výchozí 10): zavření 0,8 až
    2,0 s po zviditelnění, po inicializaci (běžné zavření za běhu).

Kontroly každého běhu: proces skončí do 15 s s kódem 0; INI má stejné
sekce v témže pořadí a v nich stejné klíče se stejnými hodnotami jako po
referenčním běhu (kromě času vzniku INI). Vadné hodnoty v referenčním běhu
by se projevily rozdílem u ostatních běhů.

Počet běhů: bez opravy selhalo v S38 46 ze 120 běhů "early" (38 %, z toho
8 pádů), 60 běhů by i při 10 % na běh selhalo aspoň jednou
s pravděpodobností 1 - 0,9^60 = 99,8 %.

Jen Windows (WM_CLOSE přes user32) a jen na vyžádání: proměnná
``MZ_GUI_TESTS=1``, jinak skončí kódem 77 (ctest SKIP). Binárka ``MZ_EMU``
(výchozí mz800emu.exe v kořeni repozitáře), pracovní adresář emulátoru
``MZ_EMU_CWD`` (výchozí adresář binárky). Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů

_TESTS_DIR = Path(__file__).resolve().parent
_REPO_ROOT = _TESTS_DIR.parent.parent
_EXE_CANDIDATES = [_REPO_ROOT / "mz800emu.exe"]
#: Počáteční INI: bez automatického načítání a ukládání breakpointů.
_INI_HEAD = "[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
#: Rozsah času zavření v bězích "early" (s od spuštění procesu).
_EARLY_FROM = 0.27
_EARLY_TO = 0.75
#: Rozsah času zavření v bězích "late" (s po zviditelnění okna).
_LATE_FROM = 0.8
_LATE_TO = 2.0
#: Prodleva zavření v referenčním běhu (s po zviditelnění okna).
_REF_DELAY = 3.0
#: Klíče, jejichž hodnota se mezi běhy mění vždy (čas vzniku INI), (sekce, klíč).
_VOLATILE_KEYS = {("CFGMAIN", "config_creation_timestamp")}
_WM_CLOSE = 0x0010


def _find_exe():
    """Najde binárku mz800emu (přednost má proměnná MZ_EMU)."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file():
        return Path(env).resolve()
    for c in _EXE_CANDIDATES:
        if c.is_file():
            return c
    print("ERROR: mz800emu binary not found", file=sys.stderr)
    sys.exit(1)


class _Win32:
    """Výčet oken nejvyšší úrovně procesu a WM_CLOSE (user32 přes ctypes)."""

    def __init__(self):
        import ctypes
        import ctypes.wintypes as wt
        self.ct = ctypes
        self.wt = wt
        self.u = ctypes.WinDLL("user32", use_last_error=True)
        self.proc_t = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        self.u.EnumWindows.argtypes = [self.proc_t, wt.LPARAM]
        self.u.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
        self.u.GetWindowThreadProcessId.restype = wt.DWORD
        self.u.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
        self.u.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
        self.u.IsWindowVisible.argtypes = [wt.HWND]
        self.u.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]

    def windows(self, pid):
        """Okna procesu @p pid: seznam (hwnd, třída, titulek, viditelné)."""
        out = []
        ct, wt, u = self.ct, self.wt, self.u

        def cb(hwnd, _):
            p = wt.DWORD()
            u.GetWindowThreadProcessId(hwnd, ct.byref(p))
            if p.value == pid:
                cls = ct.create_unicode_buffer(256)
                title = ct.create_unicode_buffer(256)
                u.GetClassNameW(hwnd, cls, 256)
                u.GetWindowTextW(hwnd, title, 256)
                out.append((int(hwnd), cls.value, title.value, bool(u.IsWindowVisible(hwnd))))
            return True
        u.EnumWindows(self.proc_t(cb), 0)
        return out

    def main_window(self, pid):
        """Viditelné hlavní okno SDL (třída SDL_app, ne pomocné okno s titulkem 'SDL_app'), nebo None.

        Jen viditelné: zavřít jde jen okno, které uživatel vidí; WM_CLOSE oknu,
        které SDL teprve vytváří, ho zničí uprostřed SDL_CreateWindow()
        (SetProp() selže, emulátor skončí "Failed to initialize interface").
        """
        return next((w for w in self.windows(pid)
                     if w[1] == "SDL_app" and w[2] != "SDL_app" and w[3]), None)

    def close(self, hwnd):
        """Pošle oknu WM_CLOSE (PostMessage); vrátí True při úspěchu."""
        return bool(self.u.PostMessageW(hwnd, _WM_CLOSE, 0, 0))


def _ini_sections(path):
    """Přečte INI jako seznam (sekce, seznam (klíč, hodnota)) v pořadí souboru.

    Hodnoty klíčů z _VOLATILE_KEYS se nahradí '*' (porovnává se jen jejich výskyt).
    """
    out = []
    for ln in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = ln.strip()
        if not s:
            continue
        if s.startswith("[") and s.endswith("]"):
            out.append((s[1:-1], []))
        elif "=" in s and out:
            k, v = s.split("=", 1)
            k, v = k.strip(), v.strip()
            if (out[-1][0], k) in _VOLATILE_KEYS:
                v = "*"
            out[-1][1].append((k, v))
    return out


def _run_once(w32, exe, cfg, from_start=None, after_visible=None):
    """Jeden běh emulátoru se zavřením hlavního okna.

    @param from_start Zavřít v tomto čase od spuštění (s), nejdřív ale po
           zviditelnění okna; nebo None.
    @param after_visible Zavřít tolik sekund po zviditelnění okna; nebo None.
    @return (návratový kód nebo None, čas zavření od spuštění nebo None, cesta INI).
    """
    cfg.mkdir()
    ini = cfg / "mz800emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    log = open(cfg / "emu.log", "w", encoding="utf-8", errors="replace")
    t0 = time.time()
    p = subprocess.Popen([str(exe), f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}",
                          "--no-version-check"],
                         stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                         cwd=os.environ.get("MZ_EMU_CWD") or str(exe.parent))
    closed_at = None
    visible_at = None
    try:
        while p.poll() is None and time.time() - t0 < 20.0:
            now = time.time() - t0
            w = w32.main_window(p.pid)
            if w is not None:
                if visible_at is None:
                    visible_at = now
                due = (from_start is not None and now >= from_start) or \
                      (after_visible is not None and now - visible_at >= after_visible)
                if due:
                    closed_at = now if w32.close(w[0]) else None
                    break
            time.sleep(0.002)
        try:
            rc = p.wait(timeout=15)
        except subprocess.TimeoutExpired:
            rc = None
    finally:
        emu_test_proc.kill_proc(p)
        log.close()
    return rc, closed_at, ini


def _check(rc, at, ini, ref):
    """Kontroly jednoho běhu; vrátí seznam chyb (prázdný = v pořádku)."""
    errs = []
    if at is None:
        errs.append("WM_CLOSE not posted")
    if rc != 0:
        errs.append(f"exit code {rc}" if rc is not None else "still running 15 s after close")
    size = ini.stat().st_size if ini.is_file() else -1
    got = _ini_sections(ini) if size > 0 else []
    if [s for s, _ in got] != [s for s, _ in ref]:
        errs.append(f"INI sections differ from the reference ({len(got)} vs {len(ref)})")
    else:
        diff = [f"[{s}] {a[0]} = {a[1]} (reference {b[0]} = {b[1]})"
                for (s, ka), (_, kb) in zip(got, ref) for a, b in zip(ka, kb) if a != b]
        diff += [f"[{s}] keys {len(ka)} vs {len(kb)}" for (s, ka), (_, kb) in zip(got, ref)
                 if len(ka) != len(kb)]
        if diff:
            errs.append("INI values differ from the reference: " + "; ".join(diff[:5]))
    return errs


def main():
    early = int(os.environ.get("MZ_CLOSE_INIT_RUNS", "60"))
    late = int(os.environ.get("MZ_CLOSE_LATE_RUNS", "10"))
    # Vnitřní limit podle počtu běhů; pro výchozí počty 380 s, kratší než
    # TIMEOUT 600 s v ctestu.
    emu_test_proc.install(deadline_s=60 + 4 * early + 8 * late)
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("SKIP: GUI test (opens a window); set MZ_GUI_TESTS=1 to run")
        return 77
    if os.name != "nt":
        print("SKIP: the test closes the window by WM_CLOSE (Windows only)")
        return 77
    exe = _find_exe()
    w32 = _Win32()
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_close_init_"))
    ok = False
    try:
        print(f"Close the main window during and after initialization ({exe}; {early} early runs "
              f"{_EARLY_FROM:.2f} to {_EARLY_TO:.2f} s after start, {late} late runs "
              f"{_LATE_FROM:.1f} to {_LATE_TO:.1f} s after the window is visible)")
        rc, at, ini = _run_once(w32, exe, tmp / "ref", after_visible=_REF_DELAY)
        if rc != 0 or at is None:
            print(f"FAIL: reference run (close {_REF_DELAY:.0f} s after the window is visible): "
                  f"exit code {rc}, close at {at}")
            return 1
        ref = _ini_sections(ini)
        print(f"reference run: exit code 0, close at {at:.3f} s, INI {ini.stat().st_size} B, "
              f"{len(ref)} sections")
        plan = [("early", i, _EARLY_FROM + (_EARLY_TO - _EARLY_FROM) * (i / max(1, early - 1)))
                for i in range(early)]
        plan += [("late", i, _LATE_FROM + (_LATE_TO - _LATE_FROM) * (i / max(1, late - 1)))
                 for i in range(late)]
        failed = {"early": 0, "late": 0}
        for kind, i, t in plan:
            if kind == "early":
                rc, at, ini = _run_once(w32, exe, tmp / f"{kind}-{i}", from_start=t)
            else:
                rc, at, ini = _run_once(w32, exe, tmp / f"{kind}-{i}", after_visible=t)
            errs = _check(rc, at, ini, ref)
            size = ini.stat().st_size if ini.is_file() else -1
            at_s = f"{at:.3f} s" if at is not None else "-"
            if errs:
                failed[kind] += 1
                print(f"{kind} {i}: close at {at_s}, INI {size} B: FAIL - {', '.join(errs)}")
            else:
                print(f"{kind} {i}: close at {at_s}, exit code 0, INI {size} B: ok")
        print(f"{failed['early']} of {early} early runs failed, {failed['late']} of {late} late runs failed")
        ok = failed["early"] == 0 and failed["late"] == 0
        print("PASS" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
