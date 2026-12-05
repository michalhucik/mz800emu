#!/usr/bin/env python3
"""Pravidla sítě karty Unicard a rezerva místa na SD přes MCP (pipe).

Klíče ``[UNICARD] net_profile``, ``net_allow``, ``net_deny`` (text, ověřené
pravidly ``unicard_net_policy.h``) a ``sd_min_free_mb`` (MiB):

  A  výchozí INI bez klíčů: profil ``internet``, prázdné ``net_allow``
     a ``net_deny``, ``sd_min_free_mb`` 1024,
  B  ``settings_set`` platné hodnoty (zapíše se bez mezer na okrajích);
     neplatná položka (jméno DNS, hostitelské bity, neznámý profil, rezerva
     nad mez) se odmítne celá čitelnou chybou se jménem klíče a položkou
     a hodnota zůstane,
  C  migrace: ``net_allow_loopback = 1`` ze starého INI se převede na výjimku
     ``127.0.0.0/8:*`` v ``net_allow`` (za existující pravidla) a starý klíč
     je 0; při uložení INI se zapíše nový stav,
  D  při přehrávání vstupů se změna pravidel odmítne vlastním textem.

Test běží v režimu offline sítě karty (``MZ800EMU_UNICARD_NET=offline`` z ctestu,
podproces ho zdědí). Proces běží izolovaně (dočasný ``--cfg-dir``, vlastní INI),
zabíjí se jen vlastní PID. Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Chyba settings_set pravidel sítě při přehrávání vstupů (dispatch.c).
_IN_REPLAY = "The network rules cannot be changed while an input replay is played."


def _call_raw(emu, cmd, data=None, timeout=30.0):
    """Request bez výjimky při neúspěchu: celá response (``success``, ``error``, ``data``)."""
    emu.rid += 1
    rid = emu.rid
    emu.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(timeout, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
    if resp is None:
        raise TestFailure(f"no response to {cmd} (emulator exit code: {emu.proc.poll()})")
    return resp


def _get(emu, key):
    """Hodnota klíče INI (``settings_get``)."""
    return emu.call("settings_get", {"key": key}).get("value")


def _ini(d, unicard=""):
    """INI testu s vypnutým ukládáním breakpointů a volitelnou sekcí [UNICARD]."""
    ini = d / "emu.ini"
    text = "[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
    if unicard:
        text += "[UNICARD]\n" + unicard
    ini.write_text(text, encoding="utf-8")
    return ini


def _refused(emu, key, value, needles):
    """settings_set musí selhat, chyba obsahovat všechny ``needles`` a hodnota zůstat."""
    before = _get(emu, key)
    resp = _call_raw(emu, "settings_set", {"key": key, "value": value})
    err = resp.get("error") or ""
    check(not resp.get("success"), f"{key} = {value!r} is refused ({err})")
    for n in needles:
        check(n in err, f"{key} = {value!r}: the error names {n!r} ({err})")
    check(_get(emu, key) == before, f"{key} keeps {before!r} after a refused value")


def phases_abd(exe, tmp):
    """A, B a D v jednom procesu."""
    d = tmp / "abd"
    d.mkdir()
    emu = PipeEmu(exe, d, _ini(d))
    try:
        emu.call("pause")
        print("Phase A: defaults")
        check(_get(emu, "UNICARD/net_profile") == "internet",
              f"A: net_profile defaults to internet ({_get(emu, 'UNICARD/net_profile')})")
        check(_get(emu, "UNICARD/net_allow") == "", "A: net_allow is empty")
        check(_get(emu, "UNICARD/net_deny") == "", "A: net_deny is empty")
        check(_get(emu, "UNICARD/sd_min_free_mb") == "1024",
              f"A: sd_min_free_mb defaults to 1024 ({_get(emu, 'UNICARD/sd_min_free_mb')})")

        print("Phase B: settings_set")
        r = emu.call("settings_set", {"key": "UNICARD/net_allow", "value": " 192.168.1.50:6502, public:23 "})
        check(r.get("previous_value") == "", f"B: previous net_allow empty ({r})")
        check(_get(emu, "UNICARD/net_allow") == "192.168.1.50:6502, public:23",
              f"B: net_allow stored trimmed ({_get(emu, 'UNICARD/net_allow')!r})")
        r = emu.call("settings_set", {"key": "UNICARD/net_profile", "value": "internet_lan"})
        check(r.get("previous_value") == "internet", f"B: previous profile internet ({r})")
        emu.call("settings_set", {"key": "UNICARD/net_deny", "value": "10.0.0.0/8:*"})
        check(_get(emu, "UNICARD/net_deny") == "10.0.0.0/8:*", "B: net_deny set")
        _refused(emu, "UNICARD/net_allow", "192.168.1.50:6502, nas:80", ["net_allow", "'nas:80'"])
        _refused(emu, "UNICARD/net_deny", "192.168.1.1/24:*", ["net_deny", "host bits"])
        _refused(emu, "UNICARD/net_profile", "everything", ["net_profile", "'everything'"])
        _refused(emu, "UNICARD/sd_min_free_mb", "2000000", ["out of range"])
        r = emu.call("settings_set", {"key": "UNICARD/sd_min_free_mb", "value": "0"})
        check(_get(emu, "UNICARD/sd_min_free_mb") == "0", "B: the SD reserve can be switched off")

        print("Phase D: input replay")
        emu.call("set_speed", {"mode": "max"})
        rec = tmp / "d.mzr"
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10})
        check(st.get("mode") == "recording", f"D: recording ({st.get('mode')})")
        emu.call("settings_set", {"key": "UNICARD/net_profile", "value": "off"})
        check(_get(emu, "UNICARD/net_profile") == "off", "D: the profile changes while recording")
        emu.call("run", {"frames": 10})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"D: recording saved ({st.get('outcome_message')})")
        st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True})
        check(st.get("mode") == "playing", f"D: playing ({st.get('mode')})")
        resp = _call_raw(emu, "settings_set", {"key": "UNICARD/net_profile", "value": "all"})
        check(not resp.get("success") and _IN_REPLAY in (resp.get("error") or ""),
              f"D: refused while an input replay is played ({resp.get('error')})")
        emu.call("replay_play_stop")
        check(_get(emu, "UNICARD/net_profile") == "off", "D: the profile stayed off")
    finally:
        emu.close()


def _ini_values(ini, key):
    """Hodnoty klíče v sekci [UNICARD] uloženého INI."""
    text = ini.read_text(encoding="utf-8", errors="replace")
    section = text.split("[UNICARD]", 1)[1].split("\n[", 1)[0] if "[UNICARD]" in text else ""
    return [ln.split("=", 1)[1].strip() for ln in section.splitlines()
            if ln.split("=", 1)[0].strip() == key]


def phase_c(exe, tmp):
    """C: migrace net_allow_loopback a uložení."""
    print("Phase C: migration of net_allow_loopback")
    d = tmp / "c"
    d.mkdir()
    ini = _ini(d, "net_allow_loopback = 1\nnet_allow = 10.0.0.1:80\n")
    emu = PipeEmu(exe, d, ini, save_ini=True)
    try:
        emu.call("pause")
        check(_get(emu, "UNICARD/net_allow") == "10.0.0.1:80, 127.0.0.0/8:*",
              f"C: loopback exception appended ({_get(emu, 'UNICARD/net_allow')!r})")
        check(_get(emu, "UNICARD/net_allow_loopback") in ("false", "0"),
              f"C: the old key reads false ({_get(emu, 'UNICARD/net_allow_loopback')})")
        check(_get(emu, "UNICARD/net_profile") == "internet", "C: no net_profile means internet")
    finally:
        emu.close()
    check(_ini_values(ini, "net_allow") == ["10.0.0.1:80, 127.0.0.0/8:*"],
          f"C: INI has the migrated net_allow ({_ini_values(ini, 'net_allow')})")
    check(_ini_values(ini, "net_allow_loopback") in ([], ["0"]),
          f"C: INI no longer enables the old key ({_ini_values(ini, 'net_allow_loopback')})")

    # druhý start z uloženého INI: výjimka se nepřidá podruhé
    emu = PipeEmu(exe, d, ini)
    try:
        emu.call("pause")
        check(_get(emu, "UNICARD/net_allow") == "10.0.0.1:80, 127.0.0.0/8:*",
              f"C: second start keeps a single exception ({_get(emu, 'UNICARD/net_allow')!r})")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe("mz800emu")
    if exe is None:
        print("FAIL: mz800emu binary not found in the repository root")
        return 1
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rules-") as td:
            tmp = Path(td)
            phases_abd(exe, tmp)
            phase_c(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
