#!/usr/bin/env python3
"""INI ``[UNICARD] firmware``: volba firmwaru karty identifikátorem z registru.

Firmware karty Unicard se volí klíčem ``firmware`` (identifikátor modulu,
``devdoc/unicard/firmware-moduly.md``); starší klíč ``fw_version`` (0 = uc1,
1 = uc3) zůstává kvůli starším INI. Emulátor (mz800emu, režim MCP pipe bez
``--no-save-ini``, karta odpojená) se spustí s danou sekcí ``[UNICARD]``,
hned se ukončí a kontroluje se uložené INI:

  1. jen ``firmware = uc3-0.37``         -> firmware uc3-0.37, fw_version 1,
  2. jen ``fw_version = 1`` (starší INI) -> firmware uc3-0.37 (na MZ-800 je starý kód 1 0.37),
  3. neznámý ``firmware`` + fw_version 0 -> firmware uc1-rev60 (rozhodne fw_version),
  4. sekce chybí                         -> výchozí firmware MZ-800 uc1-rev60, fw_version 0,
  5. ``firmware = uc3-0.26`` (na MZ-800 není, jen MZ-700 a MZ-1500) + fw_version 0
     -> výchozí firmware stroje uc1-rev60.

Binárka: kořen repa. Bez ní kód 77 (SKIP). Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů
from test_cli_cmt import PipeEmu, TestFailure  # noqa: E402
from test_media_insert_ini import _find_exe, _ini_value, _INI_HEAD  # noqa: E402

CASES = (
    ("1-firmware-key", "[UNICARD]\nconnected = 0\nfirmware = uc3-0.37\n", "uc3-0.37", "1"),
    ("2-legacy-fw_version", "[UNICARD]\nconnected = 0\nfw_version = 1\n", "uc3-0.37", "1"),
    ("3-unknown-firmware", "[UNICARD]\nconnected = 0\nfirmware = no-such-fw\nfw_version = 0\n", "uc1-rev60", "0"),
    ("4-no-section", "", "uc1-rev60", "0"),
    ("5-uc3-0.26-not-on-mz800", "[UNICARD]\nconnected = 0\nfirmware = uc3-0.26\nfw_version = 0\n", "uc1-rev60", "0"),
)


def run(exe, tmp):
    """Projde případy; vrátí seznam selhání (prázdný = PASS)."""
    failed = []
    for name, section, want_fw, want_code in CASES:
        cfg = tmp / name
        cfg.mkdir()
        ini = cfg / "emu.ini"
        ini.write_text(_INI_HEAD + section, encoding="utf-8")
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
        try:
            emu.call("pause")
        finally:
            emu.close()
        got_fw = _ini_value(ini, "UNICARD", "firmware")
        got_code = _ini_value(ini, "UNICARD", "fw_version")
        ok = (got_fw == want_fw) and (got_code == want_code)
        print(f"  {'PASS' if ok else 'FAIL'}: {name}: firmware = {got_fw!r} (want {want_fw!r}), "
              f"fw_version = {got_code!r} (want {want_code!r})")
        if not ok:
            failed.append(name)
    return failed


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_unicard_ini_fw_"))
    try:
        failed = run(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        print(f"Artifacts kept in {tmp}")
        return 1
    if failed:
        print(f"FAIL: {len(failed)} case(s): {', '.join(failed)}")
        print(f"Artifacts kept in {tmp}")
        return 1
    emu_test_proc.rmtree_retry(tmp)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
