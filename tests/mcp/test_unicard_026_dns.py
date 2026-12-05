#!/usr/bin/env python3
"""DNS karty uc3-0.26 bez kabelu: dotaz na jméno zůstane navždy ve stavu 1.

Firmware 0.26 (unicard-mk3b ``0b8374c``) má v ``src/lwipopts.h`` ``NO_SYS 1``
a ``NO_SYS_NO_TIMERS 1``, takže ``LWIP_TIMERS`` je 0 a časovač ``dns_timer``
z ``timers.c`` se nepřeloží; ``LwIP_Periodic_Handle`` (``netconf.c``) volá jen
``tcp_tmr``, ``etharp_tmr`` a časovače DHCP. ``dns_tmr()`` tedy nikdo nevolá
(volá ho až 0.37 ``2feaff1`` ``netconf.c:226``). Dotaz na jméno odešle jen
``dns_enqueue()`` přes ``dns_check_entry()`` (stav NEW -> ASKING) a bez
odpovědi položka tabulky lwIP zůstane ASKING navždy: DNSRES vrací stav 1
(DNS_NAME_RESOLVING) a položka se neuvolní. Tabulka má 4 položky
(``DNS_TABLE_SIZE``), pátý dotaz na jméno ``dns_enqueue()`` odmítne
(``ERR_MEM``) a ``emuDNSREQ`` nastaví stav 4 (DNS_BAD_ARGS). Číselná adresa
jde přes ``ipaddr_addr()`` hned (stav 2) a tabulku nepotřebuje.

Program na MZ (mz1500emu, vlastní INI s ``net_cable = 0``, ``--no-save-ini``,
dočasný kořen SD; s výchozím kabelem by od E7b-6 dotaz po zjištění linky
odešel k resolveru hostitele):

  1  čtyři dotazy na jména, po každém DNSRES: stav 1;
  2  po 1 500 snímcích (25 s při 60 Hz; dřív emulátor po 14 s hlásil 3):
     DNSRES stav 1, pátý dotaz na jméno stav 4, číselná adresa stav 2
     a adresa 10.1.2.3, další jméno zase 4.

Na ``cbd483a0`` (modul s časovačem dns_tmr) selže bod 2 (stav 3, pátý
dotaz 1). Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_026_units1500 import _find_exe, _run_prog  # noqa: E402

#: Příkazy repozitáře karty (emu_MZFREPO.c).
C_DNSREQ = 0x88
C_DNSRES = 0x89
#: Kam program ukládá přečtené bajty.
OUT = 0x4000


def _out(port, value):
    """LD A,value; OUT (port),A."""
    return f"3E{value:02X}D3{port:02X}"


def _req(name):
    """DNSREQ: příkaz na 50h, jméno a 0Dh na 51h."""
    return _out(0x50, C_DNSREQ) + "".join(_out(0x51, ord(c)) for c in name) + _out(0x51, 0x0D)


def _res(addr, n=1):
    """DNSRES: příkaz na 50h, `n` bajtů z 51h na `addr`."""
    code = _out(0x50, C_DNSRES)
    for i in range(n):
        code += "DB51" + f"32{(addr + i) & 0xFF:02X}{(addr + i) >> 8:02X}"
    return code


def _read(emu, n):
    """Prvních `n` bajtů výstupu programu."""
    return base64.b64decode(emu.call("mem_read", {"addr": OUT, "len": n})["data_b64"])


def run(exe, tmp):
    cfg = tmp / "cfg"
    cfg.mkdir()
    sd = tmp / "sd"
    sd.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\nconnected = 1\n"
                   f"firmware = uc3-0.26\nsd_root = {sd}\nruntime_check_on_connect = 0\n"
                   "net_cable = 0\n",
                   encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("mem_write", {"addr": OUT, "data_hex": "FF" * 0x20})
        # 1: čtyři jména, po každém DNSRES
        code = "F3"
        for k in range(4):
            code += _req(f"host{k}.example") + _res(OUT + k)
        _run_prog(emu, code + "18FE", 2)
        got = _read(emu, 4)
        check(got == bytes([1, 1, 1, 1]), f"1 four name queries are resolving (state 1) ({got.hex()})")

        # 2: po 25 s bez odpovědi
        for frames in (1000, 500):
            emu.call("run", {"frames": frames}, timeout=120)
        code = ("F3" + _res(OUT + 0x10) + _req("host4.example") + _res(OUT + 0x11)
                + _req("10.1.2.3") + _res(OUT + 0x12, 5) + _req("host5.example") + _res(OUT + 0x17))
        _run_prog(emu, code + "18FE", 2)
        got = _read(emu, 0x18)[0x10:]
        check(got[0] == 1, f"2 after 25 s the last query is still resolving (state 1, no dns_tmr in 0.26) ({got[0]})")
        check(got[1] == 4, f"2 a fifth name query finds the table full (state 4) ({got[1]})")
        check(got[2:7] == bytes([2, 10, 1, 2, 3]), f"2 a numeric address resolves at once ({got[2:7].hex()})")
        check(got[7] == 4, f"2 the table stays full (state 4) ({got[7]})")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc26-dns-") as td:
            run(exe, Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
