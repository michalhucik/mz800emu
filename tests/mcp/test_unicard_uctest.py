#!/usr/bin/env python3
"""Přejímací zkouška firmwaru karty Unicard uc3-0.37: samotest ``uctest.mzf``.

``uctest.mzf`` je program Martina Lukáška (UC-UniMgr, ``src/test/uctest.asm``,
GPL-3.0-or-later), který přes porty karty projde UC API rev 2 a výsledek zapíše
do ``/UCTEST/RESULT.TXT`` na SD. Je v ``tests/data/unicard/uc3-0.37/`` i se zdrojem
a licencí (README tamtéž); proměnná prostředí ``MZ_UCTEST_MZF`` ho může nahradit
jiným překladem. Bez binárky emulátoru končí kódem 77 (SKIP).

Postup jako ``tests/emu/run_uctest.py`` v UC-UniMgr: dočasný kořen SD
s ``/UCTEST/BIG.BIN`` (1 MB), ``/UCTEST/HUGE.BIN`` (2 MB) a
``/unicard/unicard.cfg``, karta připojená s firmwarem ``uc3-0.37`` (INI),
``media_run_mzf`` a čekání na ``RESULT.TXT``. Karta bez kabelu (``net_cable = 0``
výslovně, výchozí je kabel zapojený): testy sítě a cloudu uctest sám vynechá.
S kabelem a bez sítě (ctest běží s ``MZ800EMU_UNICARD_NET=offline``) by uctest
podle STATUS (LINK=1, DNSADDR 208.67.222.222) pustil překlad jména, ten
v režimu offline selže. Pass = ``TESTS n, FAILED 0``.

S volbou ``--cloud`` (test ``mcp_unicard_uctest_cloud``, E7b-5) má karta kabel
a loopback, ``network.cfg`` s ``CLOUDHOST`` na malý HTTP server na 127.0.0.1
(``unicard_cloud_server.py``: ``cloud:/`` se složkou ``featured``,
``featured/Fatty.mzf`` = syntetický MZF typu 01h o 8577 B, jiný soubor 404)
a režim offline s tabulkou jmen ``github.com=127.0.0.1`` (test DNS). uctest pak
projde i testy DNS a svazku ``cloud:`` (výpis, OPEN, chybějící soubor 7/3,
STATUS ``CLOUD=OK``); pass = ``FAILED 0`` a stažení ``Fatty.mzf`` na serveru.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_insert_ini import _find_exe  # noqa: E402
from unicard_cloud_server import CloudServer, make_mzf  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
#: Obsah souboru pro COPY a SEEK (stejný vzor jako run_uctest.py v UC-UniMgr).
BIG = bytes((i * 7 + (i >> 8)) & 0xFF for i in range(1 << 20))
#: Nejvýš tolik snímků se čeká na výsledek.
MAX_FRAMES = 100 * 50


def find_mzf():
    """Cesta k uctest.mzf, nebo None."""
    env = os.environ.get("MZ_UCTEST_MZF")
    if env and Path(env).is_file():
        return Path(env).resolve()
    p = REPO / "tests" / "data" / "unicard" / "uc3-0.37" / "uctest.mzf"
    return p if p.is_file() else None


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    cloud = "--cloud" in sys.argv[1:]
    srv = None
    exe = _find_exe("mz800emu")
    mzf = find_mzf()
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    if mzf is None:
        print("FAIL: uctest.mzf not found (MZ_UCTEST_MZF or tests/data/unicard/uc3-0.37/uctest.mzf)")
        return 1
    with tempfile.TemporaryDirectory(prefix="mz-uctest-") as td:
        td = Path(td)
        sd = td / "sd"
        (sd / "UCTEST").mkdir(parents=True)
        (sd / "unicard").mkdir()
        (sd / "UCTEST" / "BIG.BIN").write_bytes(BIG)
        (sd / "UCTEST" / "HUGE.BIN").write_bytes(BIG * 2)
        (sd / "unicard" / "unicard.cfg").write_bytes(b"[MZ800]\r\nBORDER=0\r\n")
        net = "net_cable = 0\n"
        env = {}
        if cloud:
            srv = CloudServer()
            srv.add_dir("/", ["featured"], {})
            srv.add_dir("/featured", [], {"Fatty.mzf": make_mzf("FATTY", 8577 - 128)})
            (sd / "unicard" / "network.cfg").write_bytes(f"CLOUDHOST=127.0.0.1:{srv.port}\r\n".encode())
            net = "net_cable = 1\nnet_allow_loopback = 1\n"
            env = {"MZ800EMU_UNICARD_NET": "offline", "MZ800EMU_UNICARD_NET_HOSTS": "github.com=127.0.0.1"}
        ini = td / "emu.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\nsd_min_free_mb = 0\n"
                       f"connected = 1\nfirmware = uc3-0.37\nsd_root = {sd}\n"
                       "runtime_check_on_connect = 0\n" + net, encoding="utf-8")
        result = sd / "UCTEST" / "RESULT.TXT"
        text = ""
        saved = {k: os.environ.get(k) for k in env}
        os.environ.update(env)
        try:
            emu = PipeEmu(exe, td, ini)
        finally:
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
        try:
            emu.call("media_run_mzf", {"path": str(mzf)})
            frames = 0
            while frames < MAX_FRAMES:
                emu.call("run", {"frames": 50}, timeout=120)
                frames += 50
                if result.exists():
                    text = result.read_bytes().decode("latin-1")
                    if "TESTS " in text:
                        break
        finally:
            emu.close()
            if srv:
                srv.close()
    if not text:
        print(f"FAIL: RESULT.TXT not written after {frames} frames")
        return 1
    lines = text.split("\r\n")
    fails = [ln for ln in lines if ln.startswith("FAIL ")]
    summary = [ln for ln in lines if ln.startswith("TESTS ")]
    for ln in fails:
        print(f"  {ln}")
    print(f"  {summary[-1] if summary else 'no summary'} (frames {frames})")
    if fails or not summary or not summary[-1].endswith("FAILED 0"):
        print("FAIL")
        return 1
    if cloud:
        # testy cloudu nesmí uctest vynechat ("NO CLOUD TESTS")
        if "NO CLOUD TESTS" in text or not srv.count("download", "/featured/Fatty.mzf"):
            print("FAIL: uctest skipped the cloud tests")
            return 1
        print(f"  cloud requests: {len(srv.requests)}")
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
