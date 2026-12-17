"""Sdílené obrazy, programy Z80 a ovládání pro testy karty GIDE (test_gide*.py).

Programy jsou vlastní bajty Z80, rozpis je u každé funkce; ``x`` v adrese portu
je horní číslice základny karty. Program vždy skončí smyčkou ``JR $``. Běží
z RAM od 3000h, kde leží RAM na všech třech platformách.

Žádný test sám o sobě. Výstup anglicky.
"""

import base64

from test_cmt_snapshot import check
from test_unicard_net_rules import _call_raw

#: Nejmenší obraz: jeden válec výchozí geometrie (16 hlav, 63 sektorů po 512 B).
IMG_SECTORS = 1008
#: Adresa programu; buffer čtení, výsledek a buffer zápisu leží v RAM za ním.
PROG, RBUF, RESULT, WBUF = 0x3000, 0x4000, 0x4200, 0x5000
#: Adresa druhé části programu prog_split().
SPLIT_REST = PROG + 0x30
#: Čítač průchodů programu prog_writer().
COUNTER = 0x4300
#: Stav disku v klidu (DRDY a DSC), s chybou a s čekajícími daty (DRQ).
ST_READY, ST_ERROR, ST_DRQ = 0x50, 0x51, 0x58
#: Příkazy ATA: čtení a zápis sektorů.
CMD_READ, CMD_WRITE = 0x20, 0x30
#: Výběr disku v registru 14: LBA master, LBA slave, CHS master.
LBA0, LBA1, CHS0 = 0xE0, 0xF0, 0xA0


# ---- Obrazy -----------------------------------------------------------------

def sector(seed, n):
    """Obsah sektoru ``n`` obrazu ``seed``: sousední bajty i sektory se liší."""
    return bytes((seed + n * 7 + i * 3) & 0xFF for i in range(512))


def image_bytes(seed, sectors=IMG_SECTORS):
    """Celý obsah obrazu ``seed``."""
    return b"".join(sector(seed, n) for n in range(sectors))


def make_image(path, seed, sectors=IMG_SECTORS):
    """Založí obraz; vrátí cestu."""
    path.write_bytes(image_bytes(seed, sectors))
    return path


def image_sector(path, n):
    """Sektor ``n`` ze souboru obrazu."""
    return path.read_bytes()[n * 512:(n + 1) * 512]


# ---- Programy ---------------------------------------------------------------

def prog_in(*ports):
    """Přečte porty přes ``IN A,(n)`` do paměti od 4000h.

    F3        DI
    DB pp     IN A,(pp)         ; pro každý port
    32 lo hi  LD (4000h + i),A
    18 FE     JR $
    """
    body = b"".join(bytes([0xDB, p, 0x32, (RBUF + i) & 0xFF, (RBUF + i) >> 8]) for i, p in enumerate(ports))
    return b"\xF3" + body + b"\x18\xFE"


def prog_sector(base, devhead, sec, cmd):
    """Jeden sektor přes INIR (čtení do 4000h) nebo OTIR (zápis z 5000h); stav na 4200h, chyba na 4201h.

    3000 F3        DI
    3001 3E dh     LD A,devhead
    3003 D3 xE     OUT (x+14),A
    3005 3E 01     LD A,1
    3007 D3 xA     OUT (x+10),A      ; počet sektorů
    3009 3E ss     LD A,sektor
    300B D3 xB     OUT (x+11),A
    300D AF        XOR A
    300E D3 xC     OUT (x+12),A      ; válec 0
    3010 D3 xD     OUT (x+13),A
    3012 3E cc     LD A,příkaz
    3014 D3 xF     OUT (x+15),A
    3016 DB xF     IN A,(x+15)
    3018 E6 08     AND 08h           ; DRQ
    301A 28 0A     JR Z,3026h
    301C 21 lo hi  LD HL,buffer
    301F 01 x8 00  LD BC,00x8h       ; B = 0: 256 bajtů
    3022 ED B2/B3  INIR / OTIR
    3024 ED B2/B3  INIR / OTIR
    3026 DB xF     IN A,(x+15)
    3028 32 00 42  LD (4200h),A
    302B DB x9     IN A,(x+9)
    302D 32 01 42  LD (4201h),A
    3030 18 FE     JR $
    """
    buf, op = (WBUF, 0xB3) if cmd == CMD_WRITE else (RBUF, 0xB2)
    return bytes([0xF3, 0x3E, devhead, 0xD3, base + 14, 0x3E, 1, 0xD3, base + 10, 0x3E, sec, 0xD3, base + 11,
                  0xAF, 0xD3, base + 12, 0xD3, base + 13, 0x3E, cmd, 0xD3, base + 15,
                  0xDB, base + 15, 0xE6, 0x08, 0x28, 0x0A, 0x21, buf & 0xFF, buf >> 8,
                  0x01, base + 8, 0x00, 0xED, op, 0xED, op,
                  0xDB, base + 15, 0x32, 0x00, 0x42, 0xDB, base + 9, 0x32, 0x01, 0x42, 0x18, 0xFE])


def prog_split(base, sec, cmd, first):
    """Začne přenos LBA sektoru ``sec``, přenese ``first`` (1 až 255) bajtů a zastaví se; od 3030h dokončí zbytek.

    Data při čtení do 4000h, při zápisu z 5000h. Druhá část čeká na nastavení
    PC na 3030h, HL pokračuje; stav uloží na 4200h a alternativní stav na
    4201h.

    3000 F3        DI
    3001 3E E0     LD A,0E0h
    3003 D3 xE     OUT (x+14),A
    3005 3E 01     LD A,1
    3007 D3 xA     OUT (x+10),A
    3009 3E ss     LD A,sektor
    300B D3 xB     OUT (x+11),A
    300D AF        XOR A
    300E D3 xC     OUT (x+12),A
    3010 D3 xD     OUT (x+13),A
    3012 3E cc     LD A,příkaz
    3014 D3 xF     OUT (x+15),A
    3016 21 lo hi  LD HL,buffer
    3019 01 x8 nn  LD BC,nnx8h       ; B = počet bajtů první části
    301C ED B2/B3  INIR / OTIR
    301E 18 FE     JR $
    3020           (výplň NOP)
    3030 01 x8 mm  LD BC,mmx8h       ; B = zbytek do 256
    3033 ED B2/B3  INIR / OTIR
    3035 ED B2/B3  INIR / OTIR       ; B = 0: dalších 256
    3037 DB xF     IN A,(x+15)
    3039 32 00 42  LD (4200h),A
    303C DB x6     IN A,(x+6)
    303E 32 01 42  LD (4201h),A
    3041 18 FE     JR $
    """
    buf, op = (WBUF, 0xB3) if cmd == CMD_WRITE else (RBUF, 0xB2)
    one = bytes([0xF3, 0x3E, 0xE0, 0xD3, base + 14, 0x3E, 1, 0xD3, base + 10, 0x3E, sec, 0xD3, base + 11,
                 0xAF, 0xD3, base + 12, 0xD3, base + 13, 0x3E, cmd, 0xD3, base + 15,
                 0x21, buf & 0xFF, buf >> 8, 0x01, base + 8, first, 0xED, op, 0x18, 0xFE])
    two = bytes([0x01, base + 8, 256 - first, 0xED, op, 0xED, op,
                 0xDB, base + 15, 0x32, 0x00, 0x42, 0xDB, base + 6, 0x32, 0x01, 0x42, 0x18, 0xFE])
    return one + bytes(SPLIT_REST - PROG - len(one)) + two



def prog_writer(base, sec, reader=LBA0):
    """Pořád dokola zapíše LBA sektor ``sec`` masteru z 5000h a přečte ho zpět do 4000h.

    Čte disk ``reader`` (LBA0 = zase master, LBA1 = slave). První bajt dat je čítač
    průchodů (4300h), každý zápis je proto jiný. Bez disku (DRQ se nenastaví) data
    přeskočí a pokračuje dál.

    3000 F3        DI
    3001 21 00 43  LD HL,4300h
    3004 34        INC (HL)
    3005 7E        LD A,(HL)
    3006 32 00 50  LD (5000h),A
    3009           tělo prog_sector() pro zápis (bez DI a JR $)
    3038           tělo prog_sector() pro čtení
    3067 18 98     JR 3001h
    """
    body = bytes([0x21, COUNTER & 0xFF, COUNTER >> 8, 0x34, 0x7E, 0x32, WBUF & 0xFF, WBUF >> 8])
    body += prog_sector(base, LBA0, sec, CMD_WRITE)[1:-2] + prog_sector(base, reader, sec, CMD_READ)[1:-2]
    return b"\xF3" + body + bytes([0x18, 256 - len(body) - 2])


# ---- Ovládání emulátoru -----------------------------------------------------

def mem_write(emu, addr, data):
    """Zápis bajtů do paměti Z80."""
    emu.call("mem_write", {"addr": addr, "data_hex": bytes(data).hex()})


def mem_read(emu, addr, n):
    """Čtení ``n`` bajtů z paměti Z80."""
    return base64.b64decode(emu.call("mem_read", {"addr": addr, "len": n})["data_b64"])


def start_prog(emu, code):
    """Nahraje program a nastaví PC; buffer čtení a výsledek vyplní bajtem 0C7h (poznat, že program nezapsal)."""
    emu.call("pause")
    mem_write(emu, RBUF, b"\xC7" * 0x210)
    mem_write(emu, PROG, code)
    emu.call("set_register", {"reg": "PC", "value": PROG})


def run_prog(emu, code, frames=3):
    """Spustí program a nechá ho doběhnout do závěrečné smyčky."""
    start_prog(emu, code)
    emu.call("run", {"frames": frames}, timeout=60)


def run_rest(emu, frames=3):
    """Dokončí přenos rozdělaný programem prog_split(); vrátí (stav, alternativní stav)."""
    emu.call("set_register", {"reg": "PC", "value": SPLIT_REST})
    emu.call("run", {"frames": frames}, timeout=60)
    return tuple(mem_read(emu, RESULT, 2))


def read_ports(emu, *ports):
    """Bajty, které program přečetl z portů instrukcí ``IN A,(n)``."""
    run_prog(emu, prog_in(*ports))
    return mem_read(emu, RBUF, len(ports))


def read_sector(emu, base, devhead, sec):
    """Přečte sektor programem; vrátí (data, stav, chyba)."""
    run_prog(emu, prog_sector(base, devhead, sec, CMD_READ))
    res = mem_read(emu, RESULT, 2)
    return mem_read(emu, RBUF, 512), res[0], res[1]


def write_sector(emu, base, devhead, sec, data):
    """Zapíše sektor programem; vrátí (stav, chyba)."""
    emu.call("pause")
    mem_write(emu, WBUF, data)
    run_prog(emu, prog_sector(base, devhead, sec, CMD_WRITE))
    res = mem_read(emu, RESULT, 2)
    return res[0], res[1]


def refused(emu, cmd, data, what, text=None):
    """Příkaz se musí odmítnout (s textem obsahujícím ``text``); vrátí text chyby."""
    r = _call_raw(emu, cmd, data)
    err = r.get("error") or ""
    check(r.get("success") is False and (text is None or text.lower() in err.lower()), f"{what}: refused ({err})")
    return err


def slot(emu, name):
    """Záznam slotu z ``media_state``."""
    found = [s for s in emu.call("media_state")["slots"] if s["slot"] == name]
    if len(found) != 1:
        check(False, f"media_state has slot {name} once")
    return found[0]


def setting(emu, name):
    """Hodnota klíče ``GIDE/<name>``: (prvek INI, živá proměnná nebo None)."""
    r = emu.call("settings_get", {"key": f"GIDE/{name}"})
    return r.get("value"), r.get("live")


def put(emu, name, value):
    """``settings_set GIDE/<name>``; vrátí data odpovědi."""
    return emu.call("settings_set", {"key": f"GIDE/{name}", "value": value})
