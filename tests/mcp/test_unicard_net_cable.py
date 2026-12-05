#!/usr/bin/env python3
"""Síťový kabel karty Unicard přes MCP (pipe): ``UNICARD/net_cable``.

Volba ``[UNICARD] net_cable`` (výchozí 1 = kabel zapojený) jde z MCP měnit
přes ``settings_set`` jako zásah menu (dbgapi SETTINGS_SET, větev UNICARD):

  A  výchozí INI bez klíče: ``settings_get`` dá true; ``net_allow_loopback``
     false a ``net_dhcp_ip`` 192.168.1.100,
  B  ``settings_set`` false: ``previous_value`` true, ``settings_get`` false;
     neplatná hodnota chybou; true zpět,
  C  při záznamu vstupů se zápis provede (vrstva sítě ho zapíše jako fakt
     LINK, E7b-2), při přehrávání ho odmítne větev karty vlastním textem
     (kabel se nezmění),
  D  s ukládáním INI: false se po ukončení zapíše do ``[UNICARD] net_cable``.

Test běží v režimu offline sítě karty (``MZ800EMU_UNICARD_NET=offline`` z ctestu,
podproces ho zdědí), karta síť v této etapě nepoužívá. Proces běží izolovaně
(dočasný ``--cfg-dir``, vlastní INI), zabíjí se jen vlastní PID.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Chyba settings_set UNICARD/net_cable při přehrávání vstupů (dispatch.c).
_IN_REPLAY = ("The network cable cannot be plugged in or unplugged while an input "
              "replay is played.")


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


def _ini(d, extra=""):
    """INI testu s vypnutým ukládáním breakpointů; sekci [UNICARD] nepíše (výchozí hodnoty)."""
    ini = d / "emu.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n" + extra, encoding="utf-8")
    return ini


def phases_abc(exe, tmp):
    """A až C v jednom procesu."""
    d = tmp / "abc"
    d.mkdir()
    emu = PipeEmu(exe, d, _ini(d))
    try:
        emu.call("pause")
        print("Phase A: defaults")
        check(_get(emu, "UNICARD/net_cable") in ("true", "1"),
              f"A: net_cable defaults to true ({_get(emu, 'UNICARD/net_cable')})")
        check(_get(emu, "UNICARD/net_allow_loopback") in ("false", "0"),
              f"A: net_allow_loopback defaults to false ({_get(emu, 'UNICARD/net_allow_loopback')})")
        check(_get(emu, "UNICARD/net_dhcp_ip") == "192.168.1.100",
              f"A: net_dhcp_ip defaults to 192.168.1.100 ({_get(emu, 'UNICARD/net_dhcp_ip')})")

        print("Phase B: settings_set")
        r = emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
        check(r.get("previous_value") == "true" and r.get("type") == "bool",
              f"B: previous value true, type bool ({r})")
        check(_get(emu, "UNICARD/net_cable") in ("false", "0"), "B: settings_get reads false")
        resp = _call_raw(emu, "settings_set", {"key": "UNICARD/net_cable", "value": "maybe"})
        check(not resp.get("success"), f"B: an invalid value is refused ({resp.get('error')})")
        r = emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "1"})
        check(r.get("previous_value") == "false", f"B: back to true ({r})")
        check(_get(emu, "UNICARD/net_cable") in ("true", "1"), "B: settings_get reads true")

        print("Phase C: input replay")
        emu.call("set_speed", {"mode": "max"})
        rec = tmp / "c.mzr"
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10})
        check(st.get("mode") == "recording", f"C: recording ({st.get('mode')})")
        r = emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
        check(r.get("previous_value") in ("true", "1"), f"C: unplugged while an input replay is recorded ({r})")
        check(_get(emu, "UNICARD/net_cable") in ("false", "0"), "C: settings_get reads false while recording")
        emu.call("run", {"frames": 10})
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "true"})
        emu.call("run", {"frames": 10})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"C: recording saved ({st.get('outcome_message')})")
        st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True})
        check(st.get("mode") == "playing", f"C: playing ({st.get('mode')})")
        resp = _call_raw(emu, "settings_set", {"key": "UNICARD/net_cable", "value": "false"})
        check(not resp.get("success") and _IN_REPLAY in (resp.get("error") or ""),
              f"C: refused while an input replay is played ({resp.get('error')})")
        emu.call("replay_play_stop")
        check(_get(emu, "UNICARD/net_cable") in ("true", "1"), "C: the cable stayed plugged in")
    finally:
        emu.close()


def phase_d(exe, tmp):
    """D: hodnota z MCP se při ukončení uloží do INI."""
    print("Phase D: saved to the INI file")
    d = tmp / "d"
    d.mkdir()
    ini = _ini(d)
    emu = PipeEmu(exe, d, ini, save_ini=True)
    try:
        emu.call("pause")
        emu.call("settings_set", {"key": "UNICARD/net_cable", "value": "false"})
    finally:
        emu.close()
    text = ini.read_text(encoding="utf-8", errors="replace")
    section = text.split("[UNICARD]", 1)[1].split("\n[", 1)[0] if "[UNICARD]" in text else ""
    vals = [ln.split("=", 1)[1].strip() for ln in section.splitlines()
            if ln.split("=", 1)[0].strip() == "net_cable"]
    check(vals == ["0"], f"D: INI has [UNICARD] net_cable = 0 ({vals})")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe("mz800emu")
    if exe is None:
        print("FAIL: mz800emu binary not found in the repository root")
        return 1
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-net-") as td:
            tmp = Path(td)
            phases_abc(exe, tmp)
            phase_d(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
