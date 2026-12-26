#!/usr/bin/env python3
"""Zkouška aplikací pro macOS sestavených `make portable-mac`. Volá ji úloha `macos` v .github/workflows/build.yml.

    macos_app_smoke.py <složka s aplikacemi> <složka výstupů> <program.mzf> <jiný program.mzf>

Každou ze čtyř aplikací spustí z kořene disku (tak ji spouští Finder) a ověří:

  1. program s oknem běží zadaný počet snímků, uloží snímek obrazu počítače a na žádost systému o ukončení
     (SIGTERM, v SDL událost ukončení) skončí kódem 0; s oknem emulátor po podmínce konce sám neskončí,
  2. nenačetl žádnou knihovnu z Homebrew (DYLD_PRINT_LIBRARIES),
  3. našel své zdroje ve složce Resources (žádná hláška o chybějícím ui_resources),
  4. po ukončení leží nastavení v ~/Library/Application Support/<program>/,
  5. do aplikace se nic nezapsalo: její podpis dál platí,
  6. každá přibalená knihovna má ve složce Resources/licenses soubor licence a knihovna libintl (balík gettext)
     text LGPL, který v balíku Homebrew není; ve složce je i soupis README.txt a licence vloženého kódu
     (Dear ImGui) a soupis odkazuje jen na soubory, které v aplikaci jsou.

U mz800emu navíc předá soubor MZF přes `open -a`, tedy stejnou cestou jako dvojklik a puštění na ikonu: poprvé
aplikaci s ním spustí, podruhé ho dostane běžící aplikace. Že emulátor program zavedl, pozná podle jeho těla
v paměti (čte ji přes MCP po TCP); druhý proces vzniknout nesmí. Aplikaci pak ukončí jako uživatel z Docku
(žádost systému o ukončení); příkaz MCP `shutdown` ukončuje jen emulátor řízený rourou.

Okno je skutečné. Displej Retina runner nemá, ostrost obrazu zkouška neověřuje. Výstup anglicky, řádky `::error::`
čte GitHub jako anotace. Exit code: 0 = v pořádku, 1 = chyba.
"""
from pathlib import Path
import base64
import json
import os
import socket
import struct
import subprocess
import sys
import time

PROGRAMS = ("mz800emu", "mz1500emu", "mz700emu-pal", "mz700emu-ntsc")
#: Jméno souboru s nastavením ve složce nastavení programu (cfgmain.c: <platforma>emu.ini).
INI = {"mz800emu": "mz800emu.ini", "mz1500emu": "mz1500emu.ini",
       "mz700emu-pal": "mz700emu.ini", "mz700emu-ntsc": "mz700emu.ini"}
#: Kolik bajtů těla programu se porovnává s pamětí emulátoru.
PROBE = 256
#: Vlastní porty, výchozí 23800 může mít emulátor uživatele.
PORT = 23871
HOMEBREW = ("/opt/homebrew", "/usr/local/")
#: Hlášky, které znamenají, že program nenašel sám sebe nebo své zdroje.
BAD_LOG = ("directory was not found in the home directory", "binary dir detection failed",
           "cannot create the settings folder")
OPTIONS = ("--no-version-check",)
#: Kolik snímků běží program spuštěný přímo (50 za sekundu, u MZ-700 NTSC a MZ-1500 60).
FRAMES = 250


class Failure(Exception):
    """Zkouška selhala; text je anglicky pro výpis CI."""


def mzf_body(path):
    """Vrátí (adresa uložení, tělo) programu MZF: hlavička má 128 bajtů, velikost na 12h, adresa na 14h."""
    data = Path(path).read_bytes()
    if len(data) < 128:
        raise Failure(f"{path} is not an MZF file")
    size, start = struct.unpack("<HH", data[0x12:0x16])
    body = data[128:128 + size]
    if not size or len(body) != size:
        raise Failure(f"{path} has a damaged MZF header")
    return start, body


class Mcp:
    """Spojení s MCP serverem běžícího emulátoru: řádky JSON přes TCP."""

    def __init__(self, port, alive, timeout=60.0):
        """Čeká na spojení; alive() vrací False, když program mezitím skončil."""
        self.sock = None
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if not alive():
                raise Failure("the emulator exited during startup")
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
                break
            except OSError:
                time.sleep(0.3)
        if self.sock is None:
            raise Failure(f"cannot connect to MCP TCP port {port}")
        self.sock.settimeout(60.0)
        self.stream = self.sock.makefile("rw", buffering=1, encoding="utf-8", newline="\n")
        self.rid = 0
        if self._read(lambda m: m.get("type") == "hello") is None:
            raise Failure("no hello from the emulator")

    def _read(self, wanted):
        while True:
            try:
                line = self.stream.readline()
            except OSError:
                return None
            if not line:
                return None
            try:
                message = json.loads(line)
            except ValueError:
                continue
            if wanted(message):
                return message

    def call(self, cmd, data=None, must=True):
        """Pošle příkaz a vrátí data odpovědi; s must=False vrací při chybě nebo bez odpovědi None."""
        self.rid += 1
        rid = self.rid
        try:
            self.stream.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}) + "\n")
            self.stream.flush()
        except OSError:
            response = None
        else:
            response = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid)
        if response is None or not response.get("success"):
            if must:
                raise Failure(f"{cmd} failed: {response.get('error') if response else 'no response'}")
            return None
        return response.get("data") or {}

    def memory(self, addr, length):
        """Bajty paměti z pohledu procesoru."""
        return base64.b64decode(self.call("mem_read", {"addr": addr, "len": length})["data_b64"])

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def wait_program(mcp, mzf, what, timeout=60.0):
    """Čeká, až je v paměti emulátoru začátek těla programu MZF."""
    start, body = mzf_body(mzf)
    want = body[:PROBE]
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if mcp.memory(start, len(want)) == want:
            print(f"  {what}: {Path(mzf).name} is loaded at {start:04X}h")
            return
        time.sleep(0.5)
    raise Failure(f"{what}: {Path(mzf).name} was not loaded")


def processes(program):
    """Čísla běžících procesů programu."""
    result = subprocess.run(["pgrep", "-x", program], capture_output=True, text=True)
    return sorted(int(pid) for pid in result.stdout.split())


def quit_application(program, timeout=30.0):
    """Požádá aplikaci o ukončení stejně jako Dock a čeká na konec; zbylý proces ukončí a ohlásí chybu."""
    subprocess.run(["osascript", "-e", f'tell application id "io.github.michalhucik.{program}" to quit'],
                   capture_output=True)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if not processes(program):
            return
        time.sleep(0.3)
    subprocess.run(["pkill", "-x", program])
    raise Failure(f"{program} did not exit when asked to quit")


def check_log(program, log):
    """Ověří výpis programu: žádná knihovna z Homebrew, zdroje nalezené. Vrátí počet načtených knihoven."""
    text = Path(log).read_text(encoding="utf-8", errors="replace")
    # řádek dyld končí cestou načtené knihovny; přesný tvar se mezi verzemi macOS liší
    loaded = [line for line in text.splitlines() if line.startswith("dyld")]
    if not loaded:
        raise Failure(f"{program}: no dyld lines in the log, the library check did not run")
    foreign = [line.strip() for line in loaded if any(place in line for place in HOMEBREW)]
    if foreign:
        raise Failure(f"{program} loads Homebrew libraries: {'; '.join(foreign[:5])}")
    for line in text.splitlines():
        if any(bad in line for bad in BAD_LOG):
            raise Failure(f"{program}: {line.strip()}")
    return len(loaded)


def check_after(program, app, before):
    """Po ukončení: nastavení ve složce uživatele, aplikace beze změny."""
    support = Path.home() / "Library" / "Application Support" / program
    ini = support / INI[program]
    if not ini.is_file():
        found = sorted(p.name for p in support.iterdir()) if support.is_dir() else "no folder"
        raise Failure(f"{program}: settings file {ini} was not written ({found})")
    result = subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)], capture_output=True, text=True)
    if result.returncode:
        raise Failure(f"{program}: the application was modified, signature check failed: {result.stderr.strip()}")
    after = sorted(str(p.relative_to(app)) for p in app.rglob("*"))
    if after != before:
        extra = sorted(set(after) - set(before))[:5]
        raise Failure(f"{program}: files appeared inside the application: {extra}")
    print(f"  settings in {support}: {', '.join(sorted(p.name for p in support.iterdir()))}")


def check_licenses(program, app):
    """Licence přibalených knihoven: každý balík má aspoň jeden soubor, gettext i text LGPL knihovny libintl."""
    licenses = app / "Contents" / "Resources" / "licenses"
    packages = sorted(p for p in licenses.iterdir() if p.is_dir()) if licenses.is_dir() else []
    if not packages:
        raise Failure(f"{program}: no licenses of the bundled libraries in {licenses}")
    listing = []
    for package in packages:
        files = sorted(p.relative_to(package).as_posix() for p in package.rglob("*") if p.is_file())
        if not files:
            raise Failure(f"{program}: no license file for the bundled package {package.name}")
        listing.append(f"{package.name} ({', '.join(files)})")
    lgpl = licenses / "gettext" / "gettext-runtime" / "intl" / "COPYING.LIB"
    if (licenses / "gettext").is_dir() and "LESSER GENERAL PUBLIC LICENSE" not in lgpl.read_text(errors="replace")[:200]:
        raise Failure(f"{program}: the LGPL text of libintl is missing ({lgpl})")
    readme = licenses / "README.txt"
    if not readme.is_file() or not (licenses / "imgui" / "LICENSE.txt").is_file():
        raise Failure(f"{program}: the list of licenses or the license of the built-in code is missing in {licenses}")
    # řádky odsazené o šest mezer jsou cesty od složky Resources
    for line in readme.read_text(encoding="utf-8").splitlines():
        if line.startswith("      ") and not (licenses.parent / line.strip()).exists():
            raise Failure(f"{program}: {readme} refers to {line.strip()}, which is not in the application")
    return "; ".join(listing)


def screenshot(out, name):
    """Snímek obrazovky runneru; když ho systém nepovolí, nic se neděje."""
    subprocess.run(["screencapture", "-x", str(out / name)], capture_output=True)


def direct_start(folder, out, program, port):
    """Spustí program aplikace přímo, z kořene disku, a po FRAMES snímcích ho požádá o ukončení."""
    app = folder / f"{program}.app"
    binary = app / "Contents" / "MacOS" / program
    before = sorted(str(p.relative_to(app)) for p in app.rglob("*"))
    log = out / f"{program}.log"
    picture = out / f"smoke-{program}.png"
    picture.unlink(missing_ok=True)
    env = dict(os.environ, DYLD_PRINT_LIBRARIES="1")
    with open(log, "w", encoding="utf-8") as stream:
        proc = subprocess.Popen([str(binary), "--exit-after-frames", str(FRAMES),
                                 "--exit-screenshot", str(picture), *OPTIONS], cwd="/", env=env,
                                stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT)
        try:
            # po podmínce konce emulátor zapíše snímek a s oknem zůstane stát v pauze
            deadline = time.monotonic() + 120.0
            while not picture.is_file() and proc.poll() is None and time.monotonic() < deadline:
                time.sleep(0.3)
            if proc.poll() is not None:
                raise Failure(f"{program} exited by itself with code {proc.returncode}")
            if not picture.is_file():
                raise Failure(f"{program} did not reach {FRAMES} frames")
            time.sleep(1.0)
            screenshot(out, f"desktop-{program}.png")
            proc.terminate()
            try:
                code = proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                raise Failure(f"{program} did not exit when asked to quit") from None
            if code:
                raise Failure(f"{program} exited with code {code}")
        finally:
            if proc.poll() is None:
                proc.kill()
    if not picture.is_file() or picture.read_bytes()[:8] != b"\x89PNG\r\n\x1a\n":
        raise Failure(f"{program} did not write the screenshot {picture}")
    count = check_log(program, log)
    print(f"  started from /, ran {FRAMES} frames, {count} libraries loaded, none from Homebrew")
    check_after(program, app, before)


def open_files(folder, out, program, port, first, second):
    """Předá soubory přes `open -a`: poprvé aplikaci spustí, podruhé soubor dostane běžící aplikace."""
    app = folder / f"{program}.app"
    before = sorted(str(p.relative_to(app)) for p in app.rglob("*"))
    log = out / f"{program}-open.log"
    if processes(program):
        raise Failure(f"{program} is still running before the open test")
    subprocess.run(["open", "--stderr", str(log), "--stdout", str(log), "-a", str(app), str(first),
                    "--args", "--mcp-tcp-port", str(port), *OPTIONS], check=True)
    started = time.monotonic()
    try:
        mcp = Mcp(port, lambda: bool(processes(program)) or time.monotonic() - started < 20.0)
        try:
            wait_program(mcp, first, "file passed at start")
        except Failure:
            # co o souboru ví emulátor: řádek o souboru ze systému a konec výpisu
            text = log.read_text(encoding="utf-8", errors="replace") if log.is_file() else "(no log)"
            lines = [line for line in text.splitlines() if "dyld" not in line and line.strip()]
            for line in [line for line in lines if "File from" in line or "MZF" in line.upper()][:8] + lines[-12:]:
                print(f"::warning::open log: {line}")
            screenshot(out, f"smoke-{program}-open-failed.png")
            raise
        pids = processes(program)
        subprocess.run(["open", "-a", str(app), str(second)], check=True)
        wait_program(mcp, second, "file passed to the running application")
        if processes(program) != pids:
            raise Failure(f"a second {program} process was started: {pids} -> {processes(program)}")
        screenshot(out, f"smoke-{program}-open.png")
        mcp.close()
        quit_application(program)
    finally:
        if processes(program):
            subprocess.run(["pkill", "-x", program])
    check_after(program, app, before)


def main():
    if len(sys.argv) != 5:
        sys.exit("Usage: macos_app_smoke.py <folder with applications> <output dir> <first.mzf> <second.mzf>")
    folder, out, first, second = (Path(arg).resolve() for arg in sys.argv[1:])
    out.mkdir(parents=True, exist_ok=True)
    (start1, body1), (start2, body2) = mzf_body(first), mzf_body(second)
    if (start1, body1[:PROBE]) == (start2, body2[:PROBE]):
        sys.exit("The two MZF files must differ at their beginning")
    try:
        for index, program in enumerate(PROGRAMS):
            print(f"{program}.app")
            direct_start(folder, out, program, PORT + index)
            listing = check_licenses(program, folder / f"{program}.app")
            if index == 0:
                print(f"::notice::Licenses of the bundled libraries: {listing}")
        print("mz800emu.app, files through open -a")
        open_files(folder, out, "mz800emu", PORT + len(PROGRAMS), first, second)
    except (Failure, OSError, subprocess.CalledProcessError) as error:
        print(f"::error::{error}")
        for log in sorted(out.glob("*.log")):
            lines = [line for line in log.read_text(encoding="utf-8", errors="replace").splitlines()
                     if "dyld" not in line]
            for line in lines[-6:]:
                print(f"::warning::{log.name}: {line}")
        sys.exit(1)
    print("=== All applications passed ===")


if __name__ == "__main__":
    main()
