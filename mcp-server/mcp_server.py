#!/usr/bin/env python3
"""MCP server pro mz800emu - FastMCP wrapper s pipe nebo TCP transportem.

Tento modul implementuje Python MCP (Model Context Protocol) server, který
komunikuje s Claude Code (nebo jiným MCP klientem) přes stdio MCP transport
a dispatchuje příkazy na headless emulátor mz800emu. Komunikace s emu
backendem probíhá přes JSONL (line-delimited JSON) protokol a může běžet
přes dva alternativní transporty:

* ``pipe`` (default) - mcp_server.py spawne ``mz800emu.exe --mcp-pipe``
  jako child subprocess a komunikuje přes jeho stdin/stdout.
* ``tcp`` - mcp_server.py se připojí na běžící GUI emulátor, který má
  zapnutý MCP TCP server (Tools -> MCP TCP Server -> Start, nebo
  ``--mcp-tcp-port=23800`` na příkazové řádce). V tomto módu se
  nespawnuje žádný subprocess - sdílí se jedna live session mezi
  uživatelem (GUI) a AI klientem (MCP).

Výběr transportu je řízený env proměnnou ``MZ800EMU_TRANSPORT``:

    MZ800EMU_TRANSPORT=pipe (default) | tcp
    MZ800EMU_TCP_HOST=127.0.0.1 (pouze tcp)
    MZ800EMU_TCP_PORT=23800 (pouze tcp)
    MZ800EMU_EXE=./mz800emu.exe (pouze pipe)
    MZ800EMU_WORK_DIR=<adresář> (pouze pipe, předá se jako --work-dir)
    MZ800EMU_CFG_DIR=<adresář> (pouze pipe, předá se jako --cfg-dir)

Architektura:

    Claude Code  <-- MCP stdio JSON-RPC -->  mcp_server.py
                                                  |
                                                  | JSONL přes
                                                  | pipe NEBO TCP
                                                  v
                          mz800emu (subprocess --mcp-pipe NEBO běžící GUI)

Stav V1.A.1:

    - Dva transporty (pipe / tcp) přes polymorphic ``_Transport``
      abstrakci.
    - 22 toolů celkem:
        * V0.B.3 (10): emu_status, emu_ping, emu_pause,
          emu_get_registers, emu_mem_read, emu_mem_write (sensitive!),
          emu_run, emu_reset, emu_bp_add, emu_bp_list.
        * V0.B.6 (7): emu_bp_remove, emu_bp_clear, emu_bp_enable,
          emu_step_into, emu_step_over, emu_step_n, emu_run_until_addr.
        * V1.A.1 (5): emu_snapshot_save, emu_snapshot_save_buffer,
          emu_snapshot_load, emu_snapshot_load_buffer,
          emu_cooperation_hint_set.
    - 7 read-only Resources (V0.B.7):
        * emulator://state, emulator://cpu/registers,
          emulator://memory/{addr_hex}/{length} (= template URI),
          emulator://breakpoints, emulator://platform/info (stub),
          emulator://config/mcp, emulator://config/peripherals (stub).
    - Lazy connect - spawn pipe childa NEBO TCP konexe se provede až
      při prvním tool callu, takže discovery (``tools/list``,
      ``resources/list``) z Claude Code je instantní.
    - Žádné EVENT subscribe / TRAP forwarding (= V1.A+).

Logging:

    MCP wire protocol používá stdio (stdin/stdout) pro JSON-RPC zprávy.
    Cokoliv napsaného na stdout/stderr by mohlo MCP wire protokol rozbít
    (Claude Code by JSON-RPC frameování ztratil). Proto je veškerý
    logging směřován do souboru ``mcp_server.log`` v adresáři tohoto
    modulu. Diagnostiku tedy hledej tam, ne v terminálu.

Reference design:

    Inspirováno ``~/projects/ai2-mz800emu/mcp-server/mcp_server.py``
    (791 řádků, FastMCP). Tento V0.B.2 skeleton je výrazně menší
    a slouží jako základ pro V0.B.3+.
"""

import asyncio
import configparser
import contextlib
import contextvars
import functools
import json
import logging
import logging.handlers
import os
import subprocess
import re
from pathlib import Path
from typing import Annotated, Any, Optional

from mcp.server.fastmcp import FastMCP
from mcp.server.fastmcp.resources import TextResource
from pydantic import BeforeValidator, WithJsonSchema


# === Čísla v soustavách (vstup i výstup nástrojů) ====================
#
# Argumenty MCP jsou čísla v JSON, která hex literál nemají; agent proto
# převáděl adresy do desítkové soustavy z hlavy a chybný převod (0F633h
# -> 62515 = 0F433h) se tvářil jako chyba emulátoru. Celočíselné parametry
# nástrojů proto přijmou i řetězec v soustavách zvyklých v informatice
# (NumInt) a výsledky nástrojů nesou u přirozeně šestnáctkových čísel
# i `<klíč>_hex` (_add_hex_fields). Pipe protokol emulátoru zůstává na
# číslech; převod dělá jen tento wrapper.

#: Povolené zápisy čísla (text chybové hlášky a popisu ve schématu).
_NUM_FORMS = ("decimal 63027, hex 0xF633 / F633h / 0F633h / $F633 / #F633 / &HF633, "
              "binary 0b1010 / 1010b / %1010, octal 0o17 / 17q / 17o")

#: Tvary těla čísla (bez znaménka) a jejich základ, v pořadí zkoušení.
#: Přípona h má přednost před příponou b ("0Bh" = 11); přípona b jen
#: s číslicemi 0 a 1; bez předpony a přípony desítkově (i "017" = 17).
_NUM_PATTERNS = (
    (re.compile(r"(?:0x|\$|#|&h)([0-9a-f]+)", re.IGNORECASE), 16),
    (re.compile(r"([0-9a-f]+)h", re.IGNORECASE), 16),
    (re.compile(r"(?:0b|%)([01]+)", re.IGNORECASE), 2),
    (re.compile(r"([01]+)b", re.IGNORECASE), 2),
    (re.compile(r"0o([0-7]+)", re.IGNORECASE), 8),
    (re.compile(r"([0-7]+)[qo]", re.IGNORECASE), 8),
    (re.compile(r"([0-9]+)"), 10),
)


def _parse_num(value: Any) -> Any:
    """Převede číslo zapsané řetězcem v některé ze soustav na int.

    Přijme zápisy podle ``_NUM_FORMS`` s volitelným znaménkem ``+``/``-``
    a mezerami okolo; velikost písmen nerozhoduje. Hodnota, která není
    řetězec (číslo v JSON, None, seznam), se vrátí beze změny a o typu
    rozhodne validace pydantic jako dosud.

    Args:
        value: Hodnota argumentu nástroje.

    Returns:
        int pro řetězec v povoleném tvaru, jinak ``value`` beze změny.

    Raises:
        ValueError: řetězec není číslo v žádném povoleném tvaru (prázdný,
            hex bez předpony nebo přípony jako ``"F633"``, ``"12b"``,
            ``"0o8"``, desetinné číslo). Hláška zápis jmenuje a vyjmenuje
            povolené tvary; FastMCP ji vrátí klientovi jako chybu validace
            a nástroj se nespustí.
    """
    if not isinstance(value, str):
        return value
    body = value.strip()
    sign = 1
    if body[:1] in ("+", "-"):
        sign = -1 if body[0] == "-" else 1
        body = body[1:]
    for pattern, base in _NUM_PATTERNS:
        found = pattern.fullmatch(body)
        if found:
            return sign * int(found.group(1), base)
    raise ValueError(f"invalid number {value!r}: use {_NUM_FORMS}")


#: Celé číslo argumentu nástroje: číslo v JSON, nebo řetězec v soustavě
#: podle _parse_num(). Schéma pro klienta připouští integer i string, bez
#: popisu u každého parametru (198 parametrů x popis = +37 KB schémat);
#: povolené zápisy jsou jednou v instrukcích serveru (_SERVER_INSTRUCTIONS)
#: a v chybové hlášce _parse_num().
NumInt = Annotated[
    int,
    BeforeValidator(_parse_num),
    WithJsonSchema({"anyOf": [{"type": "integer"}, {"type": "string"}]}),
]

#: Instrukce serveru MCP pro klienta (posílají se jednou při inicializaci).
_SERVER_INSTRUCTIONS = (
    "Integer arguments accept a JSON number or a string: " + _NUM_FORMS + ". "
    "Results add <key>_hex (for example addr_hex: \"0xF633\") next to "
    "addresses, registers, ports, values and masks."
)

#: Celočíselná pole ve ``values`` u ``emu_bp_create_with_init`` /
#: ``emu_bp_update`` (čte je _bp_fill_param_from_json() v dispatch.c přes
#: _obj_int_or()). Výčtová pole (type, zone, *_match_mode, ...) přijímají
#: i jméno, proto se nepřevádějí.
_BP_VALUE_INT_FIELDS = frozenset({
    "bg_rgb", "fg_rgb", "parent", "addr", "addr_end", "bank_id", "port",
    "sp_threshold", "hit_count", "skip_count", "addr_mask", "port_end",
    "port_mask", "bank_id_end", "bank_id_mask", "sp_upper",
    "im2_vector_addr", "im2_vector_addr_end", "im2_vector_mask",
    "im2_isr_addr", "im2_isr_addr_end", "im2_isr_mask", "im0_rst_mask",
    "irq_sig_source_mask", "fwd_min_interval_ms", "fwd_max_fires",
})


def _parse_bp_values(values: Optional[dict]) -> Optional[dict]:
    """Převede čísla zapsaná řetězcem v celočíselných polích ``values`` breakpointu.

    Args:
        values: ``values`` z ``emu_bp_create_with_init`` / ``emu_bp_update``
            (smí být None).

    Returns:
        Nový slovník s převedenými poli z ``_BP_VALUE_INT_FIELDS``; ostatní
        pole (``name``, ``expr``, ``action``, výčty) beze změny. None nebo
        prázdný slovník se vrátí, jak je.

    Raises:
        ValueError: celočíselné pole obsahuje řetězec, který není číslo
            (viz _parse_num()); hláška jmenuje pole i zápis.
    """
    if not values:
        return values
    out = dict(values)
    for key in _BP_VALUE_INT_FIELDS & out.keys():
        try:
            out[key] = _parse_num(out[key])
        except ValueError as e:
            raise ValueError(f"values.{key}: {e}") from None
    return out


#: Klíče výsledků s přirozeně šestnáctkovou hodnotou o 16 bitech: adresy,
#: ukazatele a 16bitové registry. `<klíč>_hex` má nejméně 4 číslice.
_HEX_KEYS_16 = frozenset({
    "addr", "addr_end", "addr_start", "addr_mask", "pc", "PC", "pc0", "sp", "SP",
    "sp_now", "sp_at_entry", "sp_threshold", "sp_upper", "return_addr",
    "call_site_addr", "target_addr", "load_addr", "exec_addr", "isr_addr",
    "isr_target", "z80_addr", "from_addr", "to_addr", "logical_base",
    "vector", "vec", "vector_used", "im2_vector_addr", "im2_isr_addr",
    "fstrt", "fexec", "loader_addr",
    "AF", "BC", "DE", "HL", "IX", "IY", "WZ", "IR",
    "AF_", "BC_", "DE_", "HL_", "AF_alt", "BC_alt", "DE_alt", "HL_alt",
})

#: Ostatní klíče s přirozeně šestnáctkovou hodnotou: 8bitové registry,
#: porty, hodnoty, masky a registry čipů. `<klíč>_hex` má nejméně 2 číslice.
_HEX_KEYS_OTHER = frozenset({
    "I", "R", "port", "port_end", "port_mask", "port_a", "port_b", "port_c",
    "value", "mask", "io_mask", "drive_mask", "driven_mask", "bank_id_mask",
    "int_vec", "pio_int_vec_a", "pio_int_vec_b", "regDMD", "regBOR",
    "regPALGRP", "reg_status", "reg_command", "reg_track", "reg_sector",
    "reg_data", "control_word", "last_cw_byte", "last_ctrl_byte",
    "read_latch", "idle_byte", "bus_idle_value", "rl_byte", "data_output",
})


def _hex_text(value: int, min_digits: int) -> str:
    """Vrátí ``value`` jako ``0x`` a velká hex písmena, nejméně min_digits a sudý počet číslic."""
    digits = max(min_digits, len(f"{value:X}"))
    digits += digits % 2
    return f"0x{value:0{digits}X}"


def _add_hex_fields(obj: Any) -> Any:
    """Doplní k přirozeně šestnáctkovým číslům výsledku pole ``<klíč>_hex``.

    Projde objekty a pole rekurzivně. U klíče z ``_HEX_KEYS_16`` nebo
    ``_HEX_KEYS_OTHER`` s nezáporným celým číslem (bool ne) vloží hned za
    něj ``<klíč>_hex`` (``0xF633``), pokud ho objekt už nemá (např.
    ``addr_hex`` z emulátoru). Ostatní hodnoty zůstanou beze změny.

    Args:
        obj: Dekódovaný JSON výsledku nástroje.

    Returns:
        Nový objekt s doplněnými poli (vstup se nemění).
    """
    if isinstance(obj, list):
        return [_add_hex_fields(item) for item in obj]
    if not isinstance(obj, dict):
        return obj
    out: dict = {}
    for key, value in obj.items():
        out[key] = _add_hex_fields(value)
        if type(value) is not int or value < 0:
            continue
        hex_key = f"{key}_hex"
        if hex_key in obj:
            continue
        if key in _HEX_KEYS_16:
            out[hex_key] = _hex_text(value, 4)
        elif key in _HEX_KEYS_OTHER:
            out[hex_key] = _hex_text(value, 2)
    return out


def _hex_result(result: Any) -> Any:
    """Výsledek nástroje (řetězec s JSON objektem nebo polem) doplní o ``_hex`` pole.

    Jiný výsledek (text, obrázek, obsah MCP) i JSON, kterému nic nepřibylo,
    vrátí beze změny, včetně původního formátování.
    """
    if not isinstance(result, str) or result[:1] not in ("{", "["):
        return result
    try:
        decoded = json.loads(result)
    except ValueError:
        return result
    enriched = _add_hex_fields(decoded)
    if enriched == decoded:
        return result
    return json.dumps(enriched)


# === Konfigurace ======================================================

# Cesta k mz800emu binárce. Env override umožňuje testovat alternativní
# build (např. release build z jiné worktree). Relevantní pouze pro
# pipe transport - v tcp módu se subprocess nespawnuje.
EMU_EXE: str = os.environ.get(
    "MZ800EMU_EXE",
    str(Path(__file__).resolve().parent.parent / "mz800emu.exe"),
)

# Pracovní adresář spawnutého emulátoru (--work-dir) - kam jdou relativní
# výstupy (CDL export při ukončení, trace, ...). Prázdné = výchozí
# work_dir emulátoru. Relevantní pouze pro pipe transport; používají ho
# testy, aby výstupy nevznikaly v kořeni repa.
EMU_WORK_DIR: str = os.environ.get("MZ800EMU_WORK_DIR", "").strip()

# Konfigurační adresář spawnutého emulátoru (--cfg-dir) - INI, breakpointy,
# symboly, watch, bookmarky. Prázdné = výchozí (adresář binárky, tedy
# konfigurace uživatele). Relevantní pouze pro pipe transport; používají ho
# testy, aby neměnily konfiguraci uživatele (breakpointy z testu by si jinak
# načetlo GUI spuštěné z kořene repa).
EMU_CFG_DIR: str = os.environ.get("MZ800EMU_CFG_DIR", "").strip()

# Výběr transportu: pipe (default) nebo tcp.
TRANSPORT_KIND: str = os.environ.get("MZ800EMU_TRANSPORT", "pipe").lower()

# Konfigurace TCP transportu (= pouze pokud TRANSPORT_KIND == "tcp").
# Default 127.0.0.1:23800 odpovídá V0.A.5 TCP serveru zapnutému přes
# ``--mcp-tcp-port=23800`` nebo Tools -> MCP TCP Server -> Start v GUI.
TCP_HOST: str = os.environ.get("MZ800EMU_TCP_HOST", "127.0.0.1")
TCP_PORT: int = int(os.environ.get("MZ800EMU_TCP_PORT", "23800"))

# Timeout per JSONL request - emu by měl odpovídat řádově do sekundy,
# 30 s je bezpečná horní mez pro startup hello + první příkaz.
SEND_TIMEOUT_S: float = 30.0

# HID nástroje s držením (send_key, send_keys, send_keys_with_delays,
# send_joystick) odpoví až po odehrání celé sekvence, která se měří ve
# snímcích EMULACE. Při normální rychlosti je snímek 20 ms (PAL), při
# zpomalené emulaci (např. zapnuté CDL) víc. Rezerva na snímek proto
# počítá s emulací až 3x pomalejší než reálný čas (60 ms/snímek).
HID_FRAME_TIMEOUT_S: float = 0.06


def _hid_timeout_s(total_frames: int) -> float:
    """Timeout požadavku HID nástroje pro sekvenci dlouhou ``total_frames``.

    Args:
        total_frames: součet snímků držení a mezer celé sekvence.

    Returns:
        ``SEND_TIMEOUT_S`` + ``total_frames`` x ``HID_FRAME_TIMEOUT_S``.
    """
    return SEND_TIMEOUT_S + max(0, int(total_frames)) * HID_FRAME_TIMEOUT_S

# Max délka jednoho JSONL řádku (TCP transport). asyncio.StreamReader má
# default limit 64 KiB; region_read smí číst až 65536 bajtů, base64 z toho
# je ~87.4 KB v jednom řádku -> přesáhne default limit a readline() vyhodí
# ValueError -> reader task umře -> bridge se zasekne (bug 0011). Zvyšujeme
# limit s rezervou pro budoucí bulk čtení. Pipe transport tímto netrpí
# (file.readline() bez limitu).
MAX_JSONL_LINE_BYTES: int = 16 * 1024 * 1024


# === Logging ==========================================================
# MCP server používá stdio = NESMÍ psát na stdout (= MCP wire protocol)
# ani by neměl psát na stderr (Claude Code stderr loguje jinam, ale ne
# vždy bezpečně). Logging proto směřujeme do souboru NEBO úplně tichý
# NullHandler pokud uživatel vypnul log v INI.
#
# Konfigurace se čte z `mz800emu.ini` sekce [MCP] (klíče s prefixem
# `wrapper_log_*`). Default je log vypnutý - žádný soubor se nevytváří.
# INI klíče jsou definované v `src/emulator/mcp/mcp_config.c`.
#
# POZOR: ``logging.basicConfig`` je no-op pokud root logger už má
# nainstalovaný handler. FastMCP / mcp library může během importu
# (řádek ``from mcp.server.fastmcp import FastMCP`` výše) nastavit
# root logger handler na stderr. ``force=True`` (Python 3.8+) explicit
# přebije existující handlery a garantuje, že naše konfigurace platí.

_WRAPPER_LOG_LEVELS = {
    "OFF":     None,          # NullHandler, žádný soubor
    "ERROR":   logging.ERROR,
    "WARNING": logging.WARNING,
    "INFO":    logging.INFO,
    "DEBUG":   logging.DEBUG,
}

# Default cesta k log souboru pokud INI klíč wrapper_log_path je prázdný.
_DEFAULT_LOG_FILE = Path(__file__).resolve().parent / "mcp_server.log"


def _find_ini_path() -> Optional[Path]:
    """Najde mz800emu.ini soubor.

    Hierarchie:
      1. MZ800EMU_INI env override (test scénáře).
      2. <repo_root>/mz800emu.ini, kde repo_root = parent adresáře
         tohoto modulu (mcp-server/.. = worktree root).

    Vrací Path objekt i pokud soubor neexistuje (caller si ověří).
    Vrací None jen při totální chybě (= nikdy v praxi).
    """
    env_ini = os.environ.get("MZ800EMU_INI")
    if env_ini:
        return Path(env_ini)
    return Path(__file__).resolve().parent.parent / "mz800emu.ini"


def _read_ini_mcp_section() -> dict:
    """Načte sekci [MCP] z INI souboru jako dict.

    Tolerantní vůči chybějícímu souboru, chybějící sekci i parsování
    chybám - v takovém případě vrací prázdný dict (= caller padne na
    defaults).
    """
    ini_path = _find_ini_path()
    if ini_path is None or not ini_path.exists():
        return {}
    parser = configparser.ConfigParser()
    try:
        # Neselhat na case sensitivity a duplicate keys.
        parser.optionxform = str  # zachovat case INI klíčů
        parser.read(str(ini_path), encoding="utf-8")
    except (configparser.Error, OSError, UnicodeDecodeError):
        return {}
    if not parser.has_section("MCP"):
        return {}
    return dict(parser.items("MCP"))


def _ini_unsigned(value: Any, default: int, lo: int, hi: int) -> int:
    """Převede číslo z INI emulátoru na int stejně jako cfgfile (UNSIGNED).

    Emulátor ukládá čísla jako ``0x..`` a čte je vždy šestnáctkově, i bez
    prefixu (``cfgmodule_parse()``: odstraní ``0x``, ``0X`` nebo ``#``,
    zbytek je hex, takže ``50`` je 80). Wrapper musí číst tytéž klíče
    stejně, jinak se hodnota z GUI (``0x32``) neprojeví nebo znamená něco
    jiného než v emulátoru.

    Args:
        value: Hodnota z INI (řetězec) nebo None, když klíč chybí.
        default: Výchozí hodnota (chybějící klíč, neplatný zápis, mimo rozsah).
        lo: Nejmenší přípustná hodnota (jako rozsah elementu v emulátoru).
        hi: Největší přípustná hodnota.

    Returns:
        Hodnota v rozsahu lo..hi, jinak default (emulátor hodnotu mimo
        rozsah také ignoruje). Poškozený zápis (např. ``1O``) dá default;
        cfgfile ho čte jinak (od konce do prvního neplatného znaku), na
        ručně poškozená INI wrapper tuto odchylku záměrně nekopíruje.
    """
    if value is None:
        return default
    text = str(value).strip()
    if text[:2] in ("0x", "0X"):
        text = text[2:]
    elif text[:1] == "#":
        text = text[1:]
    if not text:
        return default
    try:
        number = int(text, 16)
    except ValueError:
        return default
    return number if lo <= number <= hi else default


def _build_log_handler(cfg: dict, path: str) -> logging.Handler:
    """Vyrobí logging handler podle rotate_kind. Vrátí FileHandler jako
    safe fallback při neznámé / chybné rotate konfiguraci.

    Pokud handler nelze vytvořit (např. neplatná cesta), zavolá fallback
    `NullHandler` v `_setup_logging`.
    """
    kind = cfg.get("wrapper_log_rotate_kind", "none").strip().lower()
    # Rozsahy a výchozí hodnoty jako elementy v mcp_config.c.
    keep = _ini_unsigned(cfg.get("wrapper_log_rotate_keep"), 5, 0, 1000)
    if kind == "size":
        size_mb = _ini_unsigned(cfg.get("wrapper_log_rotate_size_mb"), 10, 1, 10240)
        return logging.handlers.RotatingFileHandler(
            path,
            maxBytes=size_mb * 1024 * 1024,
            backupCount=keep,
            encoding="utf-8",
        )
    if kind == "time":
        when = (cfg.get("wrapper_log_rotate_when") or "midnight").strip()
        try:
            return logging.handlers.TimedRotatingFileHandler(
                path,
                when=when,
                backupCount=keep,
                encoding="utf-8",
            )
        except (ValueError, TypeError):
            # Neznámý when token -> safe fallback bez rotace.
            return logging.FileHandler(path, encoding="utf-8")
    # kind == "none" nebo neznámé -> single file bez rotace.
    return logging.FileHandler(path, encoding="utf-8")


def _setup_logging() -> logging.Logger:
    """Nakonfiguruje root logger podle INI sekce [MCP].

    Při OFF nebo selhání nastaví NullHandler (žádný I/O).
    Při validní konfiguraci nainstaluje File / Rotating /
    TimedRotating handler. Idempotentní díky `force=True`.

    Vrací modul-level logger pro use v subprocess setup.
    """
    cfg = _read_ini_mcp_section()
    level_str = cfg.get("wrapper_log_level", "OFF").strip().upper()
    level = _WRAPPER_LOG_LEVELS.get(level_str)

    if level is None:
        # OFF nebo neznámá hodnota -> tichý NullHandler.
        logging.basicConfig(
            level=logging.CRITICAL + 1,
            handlers=[logging.NullHandler()],
            force=True,
        )
        return logging.getLogger("mcp_server")

    # Cesta k log souboru: INI nebo default.
    path = (cfg.get("wrapper_log_path") or "").strip()
    if not path:
        path = str(_DEFAULT_LOG_FILE)

    try:
        handler = _build_log_handler(cfg, path)
        handler.setFormatter(logging.Formatter(
            "%(asctime)s %(levelname)s %(name)s: %(message)s"))
        logging.basicConfig(
            level=level,
            handlers=[handler],
            force=True,
        )
    except (OSError, ValueError):
        # Selhání otevření souboru / handleru -> safe NullHandler.
        # Nelze cokoliv smysluplně zalogovat (=> tichý fail).
        logging.basicConfig(
            level=logging.CRITICAL + 1,
            handlers=[logging.NullHandler()],
            force=True,
        )

    return logging.getLogger("mcp_server")


log = _setup_logging()


# === Wire DEBUG trace ================================================
# Raw JSON-RPC wire trace se loguje JEN na DEBUG úrovni (= TX:/RX:
# řádky). INFO a nižší zůstávají čisté - jen události connect / EOF /
# error - aby se běžný provozní log nezahltil každou zprávou protokolu.
# DEBUG je opt-in přes wrapper_log_level=DEBUG v sekci [MCP] mz800emu.ini.
#
# Limit délky JSONL řádku: payloady jako base64 screenshot nebo mem dump
# mohou mít desítky kB až MB; logovat je celé by nafouklo log o
# megabajty bez užitku. Při překročení se řádek zkrátí a doplní marker
# s původní délkou.
_WIRE_LOG_MAX_CHARS = 500


def _wire_truncate(line: str) -> str:
    """Zkrátí dlouhý JSONL řádek pro DEBUG wire log.

    Args:
        line: surový JSONL řádek (TX nebo RX).

    Returns:
        Původní řádek, pokud je kratší nebo roven ``_WIRE_LOG_MAX_CHARS``;
        jinak prvních ``_WIRE_LOG_MAX_CHARS`` znaků + marker s celkovou
        délkou (= ``...[N chars]``).
    """
    if len(line) <= _WIRE_LOG_MAX_CHARS:
        return line
    return f"{line[:_WIRE_LOG_MAX_CHARS]}...[{len(line)} chars]"


# === FastMCP instance ================================================

@contextlib.asynccontextmanager
async def _lifespan(_server):
    """Životní cyklus serveru: při konci MCP session ukončí backend.

    FastMCP opustí tento kontext, když klient zavře stdin (konec session),
    ještě uvnitř běžící smyčky událostí. Backend se proto ukončí tady
    (``_shutdown_emu``), ne až po návratu ``mcp.run()``: čtení stdout
    emulátoru běží v thread poolu (``_PipeTransport.read_line``) a smyčka
    se při ukončení na jeho vlákna čeká, takže dokud emulátor běžel,
    ``mcp.run()`` se nevrátil a obal i emulátor zůstaly viset.
    """
    try:
        yield
    finally:
        try:
            await _shutdown_emu()
        except Exception as e:  # noqa: BLE001 - úklid nesmí shodit ukončení
            log.warning("lifespan _shutdown_emu failed: %s", e)


mcp = FastMCP("mz800emu", lifespan=_lifespan, instructions=_SERVER_INSTRUCTIONS)


#: Úložiště oznámení o restartu pro právě běžící tool call. Obal toolu
#: (``_tool_with_restart_notice``) do něj na začátku volání vloží prázdný
#: dict; ``_send_request`` při automatickém restartu zapíše oznámení sem,
#: takže ho dostane právě to volání, které restart vyvolalo (i při souběžně
#: běžících voláních - každé běží ve vlastním asyncio kontextu). Mimo tool
#: call (čtení resource) je hodnota None a oznámení jde do globálního
#: ``_restart_notice`` pro nejbližší tool.
_restart_holder: contextvars.ContextVar[Optional[dict]] = \
    contextvars.ContextVar("mz800emu_restart_holder", default=None)


def _take_restart_notice(holder: Optional[dict]) -> Optional[dict]:
    """Vyzvedne oznámení o restartu pro dokončovaný tool call.

    Přednost má oznámení zapsané do ``holder`` (restart vyvolal tento
    call), jinak čekající globální ``_restart_notice`` (restart vyvolalo
    čtení resource). Vyzvednuté oznámení se smaže.

    Args:
        holder: dict tohoto volání (z ``_restart_holder``), nebo None.

    Returns:
        Oznámení ``{"restarted": True, "restart_reason": str}``, nebo None.
    """
    global _restart_notice
    if holder is not None and holder.get("notice") is not None:
        return holder.pop("notice")
    notice = _restart_notice
    _restart_notice = None
    return notice


def _attach_restart_notice(result: str, notice: Optional[dict]) -> str:
    """Přidá k výsledku toolu oznámení o automatickém restartu emulátoru.

    Tvar výsledku se mění jen při restartu: JSON objekt dostane pole
    ``restarted: true`` a ``restart_reason``; jiný výsledek se zabalí do
    ``{"result": <původní>, "restarted": true, "restart_reason": ...}``.

    Args:
        result: výsledek toolu (JSON text).
        notice: oznámení z ``_take_restart_notice``, nebo None.

    Returns:
        Původní výsledek, nebo výsledek doplněný o oznámení.
    """
    if notice is None:
        return result
    try:
        obj = json.loads(result)
    except (TypeError, ValueError):
        obj = None
    if isinstance(obj, dict):
        obj.update(notice)
        return json.dumps(obj)
    return json.dumps({"result": obj if obj is not None else result,
                       **notice})


_fastmcp_tool_decorator = mcp.tool


def _tool_with_restart_notice(*args: Any, **kwargs: Any):
    """Náhrada ``mcp.tool()``: registruje tool obalený oznámením o restartu.

    Signatura, jméno i docstring toolu zůstávají (``functools.wraps``,
    FastMCP čte signaturu přes ``__wrapped__``), mění se jen výsledek -
    viz ``_attach_restart_notice``. Všechny tooly jsou ``async`` a vracejí
    ``str``. Modulový symbol toolu je obalená funkce (testy ho volají
    přímo).

    Když tool skončí výjimkou (např. požadavek po automatickém restartu
    selže), oznámení se připojí k textu chyby
    (``... [restarted: true; <důvod>]``), aby se neztratilo ani
    nepřesunulo k jinému volání.
    """
    register = _fastmcp_tool_decorator(*args, **kwargs)

    def decorator(fn):
        @functools.wraps(fn)
        async def wrapper(*a: Any, **kw: Any) -> str:
            holder: dict = {}
            token = _restart_holder.set(holder)
            try:
                result = await fn(*a, **kw)
            except Exception as e:
                notice = _take_restart_notice(holder)
                if notice is None:
                    raise
                raise RuntimeError(
                    f"{e} [restarted: true; {notice['restart_reason']}]"
                ) from e
            finally:
                _restart_holder.reset(token)
            return _attach_restart_notice(result,
                                          _take_restart_notice(holder))
        register(wrapper)
        return wrapper

    return decorator


mcp.tool = _tool_with_restart_notice


# === Transport abstrakce =============================================
# Polymorphic API nad spawned subprocess pipe vs TCP socket konexí.
# Reader task volá ``read_line``, ``_send_request`` volá ``send_line``.
# Vlastní spawn / connect / disconnect logika je per-transport.


class _Transport:
    """Abstraktní base pro pipe / tcp transport.

    Definuje minimální API, které potřebuje reader task a
    ``_send_request``. Konkrétní implementace (``_PipeTransport``,
    ``_TcpTransport``) sdílejí společnou strukturu, ale liší se
    podkladovým I/O mechanismem.

    Invarianty:

    - Po ``connect()`` je transport plně funkční (= ``send_line``
      a ``read_line`` neselžou na "not connected").
    - ``disconnect()`` je idempotentní (= safe to call víckrát i bez
      předchozího ``connect``).
    - ``is_alive()`` vrací False pokud transport ztratil konexi (EOF,
      reset, subprocess exit).
    - ``expected_exit`` je True, jen když konec backendu vyvolal sám
      wrapper (``emu_stop``, ``_shutdown_emu``); jinak je konec nečekaný
      a další volání to klientovi oznámí (``restarted``).
    """

    #: True = konec backendu vyžádal wrapper (emu_stop / shutdown).
    expected_exit: bool = False

    async def connect(self) -> None:
        """Naváže konexi (spawn subprocess NEBO open socket)."""
        raise NotImplementedError

    async def disconnect(self) -> None:
        """Uzavře konexi (kill subprocess NEBO close socket)."""
        raise NotImplementedError

    async def send_line(self, line: str) -> None:
        """Pošle jeden JSONL řádek (bez trailing newline) emu backendu.

        Implementace přidá ``\\n`` na konec.
        """
        raise NotImplementedError

    async def read_line(self) -> Optional[str]:
        """Přečte jeden JSONL řádek (bez trailing newline) z emu backendu.

        Vrací ``None`` při EOF (= transport ztratil konexi).
        Pro legitimní prázdný řádek vrací ``""`` (= reader task ho
        skipuje stejně jako neJSONL řádek).
        """
        raise NotImplementedError

    def is_alive(self) -> bool:
        """Vrátí True dokud je konexe živá."""
        raise NotImplementedError

    async def exit_reason(self) -> str:
        """Popis, proč backend skončil (pro chybové hlášky, anglicky)."""
        return "connection closed"


class _PipeTransport(_Transport):
    """Transport spawnující ``mz800emu.exe --mcp-pipe`` jako subprocess.

    Komunikace přes stdin (REQUEST) a stdout (RESPONSE + EVENT) child
    procesu. Stderr je směrován do ``DEVNULL`` - emu může vypisovat
    volnoformátové banery, které by mátly JSONL parser, ale stderr
    nesleduje.

    Lifetime: ``connect()`` spawne proces, ``disconnect()`` ho
    terminuje (= ``shutdown`` JSONL příkaz NENÍ poslán z transportu;
    o to se stará ``_shutdown_emu``).
    """

    def __init__(self, exe_path: str) -> None:
        self.exe_path = exe_path
        self.process: Optional[subprocess.Popen] = None
        # Loop pro run_in_executor (= readline je blokující sync API,
        # musíme ho odlehčit do thread poolu).
        self._loop: Optional[asyncio.AbstractEventLoop] = None

    async def connect(self) -> None:
        exe = Path(self.exe_path)
        if not exe.is_file():
            raise RuntimeError(
                f"mz800emu binary not found at {self.exe_path} "
                f"(set MZ800EMU_EXE env var to override)"
            )
        args = [str(exe), "--mcp-pipe", "--headless", "--no-version-check"]
        if EMU_WORK_DIR:
            args.append(f"--work-dir={EMU_WORK_DIR}")
        if EMU_CFG_DIR:
            args.append(f"--cfg-dir={EMU_CFG_DIR}")
        log.info("spawning emu: %s", " ".join(args))
        self.process = subprocess.Popen(
            args,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
            cwd=str(exe.parent),
        )
        self._loop = asyncio.get_event_loop()

    async def disconnect(self) -> None:
        if self.process is None:
            return
        try:
            self.process.wait(timeout=5.0)
        except subprocess.TimeoutExpired:
            log.warning("emu didn't exit in 5s, killing")
            self.process.kill()
            try:
                self.process.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                pass
        self.process = None

    async def send_line(self, line: str) -> None:
        if self.process is None or self.process.stdin is None:
            raise RuntimeError("pipe transport not connected")
        try:
            self.process.stdin.write(line + "\n")
            self.process.stdin.flush()
        except (BrokenPipeError, OSError) as e:
            raise RuntimeError(f"emu stdin write failed: {e}") from e

    async def read_line(self) -> Optional[str]:
        if self.process is None or self.process.stdout is None:
            return None
        loop = self._loop or asyncio.get_event_loop()
        # readline je blokující sync volání - musíme ho odlehčit do
        # thread poolu, aby neblokoval event loop.
        line = await loop.run_in_executor(
            None, self.process.stdout.readline)
        if not line:
            # Empty string z readline = EOF (file closed). Legitimní
            # prázdný řádek by byl alespoň "\n".
            return None
        return line.rstrip("\r\n")

    def is_alive(self) -> bool:
        return self.process is not None and self.process.poll() is None

    async def exit_reason(self) -> str:
        """Popis konce child procesu včetně exit kódu.

        Po EOF na stdout proces obvykle už skončil, ale exit kód nemusí
        být ještě k dispozici - čeká se na něj nejvýše 2 s (v thread
        poolu, neblokuje event loop). Exit kód nad 0x7FFFFFFF (Windows
        NTSTATUS, např. 0xC0000005 = access violation) nebo záporný (signál
        na POSIX) se vypíše i hexa.

        Returns:
            Např. ``"exit code 3221225477 = 0xC0000005"``,
            ``"exit code 0"`` nebo ``"process still running, stdout closed"``.
        """
        proc = self.process
        if proc is None:
            return "process not running"
        rc = proc.poll()
        if rc is None:
            loop = asyncio.get_event_loop()
            try:
                rc = await loop.run_in_executor(
                    None, functools.partial(proc.wait, timeout=2.0))
            except subprocess.TimeoutExpired:
                return "process still running, stdout closed"
        if rc > 0x7FFFFFFF or rc < 0:
            return f"exit code {rc} = 0x{rc & 0xFFFFFFFF:08X}"
        return f"exit code {rc}"


class _TcpTransport(_Transport):
    """Transport připojující se na běžící GUI emu přes TCP socket.

    GUI emu musí mít zapnutý MCP TCP server (Tools -> MCP TCP Server
    -> Start v GUI, NEBO ``--mcp-tcp-port=23800`` na příkazové řádce).
    V0.A.5 implementuje server, který akceptuje stejný JSONL wire
    formát jako pipe transport - protokolová parita je proto plná.

    Lifetime: ``connect()`` udělá ``asyncio.open_connection``,
    ``disconnect()`` uzavře writer a počká na flush.

    Pozn.: V tcp módu se nespawnuje subprocess - sdílí se jedna live
    session mezi uživatelem (GUI) a AI klientem (MCP). To je vhodné
    pro "human in the loop" debugging.
    """

    def __init__(self, host: str, port: int) -> None:
        self.host = host
        self.port = port
        self.reader: Optional[asyncio.StreamReader] = None
        self.writer: Optional[asyncio.StreamWriter] = None
        self._alive: bool = False

    async def connect(self) -> None:
        log.info("connecting to emu TCP: %s:%d", self.host, self.port)
        try:
            # limit= zvyšuje StreamReader buffer z default 64 KiB na
            # MAX_JSONL_LINE_BYTES - velké region_read response (base64
            # 64 KB regionu ~87 KB) jinak přesáhnou limit a readline()
            # vyhodí ValueError (bug 0011).
            self.reader, self.writer = await asyncio.open_connection(
                self.host, self.port, limit=MAX_JSONL_LINE_BYTES)
        except (ConnectionRefusedError, OSError) as e:
            raise RuntimeError(
                f"TCP connect to {self.host}:{self.port} failed: {e} "
                f"(je v GUI emu zapnutý MCP TCP Server?)"
            ) from e
        self._alive = True

    async def disconnect(self) -> None:
        if self.writer is None:
            return
        try:
            self.writer.close()
            await self.writer.wait_closed()
        except Exception as e:
            log.warning("TCP writer close: %s", e)
        self.writer = None
        self.reader = None
        self._alive = False

    async def send_line(self, line: str) -> None:
        if self.writer is None:
            raise RuntimeError("tcp transport not connected")
        try:
            self.writer.write((line + "\n").encode("utf-8"))
            await self.writer.drain()
        except (ConnectionError, OSError) as e:
            self._alive = False
            raise RuntimeError(f"emu TCP write failed: {e}") from e

    async def read_line(self) -> Optional[str]:
        if self.reader is None:
            return None
        try:
            raw = await self.reader.readline()
        except (asyncio.IncompleteReadError, ConnectionError, OSError) as e:
            log.info("TCP read EOF/error: %s", e)
            self._alive = False
            return None
        except ValueError as e:
            # readline() re-raisuje LimitOverrunError jako ValueError, když
            # řádek přesáhne StreamReader limit. Buffer je tím zničený, takže
            # transport označíme za mrtvý -> reader task skončí čistě a
            # _send_request se při dalším volání reconnectne (místo aby
            # bridge tiše zůstal zaseknutý s is_alive()==True, bug 0011).
            log.error("TCP read line over limit (%d B): %s",
                      MAX_JSONL_LINE_BYTES, e)
            self._alive = False
            return None
        if not raw:
            # EOF na socketu.
            self._alive = False
            return None
        return raw.decode("utf-8", errors="replace").rstrip("\r\n")

    def is_alive(self) -> bool:
        return self._alive

    async def exit_reason(self) -> str:
        """Popis konce TCP spojení (exit kód GUI emulátoru není znám)."""
        return f"TCP connection to {self.host}:{self.port} closed"


def _create_transport() -> _Transport:
    """Vytvoří správnou transport instanci podle ``MZ800EMU_TRANSPORT``.

    Returns:
        Konkrétní instance ``_PipeTransport`` nebo ``_TcpTransport``.

    Raises:
        RuntimeError: pokud ``MZ800EMU_TRANSPORT`` má neznámou hodnotu.
    """
    if TRANSPORT_KIND == "tcp":
        return _TcpTransport(TCP_HOST, TCP_PORT)
    if TRANSPORT_KIND == "pipe":
        return _PipeTransport(EMU_EXE)
    raise RuntimeError(
        f"MZ800EMU_TRANSPORT={TRANSPORT_KIND!r} neznámý "
        f"(očekávané: pipe, tcp)"
    )


# === Globální stav bridge ============================================
# Stav transportu a JSONL kanálu. Všechny tyto proměnné jsou modifikované
# pouze z event loopu FastMCP (= jediný worker thread), takže nepotřebují
# explicitní lock, kromě _send_lock pro serializaci write na transport
# (= bezpečnost vůči souběžným tool callům).

_transport: Optional[_Transport] = None
_emu_hello: dict[str, Any] = {}
_reader_task: Optional[asyncio.Task] = None
_response_queue: Optional[asyncio.Queue] = None
_event_queue: Optional[asyncio.Queue] = None
_next_req_id: int = 1
_send_lock: Optional[asyncio.Lock] = None

#: Popis posledního NEČEKANÉHO konce backendu (pád procesu, zavřené TCP),
#: nebo None. Nastavuje reader task, maže ho automatický restart
#: v ``_send_request`` a ``emu_start``. ``emu_status`` ho hlásí jako
#: ``last_exit``.
_last_exit: Optional[str] = None

#: Oznámení, že ``_send_request`` po nečekaném konci backendu automaticky
#: spustil nový emulátor (pipe) nebo znovu navázal TCP spojení, pokud restart
#: vyvolalo volání mimo tool (čtení resource). Vyzvedne ho nejbližší
#: dokončený tool. Restart vyvolaný toolem jde přes ``_restart_holder``.
_restart_notice: Optional[dict[str, Any]] = None

#: Klíč sentinelu, který reader task při konci transportu vloží do front.
_TRANSPORT_CLOSED_KEY = "_transport_closed"


# === Bridge core =====================================================


async def _stdout_reader_task() -> None:
    """Asynchronní background task čtoucí JSONL řádky z transportu.

    Běží po celou dobu života transportu (= dokud transport hlásí
    ``is_alive``). Pro každý řádek:

    - Skipuje prázdné řádky a non-JSONL řádky (= emu během startupu
      vypisuje volnoformátové ``g_print``/``printf`` banery, viz
      lessons learned z V0.A.4 ``test_pipe.py``). V TCP módu by banery
      přicházet neměly (jen JSONL frames), ale pro robustnost filtr
      necháváme.
    - Parsuje JSON. Pokud zpráva obsahuje pole ``req_id``, jde
      o synchronní response na náš request a putneme ji do
      ``_response_queue``. Jinak jde o asynchronní event (TRAP,
      heartbeat, ...) a putneme ji do ``_event_queue`` (zatím
      nevyužito, čeká na V0.B.3+ EVENT subscribe).

    Side effects:

    - Modifikuje ``_response_queue`` / ``_event_queue``.
    - Při EOF (= emu skončil / TCP konexe shozená) task spontánně končí
      a do obou front vloží sentinel s chybou (``_signal_transport_closed``),
      takže čekající ``_send_request`` / čtení hello skončí hned chybou
      "emulator process exited ..." místo timeoutu. Nečekaný konec se
      zapíše do ``_last_exit``.

    Postconditions:

    - Po skončení už nikdo nebude readline-ovat z transportu.
    """
    global _transport
    log.info("stdout reader task started")
    # Fronty a transport tohoto spojení - _ensure_connected je při
    # reconnectu nahradí novými, sentinel ale patří do těchto.
    transport = _transport
    resp_queue = _response_queue
    event_queue = _event_queue
    try:
        # Čte se až do EOF (ne do is_alive()): proces může skončit dřív,
        # než reader vybere poslední odpovědi z bufferu stdout (např.
        # odpověď na shutdown / emu_stop). Čte se z transportu tohoto
        # spojení, ne z globálního _transport (ten mohl reconnect nahradit).
        while transport is not None:
            line = await transport.read_line()
            if line is None:
                # EOF na transportu - emu skončil nebo TCP konexe
                # shozená.
                log.info("transport EOF, reader task exiting")
                break
            if not line or not line.startswith("{"):
                # Prázdný řádek nebo volnoformátový banner z emu
                # startupu, viz test_pipe.py vzor. Mlčky ignorujeme.
                continue
            # RX wire trace - raw příchozí JSONL řádek, jen na DEBUG.
            # Logujeme tady v readeru (= jediný čtecí bod), takže
            # zachytíme i async broadcasty (MCP_ACTION) bez req_id,
            # nejen synchronní response v _send_request.
            log.debug("RX: %s", _wire_truncate(line))
            try:
                msg = json.loads(line)
            except json.JSONDecodeError:
                log.warning("nelze parsovat JSONL: %r", line[:200])
                continue

            if "req_id" in msg:
                if _response_queue is not None:
                    await _response_queue.put(msg)
            else:
                if _event_queue is not None:
                    await _event_queue.put(msg)
    except asyncio.CancelledError:
        log.info("stdout reader task cancelled")
        raise
    except Exception as e:
        log.exception("stdout reader task selhal: %s", e)
    await _signal_transport_closed(transport, resp_queue, event_queue)


async def _signal_transport_closed(transport: Optional[_Transport],
                                   resp_queue: Optional[asyncio.Queue],
                                   event_queue: Optional[asyncio.Queue]) -> None:
    """Oznámí konec transportu čekajícím požadavkům (sentinel do front).

    Do response i event fronty spojení vloží zprávu
    ``{"_transport_closed": True, "error": "emulator process exited
    (...)"}``. ``_send_request`` i ``_read_hello_with_filter`` ji převedou
    na ``RuntimeError``. Pokud konec nevyžádal wrapper
    (``transport.expected_exit`` je False), zapíše popis do ``_last_exit``.

    Args:
        transport: transport, jehož reader právě skončil.
        resp_queue: response fronta tohoto spojení.
        event_queue: event fronta tohoto spojení.

    Side effects:

    - Plní fronty, může nastavit ``_last_exit``, loguje.
    """
    global _last_exit
    if transport is None:
        return
    reason = await transport.exit_reason()
    if isinstance(transport, _TcpTransport):
        error = f"emulator connection closed ({reason})"
    else:
        error = f"emulator process exited ({reason})"
    sentinel = {_TRANSPORT_CLOSED_KEY: True, "error": error}
    for q in (resp_queue, event_queue):
        if q is not None:
            q.put_nowait(dict(sentinel))
    if transport.expected_exit:
        log.info("backend ended as requested: %s", error)
    else:
        _last_exit = error
        log.warning("backend ended unexpectedly: %s", error)


async def _ensure_connected() -> None:
    """Lazy navázání transportu k emu backendu.

    Volá se z ``_send_request`` při prvním tool callu. Pokud transport
    už existuje a je živý, vrátí se okamžitě (= idempotentní).

    Postup:

    1. Inicializace front a locku.
    2. Vytvoření transport instance přes ``_create_transport()``.
    3. ``transport.connect()`` (spawn subprocess NEBO open TCP).
    4. Start ``_stdout_reader_task`` v event loopu.
    5. Čtení uvítací ``hello`` zprávy (= první JSONL řádek z emu).

    Preconditions:

    - Při pipe: ``EMU_EXE`` musí existovat a být spustitelný.
    - Při tcp: ``TCP_HOST:TCP_PORT`` musí akceptovat konexi (= GUI emu
      má zapnutý MCP TCP Server).

    Postconditions:

    - ``_transport`` != None, ``is_alive()`` True.
    - ``_emu_hello`` obsahuje hello payload z emu (``type=hello``,
      ``commands=[...]``).
    - ``_reader_task`` aktivně běží.

    Side effects:

    - Pipe: spawnuje OS proces.
    - TCP: otevírá síťovou konexi.
    - Loguje do ``mcp_server.log``.
    """
    global _transport, _emu_hello, _reader_task
    global _response_queue, _event_queue, _send_lock

    if _transport is not None and _transport.is_alive():
        return  # už připojeno, idempotentní

    _response_queue = asyncio.Queue()
    _event_queue = asyncio.Queue()
    _send_lock = asyncio.Lock()

    _transport = _create_transport()
    log.info("transport kind: %s", TRANSPORT_KIND)
    await _transport.connect()

    # Start background reader task v aktuálním event loopu.
    _reader_task = asyncio.create_task(_stdout_reader_task())

    # Čteme uvítací hello zprávu. Emu může před hello vypsat banery
    # (viz V0.A.4 test_pipe.py), proto čteme přes _read_hello_with_filter.
    _emu_hello = await _read_hello_with_filter(timeout_sec=15.0)
    log.info("emu hello: type=%s, commands=%d",
             _emu_hello.get("type"),
             len(_emu_hello.get("commands", [])))


async def _read_hello_with_filter(timeout_sec: float) -> dict[str, Any]:
    """Přečte první JSONL zprávu z transportu, přeskakuje banery.

    Speciální helper pro startup fázi - reader task musí být spuštěný,
    ale hello zpráva ještě nebyla doručena. Hello přichází mimo response
    queue (nemá ``req_id``), takže ji vyzvedáváme z event queue.

    Args:
        timeout_sec: max doba čekání na hello v sekundách.

    Returns:
        Dict s hello payload (``type``, ``commands``, ...).

    Raises:
        TimeoutError: pokud hello nedorazí do timeout.
        RuntimeError: pokud backend skončil dřív, než hello poslal.
    """
    if _event_queue is None:
        raise RuntimeError("_event_queue not initialized")
    try:
        msg = await asyncio.wait_for(_event_queue.get(), timeout=timeout_sec)
    except asyncio.TimeoutError:
        raise TimeoutError(
            f"emu hello timeout after {timeout_sec}s")
    if msg.get(_TRANSPORT_CLOSED_KEY):
        raise RuntimeError(f"{msg['error']} before hello")
    return msg


def _with_rev(data: dict, expected_state_rev: int | None,
              on_history_change: str | None = None) -> dict:
    """Doplní do parametrů podmínku revize stavu a souhlas se zkrácením historie.

    Args:
        data: parametry požadavku (změní se a vrátí).
        expected_state_rev: revize stavu, ``None`` = bez podmínky.
        on_history_change: ``"truncate"`` = v minulosti historie kroku zpět
            zásah provést a historii za tímto bodem zahodit; ``None`` = bez
            souhlasu (v minulosti se zásah odmítne).

    Returns:
        ``data`` s klíči ``expected_state_rev`` a ``on_history_change``, jsou-li zadané.
    """
    if expected_state_rev is not None:
        data["expected_state_rev"] = expected_state_rev
    if on_history_change is not None:
        data["on_history_change"] = on_history_change
    return data


async def _send_request(cmd: str,
                        data: Optional[dict] = None,
                        timeout_s: Optional[float] = None) -> dict[str, Any]:
    """Pošle JSONL REQUEST emu backendu a čeká na synchronní response.

    Pokud transport ještě není navázaný, lazy ho připojí přes
    ``_ensure_connected``.

    Args:
        cmd: jméno příkazu (musí být v dispatch cmd_map emu - viz
            ``src/emulator/mcp/dispatch.c``).
        data: volitelný payload (např. ``{"addr": 0xE800, "len": 16}``
            pro ``mem_read``).
        timeout_s: limit čekání na response v sekundách; ``None`` =
            ``SEND_TIMEOUT_S``. Delší limit potřebují příkazy, které
            odpoví až po odehrání sekvence (HID, viz ``_hid_timeout_s``).

    Returns:
        Dict s wire formátem response: ``{"req_id": N, "success": bool,
        "data": {...}, "error": "..."?}``.

    Raises:
        RuntimeError: timeout, konec backendu během čekání (hned, ne až
            po timeoutu: "emulator process exited (exit code ...)"),
            out-of-order response, nebo connect failure.

    Side effects:

    - Inkrementuje ``_next_req_id``.
    - Zapisuje na transport pod ``_send_lock`` (serializace souběžných
      tool callů).
    - Pokud předchozí backend nečekaně skončil, spustí nový emulátor
      (pipe) / znovu se připojí (tcp) a připraví oznámení o restartu:
      do ``_restart_holder`` právě běžícího toolu (klient ho uvidí ve
      výsledku nebo chybě tohoto volání jako ``restarted: true``), mimo
      tool call do ``_restart_notice`` pro nejbližší tool.
    """
    global _next_req_id, _last_exit, _restart_notice

    if _transport is None or not _transport.is_alive():
        prev = _transport
        lost: Optional[str] = None
        if prev is not None and not prev.expected_exit:
            # Reader task nemusel EOF ještě zpracovat - důvod případně
            # zjistíme přímo z mrtvého transportu.
            lost = _last_exit or (await prev.exit_reason())
        await _ensure_connected()
        if lost is not None:
            _last_exit = None
            what = ("reconnected to the emulator (the GUI emulator keeps "
                    "its own state)"
                    if isinstance(_transport, _TcpTransport)
                    else "started a fresh emulator process "
                         "(RAM, registers, breakpoints and inserted media "
                         "were reset)")
            notice = {
                "restarted": True,
                "restart_reason": f"previous backend ended unexpectedly "
                                  f"({lost}); {what}",
            }
            holder = _restart_holder.get()
            if holder is not None:
                holder["notice"] = notice
            else:
                _restart_notice = notice
            log.warning("auto-restart after unexpected backend end: %s",
                        lost)

    assert _send_lock is not None
    assert _response_queue is not None
    assert _transport is not None

    async with _send_lock:
        req_id = _next_req_id
        _next_req_id += 1

        req: dict[str, Any] = {"req_id": req_id, "cmd": cmd}
        if data is not None:
            req["data"] = data

        req_line = json.dumps(req)
        # TX wire trace - raw odchozí JSONL request, jen na DEBUG úrovni.
        log.debug("TX: %s", _wire_truncate(req_line))
        await _transport.send_line(req_line)

        # Protokol je synchronní (jeden request naráz pod _send_lock),
        # takže response se správným req_id musí přijít jako další. Pokud
        # ale dřívější request vytimeoutoval a jeho pozdní response dorazila
        # až teď, zůstala ve frontě a způsobila by trvalý off-by-one desync
        # (bug 0011). Stale response (req_id != náš) proto zahazujeme a
        # čekáme dál až do společného deadline - self-heal desyncu.
        loop = asyncio.get_event_loop()
        limit_s = SEND_TIMEOUT_S if timeout_s is None else float(timeout_s)
        deadline = loop.time() + limit_s
        while True:
            remaining = deadline - loop.time()
            if remaining <= 0:
                raise RuntimeError(
                    f"emu request timeout after {limit_s:g}s (cmd={cmd})")
            try:
                resp = await asyncio.wait_for(
                    _response_queue.get(), timeout=remaining)
            except asyncio.TimeoutError as e:
                raise RuntimeError(
                    f"emu request timeout after {limit_s:g}s (cmd={cmd})"
                ) from e
            if resp.get(_TRANSPORT_CLOSED_KEY):
                # Backend skončil (pád procesu / zavřené TCP) - odpověď
                # nepřijde, nečekáme do timeoutu.
                if isinstance(_transport, _TcpTransport):
                    hint = ("the GUI emulator may still be running with its "
                            "state; the next call reconnects")
                else:
                    hint = ("emulator state is lost; the next call starts "
                            "a fresh emulator")
                raise RuntimeError(
                    f"{resp['error']} while waiting for the response "
                    f"(cmd={cmd}); {hint}")
            # Pozn.: RX wire trace se loguje v _stdout_reader_task (= jediný
            # čtecí bod), ne tady, aby se response neloggovala dvakrát a aby
            # se zachytily i async broadcasty bez req_id.
            if resp.get("req_id") == req_id:
                return resp
            log.warning("discarding stale response: expected %d, got %s",
                        req_id, resp.get("req_id"))


def _data_or_error(resp: dict[str, Any]) -> dict[str, Any]:
    """Vrátí ``resp["data"]``, nebo error dict když data chybí.

    Wire response na úspěch nese ``data``, na chybu jen ``error`` (bez
    ``data``). Tool wrappery dřív dělaly ``resp.get("data", {})``, což
    error tiše převedlo na holé ``{}`` - caller selhání nepoznal (bug
    0011). Tento helper error surfacuje.

    Args:
        resp: wire response z ``_send_request``.

    Returns:
        ``resp["data"]`` pokud existuje, jinak ``{"error": ...}`` se
        zprávou z ``resp["error"]`` (fallback generická hláška).
    """
    if "data" in resp:
        return resp["data"]
    return {"error": resp.get("error", "emu returned no data")}


def _write_cond_payload(payload: dict[str, Any],
                        expected_sha256: Optional[str],
                        want_hashes: bool) -> Optional[str]:
    """Doplní do požadavku zápisu podmínku ``expected_sha256`` a ``want_hashes``.

    Podmíněný zápis (observe-cas M10): emulátor zapíše jen tehdy, když
    SHA-256 přepisovaného rozsahu souhlasí s ``expected_sha256``; kontrola
    i zápis proběhnou v emu vlákně v jednom příkazu.

    Args:
        payload: data požadavku (doplní se na místě).
        expected_sha256: 64 hex znaků, nebo None (bez podmínky).
        want_hashes: True = vrátit ``before_sha256`` / ``after_sha256``.

    Returns:
        None = OK, jinak text chyby pro klienta (anglicky).
    """
    if expected_sha256 is not None:
        if (not isinstance(expected_sha256, str) or len(expected_sha256) != 64
                or any(c not in "0123456789abcdefABCDEF" for c in expected_sha256)):
            return "expected_sha256 must be 64 hex digits"
        payload["expected_sha256"] = expected_sha256
    if want_hashes:
        payload["want_hashes"] = True
    return None


async def _shutdown_emu() -> None:
    """Graceful shutdown emu backendu a uzavření transportu.

    V pipe módu pošle ``shutdown`` příkaz, počká max 5 s na exit
    child procesu, jinak kill.
    V TCP módu jen uzavře socket - GUI emu pokračuje (= nesahá se na
    "user's" instanci).

    Idempotentní (= safe to call víckrát).
    """
    global _transport, _reader_task

    if _transport is None:
        return

    # Konec backendu vyžádal wrapper - reader ho nesmí hlásit jako pád.
    _transport.expected_exit = True

    # V pipe módu posíláme shutdown (= killne child). V TCP módu NE -
    # nechceme killnout live GUI session uživatele.
    # Jen živému emulátoru: po jeho pádu by _send_request přes
    # _ensure_connected spustil nový jen proto, aby ho ukončil.
    if isinstance(_transport, _PipeTransport) and _transport.is_alive():
        try:
            await asyncio.wait_for(_send_request("shutdown"), timeout=5.0)
        except Exception as e:
            log.warning("shutdown request failed: %s", e)

    try:
        await _transport.disconnect()
    except Exception as e:
        log.warning("transport disconnect failed: %s", e)
    _transport = None

    if _reader_task is not None:
        _reader_task.cancel()
        try:
            await _reader_task
        except (asyncio.CancelledError, Exception):
            pass
        _reader_task = None


# === MCP Tools (V0.B.6 - 17 handlerů celkem) ==========================
# Tool descriptions jsou anglicky - MCP wire protocol je locale-agnostic
# a Claude klient zobrazuje description uživateli (= anglicky per
# CLAUDE.md i18n pravidla).
#
# Skupiny:
#   V0.B.3 (10): emu_status, emu_ping, emu_pause, emu_get_registers,
#                emu_mem_read, emu_mem_write (sensitive!), emu_run,
#                emu_reset, emu_bp_add, emu_bp_list.
#   V0.B.6 (7):  emu_bp_remove, emu_bp_clear, emu_bp_enable,
#                emu_step_into, emu_step_over, emu_step_n,
#                emu_run_until_addr.


@mcp.tool()
async def emu_status() -> str:
    """Get emulator backend status.

    Returns JSON with fields ``running`` (bool), ``paused`` (bool),
    ``run_seq``, ``state_rev`` (revision of the machine state, from the
    same moment as ``running``; see ``emulator://docs/state_revision``)
    and optionally other state fields when emulator is alive. If the transport has not been connected yet or
    has been closed, returns ``{"running": false, "connected": false}``;
    when the backend ended unexpectedly (emulator process crashed or
    exited, TCP connection dropped), the field ``last_exit`` describes it
    (e.g. ``"emulator process exited (exit code 3221225477 =
    0xC0000005)"``). The next tool call that needs the emulator starts a
    fresh one and its result carries ``restarted: true``.
    """
    if _transport is None or not _transport.is_alive():
        status: dict[str, Any] = {"running": False, "connected": False}
        if _last_exit is not None:
            status["last_exit"] = _last_exit
        return json.dumps(status)

    resp = await _send_request("get_state")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ping() -> str:
    """Ping the emulator backend (liveness check).

    Sends a ``ping`` command over the JSONL transport and returns the
    emulator response (typically ``{"pong": true}``). Triggers lazy
    transport connect (subprocess spawn in pipe mode, TCP open in tcp
    mode) on first call.
    """
    resp = await _send_request("ping")
    return json.dumps(_data_or_error(resp))


def _deadline_arg(deadline_frames: int | None, deadline_ms: int | None,
                  deadline_ticks: int | None) -> tuple[dict | None, str | None]:
    """Sestaví parametr ``deadline`` z nejvýš jedné z hodnot (frames / ms / ticks).

    Returns:
        (deadline dict nebo None, chybová hláška nebo None).
    """
    given = [(k, v) for k, v in (("frames", deadline_frames),
                                 ("emulated_ms", deadline_ms),
                                 ("ticks", deadline_ticks)) if v is not None]
    if not given:
        return None, None
    if len(given) > 1:
        return None, ("give at most one of deadline_frames, deadline_ms, "
                      "deadline_ticks")
    key, value = given[0]
    if not isinstance(value, int) or value < 1:
        return None, f"deadline {key} must be a positive integer"
    return {key: value}, None


@mcp.tool()
async def emu_pause(if_run_seq: NumInt | None = None) -> str:
    """Pause emulation (stop the CPU instruction stream).

    Returns ``{"paused": true, "was_running": <bool>, "paused_now": <bool>,
    "run_seq": <int>}``. Idempotent (safe to call when emulator is already
    paused; a pause of a paused emulator is not a new stop and sends no
    ``paused`` event).

    With ``if_run_seq`` the call pauses only while run number
    ``if_run_seq`` is running (the number returned by ``emu_resume``,
    ``emu_run_until_addr``, ``emu_step_out`` or ``emu_get_state``). It
    never stops a run that someone else started meanwhile, e.g. the user
    in the GUI; then ``paused`` is false and ``skipped`` is
    ``"run_seq_mismatch"`` (or ``"not_running"``).

    Args:
        if_run_seq: pause only this run (optional).
    """
    args: dict[str, Any] = {}
    if if_run_seq is not None:
        if not isinstance(if_run_seq, int) or if_run_seq < 0:
            return json.dumps({"error": "if_run_seq must be >= 0"})
        args["if_run_seq"] = if_run_seq
    resp = await _send_request("pause", args or None)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_resume(deadline_frames: NumInt | None = None,
                     deadline_ms: NumInt | None = None,
                     deadline_ticks: NumInt | None = None) -> str:
    """Resume emulation without blocking (free run), optionally with a deadline.

    Returns at once with ``{"running": true, "run_seq": <int>,
    "already_running": <bool>}``. The run continues until a breakpoint,
    a pause or the deadline stops it. Wait for the stop with
    ``emu_wait_stop(run_seq)``; the stop also sends the event ``paused``.

    A deadline limits the run in emulated time (not wall clock) and is
    deterministic: ``deadline_frames`` stops when the N-th frame boundary
    is reached (the instruction during which the frame ended completes).
    ``deadline_ms`` / ``deadline_ticks`` are checked only at emulation
    event points and stop at the first check at or after the deadline;
    while the CPU keeps waiting for VRAM that can be more than one frame
    late (MZ-1500, PCG plane: up to about 720 GDG ticks beyond a whole
    frame). For an exact point in time use ``emu_run_until_tstate`` with
    ``target_ticks``. The stop has the reason ``"deadline"``. A deadline
    holds until the next pause. Give at most one of the three.

    Args:
        deadline_frames: stop after N frame boundaries (1..1000000).
        deadline_ms: stop after N ms of emulated time (1..86400000).
        deadline_ticks: stop after N GDG clock ticks.

    Returns:
        JSON as above plus ``deadline_ticks`` (deadline length in GDG ticks)
        when a deadline was given.
    """
    deadline, err = _deadline_arg(deadline_frames, deadline_ms, deadline_ticks)
    if err:
        return json.dumps({"error": err})
    args: dict[str, Any] = {"frames": 0}
    if deadline is not None:
        args["deadline"] = deadline
    resp = await _send_request("run", args)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_wait_stop(run_seq: NumInt | None = None,
                        timeout_ms: NumInt = 5000) -> str:
    """Wait until a run of the emulator stops, and tell why and where.

    A run is the time between leaving a pause (resume, a step, a run to an
    address) and the next pause. Every run has a number ``run_seq``
    (returned by ``emu_resume``, ``emu_run_until_addr``, ``emu_step_out``,
    ``emu_step_into``, ``emu_step_over``, ``emu_pause``, ``emu_get_state``).
    Without ``run_seq`` the tool waits for the current run (or returns the
    last one when the emulator is paused).

    Returns ``{"done": true, "run_seq", "record": {...}}`` once the run
    stopped, or ``{"done": false, "running": true, ...}`` after
    ``timeout_ms``; then call the tool again. The record has ``reason``
    (``"run_to"``, ``"breakpoint"``, ``"deadline"``, ``"frames"``,
    ``"step"``, ``"manual"``, ``"exit"``, ``"bp_action_saturation"``,
    ``"event_trigger"``, ``"replay"``, ``"replay_end"``, ``"replay_desync"``,
    ``"replay_seek"``, ``"replay_goto"``, ``"run_until_ticks"``),
    ``pc``, ``bp_id`` (breakpoint), ``started_by`` /
    ``start_cmd`` (who started the run: ``"mcp"`` or ``"user"`` in the
    GUI), ``stopped_by`` (who paused it, for ``"manual"``),
    ``start_ticks`` / ``stop_ticks`` (GDG ticks since the emulator started -
    a machine reset does not restart them; same as ``Cycle`` in breakpoint
    expressions), ``elapsed_ticks`` and ``frame``.
    ``history_lost: true`` means the run stopped but its record is no longer
    in the history (32 newest).

    Args:
        run_seq: run number to wait for (optional).
        timeout_ms: longest wait in ms (0..25000, default 5000).
    """
    if not isinstance(timeout_ms, int) or timeout_ms < 0 or timeout_ms > 25000:
        return json.dumps({"error": "timeout_ms must be in range 0..25000"})
    args: dict[str, Any] = {"timeout_ms": timeout_ms}
    if run_seq is not None:
        if not isinstance(run_seq, int) or run_seq < 0:
            return json.dumps({"error": "run_seq must be >= 0"})
        args["run_seq"] = run_seq
    resp = await _send_request(
        "wait_stop", args, timeout_s=SEND_TIMEOUT_S + timeout_ms / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_stop_history(limit: NumInt = 32) -> str:
    """Return the newest stop records of the emulator (oldest first).

    Each record describes one run: why and where it stopped, who started
    it (``started_by``: ``"mcp"`` for the agent, ``"user"`` for the GUI)
    and how long it ran, see ``emu_wait_stop``. Use it to notice that the
    user started or paused the emulator in the GUI. Also available as the
    resource ``emulator://run/history``.

    Args:
        limit: number of newest records (1..32, default 32).
    """
    if not isinstance(limit, int) or limit < 1 or limit > 32:
        return json.dumps({"error": "limit must be in range 1..32"})
    resp = await _send_request("get_stop_history", {"limit": limit})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_registers() -> str:
    """Read full Z80 register snapshot.

    Returns a JSON object with the following fields (16-bit unless
    noted): ``AF``, ``BC``, ``DE``, ``HL``, ``IX``, ``IY``, ``SP``,
    ``PC``, ``AF_``, ``BC_``, ``DE_``, ``HL_`` (alternate set), ``IR``
    (combined I+R, I in high byte). Reading registers does not pause
    the emulator; for a coherent snapshot, pause first with
    ``emu_pause``.
    """
    resp = await _send_request("get_registers")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_set_register(reg: str, value: NumInt,
                           expected: Optional[NumInt] = None,
                           expected_state_rev: NumInt | None = None,
                           on_history_change: Optional[str] = None) -> str:
    """Write a 16-bit value to a Z80 register.

    Accepts the same case-insensitive register names returned by
    ``emu_get_registers``: ``AF``, ``BC``, ``DE``, ``HL``, ``AF_`` /
    ``AF2``, ``BC_`` / ``BC2``, ``DE_`` / ``DE2``, ``HL_`` / ``HL2``,
    ``IX``, ``IY``, ``SP``, ``PC``, ``WZ``, ``IR``. ``IR`` writes the
    complete I:R pair - I is the high byte, R the low byte including
    bit 7 (like LD I,A plus LD R,A) - so a saved CPU state can be
    restored exactly.

    WARNING: This is a destructive operation. Mutating ``PC`` mid-flight
    changes the execution path; mutating ``SP`` invalidates the current
    call stack. Use with care - prefer a snapshot before
    experimenting. Reading back via ``emu_get_registers`` after the
    write verifies the new value.

    Args:
        reg: register name (case-insensitive).
        value: 16-bit value 0..65535 (for ``IR``: I in the high
            byte, R in the low byte).
        expected: conditional write (compare-and-swap) - write only if
            the register still holds this value; compared and written in
            one step in the emulator thread. On a mismatch nothing is
            written and the error is ``Precondition failed: register <reg>
            changed (expected=0x...., current=0x....)``.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"reg", "value", "previous"}`` - ``previous`` is the value
        before the write.
    """
    if not (0 <= value <= 0xFFFF):
        return json.dumps({"error": "value must be in range 0..65535"})
    payload: dict[str, Any] = {"reg": reg, "value": value}
    if expected is not None:
        if not (0 <= expected <= 0xFFFF):
            return json.dumps({"error": "expected must be in range 0..65535"})
        payload["expected"] = expected
    resp = await _send_request("set_register", _with_rev(payload, expected_state_rev, on_history_change))
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_dasm(addr: NumInt, count: NumInt = 16) -> str:
    """Disassemble N Z80 instructions starting at a given address.

    Banking-aware (= reads bytes via the current Z80 memory map).
    Side-effect free.

    Returns a JSON object with ``addr``, ``count`` and ``lines``: an
    array of ``{addr, bytes_hex, num_bytes, mnemonic}`` entries. The
    mnemonic comes from the emulator's built-in Z80 disassembler.

    Args:
        addr: start address (0..65535).
        count: number of instructions to disassemble (1..256). Defaults
            to 16.
    """
    if not (0 <= addr <= 0xFFFF):
        return json.dumps({"error": "addr must be in range 0..65535"})
    if not (1 <= count <= 256):
        return json.dumps({"error": "count must be in range 1..256"})
    resp = await _send_request("dasm", {"addr": addr, "count": count})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_history_get() -> str:
    """Return the debugger history ring buffer (= 32 most recently
    executed instructions).

    No arguments. Returns ``{current_position, length, recording, entries}``
    where ``entries[i]`` is ``{valid, addr, bytes_hex, regs, step, t}`` in raw
    ring order (not chronologically sorted). ``recording`` false = the history
    does not run now (it runs with the debugger window open or an enabled
    breakpoint, INI ``[DEBUGGER] cpuhist_mode``), so the entries are old;
    ``valid`` false = the entry was never written (all zeros), ignore it. Use ``current_position`` to compute the
    chronological order: oldest entry is at ``(current_position + 1) %
    length``, newest at ``current_position``. ``regs`` is the CPU state
    just before that instruction (``af``, ``bc``, ``de``, ``hl``, ``ix``,
    ``iy``, ``sp``, ``wz`` hex16, ``i``, ``r`` hex8, ``iff1``, ``iff2``,
    ``im``); with a breakpoint hit this answers "what was HL before each
    of the last instructions" without a trace. ``step`` and ``t`` are the
    step number and the GDG time before the instruction: with the step-back
    history, ``emu_step_back(count=position.step - step)`` lands on it.

    Mnemonic is not included to keep the response small; pass a single
    ``addr`` to ``emu_dasm(addr, 1)`` to obtain it.
    """
    resp = await _send_request("history_get")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_mem_read(addr: NumInt, length: NumInt = 16, want_data: bool = True) -> str:
    """Read N bytes from Z80 memory at a given address.

    The address is interpreted via the current Z80 memory map (banking
    state applies). Returns a JSON object with fields ``addr`` (int),
    ``len`` (int), ``sha256`` (SHA-256 of the bytes, 64 lowercase hex
    digits) and ``data_b64`` (base64-encoded raw bytes). With
    ``want_data=False`` only the hash is returned - compare it with a
    previous read to see whether the memory changed without downloading
    it.

    See ``emulator://docs/memory_layout`` for per-platform memory maps,
    banking via IORQ ports 0xE0..0xE6 and key ROM entry points; live
    banking snapshot is in ``emulator://memory/map``.

    To read registers together with memory from the same moment (the
    emulator may run between two calls), use ``emu_state_observe``.

    Args:
        addr: Z80 memory address (0-65535).
        length: number of bytes to read (1-65536, ``addr + length`` at
            most 0x10000, so all 64 KiB in one call only from address
            0). Defaults to 16. Above a few KiB prefer
            ``want_data=False`` to keep the response small.
        want_data: False = only ``sha256``, no ``data_b64``.
    """
    resp = await _send_request("mem_read", {"addr": addr, "len": length,
                                            "want_data": bool(want_data)})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_mem_write(addr: NumInt, data_hex: str,
                        expected_sha256: Optional[str] = None,
                        want_hashes: bool = False,
                        expected_state_rev: NumInt | None = None,
                        on_history_change: Optional[str] = None) -> str:
    """Write bytes to Z80 memory at a given address.

    WARNING: This is a destructive operation. Writes to ROM, CG-ROM,
    prohibited or unmapped memory regions are rejected by the emulator
    (region check) - the call returns an error and NO bytes are written.
    A V0 build does not provide a force_rom override; bypassing the check
    is deferred to V1. Use with care - corrupting RAM mid-execution can
    crash the running program.

    MCP clients SHOULD prompt the user to confirm before invoking this
    tool (Claude Code asks for permission per tool category by default).

    See ``emulator://docs/memory_layout`` for per-platform memory maps
    and banking rules; live banking is in ``emulator://memory/map``.

    Args:
        addr: Z80 memory address (0-65535) where the write starts. The
            address is interpreted via the current Z80 memory map
            (banking state applies).
        data_hex: hex string of bytes to write. Both compact form
            ``"DEADBEEF"`` and space-separated form ``"DE AD BE EF"`` are
            accepted; both upper and lower case digits. The decoded byte
            count plus addr must not exceed 0x10000.

        expected_sha256: conditional write - write only if the SHA-256 of
            exactly the bytes being overwritten still equals this value
            (take it from ``emu_mem_read(addr, len, want_data=False)`` or
            a ``emu_state_observe`` window of the same range). The check
            and the write run together in the emulator thread. If the
            memory changed, nothing is written and the error starts with
            ``Precondition failed:``. The region check runs first.
            Note: the address goes through the current memory map; if the
            banking changed but the bytes happen to be equal, the write
            lands elsewhere - use ``emu_region_write`` for a physical cell.
        want_hashes: also return ``before_sha256`` and ``after_sha256``
            without a condition.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        On success: JSON ``{"addr": <int>, "length": <int>}``, with a
        condition or ``want_hashes`` also ``before_sha256`` and
        ``after_sha256``.
        On failure: JSON ``{"error": "<text>"}`` with a region check
        diagnostic (e.g. ``"MEM_WRITE region check failed at 0x0000
        (kind=1)"``) or ``"Precondition failed: memory changed
        (expected_sha256=..., current_sha256=...)"``. See
        ``emulator://docs/conditional_writes``.
    """
    if not isinstance(data_hex, str) or not data_hex:
        return json.dumps({"error": "data_hex must be a non-empty string"})
    # Quick local validation - emulator side validates again, but failing
    # early avoids a transport roundtrip for obviously malformed input.
    stripped = "".join(c for c in data_hex if not c.isspace())
    if len(stripped) % 2 != 0:
        return json.dumps({"error": "data_hex must have even number of hex digits"})
    if any(c not in "0123456789abcdefABCDEF" for c in stripped):
        return json.dumps({"error": "data_hex contains non-hex characters"})
    payload: dict[str, Any] = {"addr": addr, "data_hex": data_hex}
    err = _write_cond_payload(payload, expected_sha256, want_hashes)
    if err:
        return json.dumps({"error": err})
    resp = await _send_request("mem_write", _with_rev(payload, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "mem_write failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run(frames: NumInt) -> str:
    """Run N emulator frames and return current state.

    Resumes emulation if paused, **blocks** for the requested number
    of video frames (50 Hz on PAL = 20 ms per frame; 60 Hz on NTSC
    = ~16.7 ms per frame), then pauses the emulator and returns the
    post-run state snapshot. Use this for fine-grained stepping during
    debugging sessions.

    Blocking semantics: the emulator stops itself DETERMINISTICALLY
    exactly at the N-th frame boundary (emu-side frame-bounded stop),
    not via an asynchronous pause from the dispatch thread: the
    instruction during which the N-th frame ended completes and the
    emulator stops before the next one. Running the
    same number of frames from the same state is therefore bit-reproducible
    - important when tracing timing-sensitive programs.

    Response includes ``actual_frames`` (frames actually run), ``stopped_by``
    (why it stopped: ``"frames"`` = ran the full count, ``"breakpoint"`` = a
    breakpoint paused it first, ``"manual"`` = a manual/UI pause, ``"run_to"`` = a
    temporary breakpoint (run-to-cursor / step over), ``"exit"`` = an exit
    condition (breakpoint action ``exit``; the emulator only pauses, the event
    ``paused`` carries ``exit_code``), ``"timeout"``
    = safety timeout, ``"unknown"`` = other) and ``complete`` (= true only when
    the full requested count was reached, i.e. ``stopped_by == "frames"``).

    Args:
        frames: number of frames to run (1-1000).
    """
    if frames < 1 or frames > 1000:
        return json.dumps({"error": "frames must be in range 1..1000"})
    resp = await _send_request("run", {"frames": frames})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_reset() -> str:
    """Reset the emulator (full reset of CPU, peripherals and memory).

    Equivalent to a hardware power-on reset: CPU registers cleared,
    peripherals reinitialised, memory map restored to power-on defaults.
    Does not unload any inserted media (cartridges, floppies, tapes).
    """
    resp = await _send_request("reset")
    return json.dumps(_data_or_error(resp))


# Mapa short forem na číselný index en_BPT_TYPE (breakpoints.h:100-112).
# Drží C jako jedinou pravdu: short forma se zde převede na enum index,
# který _bp_fill_param_from_json čte přímo (dispatch.c:2451). Plné
# UPPER_SNAKE názvy (PC_EXEC/MEM_R/...) jsou kanonické na C straně.
_BP_ADD_TYPE_TO_ENUM: dict[str, int] = {
    "exec": 0,   # BPT_TYPE_PC_EXEC
    "memr": 1,   # BPT_TYPE_MEM_R
    "memw": 2,   # BPT_TYPE_MEM_W
    "ior": 3,    # BPT_TYPE_IORQ_R
    "iow": 4,    # BPT_TYPE_IORQ_W
}


@mcp.tool()
async def emu_bp_add(addr: NumInt, type: str = "exec",
                     condition: str = "") -> str:
    """Add a breakpoint at the given Z80 address.

    The breakpoint is registered in the emulator's debugger subsystem
    and will trigger a TRAP event (forwarded as an MCP event in future
    phases). Currently the tool only registers the BP; event forwarding
    is planned for a later phase.

    A plain execution breakpoint (``type="exec"``, no condition) goes
    through the lightweight ``bp_add`` path. A typed breakpoint
    (``memr`` / ``memw`` / ``ior`` / ``iow``) or one with a ``condition``
    is transparently created via ``bp_create_with_init`` (= the single
    typed-breakpoint code path); ``emu_bp_create_with_init`` exposes the
    full field set directly. Verify the resulting type with
    ``emu_bp_list``.

    Only one enabled ``exec`` breakpoint can hold an address. A second
    one on the same address is still created, but disabled: the result
    then has ``enabled: false``, ``conflict_id`` (the breakpoint that holds
    the address) and ``warning``. ``memr`` / ``memw`` / ``ior`` / ``iow``
    breakpoints do not share this limit.

    Args:
        addr: Z80 address (0-65535). MCP arguments are JSON numbers, so
            a hex address must be converted to decimal (0xF633 = 63027);
            check ``addr_hex`` in the result, it shows a wrong conversion
            at once (62515 is 0xF433, not 0xF633).
        type: breakpoint type, one of: ``exec`` (instruction fetch),
            ``memr`` (memory read), ``memw`` (memory write),
            ``ior`` (I/O read), ``iow`` (I/O write). Defaults to
            ``exec``. An unknown short form returns an error.
        condition: optional condition expression using the bp_expr DSL
            (e.g. ``A == 0x42``). Empty string means unconditional.
            See ``emulator://docs/bp_dsl`` for the full condition
            expression syntax (registers, memory deref, operators,
            built-in functions, ``$vars``). See
            ``emulator://docs/action_dsl`` for the action script
            syntax used by the ``action`` field on
            ``emu_bp_create_with_init`` / ``emu_bp_update``.

    Returns:
        JSON ``{"id": <int>, "addr": <int>, "addr_hex": "0xF633",
        "enabled": <bool>, "conflict_id": <int>}`` on success (plus
        ``warning`` when the new breakpoint was created disabled because
        ``conflict_id`` holds the address; typed or conditional
        breakpoints return the ``emu_bp_create_with_init`` result),
        ``{"error": "..."}`` on an unknown ``type`` short form.
    """
    if type not in _BP_ADD_TYPE_TO_ENUM:
        return json.dumps({
            "error": f"unknown breakpoint type '{type}' "
                     f"(expected one of {sorted(_BP_ADD_TYPE_TO_ENUM)})"
        })
    # Exec BP bez condition = lehká bp_add cesta (addr-only).
    if type == "exec" and not condition:
        resp = await _send_request("bp_add", {"addr": addr})
        return json.dumps(_data_or_error(resp))
    # Typed nebo conditional BP = transparentní remap na
    # bp_create_with_init (jediná typed cesta, sdílí fields-mask).
    fields = ["type"]
    values: dict[str, Any] = {"type": _BP_ADD_TYPE_TO_ENUM[type]}
    if condition:
        fields.append("expr")
        values["expr"] = condition
    return await emu_bp_create_with_init(addr=addr, fields=fields,
                                         values=values)


@mcp.tool()
async def emu_bp_list() -> str:
    """List all active breakpoints.

    Returns a JSON object ``{"count": int, "breakpoints": [...]}`` where
    each breakpoint record carries the fields:
    ``id`` (int), ``addr`` (int), ``addr_hex`` (string, ``addr`` as
    ``0xF633``),
    ``addr_end`` (int, inclusive upper bound, used only in ``RANGE`` mode),
    ``addr_match_mode`` (string: ``SINGLE`` = only ``addr``, ``RANGE`` =
    ``addr``..``addr_end``, ``MASK`` = ``(x & addr_mask) == (addr &
    addr_mask)``; applies to ``PC_EXEC`` / ``MEM_R`` / ``MEM_W``),
    ``addr_mask`` (int, used only in ``MASK`` mode),
    ``enabled`` (bool),
    ``type`` (string, canonical UPPER_SNAKE: ``PC_EXEC`` / ``MEM_R`` /
    ``MEM_W`` / ``IORQ_R`` / ``IORQ_W`` / ...),
    ``zone`` (string, memory zone: ``CPU_VIEW`` / ``RAM`` / ...),
    ``bank_id`` (int, bank index for ``MMEXT_BANK`` zone),
    ``bank_id_end`` / ``bank_match_mode`` / ``bank_id_mask`` (bank range,
    same meaning as the ``addr_*`` triple, applied to ``bank_id``),
    ``hits`` (int, trigger counter),
    ``condition`` (string or null if unconditional).
    """
    resp = await _send_request("bp_list")
    return json.dumps(_data_or_error(resp))


# === V0.B.6 tools (7 missing V0 Tools) ================================
# Tool descriptions jsou anglicky - MCP wire protocol je locale-agnostic.


@mcp.tool()
async def emu_bp_remove(id: NumInt) -> str:
    """Remove a breakpoint by its numeric ID.

    The ID is the integer handle returned by ``emu_bp_add`` (field
    ``id``) or visible in ``emu_bp_list`` output. Removing a breakpoint
    that does not exist returns an error.

    Args:
        id: breakpoint ID to remove.

    Returns:
        JSON ``{"id": <int>, "removed": true}`` on success,
        ``{"error": "..."}`` if the ID is unknown.
    """
    resp = await _send_request("bp_remove", {"id": id})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "bp_remove failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bp_clear() -> str:
    """Remove all breakpoints in one operation.

    Iterates the current breakpoint list and removes each entry. Used
    to reset debugger state quickly between debug sessions.

    Returns:
        JSON ``{"count": <int>, "cleared": true}`` where ``count`` is
        the number of breakpoints that were removed.
    """
    resp = await _send_request("bp_clear")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bp_enable(id: NumInt, enabled: bool) -> str:
    """Enable or disable a breakpoint without removing it.

    A disabled breakpoint stays in the list (visible via
    ``emu_bp_list``) but does not trigger the debugger when hit. Useful
    for temporarily silencing a BP without losing its address.

    Args:
        id: breakpoint ID.
        enabled: true = active (will trigger), false = inactive
            (kept in list).

    Returns:
        JSON ``{"id": <int>, "enabled": <bool>}`` on success.
    """
    resp = await _send_request("bp_enable", {"id": id, "enabled": enabled})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "bp_enable failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_step_into() -> str:
    """Execute exactly one Z80 instruction (steps into CALL/RST).

    Advances the program counter by exactly one instruction. For
    CALL/RST/JP/JR the next executed instruction is at the destination
    address (= the tool steps INTO the subroutine, unlike
    ``emu_step_over``).

    The emulator must be paused before calling this tool. In a paused
    emulator the tool returns after the step executed (``completed:
    true``). On a running emulator nothing happens and the emulator keeps
    running (``completed: false``, ``running: true``); call ``emu_pause``
    first.

    Returns:
        JSON ``{"stepped": true, "completed": <bool>, "running": <bool>,
        "run_seq": <int>}``. ``stepped`` is always true (compatibility);
        ``completed`` tells whether the step really executed.
    """
    resp = await _send_request("step_into")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "step_into failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_step_over() -> str:
    """Execute one instruction, treating CALL/RST as atomic.

    For ordinary instructions behaves like ``emu_step_into`` (returns
    after the step executed, ``completed: true``). For CALL/RST/DJNZ and
    block instructions, a temporary breakpoint is placed at the return
    address and the emulator runs until it hits that BP (= the subroutine
    is executed as one logical step): the tool returns at once with
    ``completed: false``, ``running: true`` and the stop emits the event
    ``paused`` with ``reason: "run_to"``. Wait for it with
    ``emu_wait_stop(run_seq)``.

    Requires paused state; on a running emulator the call only pauses it
    (``paused_only: true``, nothing stepped).

    Returns:
        JSON ``{"stepped": true, "completed": <bool>, "running": <bool>,
        "run_seq": <int>}`` (plus ``paused_only``). ``stepped`` is always
        true (compatibility).
    """
    resp = await _send_request("step_over")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "step_over failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_step_n(count: NumInt) -> str:
    """Execute N Z80 instructions as a sequence of step_into calls.

    The backend loops ``DBGAPI_CMD_STEP_INTO`` N times. If any step
    fails mid-loop (= a breakpoint was hit, emulator left pause for
    another reason), the tool returns the partial count and marks
    ``partial=true`` in the response.

    Args:
        count: number of instructions to advance (1-1000). Limits
            match ``emu_run(frames)`` to keep transport latency
            bounded.

    Returns:
        JSON ``{"count": <int>, "requested": <int>, "partial": <bool>}``
        where ``count`` is the actual number of executed steps. The tool
        returns after the last step executed.
    """
    if not isinstance(count, int):
        return json.dumps({"error": "count must be an integer"})
    if count < 1 or count > 1000:
        return json.dumps({"error": "count must be in range 1..1000"})
    resp = await _send_request("step_n", {"count": count})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "step_n failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run_until_addr(addr: NumInt, max_cycles: NumInt = 10_000_000,
                             deadline_frames: NumInt | None = None,
                             deadline_ms: NumInt | None = None,
                             deadline_ticks: NumInt | None = None) -> str:
    """Run emulation until PC reaches the given address.

    Places a temporary breakpoint at ``addr`` and resumes emulation.
    The backend pauses when PC equals ``addr`` (or when a permanent
    breakpoint hits first) and emits the event ``paused`` with
    ``{"reason": "run_to", "pc": addr}`` (a permanent breakpoint that
    stops instead gives ``reason: "breakpoint"``, never both). Wait for
    the stop with ``emu_wait_stop(run_seq)`` (or the ``paused`` event).

    Without a deadline the run has no limit: when ``addr`` is never
    reached, the emulator runs until paused. Give a deadline in emulated
    time (``deadline_frames``, ``deadline_ms`` or ``deadline_ticks``, at
    most one, see ``emu_resume``) to stop it deterministically with the
    reason ``"deadline"``. ``max_cycles`` is informative only (echoed,
    never enforced).

    The emulator must be paused before calling this tool. If it is
    running, the call returns an error ("Emulator is running ...") and
    the emulator keeps running unchanged; call ``emu_pause`` first.
    (A freshly started emulator runs.)

    Args:
        addr: target Z80 PC address (0-65535).
        max_cycles: informative value in Z80 T-states (echoed back).
        deadline_frames: stop after N frame boundaries.
        deadline_ms: stop after N ms of emulated time.
        deadline_ticks: stop after N GDG clock ticks.

    Returns:
        JSON ``{"addr": <int>, "addr_hex": "0xF633", "max_cycles": <int>,
        "running": true, "run_seq": <int>}`` (plus ``deadline_ticks``) on
        success.
    """
    if not isinstance(addr, int) or addr < 0 or addr > 0xFFFF:
        return json.dumps({"error": "addr must be in range 0..65535"})
    if not isinstance(max_cycles, int) or max_cycles < 1:
        return json.dumps({"error": "max_cycles must be a positive integer"})
    deadline, err = _deadline_arg(deadline_frames, deadline_ms, deadline_ticks)
    if err:
        return json.dumps({"error": err})
    args: dict[str, Any] = {"addr": addr, "max_cycles": max_cycles}
    if deadline is not None:
        args["deadline"] = deadline
    resp = await _send_request("run_until_addr", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "run_until_addr failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.1 - Snapshot Tools + cooperation hint ======================
# Tyto Tools rozšiřují V0 sadu o snapshot save/load operace přes dva
# kanály (souborový NEBO inline base64 buffer) a "cooperation hint"
# self-binding instrukci, kterou si AI klient dobrovolně uloží v server
# stavu. Detailní spec viz rozbor sekce 5.2 (snapshot) a sekce 3.3.2
# (cooperation hint).


@mcp.tool()
async def emu_snapshot_save(path: str, description: str = "") -> str:
    """Save emulator state to a .mzs snapshot file on disk.

    The emulator must be paused before calling this tool. The .mzs file
    is a ZIP archive holding an XML manifest, binary RAM/VRAM dumps and
    a screenshot. Description is embedded into the manifest metadata.

    Args:
        path: filesystem path for the .mzs file (absolute or relative
            to the emulator working directory).
        description: optional human-readable description.

    Returns:
        JSON ``{"path": <str>, "ok": true, "result_code": 0}`` on success
        or ``{"error": "..."}`` on failure.
    """
    # Komentář cesko: validace path je optimisticky lokálně - jen empty
    # check; reálnou file I/O kontrolu provede emu backend.
    if not isinstance(path, str) or path == "":
        return json.dumps({"error": "path must be a non-empty string"})
    resp = await _send_request(
        "snapshot_save", {"path": path, "description": description})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "snapshot_save failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_snapshot_save_buffer(description: str = "") -> str:
    """Save emulator state to an inline base64-encoded buffer.

    Useful when the AI client cannot or does not want to write to the
    emulator host filesystem. The .mzs ZIP content is returned inline as
    base64 and can later be passed back via emu_snapshot_load_buffer.

    The emulator must be paused before calling this tool.

    Args:
        description: optional human-readable description embedded in
            snapshot metadata.

    Returns:
        JSON ``{"bytes_b64": <str>, "size": <int>, "ok": true,
        "result_code": 0}`` on success.
    """
    resp = await _send_request(
        "snapshot_save_buffer", {"description": description})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "snapshot_save_buffer failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_snapshot_load(path: str,
                            expected_state_rev: NumInt | None = None,
                            on_history_change: Optional[str] = None) -> str:
    """Restore emulator state from a .mzs snapshot file on disk.

    The emulator must be paused (call ``emu_pause`` first; a freshly
    started emulator runs). Otherwise the call returns the error
    "snapshot_load failed: Emulator is not paused ..." and nothing is
    loaded. Other failures name the reason too (e.g. I/O error,
    incompatible architecture).

    After successful load the emulator stays paused at the snapshot's
    captured PC. Call ``emu_get_registers`` or ``emu_status`` to verify
    the post-load state.

    Args:
        path: filesystem path to the .mzs file.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"path": <str>, "ok": true, "result_code": 0}`` on success.
    """
    if not isinstance(path, str) or path == "":
        return json.dumps({"error": "path must be a non-empty string"})
    resp = await _send_request("snapshot_load", _with_rev({"path": path}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "snapshot_load failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_snapshot_load_buffer(bytes_b64: str,
                                   expected_state_rev: NumInt | None = None,
                                   on_history_change: Optional[str] = None) -> str:
    """Restore emulator state from an inline base64-encoded buffer.

    The buffer is typically produced by ``emu_snapshot_save_buffer`` in
    an earlier session.

    The emulator must be paused (call ``emu_pause`` first), the same as
    for ``emu_snapshot_load``; otherwise the error says "Emulator is not
    paused".

    Args:
        bytes_b64: base64-encoded .mzs ZIP content.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"size": <int>, "ok": true, "result_code": 0}`` on success
        or ``{"error": "..."}`` naming the reason (buffer invalid,
        emulator not paused, ...).
    """
    if not isinstance(bytes_b64, str) or bytes_b64 == "":
        return json.dumps({"error": "bytes_b64 must be a non-empty string"})
    resp = await _send_request("snapshot_load_buffer", _with_rev({"bytes_b64": bytes_b64}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "snapshot_load_buffer failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cooperation_hint_set(mode: str, until: str = "") -> str:
    """Set a self-binding cooperation hint that the AI agrees to honor.

    The hint is a persistent server-side instruction the AI uses to
    constrain its own behaviour between requests (MCP is per-request
    stateless, so without the slot the AI would have to remember the
    constraint in conversation context, which the user cannot audit).

    Per the design document section 3.3.2, V1.A.1 only persists the hint
    and broadcasts a UI notification (= future Activity Log panel V1.C).
    No hard policy enforcement happens server-side - violating the hint
    only results in an audit entry. Hard enforcement is deferred to the
    security profile work (V1.A.5+).

    Args:
        mode: one of:

            * ``"free"`` - no constraint (clear any previous hint).
            * ``"read_only"`` - AI will only call read-only tools and
              resources.
            * ``"paused_only"`` - AI will only call tools while the
              emulator is paused.

        until: optional human-readable expiration hint, e.g. an ISO 8601
            timestamp or natural-language phrase like "next user
            message" or "next 30 min". Empty string means open-ended
            (the hint stays until explicitly cleared).

    Returns:
        JSON ``{"mode": <str>, "until": <str>, "ok": true}`` on success
        or ``{"error": "..."}`` if the mode is invalid.
    """
    valid = ("free", "read_only", "paused_only")
    if not isinstance(mode, str) or mode not in valid:
        return json.dumps(
            {"error": f"Invalid mode: {mode!r}; expected one of {valid}"})
    resp = await _send_request(
        "cooperation_hint_set", {"mode": mode, "until": until})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cooperation_hint_set failed")})
    return json.dumps(_data_or_error(resp))


# === Symbol management Tools (V1.A.2) ================================
# Symbol DB (= named addresses) je vystavena přes 4 Tools (add / remove /
# lookup / list). Reálné storage je sym_db v emu (src/emulator/debugger/
# symbols/sym_db.{c,h}), které podporuje LBL (user-defined) + import
# z NoICE/MAP/SYM/.lbl. MCP úroveň záměrně exponuje CRUD nad LBL kindem
# (= user-driven anotace); ostatní zdroje jsou read-only přes lookup/list.
#
# Žádný `emulator://symbols` Resource zatím (= V1.D scope) - klient si
# výpis dělá přes emu_symbol_list. Žádný .lbl/.sym/.noice file load
# tool (= V1.B/V2 scope).


@mcp.tool()
async def emu_symbol_add(addr: NumInt, name: str,
                          comment: str = "", kind: str = "LABEL") -> str:
    """Add a user-defined symbol (named address) to the symbol database.

    Symbols give human-readable names to memory locations and are picked
    up by the disassembler view, breakpoint expressions and any AI
    introspection tools that resolve names against addresses.

    The reverse-engineering workflow per the design rozbor section 2.3.2
    expects the AI to call this tool when it identifies a routine or
    data label (= ``"this CALL target prints A as char"``).

    The ``kind`` parameter is currently echo-only - the emulator's symbol
    storage always treats user-added symbols as the ``LBL`` (user
    write-back) source kind regardless of the kind value supplied here.
    The slot is reserved for future kind-aware features (V2+ scope).

    Args:
        addr: Z80 address (0..65535).
        name: identifier - non-empty, ASCII letters / digits / underscore
            / dot only (no whitespace).
        comment: optional human-readable comment (default "").
        kind: informational kind label, e.g. "LABEL", "DATA", "BOOKMARK"
            (default "LABEL"). Echo-only in V1.A.2.

    Returns:
        JSON ``{"added": true, "addr": <int>, "name": <str>,
        "kind": <str>}`` on success or ``{"error": "..."}`` on failure.
    """
    # Komentář cesko: lokální validace odmítne whitespace a empty před
    # JSONL round-tripem - rychlá zpětná vazba pro AI klienta.
    if not isinstance(name, str) or name == "" or any(
            c.isspace() for c in name):
        return json.dumps(
            {"error": "name must be non-empty and contain no whitespace"})
    if not isinstance(addr, int) or addr < 0 or addr > 65535:
        return json.dumps({"error": "addr must be 0..65535"})
    resp = await _send_request(
        "symbol_add",
        {"addr": addr, "name": name, "comment": comment, "kind": kind})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "symbol_add failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_symbol_remove(name: str = "", addr: NumInt = -1) -> str:
    """Remove a symbol from the symbol database, by name or by address.

    Exactly one of ``name`` / ``addr`` must be supplied. Removing by
    address resolves the symbol via lookup_by_addr first, then removes
    by the resolved name (emu storage supports remove-by-name only).

    Args:
        name: identifier to remove (mutually exclusive with ``addr``).
        addr: address whose symbol should be removed (0..65535).
            ``-1`` means "not supplied".

    Returns:
        JSON ``{"removed": <bool>, "name": <str>}`` or
        ``{"removed": <bool>, "addr": <int>}`` on success;
        ``{"error": "..."}`` on invalid input.
    """
    has_name = isinstance(name, str) and name != ""
    has_addr = isinstance(addr, int) and 0 <= addr <= 65535
    if not has_name and not has_addr:
        return json.dumps(
            {"error": "either name or addr must be specified"})
    if has_name and has_addr:
        return json.dumps(
            {"error": "specify either name OR addr, not both"})
    args: dict[str, Any] = {"name": name} if has_name else {"addr": addr}
    resp = await _send_request("symbol_remove", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "symbol_remove failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bookmark_add(input: str, comment: str = "") -> str:
    """Add a named address bookmark to the debugger bookmark store.

    Bookmarks are (input, comment) pairs surfaced in the debugger UI and
    via the ``emulator://bookmarks`` resource. The ``input`` is resolved
    to a 16-bit address dynamically: it may be a hex literal ("$1234",
    "0x1234", "#1234", "1234h", "1234") or a symbol name from the symbol
    database. Using a symbol name lets the bookmark follow the symbol if
    its address later changes (map reload, new import).

    The bookmark is tagged with the MCP owner origin, so it appears with
    the "mcp" badge in the UI activity log and the resource ``owner``
    field.

    Args:
        input: hex literal or symbol name (non-empty).
        comment: optional human-readable note (default "").

    Returns:
        JSON ``{"id": <int>, "input": <str>, "comment": <str>,
        "addr": <int|null>, "addr_resolved": <bool>, "owner": "mcp"}``
        on success; ``{"error": "..."}`` on failure. ``addr`` is null
        when ``input`` cannot be resolved to an address (e.g. unknown
        symbol) - the bookmark is still stored and resolves lazily later.
    """
    # Komentář česky: lokální validace odmítne prázdný input před
    # JSONL round-tripem - rychlá zpětná vazba pro AI klienta.
    if not isinstance(input, str) or input == "":
        return json.dumps({"error": "input must be non-empty"})
    resp = await _send_request(
        "bookmark_add", {"input": input, "comment": comment})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "bookmark_add failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bookmark_remove(id: NumInt) -> str:
    """Remove a bookmark from the debugger bookmark store by its ID.

    Bookmark IDs are monotonic and never reused within a session; obtain
    them from the ``emulator://bookmarks`` resource. Removing a
    non-existent ID is not an error - it returns ``removed=false``.

    Args:
        id: bookmark ID (>= 1).

    Returns:
        JSON ``{"id": <int>, "removed": <bool>}`` on success;
        ``{"error": "..."}`` on invalid input.
    """
    if not isinstance(id, int) or id < 1:
        return json.dumps({"error": "id must be >= 1"})
    resp = await _send_request("bookmark_remove", {"id": id})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "bookmark_remove failed")})
    return json.dumps(_data_or_error(resp))


# === CMT-A - cassette tape transport + recording + cmthack toggle =====
#
# Two distinct concepts:
#  * emu_cmt_play / play_paused / stop / pause / eject / record drive the
#    REAL emulated cassette tape (a proper state machine: it reads/writes
#    the tape signal cycle-by-cycle, just like physical hardware). This is
#    the accurate path and works with any program that loads from tape.
#  * emu_cmt_hack_set toggles the cmthack ROM patch (instant load). The
#    hack short-circuits the Sharp ROM load routine and copies the file
#    straight into RAM - it only works for programs that go through the
#    patched ROM entry points and is much narrower than real tape.
#
# All of these change emulator state (sensitive) and appear in the
# Activity log as MCP actions. Inspect the current tape state via the
# ``emulator://periph/cmt`` resource (includes ``cmthack_enabled``).


@mcp.tool()
async def emu_cmt_play() -> str:
    """Start REAL cassette tape playback (transport = PLAY).

    Drives the accurate emulated tape: the program reads the tape signal
    through the normal Sharp ROM load routine. Requires a tape image to be
    inserted first (``emu_media_insert(slot="cmt", ...)``). No-op if no
    tape is loaded or playback cannot start in the current state.

    This is the real-tape path, distinct from the cmthack instant load
    (see ``emu_cmt_hack_set``). Sensitive: changes emulator state and is
    logged as an MCP action.

    With the cmthack on (``cmthack_enabled`` in ``emulator://periph/cmt``,
    the Direct loading mode; a fresh configuration has it on) the program's
    motor commands do not start or stop the tape (the Virtual CMT window
    disables Play there); the call is still done and, when it started the
    tape from STOP, returns ``warning`` (a call that did nothing - no tape,
    tape already running - returns none).

    Returns:
        JSON ``{"ok": true, "action": "play"}`` on success or
        ``{"error": "..."}`` on failure. With the cmthack on also
        ``warning`` "Direct loading (CMT hack) is on: a ROM load reads the tape block
        directly and the emulated program's motor commands do not start or
        stop the tape. To let the program drive the motor, stop the tape and
        call emu_cmt_hack_set(enabled=false); to run the tape regardless of
        the motor, call emu_cmt_pause(paused=false)".
    """
    resp = await _send_request("cmt_transport", {"action": "play"})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_play failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_play_paused() -> str:
    """Start REAL cassette tape playback with the motor stopped.

    Like ``emu_cmt_play``, but the tape stands (PLAY, ``paused`` true)
    until the emulated program turns the cassette motor on - a ROM load
    does that - so the program's own load command starts it, no further
    call is needed. ``emu_cmt_pause(paused=False)`` starts the motor
    without the program. Useful to arm playback before the load
    command. Sensitive: changes emulator state (MCP action).

    With the cmthack on the program's motor command never starts the
    waiting tape; the call returns the same ``warning`` as ``emu_cmt_play``
    (``emu_cmt_pause(paused=False)`` still starts it).

    Returns:
        JSON ``{"ok": true, "action": "play_paused"}`` on success or
        ``{"error": "..."}`` on failure; ``warning`` with the cmthack on
        when the call started the tape from STOP.
    """
    resp = await _send_request("cmt_transport", {"action": "play_paused"})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_play_paused failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_stop() -> str:
    """Stop the REAL cassette tape transport (PLAY or RECORD -> STOP).

    Stops playback or recording. No-op if the tape is already stopped.
    Without a loaded tape it still puts the transport into STOP (e.g. a
    playing state restored from a snapshot). When the stop ends a
    recording, the recording is decoded and appended to the end of the
    tape (an error-free ROM-format file as an MZF block, anything else as a
    raw signal block) and the deck stands at the first new block; the tape
    is never ejected. Sensitive: changes emulator state (MCP action).

    Returns:
        JSON ``{"ok": true, "action": "stop"}`` on success or
        ``{"error": "..."}`` on failure. After a recording also
        ``"recorded": {"blocks": int, "mzf": int, "raw": int,
        "message": str}`` (blocks appended to the tape; ``message`` e.g.
        ``Recorded "NAME", 1024 B``). ``recorded`` is present only when the
        stop ended a recording.
    """
    resp = await _send_request("cmt_transport", {"action": "stop"})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_stop failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_pause(paused: bool = True) -> str:
    """Stop or start the motor of the REAL cassette tape transport.

    In PLAY and RECORD the deck has one motor state (``paused`` = the
    motor is off and the tape stands). ``paused=True`` stops the motor,
    ``paused=False`` starts it; the tape keeps its position and continues
    from where it stood. The emulated program switches the same motor
    (each motor command toggles it), so a tape the program stopped is
    started by ``paused=False`` and a tape stopped here is started by the
    program's next motor command. On a stopped deck ``paused=True``
    starts playback with the motor off (the program's first motor
    command moves the tape, as ``emu_cmt_play_paused``; with the cmthack on
    the motor command never does and the result has the same ``warning``
    as ``emu_cmt_play``) and ``paused=False`` does nothing.
    ``emulator://periph/cmt`` shows ``paused`` and ``motor_on``.
    Sensitive: changes emulator state (MCP action).

    Args:
        paused: True = stop the motor, False = start it.

    Returns:
        JSON ``{"ok": true, "action": "pause"}`` on success or
        ``{"error": "..."}`` on failure; ``warning`` when ``paused=True``
        started a stopped tape with the cmthack on.
    """
    resp = await _send_request(
        "cmt_transport", {"action": "pause", "pause": bool(paused)})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_pause failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_eject() -> str:
    """Eject the cassette tape image from the REAL tape drive.

    Stops the transport (if running) and removes the loaded tape image.
    No-op if nothing is loaded. A running recording is discarded (nothing
    is appended or written). Equivalent to ``emu_media_eject(slot=
    "cmt")`` but scoped to the CMT subsystem. Sensitive: changes emulator
    state (MCP action).

    Returns:
        JSON ``{"ok": true, "action": "eject"}`` on success or
        ``{"error": "..."}`` on failure. ``warning`` ("Unsaved tape changes
        were discarded") is present when the tape had unsaved changes
        (``modified`` in ``emulator://periph/cmt/tape``) or a recording
        was running; the eject is done anyway.
    """
    resp = await _send_request("cmt_transport", {"action": "eject"})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_eject failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_record(path: str | None = None) -> str:
    """Start recording the REAL cassette tape output into the tape.

    Arms the deck for recording what the program writes to the cassette
    output. The recording goes into the inserted tape (without a tape into
    a new empty one, see ``emu_cmt_new_tape``); ``emu_cmt_stop`` decodes it
    and appends the blocks to the end of the tape (result in its
    ``recorded`` field). Recording starts paused; the program's motor
    command or ``emu_cmt_pause(paused=False)`` starts capturing. The tape
    must be in the STOP state.

    With ``path`` the stop additionally writes a file: ``.wav`` = the
    recording as a 44.1 kHz WAV, ``.lep`` and ``.l16`` = pulse recordings in
    50 and 16 microsecond units respectively, ``.tmz``, ``.tzx``, ``.mzt``, ``.mzf``,
    ``.m12`` = the whole tape saved (as ``emu_cmt_save``). Nothing is
    written when nothing was recorded. With ``path`` it is refused while
    an input replay is played ("Recording to a file is not allowed while
    a replay is played"); without ``path`` it is allowed then.

    This records the real tape signal; it is unrelated to the cmthack
    instant load. Sensitive: changes emulator state (MCP action).

    Args:
        path: optional output file (must be writable).

    The cmthack (loading mode Direct) does not affect recording of a
    program's own tape routine: also with it on, the program's motor
    command starts and stops the recording and its SAVE records onto the
    tape. A SAVE through the ROM routines (monitor S, @WHEAD / @WDATA) is
    recorded as signal too: while the deck records, the Direct Save patch
    is not in ROM. Without this tool, with ``direct_save`` true in
    ``emulator://periph/cmt``, a ROM SAVE is stored at once as a new MZF
    block at the end of the tape instead.

    Returns:
        JSON ``{"ok": true, "path": str | null}`` on success or
        ``{"error": "..."}`` on failure (not in STOP, path not writable,
        unsupported extension).
    """
    data = {"path": path} if path else {}
    resp = await _send_request("cmt_record", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_record failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_hack_set(enabled: bool) -> str:
    """Enable or disable the cmthack ROM patch (instant tape load).

    The cmthack is a ROM-patch shortcut, NOT the real tape: when enabled,
    the patched Sharp ROM load routine copies an MZF directly into RAM,
    skipping the cycle-accurate tape signal. With a tape inserted it reads
    the MZF of the current tape block and then moves the tape to the next
    block with an MZF (the transport is not started); a block without an
    MZF, the end of the tape or no tape open the file dialog (headless:
    Break with a warning). With the setting ``CMTHACK/direct_save`` on
    (default) the ROM write routines are patched too while the deck does
    not record: a ROM SAVE stores the file at once as a new block at the
    end of the tape and the ROM VERIFY compares memory with the open block
    (``direct_save`` in ``emulator://periph/cmt``). It is faster but only
    works for programs that load through the patched ROM entry points.
    For anything else (custom loaders, copy-protection, recording) use the
    real tape transport (``emu_cmt_play`` / ``emu_cmt_record``).

    The rules of the main menu item "Use CMT Hack", shared with the
    Loading switch of the Virtual CMT window: the patch changes only with
    the tape stopped (otherwise the error "tape is not stopped" and nothing
    changes); a request that changes nothing (the patch already has that
    state) succeeds in any state. Turning the patch off forgets what it had
    read from the tape (a header read without its body, the end of the tape
    reached). The CPU boost is not changed. Only the window's switch
    additionally refuses Direct when the current tape block carries no MZF
    file; this tool does not check the block. Switching the patch on with a
    ROM that does not support it (MZ-800 Willy, MZ-1500 MZ-NEWMON, a user
    ROM set without the hack) is the error "The selected ROM does not
    support the CMT hack" and nothing changes (the window cannot switch to
    Direct then either). Refused while an input replay is recorded or
    played. To pick a block and switch the patch on in one step use
    ``emu_cmt_load_directly``.

    The current patch state is also readable as ``cmthack_enabled`` in the
    ``emulator://periph/cmt`` resource. Sensitive: changes emulator state
    (MCP action).

    Args:
        enabled: True = install the ROM patch, False = remove it.

    Returns:
        JSON ``{"ok": true, "installed": bool}`` echoing the patch state
        after the operation, or ``{"error": "..."}`` on failure (e.g.
        "tape is not stopped").
    """
    resp = await _send_request("cmt_hack_set", {"enabled": bool(enabled)})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_hack_set failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_load_directly(block_id: NumInt) -> str:
    """Pick a tape block and switch to the Direct loading mode in one step.

    The same action as "Load directly" in the block list of the Virtual
    CMT window: all or nothing. Needs the deck stopped ("tape is not
    stopped"), a block that exists ("Block N does not exist") and carries
    an MZF file ("Block N does not contain an MZF file"; control, raw and
    ZX blocks do not, nor a file block whose MZF cannot be assembled - the
    blocks with ``size`` null in ``emulator://periph/cmt/tape``); a block
    that cannot be opened gives "Block N cannot be opened", without a tape
    "No tape inserted", with a ROM that does not support the cmthack "The
    selected ROM does not support the CMT hack" (nothing changes, not even
    the block or the CPU boost). Then the block becomes the current block and the
    cmthack ROM patch is switched on with the CPU boost off; when the patch
    was already on, only the block changes (the boost stays). The next ROM
    load of the program reads this block instantly. Refused while an
    input replay is recorded or played. Sensitive: changes emulator state
    (MCP action).

    Args:
        block_id: 0-based block number (see ``emulator://periph/cmt/tape``).

    Returns:
        JSON ``{"ok": true, "block_id": int, "mode_changed": bool,
        "installed": bool, "current_block": int}`` (``mode_changed`` false =
        the patch was already on) or ``{"error": "..."}``.
    """
    if isinstance(block_id, bool):
        return json.dumps({"error": "block_id must be a non-negative integer"})
    resp = await _send_request("cmt_load_directly", {"block_id": block_id})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_load_directly failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_step(direction: str) -> str:
    """Move the tape to the next, previous or first playable block.

    The same as the Next block, Previous block and Rewind buttons of the
    Virtual CMT deck: ``direction`` "next", "prev" or "start". Control and
    information blocks and blocks the player cannot play are skipped
    (``playable`` false in ``emulator://periph/cmt/tape``). "next" and
    "prev" keep the transport: a playing tape plays the new block from its
    start, a paused tape stays paused. "start" opens the first playable
    block without changing the transport (as ``emu_cmt_tape_seek``). Works
    in the Direct mode too (it picks the block the next ROM load reads).
    Errors (nothing changes): "No tape inserted", "The tape is empty",
    "Not available while recording", "The tape has no playable block",
    "There is no playable block after this one" / "before this one". An
    input replay records it like the deck buttons; while an input replay is
    played the step is done (the window disables the buttons then) and the
    playback deviates, as with ``emu_cmt_tape_seek``. Sensitive: changes
    emulator state (MCP action).

    Args:
        direction: "next", "prev" or "start".

    Returns:
        JSON ``{"ok": true, "direction": str, "block_id": int}``
        (``block_id`` = the current block afterwards) or ``{"error":
        "..."}``.
    """
    if direction not in ("next", "prev", "start"):
        return json.dumps(
            {"error": "direction must be one of: next, prev, start"})
    resp = await _send_request("cmt_tape_step", {"direction": direction})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_step failed")})
    return json.dumps(_data_or_error(resp))


# CMT-B - tape speed ratio keys -> en_CMTSPEED integer values.
# The emulator enum (cmtspeed.h) is: 1_1=1, 2_1=2, 2_1_cpm=3, 3_1=4,
# 3_2=5, 7_3=6, 8_3=7, 9_7=8, 25_14=9, custom=10 (custom pulse lengths,
# see pulses_us). We expose stable string ratio keys plus the raw int for
# clients that prefer numeric.
_CMT_SPEED_KEYS = {
    "1:1": 1,
    "2:1": 2,
    "2:1_cpm": 3,
    "3:1": 4,
    "3:2": 5,
    "7:3": 6,
    "8:3": 7,
    "9:7": 8,
    "25:14": 9,
    "custom": 10,
}

# en_CMTSPEED value of custom pulse lengths (CMTSPEED_CUSTOM).
_CMT_SPEED_CUSTOM = 10


def _cmt_resolve_speed(speed, allow_custom: bool = True) -> int:
    """Resolve a CMT speed argument to the en_CMTSPEED integer.

    Accepts either a ratio string key ("1:1", "2:1", "2:1_cpm", "3:1",
    "3:2", "7:3", "8:3", "9:7", "25:14", "custom") or an integer /
    numeric string in range 1..10 (10 = custom pulse lengths, only when
    ``allow_custom``). Returns 0 for anything unrecognized (the backend
    then rejects it).
    """
    if isinstance(speed, str):
        key = speed.strip().lower()
        if key in _CMT_SPEED_KEYS:
            v = _CMT_SPEED_KEYS[key]
            return v if (allow_custom or v != _CMT_SPEED_CUSTOM) else 0
        try:
            speed = int(key)
        except ValueError:
            return 0
    try:
        v = int(speed)
    except (TypeError, ValueError):
        return 0
    top = _CMT_SPEED_CUSTOM if allow_custom else 9
    return v if 1 <= v <= top else 0


def _cmt_convert_speed_value(speed) -> int:
    """Speed argument of emu_cmt_tape_convert_block -> the integer the emulator takes.

    The emulator command ``cmt_tape_convert_block`` takes only an integer
    1..9 (en_CMTSPEED without custom pulses). A ratio key ("2:1"), a
    numeric string ("2") and an integer (2) all map to that integer; a bool
    (JSON true / false would otherwise pass as 1 / 0) and anything else map
    to 0 (invalid). Checked by tests/mcp/test_mcp_wrapper_speed.py.
    """
    if isinstance(speed, bool):
        return 0
    return _cmt_resolve_speed(speed, allow_custom=False)


def _cmt_resolve_pulses(pulses_us):
    """Validate custom tape pulse lengths.

    Returns a list of 4 floats (microseconds: long high, long low, short
    high, short low - the order of the UniCMT CMTSPEED header) or None
    when the argument is not a sequence of 4 numbers in (0, 65535].
    A JSON string with such a list is accepted too.
    """
    if isinstance(pulses_us, str):
        try:
            pulses_us = json.loads(pulses_us)
        except ValueError:
            return None
    if not isinstance(pulses_us, (list, tuple)) or len(pulses_us) != 4:
        return None
    out = []
    for v in pulses_us:
        if isinstance(v, bool):
            return None
        try:
            f = float(v)
        except (TypeError, ValueError):
            return None
        if not (0 < f <= 65535):
            return None
        out.append(f)
    return out


@mcp.tool()
async def emu_cmt_set_speed(speed=None, pulses_us=None) -> str:
    """Set the default playback speed of the virtual cassette (Virtual CMT).

    The Sharp MZ tape can run at several speed ratios relative to the
    1200 Bd baseline, or with custom pulse lengths. Pass either ``speed``
    (ratio string key or the raw en_CMTSPEED integer) or ``pulses_us``:

    * "1:1" (1) - standard 1200 Bd
    * "2:1" (2), "2:1_cpm" (3), "3:1" (4), "3:2" (5)
    * "7:3" (6, Intercopy 10.2), "8:3" (7, CP/M cmt.com)
    * "9:7" (8), "25:14" (9)
    * "custom" (10) - the custom pulse lengths stored earlier
    * ``pulses_us=[long_high, long_low, short_high, short_low]`` - custom
      pulse lengths in microseconds, the order of the UniCMT CMTSPEED
      header (UniCMT 3x = [156, 164, 80, 92]); each in (0, 65535]. The
      default speed switches to custom (10) and the lengths are stored.

    The change applies to blocks with the default speed; per-block
    overrides are set with ``emu_cmt_tape_set_block_speed`` (blocks after
    a UniCMT CMTSPEED header in an .mzt already have their own speed).
    Reflected as ``cmtspeed``, ``default_pulses_us`` and
    ``custom_pulses_us`` in ``emulator://periph/cmt``. Sensitive: changes
    emulator state.

    Args:
        speed: ratio string ("2:1") or int (2); omit when using pulses_us.
        pulses_us: list of 4 numbers (microseconds); omit when using speed.

    Returns:
        JSON ``{"ok": true, "property": "speed", "value": int}`` or, for
        ``pulses_us``, ``{"ok": true, "property": "custom_pulses",
        "pulses_us": [...]}``; ``{"error": "..."}`` on failure.
    """
    if pulses_us is not None:
        if speed not in (None, "", "custom", _CMT_SPEED_CUSTOM):
            return json.dumps(
                {"error": "Pass either speed or pulses_us, not both"})
        pulses = _cmt_resolve_pulses(pulses_us)
        if pulses is None:
            return json.dumps(
                {"error": f"Invalid pulses_us: {pulses_us!r} (use 4 "
                          f"numbers in microseconds, each in (0, 65535])"})
        resp = await _send_request(
            "cmt_set_property",
            {"property": "custom_pulses", "pulses_us": pulses})
        if not resp.get("success", False):
            return json.dumps(
                {"error": resp.get("error", "cmt_set_speed failed")})
        return json.dumps(_data_or_error(resp))
    value = _cmt_resolve_speed(speed)
    if value == 0:
        return json.dumps(
            {"error": f"Invalid CMT speed: {speed!r} "
                      f"(use one of {sorted(_CMT_SPEED_KEYS)}, 1..10 "
                      f"or pulses_us)"})
    resp = await _send_request(
        "cmt_set_property", {"property": "speed", "value": value})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_speed failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_set_external_recorder(enabled: bool) -> str:
    """Switch between the built-in deck and an external tape recorder.

    Off (default): the built-in deck, the program's motor commands (PC3
    edges) stop and start the tape. On: an external recorder connected to
    the READ / WRITE jacks (the jumper in the deck connector). The program
    does not control its motor: the tape moves only by ``emu_cmt_play``,
    ``emu_cmt_pause``, ``emu_cmt_stop`` and ``emu_cmt_record`` (and a
    stop-the-tape block stops it), and a recording runs as soon as it
    starts. The program still toggles the motor flip-flop with every
    motor command and reads it on PC4, in every deck state, so it
    believes it controls the motor; ``motor_on`` in
    ``emulator://periph/cmt`` is then that flip-flop and says nothing
    about the tape, whose movement is ``paused``. With the CMT hack on
    (Direct loading) nothing changes. Reflected as ``external_recorder``
    in ``emulator://periph/cmt``; the setting is INI ``[CMT]
    external_recorder``. Not while an input replay is recorded or played.
    Sensitive: changes emulator state (MCP action).

    Args:
        enabled: True = external recorder, False = built-in deck.

    Returns:
        JSON ``{"ok": true, "property": "external_recorder", "value":
        0|1}`` or ``{"error": "..."}`` on failure.
    """
    resp = await _send_request(
        "cmt_set_property",
        {"property": "external_recorder", "value": 1 if enabled else 0})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_external_recorder failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_set_sw4(on: bool) -> str:
    """Set rear DIP switch 4, the polarity of an external tape recorder.

    On the machine the switch is one input of an XOR gate between the
    READ jack and PC5; the built-in deck bypasses the gate. The switch
    therefore has an effect only with the external recorder on
    (``emu_cmt_set_external_recorder``): in position OFF the level the
    program reads on PC5 is inverted, for every kind of block and also
    with the tape standing. ON (default, the factory position) does not
    invert. The written signal is not affected, and the ROM routines
    patched by the CMT hack do not read the signal at all. Measured on
    an MZ-800: with SW4 ON a positive WAV sample on the READ jack reads
    as PC5 = 1; with SW4 OFF the same tape reads inverted
    (measured). Reflected as ``sw4_on`` and
    ``read_inverted`` (the effect: external recorder on and the switch
    inverting) in ``emulator://periph/cmt``; ``output`` stays the level
    of the tape. The setting is INI ``[CMT] rear_sw4_on``. The menu
    offers the switch on the MZ-800 only. Not while an input replay is
    recorded or played. Sensitive: changes emulator state (MCP action).

    Args:
        on: True = position ON (default), False = OFF.

    Returns:
        JSON ``{"ok": true, "property": "sw4", "value": 0|1}`` or
        ``{"error": "..."}`` on failure.
    """
    resp = await _send_request(
        "cmt_set_property", {"property": "sw4", "value": 1 if on else 0})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_sw4 failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_set_polarity(inverted: bool) -> str:
    """Invert the signal of audio recordings from WAV files.

    The option Invert WAV signal of the cassette menus, for a recording
    with reversed polarity (up to version 2.0.9 shown as the rear DIP
    switch "CMT Polarity"; it is not a switch of the computer). It inverts
    the signal of blocks imported from a WAV file (``type`` 0 in
    ``emulator://periph/cmt/tape``); other blocks and the recording are
    not affected. Reflected as ``polarity_inverted`` in
    ``emulator://periph/cmt``. Sensitive: changes emulator state (MCP
    action).

    Args:
        inverted: True = inverted polarity, False = normal.

    Returns:
        JSON ``{"ok": true, "property": "polarity", "value": 0|1}`` or
        ``{"error": "..."}`` on failure.
    """
    resp = await _send_request(
        "cmt_set_property",
        {"property": "polarity", "value": 1 if inverted else 0})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_polarity failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_set_cpu_boost(enabled: bool) -> str:
    """Enable or disable CPU boost during tape transport.

    When enabled, the emulator runs at maximum speed while the tape is
    playing/recording, so long loads finish quickly. When disabled, the
    tape runs at real time. Reflected as ``cpu_boost`` in
    ``emulator://periph/cmt``. Sensitive: changes emulator state
    (MCP action).

    Args:
        enabled: True = boost during transport, False = real time.

    Returns:
        JSON ``{"ok": true, "property": "cpu_boost", "value": 0|1}`` or
        ``{"error": "..."}`` on failure.
    """
    resp = await _send_request(
        "cmt_set_property",
        {"property": "cpu_boost", "value": 1 if enabled else 0})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_cpu_boost failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_set_mzfsize_check(enabled: bool) -> str:
    """Enable or disable the MZF size check when a tape file is opened.

    When enabled, opening a ``.mzf`` / ``.m12`` file that is longer than
    its header says (header file size + 128 bytes) writes the line "MZF
    file size check: ..." to the emulator output and offers to fix the
    file in a dialog of the emulator window; the file is opened either way
    and nothing is refused. The same check runs when the cmthack loads an
    MZF file chosen in its file dialog; other tape files are not checked.
    Reflected as
    ``mzfsize_check`` in ``emulator://periph/cmt``. Sensitive: changes
    emulator state (MCP action).

    Args:
        enabled: True = check the size on open, False = skip it.

    Returns:
        JSON ``{"ok": true, "property": "mzfsize_check", "value": 0|1}``
        or ``{"error": "..."}`` on failure.
    """
    resp = await _send_request(
        "cmt_set_property",
        {"property": "mzfsize_check", "value": 1 if enabled else 0})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_set_mzfsize_check failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_open(path: str, play_immediately: bool = False) -> str:
    """Open a CMT tape file into the REAL tape drive (by extension).

    Accepted extensions: .tmz, .tzx, .mzf, .m12, .mzt, .tap, .wav, .wave.
    Every file becomes a tape with a block list (a single MZF or WAV is a
    tape with one block), see ``emulator://periph/cmt/tape``. TMZ / TZX
    loops, jumps and calls are followed; Pause 0 and the stop-the-tape
    block pause the deck. Unlike the generic
    ``emu_media_insert(slot="cmt")``, this can immediately start playback
    via ``play_immediately`` (= one round trip instead of open + play).

    This loads the real tape image. With the cmthack on, a ROM load reads
    the MZF of the current tape block instantly instead of playing the
    signal (see ``emu_cmt_hack_set``). Sensitive: changes emulator state
    (MCP action).

    Args:
        path: tape file path. The extension selects the backend.
        play_immediately: if True, start playback right after opening.

    Returns:
        JSON ``{"ok": true, "path": str, "playing": bool, "state": str,
        "paused": bool}`` on success or ``{"error": "..."}`` on failure
        (unknown extension / open error). The new file is read and
        checked first: a failed open leaves the inserted tape, its unsaved
        changes and a running recording untouched. ``playing``, ``state``
        (``"stop"`` / ``"play"`` / ``"record"``) and ``paused`` report the
        actual transport state after the operation (same meaning as in
        ``emulator://periph/cmt``); ``playing`` is true only for PLAY
        without pause. ``warning`` is present when the import of the file
        reported a problem (for example blocks the player cannot play;
        also written to the log), when ``play_immediately`` was
        requested but the tape is not playing afterwards, when
        ``play_immediately`` started the tape with the cmthack on (the
        text of ``emu_cmt_play``), and ("Unsaved tape changes were discarded")
        when the previously inserted tape had unsaved changes or a
        recording was running - the open is done anyway (several warnings
        are separated by "; ").
    """
    if not path:
        return json.dumps({"error": "Missing required field: path"})
    resp = await _send_request(
        "cmt_open", {"path": path,
                     "play_immediately": bool(play_immediately)})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_open failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_save(path: str | None = None) -> str:
    """Save the inserted tape to a file.

    The extension selects the format: ``.tmz`` / ``.tzx`` = the whole tape
    (a tape with MZ blocks saved as ``.tzx`` stays in TMZ format, with a
    warning), ``.mzt`` = the MZF files of all blocks (every block must hold
    an MZF; speeds of blocks with their own speed are stored as UniCMT
    CMTSPEED headers), ``.mzf`` / ``.m12`` = a tape with a single MZF block.
    The file is replaced atomically; on any error the old file stays
    intact. After success the tape belongs to ``path`` and ``modified`` in
    ``emulator://periph/cmt/tape`` is false. Refused while an input replay
    is recorded or played (it is not part of the replay). Sensitive: writes
    a file (MCP action).

    Args:
        path: output file; omitted = the current file of the tape (an
            unnamed new tape needs a path).

    Returns:
        JSON ``{"ok": true, "path": str, "message": str}`` with
        ``warning`` when something could not be stored (e.g. "Speed of
        block N cannot be stored in MZT"), or ``{"error": "..."}`` (e.g.
        "Tape has no file name", "Tape contains blocks that cannot be
        stored as MZT").
    """
    data = {"path": path} if path else {}
    resp = await _send_request("cmt_save", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_save failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_export_block(block: NumInt | None = None, path: str = "",
                               block_id: NumInt | None = None) -> str:
    """Export one block of the inserted tape to a file.

    ``.mzf`` / ``.m12`` = the MZF file the block carries (error for a block
    without an MZF, e.g. a raw recording), ``.wav`` = the block signal as a
    44.1 kHz WAV (as it would play now). The tape, its position and
    ``modified`` do not change. The file is replaced atomically. Sensitive:
    writes a file (MCP action).

    Args:
        block: 0-based block index (see ``emulator://periph/cmt/tape``).
        path: output file (required).
        block_id: the same as ``block`` under the name the other tape tools
            use; pass one of them, not both.

    Returns:
        JSON ``{"ok": true, "block": int, "block_id": int, "path": str,
        "message": str}`` (``block`` and ``block_id`` hold the same number)
        or ``{"error": "..."}``.
    """
    if not path:
        return json.dumps({"error": "Missing required field: path"})
    if block is not None and block_id is not None:
        return json.dumps({"error": "Pass either block or block_id, not both"})
    if block is None and block_id is None:
        return json.dumps({"error": "Missing required fields: block (or block_id), path"})
    if isinstance(block, bool) or isinstance(block_id, bool):
        return json.dumps({"error": "block and block_id must be integers"})
    data = {"path": path}
    if block_id is not None:
        data["block_id"] = int(block_id)
    else:
        data["block"] = int(block)
    resp = await _send_request("cmt_export_block", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_export_block failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_new_tape() -> str:
    """Insert a new empty tape (no file name, no blocks).

    The inserted tape is ejected first; a running recording is discarded.
    Record into the new tape with ``emu_cmt_record`` and save it with
    ``emu_cmt_save(path)``. An input replay records it like an eject.
    Sensitive: changes emulator state (MCP action).

    Returns:
        JSON ``{"ok": true}``; ``warning`` ("Unsaved tape changes were
        discarded") when the previous tape had unsaved changes or a
        recording was running.
    """
    resp = await _send_request("cmt_new_tape", {})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cmt_new_tape failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_delete_blocks(block_ids: list[NumInt]) -> str:
    """Delete blocks from the inserted tape (in memory; the file changes only on save).

    Only with the deck stopped (error "tape is not stopped" otherwise), not
    while recording and not while an input replay is recorded or played
    (the replay cannot repeat tape edits). All block numbers refer to the
    tape before the deletion; the order does not matter, a number may not
    repeat. On any error nothing is deleted. Block numbers of the following
    blocks shift; the deck stands at the block that took the place of the
    deleted current block (or the last block). The tape becomes
    ``modified``; ``unsaved`` of the other blocks does not change. Deleting
    loop, group or call control blocks is allowed (the player copes with an
    unbalanced structure). Sensitive: changes emulator state (MCP action).

    Args:
        block_ids: 0-based block numbers (see ``emulator://periph/cmt/tape``).

    Returns:
        JSON ``{"ok": true, "deleted": int, "count": int, "current_block":
        int}`` (``count`` = blocks left, ``current_block`` -1 = none) with
        ``warning`` when the deletion changes the CPU clock other file
        blocks play with (a deleted MZ Machine Info block 0x43: "The tape
        clock setting now applies to different blocks; check their
        speed."), or ``{"error": "..."}`` (e.g. "tape is not stopped",
        "Block 7 does not exist").
    """
    try:
        ids = [int(b) for b in block_ids]
    except (TypeError, ValueError):
        return json.dumps({"error": f"Invalid block_ids: {block_ids!r}"})
    resp = await _send_request("cmt_tape_delete_blocks", {"block_ids": ids})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_delete_blocks failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_move_block(block_id: NumInt, to: NumInt) -> str:
    """Move one block of the inserted tape to another position.

    ``to`` is the position of the block after the move (0 = first,
    count - 1 = last). Same conditions as ``emu_cmt_tape_delete_blocks``
    (deck stopped, no recording, no input replay). A block with a zero
    pause (emulator profile MZ800EMU-CMT) that gets a block behind it
    receives a 1000 ms pause. The deck follows the block it stood at;
    the tape becomes ``modified``, ``unsaved`` flags move with the blocks.
    Moving a block to its own place changes nothing. Sensitive: changes
    emulator state (MCP action).

    Args:
        block_id: 0-based number of the block to move.
        to: 0-based position of the block after the move.

    Returns:
        JSON ``{"ok": true, "block_id": int, "to": int, "count": int,
        "current_block": int}`` with ``warning`` when the move changes the
        CPU clock a file block plays with (a block moved across an MZ
        Machine Info block 0x43, or that block moved: "The tape clock
        setting now applies to different blocks; check their speed."), or
        ``{"error": "..."}``.
    """
    resp = await _send_request("cmt_tape_move_block",
                               {"block_id": int(block_id), "to": int(to)})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_move_block failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_import(path: str, at: NumInt | None = None) -> str:
    """Insert all blocks of a tape file into the inserted tape.

    The file (.mzf, .m12, .mzt, .tap, .wav, .tmz, .tzx) is converted like
    ``emu_cmt_open`` does and its blocks are inserted before block ``at``
    (omitted, None or -1 = at the end). Without a tape (deck stopped) a new
    tape is created (``new_tape`` true) when ``at`` is omitted, None or -1;
    a position 0 or higher with no tape is the error "no tape in the deck". Same conditions as
    ``emu_cmt_tape_delete_blocks``. Imported blocks are ``unsaved``, the
    tape becomes ``modified``; the deck follows the block it stood at (into
    an empty tape it stands at the first block). An unreadable or empty
    file is an error and the tape does not change. A large WAV is
    converted synchronously (the emulation waits). Sensitive: changes
    emulator state (MCP action).

    Args:
        path: file to import.
        at: 0-based position of the first imported block (0 .. count);
            omitted, None or -1 = after the last block.

    Returns:
        JSON ``{"ok": true, "path": str, "at": int, "imported": int,
        "count": int, "current_block": int, "new_tape": bool}`` with
        ``warning`` for import warnings (e.g. blocks the player cannot
        play), or ``{"error": "..."}`` (e.g. "Can't import <path>: ...").
    """
    if not path:
        return json.dumps({"error": "Missing required field: path"})
    data = {"path": path}
    if at is not None:
        data["at"] = int(at)
    resp = await _send_request("cmt_tape_import", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_import failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_export_tape(path: str) -> str:
    """Export the whole inserted tape to a WAV file as the player plays it.

    44.1 kHz, 8 bit mono: all blocks with their pauses, loops, jumps and
    calls; blocks with their own speed at that speed. Blocks the player
    cannot play are skipped with a warning; a tape longer than 4 hours is
    an error. The tape, its position and ``modified`` do not change; works
    in any transport state and during an input replay (it only writes a
    file). A recording in progress is not part of the export (it is added
    to the tape only when the recording stops); stop it first. The file is
    replaced atomically. Sensitive: writes a file (MCP
    action).

    Args:
        path: output file with the ``.wav`` extension.

    Returns:
        JSON ``{"ok": true, "path": str, "message": str}`` (``message``
        e.g. "Tape exported: <path>, 12.3 s") with ``warning`` when
        blocks were skipped, or ``{"error": "..."}`` (e.g. "The tape is
        empty").
    """
    if not path:
        return json.dumps({"error": "Missing required field: path"})
    resp = await _send_request("cmt_export_tape", {"path": path})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_export_tape failed")})
    return json.dumps(_data_or_error(resp))


# Čekání na emu_cmt_tape_analyze: emulátor odpoví nejpozději po
# MCP_DISPATCH_DBGAPI_TIMEOUT_MS + MCP_DISPATCH_DBGAPI_STALL_LONG_MS (10 s + 600 s,
# dispatch.c) "Emulator busy"; wrapper čeká déle, aby dostal odpověď emulátoru
# a ne vlastní vypršení čekání. Samotná analýza mez nemá.
_CMT_ANALYZE_TIMEOUT_S: float = SEND_TIMEOUT_S + 610.0


@mcp.tool()
async def emu_cmt_tape_analyze(block_id: NumInt, tolerance: float = 0.20,
                               repair_header: bool = False,
                               repair_body: bool = False,
                               repair_bsd: bool = False,
                               apply: str = "none") -> str:
    """Find files in a raw signal block of the tape and optionally add them as file blocks.

    A raw block (TZX 0x18, ``type`` 0 or 4 named "Raw recording" / "WAV
    recording" in ``emulator://periph/cmt/tape``: an imported or opened
    WAV, or a recording the emulator could not decode) is analyzed for
    tape files. Every file found is a row; parts of the signal without a
    file (64 pulses or more) are ``unknown`` rows. The analysis runs
    synchronously in the emulator: the emulation waits, the emulator window
    keeps drawing. There is no time limit for the analysis itself; when it
    takes longer than about 610 s the emulator answers "Emulator busy" (the
    result is then unknown - read ``emulator://periph/cmt/tape`` again
    before repeating ``apply``); this tool waits up to 640 s.

    A file with a correct header and body checksum can be added
    (``result`` "addable"), or one repaired by an enabled repair option
    ("addable_repaired"), when its ``format`` is "NORMAL" (the standard
    Sharp format), "CPM-CMT", "TURBO", "FASTIPL", "CPM-TAPE" or "BSD".
    ``profile`` names the writer profile that builds the block
    ("MZ800EMU-CMT", "TC-1.21", "IC-10.2-TURBO", "IC-10.2-FASTIPL",
    "PEZIK-2.0A", "IC-10.2-CPM", "BASIC-1Z016", or "MZ Turbo Data" for a
    TURBO / FASTIPL file of an unknown writer); a block of a format other
    than NORMAL carries the same file, but its signal is generated again
    by the profile (the timing of the recording is not kept). A file with
    a checksum error stays raw ("stays_raw"); MZ-80B, SINCLAIR, FSK, SLOW,
    DIRECT and ZX Spectrum files, and a file the profile refuses, cannot
    be added ("cannot_add", ``profile`` ""); ``reason`` says why (or that
    a repair was used; "" for "addable").

    ``apply``: "none" only analyzes (the tape does not change; allowed in
    any transport state and during an input replay); "add" inserts every
    addable file as a new block right after the raw block (the raw block
    stays); "replace" replaces the raw block by the file blocks and keeps
    every part of the signal that is not added in raw blocks, in the
    original order (unknown parts shorter than 64 pulses next to a file are
    dropped, as when recording). "add" and "replace" need the deck stopped
    ("tape is not stopped" otherwise) and are refused while an input
    replay is recorded or played. New blocks are ``unsaved`` and the tape
    becomes ``modified``; block numbers after the raw block shift. NORMAL
    file blocks use the emulator profile MZ800EMU-CMT at the default tape
    speed (as a recording would).

    Args:
        block_id: 0-based number of the raw block.
        tolerance: leader detection tolerance, 0.02 .. 0.35 (default 0.20);
            a value outside the range is an error.
        repair_header: keep a file with a valid header but no body (body
            filled with 00h).
        repair_body: keep an incomplete body (rest filled with 00h) and
            merge two damaged copies.
        repair_bsd: keep incomplete BSD files (BSD cannot be added as a
            block; it only changes what the analysis finds).
        apply: "none", "add" or "replace".

    Returns:
        JSON ``{"ok": true, "block_id": int, "apply": str, "sample_rate":
        int, "pulse_count": int, "length_s": float, "rows": [{"row": int,
        "kind": "file" | "unknown", "name": str, "type": int | null,
        "format": str, "start_s": float, "length_s": float, "size": int,
        "header": "ok" | "checksum_error" | "not_available", "body": ...,
        "result": "addable" | "addable_repaired" | "stays_raw" |
        "cannot_add", "reason": str, "recovery": str, "profile": str}],
        "applied": int,
        "first_added": int | null, "count": int, "current_block": int}``
        (``analysis_error`` when the analysis found no signal, ``applied``
        = file blocks added, ``first_added`` = number of the first of them;
        ``warning`` after "add" or "replace" when an MZ Machine Info block
        0x43 with another CPU clock lies before the raw block, so the new
        file blocks play with that clock: "The tape clock setting now
        applies to different blocks; check their speed.") or ``{"error":
        "..."}`` (e.g. "Block 0 is not a raw signal block (CSW recording)").
    """
    if apply not in ("none", "add", "replace"):
        return json.dumps(
            {"error": f"Invalid apply: {apply!r} (use none, add or replace)"})
    for name, flag in (("repair_header", repair_header),
                       ("repair_body", repair_body),
                       ("repair_bsd", repair_bsd)):
        if not isinstance(flag, bool):
            return json.dumps({"error": f"{name} must be a boolean"})
    if isinstance(tolerance, bool):
        return json.dumps({"error": "tolerance must be a number"})
    try:
        tol = float(tolerance)
        bid = int(block_id)
    except (TypeError, ValueError):
        return json.dumps({"error": "Invalid block_id or tolerance"})
    resp = await _send_request("cmt_tape_analyze", {
        "block_id": bid, "tolerance": tol,
        "repair_header": repair_header, "repair_body": repair_body,
        "repair_bsd": repair_bsd, "apply": apply},
        timeout_s=_CMT_ANALYZE_TIMEOUT_S)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_analyze failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_info(set: dict | None = None) -> str:
    """Read or change the tape information (TZX Archive Info and the target machine).

    Without ``set`` the information is only read (any state, also during
    an input replay). With ``set`` the given fields are written in one
    step (read, merge, write; fields not given keep their value):
    ``title``, ``publisher``, ``author``, ``year``, ``language``,
    ``type``, ``price``, ``protection``, ``origin``, ``comment`` (strings;
    "" removes the entry; at most 255 characters; ISO 8859-1 - other
    characters are replaced with "?" and reported in ``warning``; a new
    line in ``comment`` is allowed) and ``machine`` ("generic", "mz700",
    "mz800", "mz1500", "mz80b" or null to remove the Machine Info block).
    The Archive Info block is the first block of the tape and Machine Info
    follows it; they are inserted when missing and removed when empty
    (entries the emulator does not know are kept). Writing needs the deck
    stopped, no recording and no input replay; a write that changes
    nothing leaves the tape untouched (``changed`` false). A tape opened
    from .mzf / .m12 / .mzt (``storable`` false) can be saved with the
    information only as .tmz or .tzx. A real change renumbers the
    following blocks when blocks are inserted or removed and marks the
    tape ``modified``.

    Args:
        set: fields to write, e.g. ``{"title": "Game", "machine": "mz800"}``.

    Returns:
        JSON ``{"ok": true, "title": str, ..., "comment": str, "machine":
        str | null, "machine_code": int, "storable": bool,
        "other_entries": int, "other_archive_blocks": int,
        "other_archive_block": int | null}``; with ``set`` also
        ``changed`` and ``warning`` (when characters were replaced or the
        CPU clock of some blocks changed), or ``{"error": "..."}``.
    """
    data = {}
    if set is not None:
        if not isinstance(set, dict):
            return json.dumps({"error": "set must be an object"})
        data["set"] = set
    resp = await _send_request("cmt_tape_info", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_info failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_check() -> str:
    """Check the structure of the inserted tape (read only).

    Reports problems that can make playback or loading fail: unbalanced
    loops and groups, jumps and calls outside the tape, call sequences
    without a return block, unknown block IDs, MZ file blocks that cannot
    be parsed, a file header without the 0Dh name terminator, an unknown
    file type, a body length different from the header size, and (as
    information) TMZ profiles the emulator does not know. The body
    checksum is not checked. At most 500 findings are listed.

    Returns:
        JSON ``{"ok": true, "blocks_checked": int, "count": int,
        "findings": [{"block_id": int, "severity": "warning" | "info",
        "text": str}]}`` (``block_id`` -1 = note about the limit) or
        ``{"error": "No tape inserted"}``.
    """
    resp = await _send_request("cmt_tape_check", {})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_check failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_convert_block(block_id: NumInt, profile: str,
                                     speed: str | int | None = None) -> str:
    """Rebuild a TMZ file block with another writer profile.

    The MZ file of block ``block_id`` (TMZ 0x46 with ``convertible`` true
    in ``emulator://periph/cmt/tape``) is rebuilt with ``profile`` (an
    ``id`` from ``profiles`` there); the file bytes stay the same, the
    signal changes. Settings of the old profile that the new one accepts
    are carried over (pause, machine, speed, ...); those that are not are
    listed in ``warning``. ``speed`` - a ratio key ("2:1", "3:1", ...) or
    the integer 1..9 as for ``emu_cmt_set_speed`` (no custom pulses; the
    emulator command itself takes only the integer) - only for profiles
    with ``accepts_speed``. The emulator answers within about 20 s.
    Converting to the block's own profile without a speed changes nothing
    (``changed`` false). After converting to a
    profile other than MZ800EMU-CMT the block speed cannot be set with
    ``emu_cmt_tape_set_block_speed``; convert back to change it. Needs the
    deck stopped, no recording and no input replay; the block becomes
    ``unsaved`` and the tape ``modified``.

    Args:
        block_id: 0-based block number.
        profile: writer profile ID, e.g. "ROM-800-NOMINAL", "TC-1.21",
            "MZ800EMU-CMT".
        speed: optional speed: ratio key ("2:1") or integer 1..9 (2).

    Returns:
        JSON ``{"ok": true, "block_id": int, "profile": str, "changed":
        bool, "count": int, "current_block": int}`` with ``warning`` when
        settings were not carried over, or ``{"error": "..."}`` (e.g.
        "Unknown profile: X", "Profile X does not accept a speed").
    """
    if not profile:
        return json.dumps({"error": "Missing required field: profile"})
    data = {"block_id": int(block_id), "profile": profile}
    if speed is not None and speed != "":
        value = _cmt_convert_speed_value(speed)
        if value == 0:
            return json.dumps(
                {"error": f"Invalid CMT speed: {speed!r} (use a ratio key or 1..9)"})
        data["speed"] = value
    resp = await _send_request("cmt_tape_convert_block", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_convert_block failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_seek(block_id: NumInt,
                            position_ms: Optional[NumInt] = None) -> str:
    """Seek the REAL tape to a specific block.

    Positions the tape at block ``block_id`` (0-based). Works for every
    tape, including a single .mzf or .wav (a tape with one block). A
    CONTROL block (``type`` 5) or a block the player cannot play cannot
    be opened. The transport state is not changed; while playing or
    paused the block plays from its start. Requires a loaded
    tape. The list of blocks is in ``emulator://periph/cmt/tape``. With
    the cmthack on, the next ROM load reads the MZF of this block.
    Sensitive: changes emulator state (MCP action).

    ``position_ms`` also winds the tape inside the block (like the
    rewind and fast forward keys of a real deck): the block then
    continues from that time instead of its start. It needs a standing
    tape - the deck in STOP (the position holds for the next PLAY) or in
    PLAY with the motor off (``paused`` true); on a moving tape the whole
    call is refused and the block does not change. A position past the
    end of the block means its end. The position is
    ``block_position_s`` in ``emulator://periph/cmt/tape``.

    Args:
        block_id: 0-based block index to seek to.
        position_ms: optional position inside the block in milliseconds
            from its start (0 to 2147483647).

    Returns:
        JSON ``{"ok": true, "block_id": int}`` (with ``position_ms``
        also ``"position_ms": int``) on success or
        ``{"error": "..."}`` on failure (no tape, block out of range, a
        block that cannot be opened, or ``position_ms`` on a moving
        tape).
    """
    data = {"block_id": int(block_id)}
    if position_ms is not None:
        data["position_ms"] = int(position_ms)
    resp = await _send_request("cmt_tape_seek", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_seek failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cmt_tape_set_block_speed(block_id: NumInt, speed=None,
                                       pulses_us=None) -> str:
    """Set the playback speed of a single tape block (cmt speed only).

    Per-block speed override. Only blocks imported from MZF, MZT and TAP
    files and TMZ 0x46 blocks of the emulator's own profile MZ800EMU-CMT
    can change speed (other TMZ / TZX blocks and WAV play as recorded,
    ``block_speed`` "none"); TAP blocks accept ratios only. Custom pulse
    lengths are stored in whole microseconds. Only the cmt
    speed is adjustable per block (no other per-block parameters): pass
    either ``speed`` (the same ratio string keys or int 1..9 as
    ``emu_cmt_set_speed``) or ``pulses_us`` (custom pulse lengths in
    microseconds, [long_high, long_low, short_high, short_low], the order
    of the UniCMT CMTSPEED header; MZ blocks only). Requires a loaded
    tape. The speed applies from the next opening of the block (advancing
    to it during playback, ``emu_cmt_tape_seek``); the currently open
    block is not changed. A real change of the speed marks the tape
    ``modified``; saving the tape (.tmz, .tzx, .mzt) writes the block at
    its new speed. Sensitive: changes emulator state (MCP action).

    Args:
        block_id: 0-based block index.
        speed: ratio string ("2:1") or int (2); omit when using pulses_us.
        pulses_us: list of 4 numbers (microseconds); omit when using speed.

    Returns:
        JSON ``{"ok": true, "block_id": int, "speed": int}`` (with
        ``"speed": 10`` and ``"pulses_us"`` for custom pulses) on success
        or ``{"error": "..."}`` on failure (no tape / bad speed).
    """
    if pulses_us is not None:
        if speed not in (None, "", "custom", _CMT_SPEED_CUSTOM):
            return json.dumps(
                {"error": "Pass either speed or pulses_us, not both"})
        pulses = _cmt_resolve_pulses(pulses_us)
        if pulses is None:
            return json.dumps(
                {"error": f"Invalid pulses_us: {pulses_us!r} (use 4 "
                          f"numbers in microseconds, each in (0, 65535])"})
        resp = await _send_request(
            "cmt_tape_block_speed",
            {"block_id": int(block_id), "pulses_us": pulses})
        if not resp.get("success", False):
            return json.dumps(
                {"error": resp.get("error", "cmt_tape_set_block_speed failed")})
        return json.dumps(_data_or_error(resp))
    value = _cmt_resolve_speed(speed, allow_custom=False)
    if value == 0:
        return json.dumps(
            {"error": f"Invalid CMT speed: {speed!r} "
                      f"(use a ratio key, 1..9 or pulses_us)"})
    resp = await _send_request(
        "cmt_tape_block_speed",
        {"block_id": int(block_id), "speed": value})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "cmt_tape_set_block_speed failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_symbol_lookup(query: str) -> str:
    """Look up a single symbol by name or by hex address (read-only).

    The query is auto-detected:

    * hex string ("0x4242", "4242h", "$4242") -> address lookup.
    * any other non-empty string -> name lookup (case-sensitive).

    Returns the highest-priority symbol matching the criterion (LBL
    beats MAP beats NOI beats SYM in the symbol database).

    Args:
        query: symbol name or hex address.

    Returns:
        JSON ``{"found": true, "addr": <int>, "name": <str>,
        "comment": <str>, "source": <int>}`` if a match exists, or
        ``{"found": false}`` otherwise. ``source`` is the symbol kind
        enum: 0=SJASMPLUS, 1=NOI, 2=MAP, 3=LBL (= user-added).
    """
    if not isinstance(query, str) or query == "":
        return json.dumps({"error": "query must be a non-empty string"})
    resp = await _send_request("symbol_lookup", {"query": query})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "symbol_lookup failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_symbol_list(prefix: str = "", limit: NumInt = 100) -> str:
    """List symbols matching an optional name prefix.

    Useful for AI introspection of the symbol database, e.g. to browse
    all "ROM_*" routines or all "DATA_*" labels.

    Args:
        prefix: optional name prefix filter (e.g. ``"ROM_"`` matches
            "ROM_CHR_OUT", "ROM_GET_KEY", ...). Empty string means
            "no filter" (= all symbols).
        limit: maximum number of entries returned (1..1000, default 100).

    Returns:
        JSON ``{"count": <int>, "items": [{"addr": <int>, "name": <str>,
        "comment": <str>, "source": <int>}, ...]}`` on success or
        ``{"error": "..."}`` on invalid ``limit``.
    """
    if not isinstance(limit, int) or limit < 1 or limit > 1000:
        return json.dumps({"error": "limit must be 1..1000"})
    resp = await _send_request(
        "symbol_list", {"prefix": prefix, "limit": limit})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "symbol_list failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.3 - step out + run_until_* Tools (4 nové) ==================
# Pokročilé krokování pro AI ladění - step_out přes callstack frame
# pop, run_until_raster pro mid-frame efekty, run_until_tstate pro
# přesné cycle targeting, run_until_event jako základ event-driven
# debug workflow. Polling implementace - V1.A.4 přinese event
# subscribe a notifications.


@mcp.tool()
async def emu_step_out(max_cycles: NumInt = 10_000_000,
                       deadline_frames: NumInt | None = None,
                       deadline_ms: NumInt | None = None,
                       deadline_ticks: NumInt | None = None) -> str:
    """Run until RET from current Z80 subroutine (callstack frame pop).

    Uses shadow callstack tracking to look up the return address of the
    top frame, then sets a temporary breakpoint and runs until PC reaches
    it (the stop emits the event ``paused`` with ``reason: "run_to"``).
    Useful for the "step out of this function" debug workflow.

    Requires callstack tracking to be active (toggle via the Callstack
    debugger window or the --callstack CLI flag). Requires emulator
    to be paused before invocation.

    Wait for the stop with ``emu_wait_stop(run_seq)``. When the function
    may never return, give a deadline in emulated time (at most one of
    ``deadline_frames``, ``deadline_ms``, ``deadline_ticks``, see
    ``emu_resume``); the run then stops with the reason ``"deadline"``.

    Args:
        max_cycles: informative value (default 10M), echoed back, never
            enforced.
        deadline_frames: stop after N frame boundaries.
        deadline_ms: stop after N ms of emulated time.
        deadline_ticks: stop after N GDG clock ticks.

    Returns:
        JSON ``{"return_addr": <int>, "max_cycles": <int>, "running":
        true, "run_seq": <int>}`` (plus ``deadline_ticks``) on success, or
        ``{"error": "..."}`` if callstack tracking is inactive, the stack
        is empty, or the emulator is already running.
    """
    if not isinstance(max_cycles, int) or max_cycles < 1:
        return json.dumps({"error": "max_cycles must be >= 1"})
    deadline, err = _deadline_arg(deadline_frames, deadline_ms, deadline_ticks)
    if err:
        return json.dumps({"error": err})
    args: dict[str, Any] = {"max_cycles": max_cycles}
    if deadline is not None:
        args["deadline"] = deadline
    resp = await _send_request("step_out", args)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "step_out failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run_until_raster(line: NumInt, col: NumInt = -1,
                                max_cycles: NumInt = 10_000_000) -> str:
    """Run until GDG raster reaches the given scanline (and optional column).

    Useful for debugging mid-frame raster effects (palette swaps, scroll
    register writes, BCOL changes) timed against the video beam position.

    Implementation is a polling loop: the server alternates ``step_into``
    with a raster snapshot until the target line/column is reached or
    ``max_cycles`` worth of T-states have been consumed. Precision is
    bounded by Z80 instruction length (~4-23 T-states ~ ~10 GDG ticks).

    Args:
        line: target scanline (0..511; PAL frames have 312 lines, NTSC
            has 262 - values outside the active frame may never be
            reached).
        col: target raster column on the target line (-1 = any column).
        max_cycles: safety cap on T-states spent polling (default 10M).

    The loop runs in the emulator's request thread and cannot be
    cancelled; it ends after at most 20 s of wall-clock time
    (``time_limited: true``) so that the call answers before the 30 s
    transport limit. The emulator then stays paused where the loop got.

    Returns:
        JSON ``{"scanline": <int>, "column_pixel": <int>, "frame_number":
        <int>, "total_cycles": <int>, "delta_cycles": <int>, "reached":
        <bool>, "time_limited": <bool>}``. ``reached=false`` means the
        loop stopped at the safety cap or at the time limit.
    """
    if not isinstance(line, int) or line < 0 or line > 511:
        return json.dumps({"error": "line must be 0..511"})
    if not isinstance(col, int) or col < -1 or col > 2047:
        return json.dumps({"error": "col must be -1..2047"})
    if not isinstance(max_cycles, int) or max_cycles < 1:
        return json.dumps({"error": "max_cycles must be >= 1"})
    resp = await _send_request(
        "run_until_raster",
        {"line": line, "col": col, "max_cycles": max_cycles})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "run_until_raster failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run_until_tstate(target_total_cycles: NumInt | None = None,
                                max_cycles: NumInt = 10_000_000,
                                target_ticks: NumInt | None = None) -> str:
    """Run until the emulated time reaches a target.

    Two ways to give the target (exactly one of them):

    - ``target_ticks`` (recommended): absolute emulated time in GDG ticks
      (64-bit, the ``t`` column of ``emu_trace_read``, ``Cycle`` in
      breakpoint conditions, ``stop_ticks`` of stop records, ``time.ticks``
      from ``emu_state_observe``). It
      never wraps and a machine reset does not clear it. The emulator
      stops itself at the start of the first instruction whose time is
      >= the target (an interrupt acknowledge in between belongs to the
      instruction before, so the state is the one after acknowledging).
      The emulator must be paused. A user breakpoint can stop the run
      earlier (``stopped_by``). A target in the past or now returns at
      once with ``reached: true`` and the current time.
    - ``target_total_cycles``: absolute Z80 T-state counter
      (``total_cycles`` in the raster snapshot), uint32 counted since the
      CPU reset; it wraps every ~20 minutes at 3.5 MHz and is not the GDG
      time divided by the CPU divider. Must be greater than the current
      counter. The server steps instruction by instruction.

    Args:
        target_total_cycles: absolute Z80 T-state target (must be greater
            than the current ``total_cycles``).
        max_cycles: safety cap on delta T-states from the start of the
            polling loop (default 10M); only with ``target_total_cycles``.
        target_ticks: absolute GDG tick target (see above).

    Both ways end after at most 20 s of wall-clock time
    (``time_limited: true``; with ``target_ticks`` the emulator is paused
    then).

    Returns:
        With ``target_total_cycles``: JSON ``{"total_cycles": <int>,
        "target": <int>, "delta_cycles": <int>, "reached": <bool>,
        "time_limited": <bool>}``.
        With ``target_ticks``: JSON ``{"ticks": <int>, "target_ticks":
        <int>, "delta_ticks": <int>, "exact": <bool>, "reached": <bool>,
        "stopped_by": <str>, "time_limited": <bool>, "run_seq": <int>}``;
        ``exact`` = an instruction started exactly at the target.
    """
    if (target_total_cycles is None) == (target_ticks is None):
        return json.dumps(
            {"error": "give exactly one of target_total_cycles and target_ticks"})
    if target_ticks is not None:
        if not isinstance(target_ticks, int) or target_ticks < 0:
            return json.dumps({"error": "target_ticks must be a non-negative int"})
        resp = await _send_request("run_until_tstate", {"target_ticks": target_ticks})
        if not resp.get("success", False):
            return json.dumps(
                {"error": resp.get("error", "run_until_tstate failed")})
        return json.dumps(_data_or_error(resp))
    if not isinstance(target_total_cycles, int) or target_total_cycles < 0:
        return json.dumps(
            {"error": "target_total_cycles must be a non-negative int"})
    if not isinstance(max_cycles, int) or max_cycles < 1:
        return json.dumps({"error": "max_cycles must be >= 1"})
    resp = await _send_request(
        "run_until_tstate",
        {"target_total_cycles": target_total_cycles,
         "max_cycles": max_cycles})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "run_until_tstate failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run_until_event(kind: str,
                               params: dict = None,
                               max_cycles: NumInt = 10_000_000) -> str:
    """Run until a specific event occurs.

    Supported event kinds in V1.A.3:

    * ``"frame_done"``     - run N video frames forward. ``params`` may
      contain ``{"count": <int>}`` (default 1, range 1..10000).
    * ``"breakpoint_hit"`` - launch the emulator and wait until any
      breakpoint pauses it (or the safety cap fires). ``params`` may
      contain ``{"id": <int>}`` but in V1.A.3 the id is ignored - any
      pause satisfies the wait.
    * ``"io_write"``       - **not implemented in V1.A.3** (requires
      eventlog IO category hookup; planned for V1.A.4). Returns an
      error.

    Args:
        kind: event kind string (see above).
        params: kind-specific parameters (optional).
        max_cycles: safety cap on T-states (default 10M).

    The wait ends after at most 20 s of wall-clock time
    (``time_limited: true``; for ``breakpoint_hit`` the emulator is then
    paused). For long waits prefer ``emu_resume`` with a deadline and
    ``emu_wait_stop``.

    Returns:
        JSON ``{"kind": <str>, "reached": <bool>, "delta_cycles": <int>,
        "time_limited": <bool>, ...}`` plus kind-specific fields
        (``frames_done`` for ``frame_done``, ``paused`` for
        ``breakpoint_hit``).
    """
    if kind not in ("frame_done", "breakpoint_hit", "io_write"):
        return json.dumps(
            {"error": f"Unsupported event kind: {kind}"})
    if not isinstance(max_cycles, int) or max_cycles < 1:
        return json.dumps({"error": "max_cycles must be >= 1"})
    args = {"kind": kind,
            "params": params if params is not None else {},
            "max_cycles": max_cycles}
    resp = await _send_request("run_until_event", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "run_until_event failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.4 - EVENT subscribe + TRAP forwarding Tools ================
# Asynchronni interakce mezi AI klientem a emulatorem: misto pollovani
# get_state v cyklu (= drahe + pomale) klient subscribe na topics a
# pravidelne pollne event_poll. BP hit pripadne posle TRAP s trap_id;
# klient na nej odpovida emu_trap_respond (continue/step/abort).
#
# Topic catalog V1.A.4:
#   * breakpoint_hit   IMPLEMENTOVANO (BP hook v breakpoints.c)
#   * paused           IMPLEMENTOVANO (BP hook + CMD_PAUSE handler)
#   * step_done        deklarovan, emit body odlozen do V1.A.5+
#   * io_write         deklarovan, emit body odlozen do V1.A.5+


@mcp.tool()
async def emu_event_subscribe(topics: list[str]) -> str:
    """Subscribe to one or more emulator event topics.

    Supported topics in V1.A.4:

    * ``breakpoint_hit`` - any BP triggered with empty action (i.e. the
      BP would otherwise stop the emulator). Payload:
      ``{id, addr, type, hits, trap_id}``. The ``trap_id`` is used in
      ``emu_trap_respond``.
    * ``paused`` - exactly one event for every stop of the emulator
      (breakpoint, temporary breakpoint, step, ``emu_run`` frames,
      deadline, manual pause, exit). Payload: ``{reason, pc, run_seq,
      state_rev, step, start_ticks, stop_ticks, elapsed_ticks, frame,
      started_by, start_cmd, stopped_by}`` plus ``bp_id`` (breakpoint), ``exit_code`` /
      ``exit_reason`` / ``message`` (exit), ``bytes`` / ``detail``
      (``bp_action_saturation``). Same fields as the record of
      ``emu_wait_stop``.
    * ``resumed`` - the emulator left a pause into a run (not for a single
      step), also when the user resumed it in the GUI. Payload:
      ``{run_seq, state_rev, pc, started_by, start_cmd, start_ticks,
      deadline}``.
    * ``step_done`` - a single step finished. Payload: ``{pc, cycles,
      ticks, run_seq, state_rev}`` (``cycles`` is a 32-bit T-state counter
      that wraps after about 20 minutes of emulation, ``ticks`` are 64-bit
      GDG ticks since the emulator started).
    * ``state_changed`` - the machine state changed in pause by something
      other than an MCP client (GUI debugger windows, menus, device
      windows, replay requests), merged per pass of the pause loop.
      Payload: ``{state_rev, sources}`` (``debugger``, ``reset``,
      ``snapshot``, ``device``, ``replay``, ``input``, ``tape``). See
      ``emulator://docs/state_revision``.
    * ``io_write`` - declared topic, emit hook scheduled for V1.A.5+
      (requires Z80 OUT hot-path hook).
    * ``unicard.network_blocked`` - the network rules of the Unicard card
      refused a connection or a name lookup. The first refusal of a
      target comes at once, repeats at most once per second with the
      count. Payload: ``{op, ip, port, reason, profile, count}`` (``op``
      ``tcp`` / ``dns`` / ``policy``; ``ip`` "" and ``port`` 0 for a
      lookup; ``reason`` e.g. ``profile_port``, ``deny_rule``,
      ``rate_limit``, ``offline``; ``count`` refusals of the target since
      start). No transferred data and no looked up name.
    * ``ramdisk.backup_detached`` - a loaded snapshot set the MZ-1R18
      memory disk to another connection, type or size than the settings
      (``detached`` true: the backup file is not written until the user
      changes the MZ-1R18 settings), or a later snapshot returned to the
      settings (``detached`` false: the backup file was loaded again).
      Payload: ``{detached, connected, type, size_kb, settings_connected,
      settings_type, settings_size_kb}`` (``type`` 0 STD, 1 SRAM, 3 ROM).

    Events are queued per-connection (pipe = single connection in V1.A.4)
    and retrieved via ``emu_event_poll``. Queue limit is 100 events;
    overflow drops the oldest event and increments a dropped counter.

    Args:
        topics: list of topic names to subscribe to.

    Returns:
        JSON with ``subscribed`` (echo of topic list), ``topics_count``,
        and ``ok`` boolean.
    """
    if not isinstance(topics, list) or not topics:
        return json.dumps({"error": "topics must be a non-empty list"})
    for t in topics:
        if not isinstance(t, str) or not t:
            return json.dumps({"error": "each topic must be a non-empty string"})
    resp = await _send_request("event_subscribe", {"topics": topics})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "event_subscribe failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_event_unsubscribe(topics: list[str] = None) -> str:
    """Unsubscribe from event topics. Empty list or None = unsubscribe all.

    Pending events already in the queue are NOT discarded - they can
    still be retrieved via ``emu_event_poll`` until they expire from
    the queue.

    Args:
        topics: list of topic names to remove, or empty/None for all.

    Returns:
        JSON with ``unsubscribed_all`` flag, ``topics_count``, and
        ``ok`` boolean.
    """
    args = {"topics": topics if topics is not None else []}
    resp = await _send_request("event_unsubscribe", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "event_unsubscribe failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_event_poll(timeout_ms: NumInt = 0,
                          max_events: NumInt = 10) -> str:
    """Retrieve queued events (non-blocking or with short wait).

    The MCP protocol does not natively support server-pushed
    notifications in V1.A.4, so the AI client polls. Use
    ``timeout_ms > 0`` to wait up to N ms if no events are available
    immediately (= more efficient than a tight poll loop).

    Args:
        timeout_ms: wait up to N ms if queue empty (0 = pure poll,
                    max 60000).
        max_events: maximum events to return per call (1..100).

    Returns:
        JSON with ``events`` (array of ``{topic, ts_us, data}``),
        ``count``, ``pending`` (remaining in queue), ``dropped``
        (accumulated backpressure drops).
    """
    if not isinstance(max_events, int) or max_events < 1 or max_events > 100:
        return json.dumps({"error": "max_events must be in 1..100"})
    if not isinstance(timeout_ms, int) or timeout_ms < 0 or timeout_ms > 60000:
        return json.dumps({"error": "timeout_ms must be in 0..60000"})
    # Backend smí čekat až timeout_ms: limit odpovědi = čekání + běžná
    # rezerva SEND_TIMEOUT_S, jinak by poll nad 30 s skončil chybou wrapperu.
    resp = await _send_request(
        "event_poll",
        {"timeout_ms": timeout_ms, "max_events": max_events},
        timeout_s=SEND_TIMEOUT_S + timeout_ms / 1000.0)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "event_poll failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trap_respond(trap_id: NumInt, action: str) -> str:
    """Respond to an active TRAP (breakpoint blocking pause).

    When a BP with empty action triggers, the emulator pauses and the
    event bus emits a ``breakpoint_hit`` topic with a ``trap_id`` field.
    The AI client retrieves that event via ``emu_event_poll`` and uses
    this tool to instruct the emulator how to proceed.

    Supported actions:

    * ``continue``   - resume execution (emu unpaused, dbgapi RUN).
    * ``step_into``  - single instruction step then re-pause.
    * ``step_over``  - step over CALL/RST/DJNZ then re-pause.
    * ``abort``      - in V1.A.4 maps to continue (graceful abort is
      scheduled for V1.A.5+).

    Args:
        trap_id: ID from the ``breakpoint_hit`` event ``data.trap_id``.
        action: one of ``continue|step_into|step_over|abort``.

    Returns:
        JSON with ``trap_id``, ``action``, ``ok`` (trap was known
        and consumed), and ``emu_cmd_ok`` (dbgapi CMD submit
        succeeded).
    """
    if not isinstance(trap_id, int) or trap_id <= 0:
        return json.dumps({"error": "trap_id must be a positive integer"})
    if action not in ("continue", "step_into", "step_over", "abort"):
        return json.dumps(
            {"error": f"Invalid action: {action!r} "
                      "(continue|step_into|step_over|abort)"})
    resp = await _send_request(
        "trap_respond",
        {"trap_id": trap_id, "action": action})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "trap_respond failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.5 - Chip-level fault injection Tools (5 tools) ==============
# Tato sada Tools vystavuje low-level fault injection a state
# manipulation. Tooly s WARNING anotací v description jsou destruktivní
# a měly by být klientem (= AI agent) zavolány jen po explicit user
# confirmu (per Anthropic MCP guidance).


@mcp.tool()
async def emu_io_read(port: NumInt,
                      expected_state_rev: NumInt | None = None,
                      on_history_change: Optional[str] = None) -> str:
    """Read from a Z80 I/O port (full Z80 IN semantics including side effects).

    Some peripherals have read-side effects (e.g. PSG status flag reset,
    FDC IDX strobe, GDG DMD register latch). This tool does NOT use the
    side-effect-free probe variant - use the in-emulator UI tools when
    you need a pure peek.

    WARNING: Read may cause destructive side effects on chip state.

    Args:
        port: 16-bit I/O port (0-65535; the Z80 uses the low 8 bits for
              most chips, the high byte is on the bus).
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"port": <int>, "value": <0..255>}`` on success or
        ``{"error": "..."}`` on failure.
    """
    if not isinstance(port, int) or port < 0 or port > 65535:
        return json.dumps({"error": "port must be 0..65535"})
    resp = await _send_request("io_read", _with_rev({"port": port}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "io_read failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_io_write(port: NumInt, value: NumInt,
                       expected_state_rev: NumInt | None = None,
                       on_history_change: Optional[str] = None) -> str:
    """Write to a Z80 I/O port (full Z80 OUT semantics with side effects).

    The chip on the addressed port reacts exactly as if a Z80 OUT
    instruction had been executed (PSG latch, FDC command, GDG mode,
    PIO output bits, ...).

    WARNING: Destructive operation. May alter banking, video output,
    floppy state, sound. Use only with user consent.

    Args:
        port: 16-bit I/O port (0-65535).
        value: 8-bit value (0-255).
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"port": <int>, "value": <int>}`` echo on success or
        ``{"error": "..."}`` on failure.
    """
    if not isinstance(port, int) or port < 0 or port > 65535:
        return json.dumps({"error": "port must be 0..65535"})
    if not isinstance(value, int) or value < 0 or value > 255:
        return json.dumps({"error": "value must be 0..255"})
    resp = await _send_request("io_write", _with_rev({"port": port, "value": value}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "io_write failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_irq_inject(source: str = "manual", vector: NumInt = -1,
                         expected_state_rev: NumInt | None = None,
                         on_history_change: Optional[str] = None) -> str:
    """Force a Z80 maskable IRQ from a synthetic source.

    The Z80 INT line is asserted as if a hardware device requested an
    interrupt. Whether the IRQ is accepted depends on IFF1 (EI/DI):
    if IFF1=0 the IRQ is latched into ``int_pending`` and accepted at
    the next EI.

    WARNING: Destructive. May alter PC, SP, IFF1. Pause the emulator
    before injecting if timing-sensitive code is running.

    Args:
        source: short label for audit logs (default ``"manual"``).
        vector: IM2 vector byte (0-255), used as is (0 included, the
                bus is not read); ``-1`` = use default ``intread_cb``
                (typical for IM1 / unconnected). An injection with a
                vector acts as a separate virtual device: a pending Z80
                PIO interrupt is not acknowledged and stays pending until
                a later acceptance. With ``-1`` the vector comes from the
                bus as for a hardware request (a pending PIO supplies it).
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"injected": true, "source": "...", "vector_used": <int|null>}``
        on success or ``{"error": "..."}`` on failure.
    """
    if not isinstance(source, str) or len(source) > 64:
        return json.dumps({"error": "source must be a string <= 64 chars"})
    if not isinstance(vector, int) or vector < -1 or vector > 255:
        return json.dumps({"error": "vector must be -1 or 0..255"})
    resp = await _send_request(
        "irq_inject", _with_rev({"source": source, "vector": vector},
                                expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "irq_inject failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_nmi_inject(expected_state_rev: NumInt | None = None,
        on_history_change: Optional[str] = None) -> str:
    """Force a Z80 NMI (non-maskable interrupt).

    NMI is non-maskable: after the current instruction completes the
    CPU jumps to 0x0066 and clears IFF1; IFF2 keeps the interrupt enable
    state from before the NMI and a matching RETN copies it back to IFF1.
    An active INT line of a chip (CTC2, Z80 PIO, FDC) is not latched by
    the NMI: after RETN the INT is accepted only if the line is still
    active.

    WARNING: Very destructive. NMI cannot be vetoed by software. Pause
    the emulator before injecting.

    Args:
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"injected": true}`` on success or ``{"error": "..."}``.
    """
    resp = await _send_request("nmi_inject", _with_rev({}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "nmi_inject failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_mem_write_force(addr: NumInt, data_hex: str,
                              expected_sha256: Optional[str] = None,
                              want_hashes: bool = False,
                              expected_state_rev: NumInt | None = None,
                              on_history_change: Optional[str] = None) -> str:
    """Write bytes to Z80 memory without region-write checks.

    Unlike ``emu_mem_write`` (which refuses to write into ROM, CG-ROM,
    VRAM in MZ-800 native mode and other prohibited regions), this tool
    writes the bytes through unconditionally using the banking-aware
    write path. Useful for fault injection and quick patching of
    routines that map RAM under ROM.

    WARNING: VERY DESTRUCTIVE. Skips the safety check that prevents
    accidental corruption. Use only for testing / fault injection.

    Args:
        addr: Z80 address (0-65535).
        data_hex: hex string of bytes (even length, e.g. ``"3E01C9"``).
            The decoded byte count plus addr must not exceed 0x10000
            (all 64 KiB in one call only from address 0).
        expected_sha256: conditional write, same as ``emu_mem_write``.
        want_hashes: also return ``before_sha256`` and ``after_sha256``.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"addr": <int>, "length": <int>}`` (plus the hashes with a
        condition or ``want_hashes``) on success or ``{"error": "..."}``
        on failure; ``Precondition failed:`` = memory changed, nothing
        written.
    """
    if not isinstance(addr, int) or addr < 0 or addr > 0xFFFF:
        return json.dumps({"error": "addr must be 0..65535"})
    if not isinstance(data_hex, str) or not data_hex or len(data_hex) % 2 != 0:
        return json.dumps(
            {"error": "data_hex must be a non-empty even-length hex string"})
    payload: dict[str, Any] = {"addr": addr, "data_hex": data_hex}
    err = _write_cond_payload(payload, expected_sha256, want_hashes)
    if err:
        return json.dumps({"error": err})
    resp = await _send_request("mem_write_force", _with_rev(payload, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "mem_write_force failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.6 - Watch + Callstack + CDL Tools (9 nových) ===============
#
# Watch Tools (4) - wrapper kolem watch.h storage + bp_expr evaluator.
# Callstack Tool (1) - shadow stack snapshot přes existující GET_CALLSTACK.
# CDL Tools (4) - wrapper kolem mhmap.h Memory Heatmap (FCEUX-style CDL).
#
# Tool descriptions jsou anglicky (MCP wire protocol je locale-agnostic
# = klient zobrazí description uživateli). Docstring se používá jako
# description ve FastMCP.


@mcp.tool()
async def emu_watch_add(name: str = "", addr: NumInt = 0,
                          mode: str = "address",
                          expr: str = "",
                          type: str = "u8") -> str:
    """Add a watch (memory observation) to the debugger watch panel.

    Three watch modes are supported:
      * ``address``     - literal Z80 address + type (default mode)
      * ``expr_scalar`` - expression evaluated as int32, type controls
                          display format only
      * ``expr_deref``  - expression evaluated as uint16 address, then a
                          read of size given by ``type`` is performed

    Supported types: ``u8`` (default), ``i8``, ``u16le``, ``u16be``,
    ``i16le``, ``i16be``, ``u32le``, ``u32be``, ``i32le``, ``i32be``,
    ``bit``, ``ascii``, ``mzascii``, ``bytes``.

    See ``emulator://docs/watch_dsl`` for mode + type details and
    ``emulator://docs/bp_dsl`` for the expression syntax shared with
    breakpoint conditions.

    Args:
        name: Optional row name (empty string = anonymous row).
        addr: Z80 address (0..65535, only used for mode=address).
        mode: One of ``address`` / ``expr_scalar`` / ``expr_deref``.
        expr: Expression text (required for ``expr_*`` modes; uses the
            same syntax as breakpoint condition / action expressions -
            see ``bp_expr`` documentation).
        type: Value type (see list above).

    Returns:
        JSON ``{"index": <int>, "name": ..., "mode": ..., "type": ...,
        "addr": ...}`` on success or ``{"error": "..."}`` on failure.
    """
    if not isinstance(addr, int) or addr < 0 or addr > 0xFFFF:
        return json.dumps({"error": "addr must be 0..65535"})
    if mode not in ("address", "expr_scalar", "expr_deref"):
        return json.dumps(
            {"error": "mode must be address / expr_scalar / expr_deref"})
    if mode != "address" and not expr:
        return json.dumps({"error": "expr is required for expr_* modes"})
    data = {"mode": mode, "addr": addr, "type": type}
    if name:
        data["name"] = name
    if expr:
        data["expr"] = expr
    resp = await _send_request("watch_add", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "watch_add failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_watch_remove(name: str = "", index: NumInt = -1) -> str:
    """Remove a watch row from the debugger watch panel.

    Specify either ``name`` (first row with matching name) or ``index``
    (0-based row index). If both are provided, ``name`` takes precedence.

    Args:
        name: Watch row name (empty = use index).
        index: Watch row index (0..count-1; -1 = use name).

    Returns:
        JSON ``{"removed": <bool>, "index": <int>}``. ``removed=false``
        means the row was not found.
    """
    if not name and (not isinstance(index, int) or index < 0):
        return json.dumps(
            {"error": "specify either name or non-negative index"})
    data = {"index": index}
    if name:
        data["name"] = name
    resp = await _send_request("watch_remove", data)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "watch_remove failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_watch_list() -> str:
    """List all currently registered watches.

    Returns:
        JSON ``{"count": <int>, "items": [{"index", "name", "mode",
        "type", "addr", "expr", "value"}, ...]}`` with the current value
        formatted according to the row's type + display format.
    """
    resp = await _send_request("watch_list")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "watch_list failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_watch_eval(name: str = "", index: NumInt = -1,
                           expr: str = "") -> str:
    """Evaluate a watch (current value) or an ad-hoc expression.

    Two evaluation modes:
      * Existing watch: provide ``name`` or ``index``. The watch's
        current value is read using its type + display format.
      * Ad-hoc expression: provide ``expr``. The expression is parsed
        and evaluated with the current CPU state. Useful for one-shot
        checks without polluting the watch list.

    If ``expr`` is provided, it takes precedence over ``name`` / ``index``.
    A watch never changes the machine state: ``[addr]!`` and ``port[N]!``
    are read like ``[addr]`` / ``port[N]`` (no MEM_R breakpoint, no real
    IN); use ``emu_io_read`` for a port read with its side effect.

    See ``emulator://docs/watch_dsl`` for watch modes and
    ``emulator://docs/bp_dsl`` for the full ``expr`` syntax.

    Args:
        name: Watch row name (optional).
        index: Watch row index (optional).
        expr: Ad-hoc expression text (optional, see ``bp_expr`` syntax).

    Returns:
        JSON ``{"value_str": "...", "value_int": <int>, "error": ...}``.
        ``value_str`` holds the formatted display value; ``value_int``
        is the raw int32 result (0 for string/bytes types). On parse
        error ``error`` contains a short technical message and
        ``value_str`` is empty.
    """
    if not expr and not name and (not isinstance(index, int) or index < 0):
        return json.dumps(
            {"error": "specify one of name, index, or expr"})
    data = {"index": index}
    if name:
        data["name"] = name
    if expr:
        data["expr"] = expr
    resp = await _send_request("watch_eval", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "watch_eval failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_callstack_get(max_depth: NumInt = 64) -> str:
    """Read the current Z80 callstack (shadow stack snapshot).

    The Callstack V1 subsystem keeps a shadow stack independent of the
    CPU stack: pushes on CALL / RST / IRQ accept / NMI, pops on RET /
    RETI / RETN. This tool returns a snapshot of the top frames at the
    moment of the request, ordered with ``depth=0`` for the topmost
    (current) frame.

    The subsystem must be active for a meaningful snapshot - when
    ``active=false``, ``count`` will be 0. Activation is controlled by
    the GUI (or ``--callstack`` CLI flag); CP/M-style multi-stack OS
    code can produce divergence events tracked in ``divergence_count``.

    Args:
        max_depth: Maximum number of frames to return (1..256, default 64).

    Returns:
        JSON ``{"active": bool, "count": int, "current_depth": int,
        "max_depth_reached": int, "divergence_count": int,
        "overflow_count": int, "cycles_now": int,
        "frames": [{"depth", "return_addr", "call_site_addr",
                    "target_addr", "sp_at_entry", "cycles_at_entry",
                    "kind"}, ...]}`` where ``kind`` is one of
        ``call`` / ``rst`` / ``irq_im0`` / ``irq_im1`` / ``irq_im2`` /
        ``nmi`` / ``synthetic``.
    """
    if not isinstance(max_depth, int) or max_depth < 1 or max_depth > 256:
        return json.dumps({"error": "max_depth must be in range 1..256"})
    resp = await _send_request("callstack_get", {"max_depth": max_depth})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "callstack_get failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cdl_start() -> str:
    """Start CDL (Code/Data Logger) recording.

    Activates the Memory Heatmap subsystem in ``ALWAYS`` mode, which
    triggers a CPU callback swap: every memory / I/O access is
    classified as Read / Write / eXecute / Stack-write and counted per
    cell. The FCEUX-style CDL bitmap is derived as ``counter > 0``.

    Recording starts from the current emulator state. Existing counters
    are NOT zeroed - call ``emu_cdl_reset`` if you need a clean
    baseline.

    Returns:
        JSON ``{"started": true, "mode": "always"}`` on success or
        ``{"error": "..."}`` on failure.
    """
    resp = await _send_request("cdl_start")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cdl_start failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cdl_stop() -> str:
    """Stop CDL recording (data preserved until reset/export).

    Switches the Memory Heatmap subsystem to ``OFF`` mode. Counters
    are kept intact - the client may inspect them via ``emu_cdl_export``
    after stopping. Restart recording with ``emu_cdl_start``.

    Returns:
        JSON ``{"stopped": true, "mode": "off"}`` on success or
        ``{"error": "..."}`` on failure.
    """
    resp = await _send_request("cdl_stop")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cdl_stop failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cdl_reset() -> str:
    """Clear all CDL counters (zero the heatmap).

    The recording mode is NOT changed - if recording was active before
    the reset, it continues from a clean baseline. Use to delimit a
    measurement window (e.g. reset, run for a few frames, then export).

    Returns:
        JSON ``{"reset": true}`` on success or ``{"error": "..."}``.
    """
    resp = await _send_request("cdl_reset")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cdl_reset failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cdl_export(path: str) -> str:
    """Export CDL data to a set of binary + JSON files.

    The ``path`` argument must point to the desired meta JSON output
    file (e.g. ``/tmp/cdl-export/snap1.json``). The exporter creates the
    parent directory if missing (``g_mkdir_with_parents``), writes the
    meta JSON with region descriptors, and writes one binary CDL file
    per region alongside it (``snap1_bus.cdl``, ``snap1_ram.cdl``,
    ``snap1_rom_lower.cdl``, ...).

    Each binary file uses 16 B per cell laid out as ``r``, ``w``, ``x``,
    ``s`` uint32 LE counters (FCEUX-style flag = counter > 0).

    Args:
        path: Output path for the meta JSON file (must end with .json
            by convention; not enforced).

    Returns:
        JSON ``{"path": "...", "region_count": <int>}`` on success or
        ``{"error": "cdl_export failed: ..."}`` on failure; the error names
        the first file or folder that could not be written. Files written
        before it stay on disk.
    """
    if not isinstance(path, str) or not path:
        return json.dumps({"error": "path must be a non-empty string"})
    resp = await _send_request("cdl_export", {"path": path})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "cdl_export failed")})
    return json.dumps(_data_or_error(resp))


# === 0017 FÁZE 1 - Tracking lifecycle Tools (4) ======================
#
# Mirror of the CDL tools (emu_cdl_*) for the trace-suite recording
# subsystems. Unlike CDL (a single Memory Heatmap), the trace suite has
# four independent channels, so every tool takes a ``channel`` argument.
#
#   channel | subsystem | what it records
#   --------|-----------|--------------------------------------------
#   cputrack| cputrack  | one event per completed Z80 instruction
#   iorqlog | iorqlog   | I/O port reads / writes (incl. ghost bus)
#   intlog  | intlog    | interrupt / PIO state transitions
#   hwlog   | hwlog     | HW signal edges (CTC, PSG, ...)
#
# The data streams continuously to chunk files under the channel's
# configured dir/name. ``emu_trace_save`` finalizes the current segment
# (flush + close) and may redirect the NEXT segment to a named path.
# ``emu_trace_status`` / ``emu_trace_read`` read the records page by page
# (cursor, filter, character budget), also while recording runs.

# Valid trace channel identifiers (kept in sync with the C dispatch
# layer in src/emulator/mcp/dispatch.c::_trace_parse_channel).
_TRACE_CHANNELS = ("cputrack", "iorqlog", "intlog", "hwlog", "marklog")

# Channels readable with emu_trace_status / emu_trace_read: the trace-suite
# channels plus the Event Viewer ring (``eventlog``, controlled by
# emu_eventlog_start/stop/clear, not by emu_trace_start), the audio capture
# memory, the RAM write log and the breakpoint action output (``bplog``,
# always on, emptied by emu_bplog_clear).
_TRACE_READ_CHANNELS = _TRACE_CHANNELS + ("eventlog", "audio_psg_writes",
                                          "audio_levels", "audio_frames",
                                          "ramlog", "bplog")


def _trace_read_validate_channel(channel: str) -> "str | None":
    """Return an error message if ``channel`` cannot be read with trace_read."""
    if not isinstance(channel, str) or channel not in _TRACE_READ_CHANNELS:
        return ("channel must be one of: "
                + ", ".join(_TRACE_READ_CHANNELS))
    return None


def _trace_validate_channel(channel: str) -> "str | None":
    """Return an error message if ``channel`` is not a valid trace channel.

    Args:
        channel: Channel identifier supplied by the caller.

    Returns:
        ``None`` when the channel is valid, otherwise a human-readable
        error string to be returned as ``{"error": ...}``.
    """
    if not isinstance(channel, str) or channel not in _TRACE_CHANNELS:
        return ("channel must be one of: "
                + ", ".join(_TRACE_CHANNELS))
    return None


@mcp.tool()
async def emu_trace_start(channel: str, regs: bool | None = None) -> str:
    """Start trace recording for a trace-suite channel.

    Switches the selected channel's mode to ``ALWAYS`` and triggers the
    same callback recompute used by the debugger, so recording begins
    from the current emulator state.

    Args:
        channel: One of ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``.
        regs: cputrack only. ``True`` records the CPU registers after each
            instruction (format 3, 32 bytes per record instead of 12), so
            ``emu_trace_read`` can show them before and after every
            instruction and filter by them; ``False`` records format 2;
            omitted = the configured default (``[TRACE_CPUTRACK] regs``).
            Fails while cputrack is already recording in the other format
            (stop it first).

    Returns:
        JSON ``{"started": true}`` on success or ``{"error": "..."}``.
    """
    err = _trace_validate_channel(channel)
    if err is not None:
        return json.dumps({"error": err})
    data: dict[str, Any] = {"channel": channel}
    if regs is not None:
        data["regs"] = bool(regs)
    resp = await _send_request("trace_start", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_start failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trace_stop(channel: str) -> str:
    """Stop trace recording for a trace-suite channel.

    Switches the selected channel's mode to ``OFF`` and flushes + closes
    the current segment. The recorded chunk files stay on disk.

    Args:
        channel: One of ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``.

    Returns:
        JSON ``{"stopped": true}`` on success or ``{"error": "..."}``.
    """
    err = _trace_validate_channel(channel)
    if err is not None:
        return json.dumps({"error": err})
    resp = await _send_request("trace_stop", {"channel": channel})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_stop failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trace_reset(channel: str) -> str:
    """Flush the current trace segment of a channel to disk (nothing is discarded).

    The streamed trace logs have no counters like CDL. A reset writes the
    pending chunk and the manifest (``<name>.json``) of the current segment
    to disk and recording continues in the **same** segment; already
    recorded data stay. For ``cputrack`` the HALT/self-loop collapse state
    is reset as well: the T-states of a collapsed run that are not written
    yet are dropped and the next instruction starts a new record.
    To start a separate segment, use ``emu_trace_save`` with a new path,
    or ``emu_trace_stop`` and ``emu_trace_start``.

    Args:
        channel: One of ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``.

    Returns:
        JSON ``{"reset": true}`` on success or ``{"error": "..."}``.
    """
    err = _trace_validate_channel(channel)
    if err is not None:
        return json.dumps({"error": err})
    resp = await _send_request("trace_reset", {"channel": channel})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_reset failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trace_save(channel: str, path: str = "") -> str:
    """Finalize the current trace segment, optionally redirect output.

    When ``path`` is given, the current segment is CLOSED (its manifest
    finalized) and the channel's output dir/name is derived from path so
    the NEXT segment streams to that location - already written chunk files
    are NOT renamed (the tlog writer binds names at segment open).
    With an empty ``path`` the current segment is flushed to disk IN PLACE
    (pending chunk + manifest) and recording CONTINUES into the SAME segment
    (force save now); the manifest stays valid. Finalize a recording with
    ``trace_stop`` - that closes the segment with the correct manifest.

    Args:
        channel: One of ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``.
        path: Optional output path for the next segment (the basename
            becomes the chunk-file prefix; the directory is created if
            missing on the next start). Empty string = keep current
            dir/name.

    Returns:
        JSON ``{"saved": true, "path": <str|null>}`` on success or
        ``{"error": "..."}`` on failure.
    """
    err = _trace_validate_channel(channel)
    if err is not None:
        return json.dumps({"error": err})
    data = {"channel": channel}
    if isinstance(path, str) and path:
        data["path"] = path
    resp = await _send_request("trace_save", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_save failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_start(ranges: list[dict[str, Any]] | None = None,
                           mode: str = "ring",
                           capacity: NumInt = 1048576) -> str:
    """Start the RAM write log: record every write into the given memory ranges.

    Each record: time (GDG ticks), the address of the writing instruction
    (``pc``), the CPU address, the physical cell (``space`` + ``offset``:
    ``ram``, ``vram``, ``pcg``, ``memext``; ``rom`` = write dropped under
    ROM), old and new value and the source (``insn``, ``int_ack`` /
    ``nmi_ack`` = return address pushed when an interrupt is accepted,
    ``debugger``, ``poke``, ``freeze``, ``cmt_hack``, ``load`` = one summary
    record of a loaded block). A banked address is a different cell: the
    same CPU address 8000h can be RAM or VRAM. A write into the MZ-800
    graphics VRAM gives one record per written plane.

    Read the records with ``emu_trace_read(channel="ramlog")`` (writes that
    did not change the cell are hidden unless ``filter={"all": true}``),
    ask ``emu_ramlog_who_wrote`` (last writer from a per-cell map - works
    even after the ring wrapped) or ``emu_ramlog_writers`` (all writing
    instructions of a range). Starting again replaces the previous log;
    reset and snapshot load clear it.

    Args:
        ranges: ``[{"from": 0x4000, "to": 0x40FF}]`` (CPU addresses) or
            ``[{"space": "vram", "from": 0, "to": 0x1FFF}]`` (cells), at
            most 16; empty = all memory (slower: no RAM fast path for
            writes).
        mode: ``"ring"`` (keep the newest records) or ``"fill"`` (keep the
            first ``capacity`` records, count the rest as ``dropped``).
        capacity: Records in the ring (16-16777216, 32 B each).

    Returns:
        Status (see ``emu_ramlog_status``) or ``{"error": ...}``.
    """
    data: dict[str, Any] = {"mode": mode, "capacity": capacity}
    if ranges:
        data["ranges"] = [dict(r) for r in ranges]
    resp = await _send_request("ramlog_start", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_stop() -> str:
    """Stop the RAM write log; the records stay readable until the next start.

    Returns:
        Status (see ``emu_ramlog_status``).
    """
    resp = await _send_request("ramlog_stop", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_clear() -> str:
    """Empty the RAM write log (new segment); a running log continues.

    Returns:
        Status (see ``emu_ramlog_status``).
    """
    resp = await _send_request("ramlog_clear", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bplog_clear() -> str:
    """Empty the breakpoint action output ring (channel ``bplog``).

    The ring collects the text of every breakpoint action ``log`` and
    ``stop "..."`` (read it with ``emu_trace_read(channel="bplog")``); it
    is always on. Clearing starts a new segment, so old cursors return
    ``segment_replaced``.

    Returns:
        JSON ``{segment, allocated, capacity, first_seq, next_seq}`` after
        clearing (``allocated: false`` = no action has written anything
        yet, nothing to clear), or ``{"error": ...}``.
    """
    resp = await _send_request("bplog_clear", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_status() -> str:
    """State of the RAM write log.

    Returns:
        ``{"active", "allocated", "segment", "mode", "capacity",
        "first_seq", "next_seq", "total", "dropped", "overwritten",
        "memory_bytes", "ranges"}``. ``first_seq`` > 0 = the ring
        overwrote its oldest records; ``dropped`` > 0 = the ``fill`` ring
        is full.
    """
    resp = await _send_request("ramlog_status", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_who_wrote(addr: NumInt = -1, space: str = "", offset: NumInt = -1,
                               limit: NumInt = 20,
                               include_unchanged: bool = False) -> str:
    """Who wrote a memory cell: last writer and the write history.

    Give ``addr`` (CPU address in the current banking; the MZ-800 graphics
    VRAM gives its 4 planes) or ``space`` + ``offset`` (a physical cell, as
    in the ``ramlog`` rows).

    Args:
        addr: CPU address 0-FFFFh.
        space: ``ram``, ``vram``, ``pcg``, ``memext`` or ``rom``.
        offset: Offset in the space.
        limit: Max history records per cell (0-1000).
        include_unchanged: Include writes that did not change the cell.

    Returns:
        ``{"active", "segment", "mmio", "cells": [{"space", "offset",
        "plane"?, "last": {"seq", "pc", "src", "in_ring"} | null,
        "history": [{"seq", "t", "frame", "pc", "addr", "old", "new",
        "src", "tin"?, ...}]}]}`` (history newest first; ``t`` = start
        of the writing instruction, ``tin`` = T-state inside it). ``last`` comes from a
        per-cell map and is kept even when the ring overwrote the record
        (``in_ring: false``).
    """
    data: dict[str, Any] = {"limit": limit, "all": include_unchanged}
    if addr >= 0:
        data["addr"] = addr
    else:
        data["space"] = space
        data["offset"] = offset
    resp = await _send_request("ramlog_who_wrote", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_ramlog_writers(from_addr: NumInt, to_addr: NumInt = -1, space: str = "",
                             limit: NumInt = 50,
                             include_unchanged: bool = False) -> str:
    """Which instructions wrote into a range (grouped by writing instruction).

    Without ``space`` the range is CPU addresses at the time of the write;
    with ``space`` it is cell offsets in that space.

    Args:
        from_addr: First address / offset.
        to_addr: Last address / offset (-1 = from_addr).
        space: Empty, or ``ram``, ``vram``, ``pcg``, ``memext``, ``rom``.
        limit: Max writers (1-5000), most writes first.
        include_unchanged: Include writes that did not change the cell.

    Returns:
        ``{"active", "segment", "total", "truncated", "writers": [{"pc",
        "src", "count", "first_seq", "last_seq"}]}``.
    """
    data: dict[str, Any] = {"from": from_addr,
                            "to": from_addr if to_addr < 0 else to_addr,
                            "limit": limit, "all": include_unchanged}
    if space:
        data["space"] = space
    resp = await _send_request("ramlog_writers", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trace_status(channel: str = "") -> str:
    """State of trace-suite channels for paged reading (``emu_trace_read``).

    Args:
        channel: One of ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``, ``eventlog`` (Event Viewer ring),
            ``audio_psg_writes``, ``audio_levels``, ``audio_frames``
            (audio capture memory), ``ramlog`` (RAM write log),
            ``bplog`` (breakpoint ``log`` / ``stop`` output); empty = all.

    Returns:
        JSON ``{"channels": [{channel, segment, live, truncated,
        first_seq, next_seq, lost, record_size, format_version, chunks,
        bytes_on_disk, dir, name, has_time}]}``. ``segment`` 0 means the
        channel has recorded nothing yet; after ``emu_trace_stop`` the
        last segment stays readable (``live: false``) until the next
        start of the channel. cputrack also has ``has_regs`` (segment
        recorded with registers, format 3) and ``initial_regs`` (CPU
        state at the start of the last segment, integer values, null
        before the first recording).
    """
    data: dict[str, Any] = {}
    if channel:
        err = _trace_read_validate_channel(channel)
        if err is not None:
            return json.dumps({"error": err})
        data["channel"] = channel
    resp = await _send_request("trace_status", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_status failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_start(level: str = "branch", key: str = "opcode",
                             capacity: NumInt = 65536, reset: bool = False,
                             reset_on_discontinuity: bool = False) -> str:
    """Start code coverage: which instructions ran and which branches went which way.

    ``level="branch"`` keys by logical PC: executed addresses and, for every
    conditional instruction (JR/JP/CALL/RET cc, DJNZ, LDIR/CPIR/INIR/OTIR
    and their decrementing forms), whether the condition was true
    (``taken``: jump, call, return, next block iteration) and/or false.
    About +16-29 % emulation time (measured). The bytes are decoded from memory after
    the step.

    ``level="detail"`` adds one unit per (physical cell of the first byte,
    PC, code version) with counters ``exec``, ``taken``, ``not_taken``,
    the last operand and the last next PC. The same PC in RAM and in ROM,
    or in another MemExt bank, is a different unit. ``key="opcode"``: a
    new version only when the opcode bytes change (self-modified operands
    stay one unit flagged ``operand_varied``); ``key="full_bytes"``: the
    first 4 bytes of the step including operands. Bytes come from the
    instruction fetch (exactly what the CPU read), which forces the slow
    memory callbacks: about +35-95 % emulation time (measured).

    Reset, snapshot load and replay seek/rewind do not clear the data, they
    are counted in ``discontinuities`` (``reset_on_discontinuity=true``
    clears instead). Read with ``emu_coverage_read``; recipe in
    ``emulator://docs/coverage``.

    Args:
        level: ``"branch"`` or ``"detail"``.
        key: ``"opcode"`` or ``"full_bytes"`` (detail only).
        capacity: Detail units (1-1048576, 32 B each); a unit that does not
            fit is counted in ``dropped`` and ``complete`` turns false.
        reset: True = start with empty data; False = continue the existing
            data if level, key and capacity are the same.
        reset_on_discontinuity: Clear the data on reset / snapshot load.

    Returns:
        Status (see ``emu_coverage_status``) or ``{"error": ...}``.
    """
    resp = await _send_request("coverage_start", {
        "level": level, "key": key, "capacity": capacity, "reset": bool(reset),
        "reset_on_discontinuity": bool(reset_on_discontinuity)})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_stop() -> str:
    """Stop code coverage collection; the data stay readable.

    Returns:
        Status (see ``emu_coverage_status``).
    """
    resp = await _send_request("coverage_stop", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_reset() -> str:
    """Clear the coverage data (new ``generation``); a running collection continues.

    Returns:
        Status (see ``emu_coverage_status``).
    """
    resp = await _send_request("coverage_reset", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_status() -> str:
    """Code coverage status and completeness.

    Fields: ``active``, ``level``, ``key``, ``units`` (detail: units,
    branch: executed addresses), ``capacity``, ``complete`` (nothing
    dropped, all bytes from the fetch, no saturated counter), ``dropped``,
    ``fetch_fallback``, ``saturated``, ``discontinuities``,
    ``host_state_edits`` (PC or AF changed by the debugger),
    ``instructions`` (steps without idle HALT), ``halt_idle``, ``epoch``,
    ``generation`` and ``branches`` {``decisions``, ``both``,
    ``taken_only``, ``not_taken_only``}.

    Returns:
        Status JSON.
    """
    resp = await _send_request("coverage_status", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_mark() -> str:
    """Start a new coverage epoch ("from now on").

    Every address and unit remembers the epoch in which it first ran;
    ``emu_coverage_read(filter={"new_since_epoch": N})`` then lists only
    code that ran for the first time after the mark (e.g. what a key press
    or a game level added).

    Returns:
        Status with the new ``epoch``.
    """
    resp = await _send_request("coverage_mark", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_read(cursor: str = "", columns: list[str] | None = None,
                            filter: dict[str, Any] | None = None,
                            limit: NumInt = 500, max_chars: NumInt = 20000) -> str:
    """Read code coverage rows page by page, sorted by PC.

    branch rows (executed addresses): ``pc``, ``state``, ``int_entry``,
    ``first_epoch``. detail rows (units): ``pc``, ``space``, ``offset``,
    ``key`` (opcode bytes in hex), ``len``, ``exec``, ``taken``,
    ``not_taken``, ``state``, ``operand`` (last operand, null without one),
    ``next_pc``, ``first_epoch``, ``flags``. ``state`` is ``none``
    (unconditional), ``unobserved``, ``taken_only``, ``not_taken_only`` or
    ``both``. Rows are arrays in the order of ``columns``.

    Args:
        cursor: ``next_cursor`` of the previous page; empty = from the start.
            After ``emu_coverage_reset`` or a new start an old cursor fails
            with ``segment_replaced:``.
        columns: Subset of the columns of the level (default all).
        filter: ``pc_from``, ``pc_to``, ``space`` (detail: ram, vram, pcg,
            memext, rom, bus), ``state`` (one name or a list; also
            ``"partial"`` = one branch only, ``"decision"`` = any
            conditional), ``new_since_epoch``, ``flags`` (list, any of:
            decision, operand_varied, int_entry, cmt_trap, fetch_fallback,
            saturated, halt, cell_bus, prefix_split, key_truncated).
        limit: Rows per page (1-5000).
        max_chars: Page size limit in characters (1000-45000).

    Returns:
        Status fields plus ``columns``, ``rows``, ``returned``,
        ``page_full``, ``end_of_data`` and ``next_cursor``.
    """
    data: dict[str, Any] = {"limit": limit, "max_chars": max_chars}
    if cursor:
        data["cursor"] = cursor
    if columns:
        data["columns"] = list(columns)
    if filter:
        data["filter"] = dict(filter)
    resp = await _send_request("coverage_read", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_coverage_export(path: str, format: str = "json") -> str:
    """Write all coverage rows into a file (overwritten).

    ``format="json"``: ``{"format": "mz800emu-coverage/1", "status",
    "columns", "rows": [{...}]}``; ``format="csv"``: header and rows, flags
    separated by ``|``. Two JSON exports of two runs can be compared to
    find code that ran in only one of them.

    Args:
        path: Target file path (as seen by the emulator process).
        format: ``"json"`` or ``"csv"``.

    Returns:
        Status plus ``path``, ``format`` and ``rows``.
    """
    resp = await _send_request("coverage_export", {"path": path, "format": format})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_trace_read(channel: str, cursor: str = "", start: str = "oldest",
                         limit: NumInt = 200, format: str = "rows",
                         columns: list[str] | None = None,
                         filter: dict[str, Any] | None = None,
                         max_chars: NumInt = 20000,
                         max_scan: NumInt = 2000000,
                         regs: str = "after") -> str:
    """Read one page of trace-suite, Event Viewer or audio capture records,
    also while running.

    Records are numbered by ``seq`` within a ``segment`` (one recording).
    Page through with ``next_cursor``; ``end_of_data: true`` means the page
    reached the newest record (run the emulator and read on with the same
    cursor). Data still in RAM is readable too - no need to stop or save
    the trace first. A cursor from an older segment (the channel was
    restarted) returns an error starting with ``segment_replaced:``;
    read again from the start.

    Columns (``rows``, values in this canonical order):
      cputrack: seq, pc, bytes, asm, t_std, wait, t, sym (default), kind,
                af, bc, de, hl, ix, iy, sp, wz, i, r, iff1, iff2, im,
                halted (registers only on request)
      iorqlog:  seq, t, frame, pos, type, dir, src, addr, value, pulse
      intlog:   seq, t, frame, pos, class, chip, pin, edge, state
      hwlog:    seq, t, frame, pos, chip, sub, payload
      marklog:  seq, t, frame, pos, id, name
      eventlog: seq, t, frame, pos, cat, sub, pc, text
      audio_psg_writes: seq, t, time_us, frame, psg, byte, ch, reg, value,
                hz, note
      audio_levels: seq, t, time_us, frame, channel, level
      audio_frames: seq, t, time_us, len_ticks, edges, on_pct, rms_level,
                max_level, ref_rms, ref_peak, sdl_rms, sdl_peak, sdl_blocks
                (default); on request ref_first, sdl_first (first sample
                index of the frame in the reference / output path PCM)
      ramlog:   seq, t, frame, pc, sym, addr, space, offset, plane, old, new,
                src, flags, count, tin
      bplog:    seq, t, frame, insn_pc, sym, pc, bp, name, kind, text, flags
    ``t`` is in GDG ticks since emulation start (cputrack: start of the
    instruction, only with ``has_time``, i.e. no PC range record filter).
    cputrack ``asm`` is decoded from the recorded bytes (not current
    memory); an interrupt acknowledge record shows ``INT ACK``. ``kind``
    is ``insn``, ``loop`` (collapsed HALT or loop on itself, time in
    ``wait``), ``int`` (interrupt acknowledge) or ``sync``. Register columns
    need a segment recorded with ``emu_trace_start(regs=True)``
    (``format_version`` 3): ``regs="after"`` shows the state after the
    record, ``"before"`` the state before it (= the previous record; null
    where unknown). A ``sync`` record (``asm`` ``SYNC start``,
    ``SYNC pc_range``, ``SYNC write``) carries the CPU state at the start
    of the segment, when execution returns into the PC range record
    filter, and after a change outside an instruction (debugger, MCP,
    reset, snapshot load); it takes no time. The
    Event Viewer ring (``eventlog``) overwrites its oldest events: a cursor
    below ``first_seq`` is no error, the page starts at ``first_seq`` and
    ``gap`` names the lost range.

    The ``audio_*`` channels read the memory of the audio capture
    (``emu_audio_capture_start`` with ``memory=True``, the default): the
    same data as psg_writes.csv and events.csv plus one summary row per
    audio frame (``seq`` = frame). ``time_us`` counts from the capture
    start in real time following the crystal; ``hz``/``note`` are given for
    a new tone divider (``reg`` ``tone``), computed with the emulator's PSG
    formula and the crystal. ``audio_frames``
    lists per-channel arrays in the order of ``emu_audio_capture_status``
    ``channels``: ``edges`` (level changes), ``on_pct`` (time with level >
    0), ``rms_level`` (0-15), ``max_level``; ``ref_*`` / ``sdl_*`` are
    ``[L, R]`` int16 RMS / peak of the reference render and the output
    path (null when not captured). These rings drop their oldest records
    when full (``gap``); the next capture start replaces them
    (``segment_replaced``).

    ``bplog`` holds the text of breakpoint actions ``log "..."`` and
    ``stop "..."`` (the same text the emulator prints as ``[BP-LOG]`` /
    ``[BP-STOP]`` on stdout, which an MCP client does not see). It is
    always on - no start needed, a cursor taken while it is still empty
    stays valid - and costs nothing until an action runs. ``t``, ``frame``, ``insn_pc`` and ``pc`` are the values of
    ``Cycle``, ``Frame``, ``InsnPC`` and ``PC`` in the breakpoint
    expression at that moment (``insn_pc`` = the accessing instruction
    in MEM_R/MEM_W/IORQ breakpoints, ``sym`` is its symbol); ``bp`` is
    the breakpoint id, ``name`` its name, ``kind`` ``log`` or ``stop``.
    Text over 239 bytes is cut (``flags`` ``text_truncated``). The ring
    keeps the last 4096 records (``gap`` / ``lost`` after that); empty it
    with ``emu_bplog_clear``.

    Args:
        channel: ``cputrack``, ``iorqlog``, ``intlog``, ``hwlog``,
            ``marklog``, ``eventlog``, ``audio_psg_writes``,
            ``audio_levels``, ``audio_frames``, ``ramlog`` (RAM write
            log, see ``emu_ramlog_start``) or ``bplog`` (breakpoint
            action output).
        cursor: ``next_cursor`` of the previous page (takes precedence over
            ``start``).
        start: ``"oldest"``, ``"newest"`` (last ``limit`` records) or
            ``"seq:N"``.
        limit: Max rows per page (1-5000); with ``raw_b64`` the record
            count (0 = as many as fit in 1 MiB).
        format: ``"rows"`` (decoded) or ``"raw_b64"`` (raw records, no
            filter; ``record_size`` and ``format_version`` describe them).
        columns: Subset of the channel's columns (default all).
        filter: Optional keys ``pc_from``/``pc_to`` (cputrack), ``port``
            (<= 0xFF matches the low byte), ``dir`` (``in``/``out``),
            ``type`` (``iorq``, ``mreq_mapped``, ``iorq_unconnected``)
            (iorqlog), ``chip``/``sub`` (hwlog), ``marker`` (marklog id),
            ramlog: ``pc_from``/``pc_to`` (writing instruction),
            ``addr_from``/``addr_to`` (CPU address), ``space``, ``src``,
            ``all`` (also writes that did not change the cell or were
            dropped under ROM - hidden by default),
            bplog: ``pc_from``/``pc_to`` (``insn_pc``), ``bp`` (breakpoint
            id, or its exact name as a string), ``kind`` (``log`` or
            ``stop``),
            ``channels`` (list of channel names such as ``"ctc0"``,
            ``"psg0_1"``; audio_levels, audio_psg_writes), ``reg``
            (``tone_lo``, ``tone``, ``volume``, ``noise``; audio_psg_writes),
            ``t_from``/``t_to`` (channels with ``t``), cputrack format 3:
            register columns (``af``, ``bc``, ``de``, ``hl``, ``ix``,
            ``iy``, ``sp``, ``wz``, ``i``, ``r``, ``iff1``, ``iff2``,
            ``im``, ``halted``)
            with a value (number or ``"0x..."`` string) or ``[lo, hi]``,
            applied to the state chosen by ``regs`` - e.g.
            ``{"hl": "0xC000"}`` with ``regs="after"`` finds where HL
            became C000h.
        regs: cputrack: ``"after"`` (default) or ``"before"`` - which state
            the register columns and filters show.
        max_chars: Character budget of a ``rows`` page (1000-45000); the
            whole response stays within it.
        max_scan: Max records examined per call; when exhausted the page
            returns ``scan_exhausted: true`` and a cursor to continue.

    Returns:
        JSON with ``channel``, ``segment``, ``first_seq``, ``next_seq``,
        ``live``, ``truncated``, ``lost``, ``gap``, ``scanned``,
        ``matched``, ``scan_exhausted``, ``page_full``, ``end_of_data``,
        ``columns`` + ``rows`` (or ``record_size``, ``format_version``,
        ``from_seq``, ``count``, ``data_b64``) and ``next_cursor``; or
        ``{"error": "..."}``.
    """
    err = _trace_read_validate_channel(channel)
    if err is not None:
        return json.dumps({"error": err})
    data: dict[str, Any] = {"channel": channel, "limit": limit,
                            "format": format, "max_chars": max_chars,
                            "max_scan": max_scan}
    if cursor:
        data["cursor"] = cursor
    else:
        data["from"] = start
    if columns:
        data["columns"] = list(columns)
    if filter:
        data["filter"] = dict(filter)
    if regs and regs != "after":
        data["regs"] = regs
    resp = await _send_request("trace_read", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "trace_read failed")})
    return json.dumps(_data_or_error(resp))


# === video-capture Task 15 - Video recording Tools (5 + 1) ===========
#
# Lossless gameplay video recording (all builds: MZ-800, MZ-700 PAL/NTSC,
# MZ-1500): ZMBV AVI + 48 kHz PCM
# plus a ``<name>.cuts.json`` sidecar (segments, markers, state events).
# Task 18 added ``emu_videorec_timebase`` (emulated / real-time timebase).
# All six tools map 1:1 to the C dispatch commands ``videorec_*`` (dispatch.c), which run
# on the emulator thread via ``DBGAPI_CMD_VIDEOREC``. Every success reply
# carries the full recording status (see ``emu_videorec_status``).
#
# The complete agent workflow (start, play via send_keys, markers,
# snapshot retake, stop, export to MP4) is documented in ONE place:
# ``emulator://docs/videorec_workflow`` (docs/agent/videorec_workflow.md).

#: Poll interval (seconds) of ``emu_videorec_stop(wait=True)``.
_VIDEOREC_POLL_S = 0.1


@mcp.tool()
async def emu_videorec_start(path: str = "", frames: NumInt = 0) -> str:
    """Start lossless video recording of the emulated screen + sound (any build).

    The target file is created immediately (errors such as a missing
    directory are reported right away); the recording itself begins at the
    end of the next emulated frame - while the emulation is paused it stays
    ``start_pending`` until you run it (e.g. ``emu_run(frames=N)``). The
    frame on which the start is processed is not recorded. Recording counts
    EMULATED frames (50 per second; 60 on MZ-700 NTSC and MZ-1500 - see
    ``fps`` in the status), so the emulation speed (MAX SPEED,
    pauses between tool calls) does not affect the video.

    Args:
        path: Target ``.avi`` on the emulator host (absolute path
            recommended; an existing file is overwritten). Empty = generated
            name ``<platform>_YYYYMMDD_HHMMSS.avi`` (``mz800_...``,
            ``mz700_...``, ``mz1500_...``) in the configured output
            directory (never overwrites an existing recording).
        frames: Auto-stop after this many recorded frames (0 = no limit).
            The emulator keeps running after the auto-stop.

    Returns:
        JSON status (see ``emu_videorec_status``) plus ``start_requested``
        and ``stop_after_frames``, or ``{"error": "..."}`` (e.g. recording
        already running, cannot create the file).

    See ``emulator://docs/videorec_workflow`` for the full workflow.
    """
    # bool je v Pythonu podtřída int - True by se tiše stalo frames=1.
    if isinstance(frames, bool) or not isinstance(frames, int) or frames < 0:
        return json.dumps({"error": "frames must be an integer >= 0"})
    data: dict[str, Any] = {"frames": frames}
    if isinstance(path, str) and path:
        data["path"] = path
    resp = await _send_request("videorec_start", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_start failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_videorec_stop(wait: bool = True, timeout_s: float = 30.0) -> str:
    """Stop video recording and (by default) wait until the files are complete.

    The stop is executed at the end of the next emulated frame, or at once
    while the emulation is paused. A pending (not yet started) recording is
    cancelled and its file deleted (``start_cancelled``). Finalizing the AVI
    index and writing the ``.cuts.json`` sidecar runs on a background writer
    thread; with ``wait=True`` this tool polls ``videorec_status`` until the
    ``saved`` (or ``failed``) event arrives.

    Args:
        wait: Wait for the ``saved`` / ``failed`` event (default True).
        timeout_s: Maximum wait in seconds (default 30).

    Returns:
        JSON status plus ``stop_requested``; with ``wait`` also ``saved``
        (bool) - ``true`` when the recording was written successfully, then
        ``path`` / ``sidecar`` point to the finished files and
        ``recorded_frames`` is the number of frames in the recording (the
        status itself is already ``idle`` with ``frames`` = 0). On timeout
        ``saved`` is ``false`` and ``warning`` explains it. ``{"error": ...}``
        when no recording is running.
    """
    resp = await _send_request("videorec_stop")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_stop failed")})
    data = _data_or_error(resp)
    if not wait or "error" in data or data.get("start_cancelled"):
        return json.dumps(data)
    seq0 = (data.get("last_event") or {}).get("seq", 0)
    deadline = asyncio.get_running_loop().time() + max(0.0, float(timeout_s))
    while True:
        st_resp = await _send_request("videorec_status")
        st = _data_or_error(st_resp)
        if "error" in st:
            return json.dumps(st)
        ev = st.get("last_event") or {}
        if (st.get("state") == "idle" and ev.get("seq", 0) > seq0
                and ev.get("kind") in ("saved", "failed")):
            st["stop_requested"] = True
            st["saved"] = ev.get("kind") == "saved"
            # Po uložení je stav IDLE (frames = 0); počet snímků nese událost.
            st["recorded_frames"] = ev.get("frame", 0)
            return json.dumps(st)
        if asyncio.get_running_loop().time() >= deadline:
            st["stop_requested"] = True
            st["saved"] = False
            st["warning"] = ("timed out waiting for the recording to be "
                             "saved; poll emu_videorec_status")
            return json.dumps(st)
        await asyncio.sleep(_VIDEOREC_POLL_S)


@mcp.tool()
async def emu_videorec_pause(paused: Optional[bool] = None) -> str:
    """Record-pause: keep emulating but stop writing frames (or resume).

    Takes effect at the end of the next emulated frame. Pausing closes the
    current segment of the recording, resuming opens a new one (the export
    joins segments with the configured transition, e.g. a fade).

    Args:
        paused: ``true`` = pause recording, ``false`` = resume, omitted /
            ``null`` = toggle. Explicit values are idempotent.

    Returns:
        JSON status plus ``pause_requested`` and ``paused_target``, or
        ``{"error": ...}`` when no recording is running.
    """
    data: dict[str, Any] = {}
    if paused is not None:
        if not isinstance(paused, bool):
            return json.dumps({"error": "paused must be a boolean or null"})
        data["paused"] = paused
    resp = await _send_request("videorec_pause", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_pause failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_videorec_marker(label: str = "") -> str:
    """Add a marker (chapter) at the current position of the recording.

    The marker gets the index of the next recorded frame and is stored in
    the ``.cuts.json`` sidecar; the export turns markers into YouTube
    chapters. A retake (loading a snapshot taken during this recording)
    discards markers at or after the snapshot point.

    Args:
        label: Marker text; empty = ``"Marker at frame N"``.

    Returns:
        JSON status plus ``marker_requested`` and ``label`` (the label
        actually used), or ``{"error": ...}`` when no recording is running
        (also right after ``emu_videorec_start`` before any frame ran).
    """
    data: dict[str, Any] = {}
    if isinstance(label, str) and label:
        data["label"] = label
    resp = await _send_request("videorec_marker", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_marker failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_videorec_timebase(timebase: str) -> str:
    """Switch the recording timebase: emulated time or real time.

    ``emulated`` (default): every emulated frame is one video frame (turbo
    and pauses do not change the video). ``realtime``: 50 (60 on MZ-700
    NTSC and MZ-1500) frames per second of wall-clock time with whatever was on the screen and the sound that
    went to the speaker - turbo plays fast, pauses follow the INI option
    ``realtime_pause``. Applies to the running recording (switching to real
    time within one frame period, back to emulated time at the end of the next emulated
    frame; each switch starts a new segment) and to the next start.
    It changes the persistent user setting (saved to the INI on exit, the
    same as the GUI switch) - on a shared instance switch back to
    ``emulated`` when done.
    Without an audio device (``--headless``, ``--mcp-pipe``) the real-time
    sound is rendered by the same SDL path without playing it.

    Args:
        timebase: ``"emulated"`` or ``"realtime"``.

    Returns:
        JSON status (see ``emu_videorec_status``) plus
        ``timebase_requested``, or ``{"error": ...}`` for an invalid value.
    """
    if timebase not in ("emulated", "realtime"):
        return json.dumps({"error": 'timebase must be "emulated" or "realtime"'})
    resp = await _send_request("videorec_timebase", {"timebase": timebase})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_timebase failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_videorec_status() -> str:
    """Return the video recording status.

    Returns:
        JSON ``{"supported": bool, "state": "idle"|"recording"|"paused",
        "start_pending": bool, "frames": int, "fps": int,
        "duration_s": float, "segment": int, "segment_open": bool,
        "bytes": int, "parts": int,
        "retake_mode": "off"|"discard"|"seam", "path": str|null,
        "sidecar": str|null, "last_error": str|null,
        "timebase": "emulated"|"realtime",
        "timebase_effective": "emulated"|"realtime",
        "rt_activity": "off"|"live"|"frozen"|"skipping",
        "last_event": null | {"seq": int, "kind": "started"|"saved"|
        "failed"|"retake"|"seam", "frame": int, "path": str|null,
        "text": str}}``.

        ``frames`` counts recorded frames (after a retake it drops back to
        the snapshot point). ``path`` / ``bytes`` / ``parts`` describe the
        running or the last recording; ``path`` is the first AVI part
        (long recordings continue in ``<name>_002.avi``, ...).
        ``retake_mode`` is the mode of the running recording (without a
        recording: the setting the next start will use); ``discard``
        rewinds the recording when a snapshot taken during it is loaded.
        ``timebase`` is the requested timebase (see ``emu_videorec_timebase``),
        ``timebase_effective`` the one in use right now (``realtime`` with
        ``realtime_speed = emulated_when_fast`` falls back to ``emulated``
        while the speed is not 100 %); ``rt_activity`` tells whether real-time
        recording writes live frames, frozen frames (paused emulation) or
        skips.
    """
    resp = await _send_request("videorec_status")
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "videorec_status failed")})
    return json.dumps(_data_or_error(resp))


# === V1.A.7 - Profiler Tools (5) =====================================
#
# Profiler V1 (per-function CPU profiler) je v master mz800new mergnut
# spolu s Callstack V1 (= listener API). Tato fáze vystavuje 5 control +
# inspection Tools nad existujícím Profiler V1 backendem.
#
# Performance pozn.: aktivní profiler má measurable hot-path overhead
# (= callstack listener fan-out + hash mapa update + parallel stack push/
# pop per CALL/RST/IRQ/NMI). Po dokončení měření doporučeno volat
# emu_profiler_stop. Když nikdo neregistroval listener, fan-out je nulový
# (= žádný if-active check v Z80 step).
#
# Profiler Resource (= 'emulator://profiler/...') je ponechán pro V1.D.
# EVENT subscribe pro profiler aktualizace je V1.D / V2.


@mcp.tool()
async def emu_profiler_start() -> str:
    """Start CPU profiler recording (per-function call counts and
    exclusive/inclusive Z80 cycles). Built on top of Callstack V1
    listener API.

    Activating the profiler also activates the callstack subsystem
    if it was off (ownership tracked - profiler stop restores prior
    state).

    WARNING: Active profiler has measurable hot-path overhead
    (callstack listener fan-out + hash-map update on every CALL/
    RST/IRQ/NMI). Stop the profiler when not needed.

    Returns:
        JSON ``{"active": true}`` on success or ``{"error": "..."}``.
    """
    resp = await _send_request("profiler_start")
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "profiler_start failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_stop() -> str:
    """Stop CPU profiler recording.

    Aggregated data is preserved - the client may still call
    ``emu_profiler_get`` or ``emu_profiler_export`` afterwards. To
    discard data, call ``emu_profiler_reset``.

    Returns:
        JSON ``{"active": false}`` on success or ``{"error": "..."}``.
    """
    resp = await _send_request("profiler_stop")
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "profiler_stop failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_reset() -> str:
    """Clear all profiler aggregate data and reset the baseline cycle
    counter.

    The active flag is not changed - if profiler is recording, it
    keeps recording (new samples start from zero).

    Returns:
        JSON ``{"reset": true}`` on success or ``{"error": "..."}``.
    """
    resp = await _send_request("profiler_reset")
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "profiler_reset failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_export(path: str, format: str = "csv") -> str:
    """Export profiler aggregate data to a file.

    The export operation is read-only with respect to profiler state
    (snapshot + formatter, no reset, no recording change).

    Format details:
      * ``csv`` - UTF-8, LF line endings, locale-safe numeric format.
        Header row: ``addr,kind,calls,excl_cycles,incl_cycles,
        min_cycles,max_cycles,avg_cycles``.
      * ``json`` - ``{ "stats": {...}, "entries": [...] }`` object.

    Args:
        path: Output filesystem path. Parent directory must exist.
        format: ``"csv"`` (default) or ``"json"``.

    Returns:
        JSON ``{"path": "...", "format": "csv"|"json",
        "entry_count": <int>}`` on success or ``{"error": "..."}``.
    """
    if not isinstance(path, str) or not path:
        return json.dumps({"error": "path must be a non-empty string"})
    if format not in ("csv", "json"):
        return json.dumps({"error": "format must be 'csv' or 'json'"})
    resp = await _send_request("profiler_export",
                                 {"path": path, "format": format})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "profiler_export failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_get(limit: NumInt = 50) -> str:
    """Get the current profiler aggregate inline (no file export).

    The returned ``entries`` array is taken from the hash-map in
    arbitrary order - the client is expected to sort it (typically by
    ``excl_cycles`` descending) according to its needs. ``limit`` only
    bounds the number of returned entries; total entry count is
    available in the response.

    Args:
        limit: Maximum number of entries to return (1..1000,
            default 50).

    Returns:
        JSON ``{"active": bool, "entry_count": int, "limit": int,
        "total_cycles_64": int, "total_calls": int,
        "irq_entries": int, "unmatched_returns": int,
        "max_depth_reached": int, "overflow_count": int,
        "entries": [{"addr": int, "kind": str, "calls": int,
                     "excl_cycles": int, "incl_cycles": int,
                     "min_cycles": int, "max_cycles": int,
                     "avg_cycles": int}, ...]}``
        on success or ``{"error": "..."}`` on failure.

        ``kind`` is one of ``call``, ``rst``, ``irq_im0``,
        ``irq_im1``, ``irq_im2``, ``nmi``, ``synthetic``.
    """
    if not isinstance(limit, int) or limit < 1 or limit > 1000:
        return json.dumps({"error": "limit must be in range 1..1000"})
    resp = await _send_request("profiler_get", {"limit": limit})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "profiler_get failed")})
    return json.dumps(_data_or_error(resp))


# === V1.B.1 - Media Tools (5) ========================================
# Sjednocený přístup k media operacím: CMT pásek, FDC, QD, IDE8 a GIDE HDD a
# raw memory load. Slot konvence: "cmt" | "fdc0_fd0".."fdc0_fd3" |
# "fdc1_fd0".."fdc1_fd3" | "qd" | "ide8" | "gide0" | "gide1".
# Pro CMT (load_mzf) je dostupná i CMT-hack instant variantra (= obejde
# tape emulation, nahraje přímo do RAM).


@mcp.tool()
async def emu_media_load_mzf(path: str = "", bytes_b64: str = "") -> str:
    """Load an MZF program via the CMT hack (instant load into RAM,
    bypasses cassette emulation). Loads BOTH the 128-byte header and the
    full program body into RAM at the MZF load address (LOAD_ADDR).

    Provide exactly one of ``path`` or ``bytes_b64``. The MZF file is
    parsed by the cmthack subsystem: the header is read into the standard
    Sharp tape header buffer (0x10F0), the body is then placed at the
    load address from the MZF header. No tape playback is simulated.

    This is a load-only primitive: it does NOT set PC or SP and restores
    the CPU scratch registers (HL/BC/AF) it uses. Use ``emu_media_run_mzf``
    to load and start execution.

    SIDE EFFECT: For programs whose load address is below 0x1000 the lower
    ROM (0x0000-0x0FFF) is temporarily unmapped during the body write so
    the program lands in RAM (otherwise it would be written under ROM and
    lost). The original memory map is restored after the load completes,
    so there is no lasting banking side effect.

    Args:
        path: Filesystem path to a .mzf file.
        bytes_b64: Inline base64-encoded MZF content (server decodes to
            a temporary file before passing to the emulator).

    Returns:
        JSON ``{"ok": true, "load_addr": int, "exec_addr": int,
        "size": int, "result_code": int}`` on success (``load_addr`` =
        MZF fstrt, ``exec_addr`` = MZF fexec, ``size`` = body length).
        ``{"error": "..."}`` on failure (file cannot be opened / invalid
        header / body load failed) - no false success is returned.
    """
    has_path = bool(path)
    has_b64 = bool(bytes_b64)
    if has_path == has_b64:
        return json.dumps(
            {"error": "Provide exactly one of: path, bytes_b64"})
    args = {"path": path} if has_path else {"bytes_b64": bytes_b64}
    resp = await _send_request("media_load_mzf", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_load_mzf failed")})
    return json.dumps(_data_or_error(resp))


def _parse_mzf_header(raw: bytes) -> dict:
    """Parsuje 128-bajtovou MZF hlavičku.

    Návratová struktura:
      - ``file_type`` (int) - typ programu (1 = machine code, 2 = BASIC, ...)
      - ``filename`` (str) - Sharp ASCII filename, trimmed
      - ``file_size`` (int) - délka body bloku v bajtech
      - ``load_addr`` (int) - kam se body uloží do RAM
      - ``exec_addr`` (int) - kam se po LOAD skočí (= STRT)
    """
    if len(raw) < 0x18:
        return {"error": "MZF too short (need at least 24 bytes header)"}
    file_type = raw[0]
    filename = raw[1:0x11].rstrip(b" \x00\r").decode("ascii", errors="replace")
    file_size = raw[0x12] | (raw[0x13] << 8)
    load_addr = raw[0x14] | (raw[0x15] << 8)
    exec_addr = raw[0x16] | (raw[0x17] << 8)
    return {
        "file_type": file_type,
        "filename": filename,
        "file_size": file_size,
        "load_addr": load_addr,
        "exec_addr": exec_addr,
    }


@mcp.tool()
async def emu_media_run_mzf(path: str = "", bytes_b64: str = "",
                            bootstrap: bool = True, device: str = "") -> str:
    """Load an MZF program AND start executing it from the MZF EXEC
    address.

    With ``bootstrap=True`` (default) the emulator is RESET and the
    program is started exactly like the CLI option ``--run-mzf``: the
    machine is put into the state the ROM leaves it in after loading a
    program from tape (CPU registers incl. IM 1, DI and SP=0x10F0, 8255,
    8253 CTC, Z80 PIO, PSG, GDG, VRAM, monitor work area in RAM, the
    jump register the platform ROM passes to the program, BC = device
    code), then PC = exec address. Of the CPU registers only these are
    set like the ROM: BC, the jump register (HL on MZ-700 and MZ-1500,
    IX on MZ-800), SP, IM 1 and DI; the others are not (a comparison
    found AF, and on MZ-800 HL and the alternate DE' and HL', on MZ-700
    DE, different from the ROM). The reset is the same as ``emu_reset``, so the result
    does not depend on what ran in the emulator before. The pause state
    is kept: if the emulation was paused, the program waits at its first
    instruction. The file is checked before the reset - a missing,
    unreadable or truncated file returns an error and does NOT reset the
    machine.

    With ``bootstrap=False`` this is the older composite without a reset:
    ``emu_media_load_mzf`` + ROM disconnect via ``emu_io_write`` on ports
    0xE0/0xE1 + ``emu_set_register`` PC=exec_addr. Nothing else is
    initialised: interrupt mode, IFF, Z80 PIO, CTC, palette and all other
    state stay whatever the previous program left there, so a program can
    behave differently than after a real tape load (e.g. no interrupts).

    WARNING: Both variants are destructive. Save a snapshot beforehand if
    you need to recover the previous state.

    BC is the code of the device the program was "loaded" from (a ROM
    passes it; some programs, for example the BASIC 1Z-016, choose their
    default device by it): the setting 'CMT/run_mzf_device' (default
    cmt: 0100h, on MZ-700 0000h, as the ROM leaves it after a tape load),
    or ``device`` for this call only.

    Provide exactly one of ``path`` or ``bytes_b64``. The MZF header is
    parsed client-side (Python) to report the header fields.

    Args:
        path: Filesystem path to a .mzf file.
        bytes_b64: Inline base64-encoded MZF content.
        bootstrap: True = reset + ``--run-mzf`` bootstrap (defined state),
            False = load into the running machine and jump (no reset).
        device: Only with ``bootstrap=True``: the device code in BC for
            this start, without changing the setting - cmt (0100h, on
            MZ-700 0000h), fd (0200h), qd (0300h), rd or sram (0000h),
            case-insensitive, or a number 0-65535 ("512", "0x0200",
            "0200h"; a decimal number without leading zeros, "0200" is
            an error). Empty = the setting. An invalid value is an error
            and the machine is not reset.

    Returns on success:
      ``{"loaded": true, "header": {file_type, filename, file_size,
         load_addr, exec_addr}, "bootstrap": bool, "reset": bool,
         "pc_set_to": int}``; with ``bootstrap=True`` also ``"device"``
         (the choice used: ``device`` normalised, or the setting) and
         ``"bc"`` (BC the program starts with); with ``bootstrap=False``
         also ``"rom_disconnected": true``.

    Returns on error:
      ``{"error": "..."}``. With ``bootstrap=False`` the partial
      operations performed before the error are NOT rolled back.
    """
    has_path = bool(path)
    has_b64 = bool(bytes_b64)
    if has_path == has_b64:
        return json.dumps(
            {"error": "Provide exactly one of: path, bytes_b64"})

    # Klient-side header parse (= rychlé, bez round-tripu)
    try:
        if has_path:
            with open(path, "rb") as f:
                raw = f.read(128)
        else:
            import base64
            raw = base64.b64decode(bytes_b64)[:128]
    except Exception as e:
        return json.dumps({"error": f"MZF read failed: {e}"})

    hdr = _parse_mzf_header(raw)
    if "error" in hdr:
        return json.dumps(hdr)
    exec_addr = hdr["exec_addr"]
    args = {"path": path} if has_path else {"bytes_b64": bytes_b64}
    if device and not bootstrap:
        return json.dumps(
            {"error": "device applies only with bootstrap=True"})

    if bootstrap:
        # Reset + bootstrap jako CLI --run-mzf, celé v emulátoru v jednom
        # příkazu (soubor i device ověří emulátor před resetem).
        if device:
            args["device"] = device
        resp = await _send_request("media_run_mzf", args)
        if not resp.get("success", False):
            return json.dumps(
                {"error": resp.get("error", "media_run_mzf failed"),
                 "header": hdr})
        data = resp.get("data") or {}
        return json.dumps({
            "loaded": True,
            "header": hdr,
            "bootstrap": True,
            "reset": True,
            "pc_set_to": exec_addr,
            "device": data.get("device"),
            "bc": data.get("bc"),
        })

    # Varianta bez resetu: 1. Load MZF body do RAM
    resp = await _send_request("media_load_mzf", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_load_mzf failed"),
             "header": hdr})

    # 2. Odpoj dolní + horní ROM (= GDG 0xE0/0xE1 bits per knowledge base)
    for port in (0xE0, 0xE1):
        r = await _send_request("io_write", {"port": port, "value": 0})
        if not r.get("success", False):
            return json.dumps(
                {"error": f"io_write port={port:#x} failed",
                 "header": hdr,
                 "loaded": True})

    # 3. Skoč na MZF EXEC
    r = await _send_request("set_register",
                            {"reg": "PC", "value": exec_addr})
    if not r.get("success", False):
        return json.dumps(
            {"error": "set_register PC failed",
             "header": hdr,
             "loaded": True,
             "rom_disconnected": True})

    return json.dumps({
        "loaded": True,
        "header": hdr,
        "bootstrap": False,
        "reset": False,
        "rom_disconnected": True,
        "pc_set_to": exec_addr,
    })


@mcp.tool()
async def emu_media_load_binary(path: str, addr: NumInt) -> str:
    """Load raw binary data from a file to Z80 memory at the given
    address. WARNING: destructive operation - bytes are written through
    the banking-aware path but no region checks apply, so ROM-shadow RAM,
    video memory or any other mapped region in the current bank may be
    overwritten.

    Unlike ``emu_media_load_mzf`` this does NOT parse the MZF header -
    it writes raw bytes directly. Useful for loading raw assembly output
    or fragments. The write stops at the 64 KB boundary if the file is
    larger than the remaining address space.

    Args:
        path: Filesystem path to a binary file.
        addr: Z80 memory address to load at (0..65535).

    Returns:
        JSON ``{"ok": true, "addr": int, "size": int,
        "result_code": int}`` on success or ``{"error": "..."}`` on
        failure.
    """
    if not path:
        return json.dumps({"error": "path is required"})
    if not isinstance(addr, int) or addr < 0 or addr > 65535:
        return json.dumps({"error": "addr must be in range 0..65535"})
    resp = await _send_request(
        "media_load_binary", {"path": path, "addr": addr})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_load_binary failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_media_insert(
    slot: str,
    path: str = "",
    bytes_b64: str = "",
    ro: bool | None = None,
    discard_unsaved: bool = False,
    expected_state_rev: NumInt | None = None,
on_history_change: Optional[str] = None,
) -> str:
    """Insert a media image into a peripheral slot. WARNING: if the slot
    already has a mounted image, it is automatically unmounted before
    the new image is attached (no prompt - silent replace).

    Slot values:
        cmt          - CMT cassette tape (.tmz, .tzx, .mzf, .m12, .mzt, .tap, .wav, .wave)
        fdc0_fd0..3  - WD279x FDC0 (standard, ports 0xD8-0xDF) drive 0..3 (.dsk)
        fdc1_fd0..3  - WD279x FDC1 (secondary, ports 0x58-0x5F) drive 0..3 (.dsk)
        qd           - MZ-1F11 Quick Disk image (.mzq or .qdf; a file that
                       starts with "-QD format-" is a QDF, any other an
                       MZQ: a QDF is a whole track the drive reads and
                       writes as it is, ``ro`` protects it like an MZQ);
                       the file must exist. If the drive is not connected as MZ-1F11
                       (default: Unicard boot loader), it is switched like
                       the MZ-1F11 menu choice (Unicard boot loader is
                       disconnected from the QD) and the response has
                       ``"switched_to_mz1f11": true``.
        ide8         - IDE8 master HDD image (.img)
        rrd11        - RRD 1.1, complete 2 MiB RAW image (path only)
        gide0, gide1 - disk of the GIDE card (experimental), master and
                       slave: a raw image of 512-byte sectors, 504 KiB to
                       128 GiB. An image that cannot be used leaves the
                       current disk in place. With the card disconnected a
                       ``path`` is stored and opened when the card is
                       connected (``emu_periph_attach`` kind 'gide'),
                       ``bytes_b64`` is refused. The ``path`` of a
                       temporary image from ``bytes_b64`` (see
                       ``emu_media_state``) is refused, too. Refused while
                       an input replay is recorded or played.

    Provide exactly one of ``path`` or ``bytes_b64``. The slot must be
    available in the current architecture build (e.g. FDC is only
    compiled on MZ-800). Slot 'cmt' takes only ``path``: the tape format
    is recognized by the file name extension, so ``bytes_b64`` is
    refused with an error (use ``emu_media_load_mzf`` or
    ``emu_media_run_mzf`` with ``bytes_b64`` for an MZF program).

    With ``path``, like a choice in the GUI, the image path of 'fdc*',
    'qd', 'ide8' and 'gide*' goes to the configuration and is written to the INI
    file when the emulator exits (not with ``--no-save-ini``); the next
    start inserts the image again (a connected Unicard switches the
    Quick Disk to its boot loader at every start instead, on purpose;
    switching the drive back to MZ-1F11 then inserts the saved image).
    The tape is not stored. With
    ``bytes_b64`` the image is decoded to a temporary file and the
    configuration does not change: the INI file keeps the image it had
    before, and the next start inserts that one.

    Args:
        slot: One of 'cmt' | 'fdc0_fd0'..'fdc0_fd3' |
            'fdc1_fd0'..'fdc1_fd3' | 'qd' | 'ide8' | 'gide0' | 'gide1'.
        path: Filesystem path.
        bytes_b64: Inline base64-encoded image (decoded to tmp file;
            not stored in the configuration; not for 'cmt'). Over the TCP
            transport a request line is limited to 8 MiB, that is an image
            of a little less than 6 MiB; give a larger one by ``path``.
        ro: Write protection like the menu toggle, for 'fdc*', 'qd'
            and 'gide*' only (no effect for 'cmt' and 'ide8'). Saved to the
            configuration with ``path``, only for the inserted image
            with ``bytes_b64`` (opening the image again, e.g. after a
            storage mode change, takes it from the configuration).
            Omitted: 'fdc*' and 'gide*' keep the drive's configured protection,
            'qd' is inserted without protection. An image file that is
            read-only, or already inserted in another drive, stays
            protected whatever ``ro`` says.
        discard_unsaved: 'fdc*' and 'qd' only. Replacing an inserted
            image saves its changes first; when they cannot be saved
            (read-only file, full disk, image file renamed) the command
            is refused with an error starting ``Unsaved changes:`` and
            nothing changes. ``true`` = discard the changes of this
            slot's image only and replace anyway (stderr gets a line).
            The response then has ``"discarded_unsaved": [str]``, the
            discarded media (``["FDD 0"]``, ``["Quick Disk"]``; ``[]`` =
            the changes were saved). An inserted image is also kept
            when the new file exists but cannot be opened (error
            ``... cannot be opened; the drive keeps its disk.``).
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"ok": true, "slot": str, "result_code": int}`` on
        success (slot 'qd' adds ``"switched_to_mz1f11": bool``) or
        ``{"error": "..."}`` on failure. Slot 'cmt' works like
        ``emu_cmt_open``: a file that cannot be opened leaves the inserted
        tape untouched, and ``warning`` is present with "Unsaved tape
        changes were discarded" (when the previous tape had unsaved changes
        or a recording was running) and the tape open warnings.
    """
    valid_slots = (
        "cmt",
        "fdc0_fd0", "fdc0_fd1", "fdc0_fd2", "fdc0_fd3",
        "fdc1_fd0", "fdc1_fd1", "fdc1_fd2", "fdc1_fd3",
        "qd", "ide8", "gide0", "gide1", "rrd11",
    )
    if slot not in valid_slots:
        return json.dumps(
            {"error": f"Invalid slot (allowed: {', '.join(valid_slots)})"})
    has_path = bool(path)
    has_b64 = bool(bytes_b64)
    if has_path == has_b64:
        return json.dumps(
            {"error": "Provide exactly one of: path, bytes_b64"})
    args = {"slot": slot}
    if ro is not None:
        # vynechané ro: disketa si nechá ochranu z INI (dispatch read_only_given)
        args["ro"] = ro
    if discard_unsaved:
        args["discard_unsaved"] = True
    if has_path:
        args["path"] = path
    else:
        args["bytes_b64"] = bytes_b64
    resp = await _send_request("media_insert", _with_rev(args, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_insert failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_media_eject(slot: str,
                          discard_unsaved: bool = False,
                          expected_state_rev: NumInt | None = None,
                          on_history_change: Optional[str] = None) -> str:
    """Eject a media image from the given slot. No-op if the slot is
    empty.

    Args:
        slot: One of 'cmt' | 'fdc0_fd0'..'fdc0_fd3' |
            'fdc1_fd0'..'fdc1_fd3' | 'qd' | 'ide8' | 'gide0' | 'gide1'
            (no slot while an input replay is recorded or played).
        discard_unsaved: 'fdc*' and 'qd' only. Ejecting saves the
            changes of the image first; when they cannot be saved
            (read-only file, full disk, image file renamed) the eject is
            refused with an error starting ``Unsaved changes:`` and the
            image and its changes stay. ``true`` = discard such changes
            of this slot's image and eject anyway (stderr gets a line);
            the response then has ``"discarded_unsaved": [str]``, the
            discarded media (``[]`` = the changes were saved).
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"ok": true, "slot": str}`` on success or
        ``{"error": "..."}`` on failure. Slot 'cmt' works like
        ``emu_cmt_eject``: ``warning`` "Unsaved tape changes were
        discarded" is present when the tape had unsaved changes or a
        recording was running.
    """
    valid_slots = (
        "cmt",
        "fdc0_fd0", "fdc0_fd1", "fdc0_fd2", "fdc0_fd3",
        "fdc1_fd0", "fdc1_fd1", "fdc1_fd2", "fdc1_fd3",
        "qd", "ide8", "gide0", "gide1", "rrd11",
    )
    if slot not in valid_slots:
        return json.dumps(
            {"error": f"Invalid slot (allowed: {', '.join(valid_slots)})"})
    eject_args: dict = {"slot": slot}
    if discard_unsaved:
        eject_args["discard_unsaved"] = True
    resp = await _send_request("media_eject",
                               _with_rev(eject_args, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_eject failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_media_state() -> str:
    """Get the current state of all media slots (CMT, FDC0 drives
    fdc0_fd0..3, FDC1 drives fdc1_fd0..3, QD, IDE8, GIDE disks
    gide0 and gide1). Slots that are not
    compiled into the current architecture build still appear in the
    response but with ``inserted=false`` and ``path=""``.

    ``path`` per slot: 'cmt' only the file name without the directory (the
    file the tape was opened from or last saved to; "" for a tape without
    a file), FDC drives and 'qd' the image path as it was given ("" when
    empty; 'qd' with the Unicard boot loader reports the loader image),
    'ide8' the opened image as it was given, without an image the INI
    value ``hdd0_filepath`` with ``inserted=false``.
    'gide0' and 'gide1' the opened image with ``inserted=true``; a disk
    the emulated program does not see (card disconnected, image that
    cannot be opened, disk detached by a snapshot load) has ``inserted=false`` and the configured path, inserting
    that path again opens it. They also have ``ro_requested``, the
    Read-only option; ``ro`` is the real protection of the opened image
    (also a file without write access or one another medium writes to).
    For an image inserted with ``bytes_b64`` ``ro_requested`` equals
    ``ro``: its protection was given by the insert, not by the option.

    ``ro_until_reset`` true: a replay ended and the returned floppy disks,
    Quick Disk, IDE8 and GIDE disks are write-protected (``ro`` true), because
    the machine is in the state of the replayed program. `emu_reset` ends it
    for all of them, `emu_media_insert` for the inserted one.

    ``ramdisk`` lists the RAM disk media (``device`` "mz1r18", "unicard"
    for the RAM disk of the Unicard card, "pezik_68", "pezik_e8") with the
    file on the host (``path``) and whether changes go to it (``file``):
    "written", "none" (not connected or without a file), "snapshot" (the
    backup file is detached after a snapshot load), "shared_file" (another
    medium writes to the same file, so this one keeps changes in memory
    only), "read_only" (card image read-only or Read-only SD).
    ``unicard_ramdisk_refused`` is the RAM disk image the card refused to
    attach because another medium writes to the file ("" = none).

    ``romdisk`` (MZ-800 only) is the ROM Disk: ``state`` "DISCONNECTED",
    "CONNECTED" (the user's image, read only; only with a usable image
    file) or "UNICARD" (the card's SROM loader), port ``base`` "F8" or
    "A8", the image file ``path``, ``image_size`` (image length: bytes read
    from the file, at most 65536; for an MZF file the converted image,
    9 + fsize) and the read ``pointer``. ``ipl`` tells whether the IPL loads
    the image by itself after a reset: ``boots`` and ``reason`` "boots",
    "no_image", "base_a8" (the IPL tries only 0F8h), "byte0" (byte 0 is not
    0A5h, the IPL goes on with the Quick Disk), "header_sum" or "data_sum"
    (the IPL stops with "SRAM:Check sum err"), "too_long" (FSIZE above
    80FFh, the IPL does not load all data), "fdc_first" (the IPL tries
    the floppy controller first and does not get to the ROM disk: with a
    disk in drive A it boots the disk, without one it shows "Make ready
    FD" and its menu); ``fsize``, ``fstrt``, ``fexec`` from the image
    header. ``fdc`` tells what the IPL floppy check sees after a reset:
    "none" (FDC0 not connected), "hidden" (a Unicard with firmware 0.37 and
    Hide empty floppy drive A hides it), "seen" or "unknown" (drive A
    holds a disk and the card hides the controller only with
    /unicard/fd0disabled.cfg on the SD card, which it has not read yet);
    "seen" and "unknown" give ``reason`` "fdc_first". ``image_reason`` is
    the reason from the image alone (as if no floppy controller were
    there; never "fdc_first").
    ``mzf`` is set when the image was converted from an MZF file (``name``,
    ``type``, ``size``, ``fstrt``, ``fexec``, ``fsize`` with ``padding``
    zero bytes up to a low byte of 0A5h, ``loader``, ``loader_addr``),
    otherwise null. ``loader`` true means the option ROMDISK/mzf_loader
    built an image with the emulator's loader: the IPL loads only the
    loader (``fsize`` 0A5h, ``ipl.fstrt`` and ``ipl.fexec`` =
    ``loader_addr``, 1200h or 0CF5Bh), and the loader reads the MZF header
    to 10F0h and the program to ``fstrt`` and starts ``fexec`` as after
    loading from tape (BC = 0100h, HL = 1200h, interrupts disabled).

    Returns:
        JSON ``{"count": int, "slots": [{"slot": str, "inserted": bool,
        "path": str, "ro": bool}, ...], "ramdisk": [{"device": str,
        "path": str, "file": str}, ...], "unicard_ramdisk_refused": str,
        "romdisk": {"state": str, "base": str, "path": str,
        "image_size": int, "pointer": int, "ipl": {"boots": bool,
        "reason": str, "image_reason": str, "fdc": str, "fsize": int,
        "fstrt": int, "fexec": int},
        "mzf": {...} | null}}`` on success or ``{"error": "..."}`` on
        failure.
    """
    resp = await _send_request("media_state")
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "media_state failed")})
    return json.dumps(_data_or_error(resp))


# === V1.B.2 - Platform + Config Tools (5 new tools) ==================
# Implementační poznámky:
#  * settings_set whitelistuje live-settable klíče v cfgmain INI.
#    Boot-time klíče (paths, snapshot defaults) vyžadují restart =
#    zde vráceno jako error.
#  * platform_set vrací error - mz700/mz800/mz1500 jsou separátní
#    binárky (= compile-time MZARCH). Klient se musí restartovat s
#    jinou exe.
#  * periph_attach / detach zapisují "active" BOOL do cfgmain a
#    vrací requires_restart=true (V1.B.2 = bez live re-init).


_VALID_SETTINGS_KEYS = (
    "AUDIO/volume_8253",
    "AUDIO/volume_psg0", "AUDIO/volume_psg1", "AUDIO/volume_psg2",
    "AUDIO/volume_psg3",
    "AUDIO/volume_psg1_0", "AUDIO/volume_psg1_1", "AUDIO/volume_psg1_2",
    "AUDIO/volume_psg1_3",
    "AUDIO/output_filter",
    "DISPLAY/forced_full_screen_redrawing",
    "DISPLAY/locked_window_aspect_ratio",
    "DISPLAY/custom_fps",
    "TRACE_CPUTRACK/pc_range_lo",
    "TRACE_CPUTRACK/pc_range_hi",
    "CMT/rec_autostop_s",
    "CMT/run_mzf_device",
    "CMTHACK/direct_save",
    "UNICARD/net_cable",
    "UNICARD/net_profile",
    "UNICARD/net_allow",
    "UNICARD/net_deny",
    "UNICARD/sd_min_free_mb",
    "UNICARD/boot_srom",
    "UNICARD/fdc_hide_empty",
    "ROMDISK/state",
    "ROMDISK/base",
    "ROMDISK/filepath",
    "ROMDISK/mzf_loader",
    "GIDE/connected",
    "GIDE/base",
    "GIDE/hdd0_filepath",
    "GIDE/hdd0_readonly",
    "GIDE/hdd1_filepath",
    "GIDE/hdd1_readonly",
)

_VALID_PLATFORM_KINDS = ("mz700", "mz800", "mz1500")
_VALID_PLATFORM_MODES = ("native", "compat")
# Statické druhy periferií; jiný neprázdný kind je id zařízení devbus
# (emu_get_devices) a ověří ho emulátor.
_VALID_PERIPH_KINDS = ("memext", "fdc", "qd", "ide8", "unicard", "gide", "gal5")


@mcp.tool()
async def emu_settings_set(key: str, value: str) -> str:
    """Set a live-settable emulator configuration value. WARNING: this
    mutates global emulator state and changes audio/video behaviour
    immediately, like the same change in the menu; the value is saved
    to the INI file on exit. Boot-time keys (paths, toolchain) are
    rejected - those require restarting the emulator with a different
    .ini file.

    Live-settable keys (no restart required):

        AUDIO/volume_8253           - 8253 CTC tone volume (0..MAX)
        AUDIO/volume_psg0..psg3     - PSG SN76489 channel volumes
        AUDIO/volume_psg1_0..psg1_3 - MZ-1500 second PSG channels
        AUDIO/output_filter         - bool, low-pass filter of the real
                                      MZ-800 audio output (346 Hz, default
                                      on; off = the previous brighter
                                      sound); switches without a click.
                                      Not in the MZ-700 emulators (that
                                      machine has no such filter)
        DISPLAY/forced_full_screen_redrawing - bool
        DISPLAY/locked_window_aspect_ratio   - bool
        DISPLAY/custom_fps                   - unsigned, 50..1000 (Custom
                                               frame rate mode)
        RRD11/flash_type            - am29f040, mx29f040 or sst39sf040.
                                     Changes the chip profile, preserves
                                     image bytes, and requires pause and idle Flash.
        RRD11/enabled, RRD11/readonly - bool, requires pause.
        RRD11/jumpers               - "jp3,options,chip_map" (decimal), or
                                     "default". Applies all jumpers atomically.
        RRD11/jp1 through jp11      - individual jumper, requires pause.
                                     JP3 uses 0..7, JP4..7 use 0..4, and
                                     other JP keys use 0 or 1. JP12 is read-only.
        FDC/controller             - wd279x or sfd800 on MZ-800.
                                     Applies on the next launch.
        FDC/wd279x_fdd0_readonly through wd279x_fdd3_readonly
                                   - bool, requires pause.
        TRACE_CPUTRACK/pc_range_lo - cputrack PC-range filter low bound (0..65535)
        TRACE_CPUTRACK/pc_range_hi - cputrack PC-range filter high bound (0..65535)
        CMT/rec_autostop_s         - stop a tape recording automatically after
                                     that many seconds of silence while the
                                     motor runs (0..600, 0 = off; applies
                                     from the next frame; set while an input
                                     replay is played, it holds only until
                                     the playback ends, then the value from
                                     before the playback is back)
        CMT/run_mzf_device         - device code in register BC when an MZF
                                     is started directly (emu_media_run_mzf,
                                     --run-mzf): cmt (default), fd, qd, rd /
                                     sram, or a number 0-65535 ("512",
                                     "0x0200", "0200h"; decimal without
                                     leading zeros, "0200" is an error);
                                     a name is stored in
                                     lower case, a number as written; applies
                                     from the next start
        CMTHACK/direct_save        - bool (default true): with the CMT hack
                                     on (Direct loading) and the deck not
                                     recording, a ROM SAVE stores the file
                                     at once as a new MZF block at the end
                                     of the tape and the ROM VERIFY compares
                                     memory with the open block; false = a
                                     ROM SAVE needs ``emu_cmt_record``.
                                     Only with the tape stopped and not
                                     during an input replay (else an
                                     error); applies at once (``direct_save``
                                     and ``direct_save_enabled`` in
                                     ``emulator://periph/cmt``)
        UNICARD/net_cable          - bool (default true): network cable of
                                     the Unicard card plugged in; false =
                                     unplugged, the card has no network.
                                     Not while an input replay is played
                                     (else an error), allowed while one is
                                     recorded; no cut of the step-back
                                     history (in its past it truncates
                                     the history like other changes);
                                     applies at once
        UNICARD/net_profile        - text (default "internet"): network
                                     profile of the card, one of internet,
                                     internet_lan, custom, loopback, all,
                                     off
        UNICARD/net_allow          - text (default ""): own allow rules,
        UNICARD/net_deny             own deny rules; comma separated
                                     ``target:port`` items (target IPv4,
                                     network with prefix or ``public``;
                                     port number, range or ``*``; at most
                                     64 items); deny wins over allow and
                                     the profile. All three: an invalid
                                     value is refused and nothing changes;
                                     not while an input replay is played,
                                     allowed while one is recorded;
                                     applies at once (connections the new
                                     rules refuse are closed)
        UNICARD/sd_min_free_mb     - unsigned MiB (default 1024, 0 = off):
                                     free space the card leaves on the
                                     host disk; writes growing files stop
                                     at the reserve and GETFREE reports
                                     the free space minus the reserve;
                                     applies at once
        UNICARD/boot_srom          - bool: older alias of ROMDISK/state
                                     UNICARD (true = UNICARD, false =
                                     DISCONNECTED when the state is
                                     UNICARD); not while an input replay
                                     is recorded or played
        UNICARD/fdc_hide_empty     - bool (default false): firmware
                                     uc3-0.37 hides an empty floppy drive
                                     A of the managed FDC (and drive A
                                     with unicard/fd0disabled.cfg on the
                                     SD) from the IPL like the real card,
                                     so the IPL goes on to the ROM disk;
                                     false = the card leaves the FDC
                                     alone. Applies at the next reset; not
                                     while an input replay is recorded or
                                     played
        ROMDISK/state              - DISCONNECTED (default) | CONNECTED |
                                     UNICARD (MZ-800 only): ROM Disk on
                                     ports 0F8h-0FAh or 0A8h-0AAh.
                                     CONNECTED = the user's image (read
                                     only), UNICARD = the Unicard 0.37
                                     SROM loader (needs a connected card
                                     with that firmware; loading applies
                                     at the next reset). On 0F8h the ROM
                                     Disk wins over MZ-1R18. CONNECTED
                                     needs a usable ROMDISK/filepath (set
                                     it first), otherwise an error and the
                                     state stays. Not while an input
                                     replay is recorded or played
        ROMDISK/base               - F8 (default) | A8: port base of a
                                     CONNECTED ROM Disk; the IPL boots by
                                     itself only from F8 and only an
                                     image whose byte 0 is 0A5h
        ROMDISK/filepath           - text: ROM Disk image file (at most
                                     64 KB are used). An MZF file (.mzf,
                                     .mzt, .m12, or recognised by its
                                     header) is converted to an image the
                                     IPL loads (see ``emu_media_state``
                                     ``romdisk.mzf``); an MZF the IPL
                                     cannot load is refused. An unusable
                                     file gives an error and an empty
                                     image and disconnects a CONNECTED
                                     ROM Disk
        ROMDISK/mzf_loader         - bool (default false): convert an MZF
                                     file with the emulator's loader (the
                                     IPL loads the loader, the loader
                                     loads the MZF as from tape; also MZF
                                     longer than 80A5h). The image is
                                     rebuilt from the file; a file that
                                     is not usable with the new value
                                     gives an error and disconnects a
                                     CONNECTED ROM Disk
        GIDE/connected             - bool (default false): the GIDE card
                                     (experimental IDE interface with a
                                     clock), like ``emu_periph_attach``
                                     kind 'gide'
        GIDE/base                  - port base of the card, always
                                     hexadecimal ("80", "0x80" or "80h"):
                                     10h, 20h, 30h, 40h, 80h (default),
                                     90h, B0h, on the MZ-700 also A0h;
                                     read back as "0x80". On a connected
                                     card the change is like switching the
                                     card off and on
        GIDE/hdd0_filepath         - text: disk image of the master and of
        GIDE/hdd1_filepath           the slave, like ``emu_media_insert``
                                     slots 'gide0' and 'gide1' with a
                                     path; "" ejects the disk; an unusable
                                     image gives an error and the current
                                     disk stays
        GIDE/hdd0_readonly         - bool (default false): Read-only option
        GIDE/hdd1_readonly           of the disk. It does not change an
                                     image inserted with ``bytes_b64``
                                     (insert it again with ``ro``), only
                                     the next one inserted. All six
                                     GIDE keys are refused while an
                                     input replay is recorded or played;
                                     otherwise they apply at once
        <ini_section>/<key>        - option of an MZ-700 expansion device
                                     (``emu_get_devices``); a keyword
                                     option takes the keyword, the
                                     response has ``applies``: "now" or
                                     "on_connect"

    Value is type-coerced server-side (unsigned: integer literal;
    bool: 'true'/'false' or '1'/'0'; text: passed as-is; float:
    decimal literal).

    Args:
        key: INI key in 'MODULE/element' format (case sensitive).
        value: string-encoded value.

    Returns:
        JSON ``{"key": str, "previous_value": str, "new_value": str,
        "type": str}`` (+ ``"applies"`` for a device option) on success or
        ``{"error": "..."}`` on failure.
    """
    if not key:
        return json.dumps({"error": "Missing required field: key"})
    if value is None:
        return json.dumps({"error": "Missing required field: value"})
    # Options of expansion devices ("<ini_section>/<key>" from
    # emu_get_devices) are validated by the emulator; other keys must be
    # in the static list.
    if key not in _VALID_SETTINGS_KEYS and "/" not in key:
        return json.dumps(
            {"error": "Key is not live-settable (allowed: "
                       + ", ".join(_VALID_SETTINGS_KEYS)
                       + ", or an expansion device option)"})
    resp = await _send_request(
        "settings_set", {"key": key, "value": str(value)})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "settings_set failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_settings_get(key: str) -> str:
    """Get the value of a configuration key from cfgmain INI.

    Any key registered by the emulator is readable (no whitelist for
    read access). Returns the string representation plus the element
    type (unsigned / bool / text / keyword / float). Use this before
    ``emu_settings_set`` to discover current value and type.

    ``value`` is the configured value (loaded at startup or written with
    ``emu_settings_set``); changes from the menu or other tools reach it
    only when the INI file is saved. ``live`` is the value the emulator
    is working with right now, present only for keys bound directly to
    a numeric variable (device connections and types, display
    settings), for 'CMT/run_mzf_device' and for the keys of the GIDE
    card including the image paths. Example: after switching the Quick Disk drive,
    'QDISK/mz1f11_type' keeps ``value`` 'UNICARD' while ``live`` is
    'STANDARD'.

    Args:
        key: INI key in 'MODULE/element' format (case sensitive).
              Example: 'AUDIO/volume_8253'.

    Returns:
        JSON ``{"key": str, "value": str, "type": str, "live": str}``
        (``live`` optional) on success or ``{"error": "..."}`` on
        failure.
    """
    if not key:
        return json.dumps({"error": "Missing required field: key"})
    resp = await _send_request("settings_get", {"key": key})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "settings_get failed")})
    return json.dumps(_data_or_error(resp))


# === BACKLOG D - emulation speed control ==============================
# Tool descriptions jsou anglicky - MCP wire protocol je locale-agnostic.


@mcp.tool()
async def emu_set_speed(
    mode: str, percent: NumInt = 100, step: NumInt = 0
) -> str:
    """Control the emulation speed (throttle / warp).

    Use case: let a long-running operation finish quickly without
    waiting in real time. Switch to ``max`` (warp / unthrottled) for a
    fast boot, tape/disk load or long computation, then switch back to
    ``normal`` (100%) once done. The current speed is also readable via
    the ``emulator://speed`` resource.

    This is a visible behaviour change and appears in the emulator's
    Activity log (MCP action).

    Args:
        mode: one of
            ``normal`` - run at 100% (real-time tempo, turns warp off),
            ``custom`` - run at an exact ``percent`` (turns warp off),
            ``max``    - warp / unthrottled run as fast as the host
                         allows (turns warp on),
            ``step``   - relative adjust of the custom percentage by
                         ``step`` (does not change the warp flag).
        percent: target percentage for ``mode=custom`` (1..4000,
            clamped by the core). Ignored for other modes.
        step: relative delta for ``mode=step`` (positive = faster,
            negative = slower, 0 = no-op). Ignored for other modes.

    Returns:
        JSON ``{"ok": bool, "mode": str, "current_percent": int,
        "max_speed": bool}`` echoing the resulting state.

    Note:
        ``emu_run(frames=N)`` waits for N frames; with ``max`` speed the
        frame counter advances faster, so a blocking ``emu_run`` finishes
        in less wall-clock time while remaining correct.
    """
    if not mode:
        return json.dumps({"error": "Missing required field: mode"})
    data: dict[str, Any] = {"mode": mode, "percent": percent, "step": step}
    resp = await _send_request("set_speed", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "set_speed failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_speed_step(delta: NumInt) -> str:
    """Adjust the custom emulation speed by a relative percentage.

    Convenience wrapper around ``emu_set_speed(mode="step", step=delta)``.
    Positive ``delta`` speeds up, negative slows down. Does not change the
    warp (max speed) flag. The result is visible in the Activity log.

    Args:
        delta: relative percentage delta (positive = faster, negative =
            slower).

    Returns:
        JSON ``{"ok": bool, "mode": str, "current_percent": int,
        "max_speed": bool}`` echoing the resulting state.
    """
    data: dict[str, Any] = {"mode": "step", "step": delta}
    resp = await _send_request("set_speed", data)
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "set_speed failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_platform_set(
    kind: str, mode: str = "", save_snapshot: str = ""
) -> str:
    """Switch to a different MZ platform. WARNING: runtime platform
    switch is NOT supported in V1.B.2 - mz700/mz800/mz1500 are
    separate binaries selected at compile time via MZARCH. This tool
    returns an error indicating which platform binary is currently
    active. To use a different platform, the user must restart the
    emulator with the corresponding executable.

    The ``mode`` and ``save_snapshot`` parameters are accepted for
    forward compatibility (V2 plan: persist snapshot before restart
    + spawn replacement binary), but they are currently ignored.

    Args:
        kind: Target platform - 'mz700' | 'mz800' | 'mz1500'.
        mode: Optional mode - 'native' | 'compat' (mz800 only).
              V1.B.2 ignores this.
        save_snapshot: Optional .mzs path. V1.B.2 ignores this.

    Returns:
        JSON ``{"ok": bool, "active_kind": str, "target_kind": str,
        "error": str}`` - ok=false when restart with different
        binary is required. ok=true (with ``no_op=true``) only when
        target equals the already active platform.
    """
    if kind not in _VALID_PLATFORM_KINDS:
        return json.dumps(
            {"error": "Invalid kind (allowed: "
                       + ", ".join(_VALID_PLATFORM_KINDS) + ")"})
    if mode and mode not in _VALID_PLATFORM_MODES:
        return json.dumps(
            {"error": "Invalid mode (allowed: "
                       + ", ".join(_VALID_PLATFORM_MODES) + ")"})
    args = {"kind": kind}
    if mode:
        args["mode"] = mode
    if save_snapshot:
        args["save_snapshot"] = save_snapshot
    resp = await _send_request("platform_set", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "platform_set failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_periph_attach(
    kind: str, options: dict | None = None, discard_unsaved: bool = False
) -> str:
    """Attach a peripheral to the running emulator. WARNING: this
    changes the emulated machine immediately, the same way as the
    HW & Devices menu (the choice is saved to the INI file on exit). Refused
    while a replay is being recorded or played back.

    Supported kinds and ``options.type`` values (first = default):

        memext - Memory expansion: 'pehu' | 'luftner' (default: the
                 current type). Attaching resets the bank map.
        fdc    - WD279x floppy controller: 'fdc0' (ports 0D8h-0DFh) |
                 'fdc1' (secondary, ports 58h-5Fh).
        qd     - Quick Disk drive: 'mz1f11' (.MZQ or .QDF image) | 'virtual' |
                 'unicard' (Unicard boot loader, needs Unicard).
        ide8   - 8-bit IDE disk: 'master' | 'slave'. Opens the configured
                 disk image (IDE8/hdd0_filepath, hdd1_filepath) and
                 creates it when missing.
        gide   - The GIDE card (experimental IDE interface with a clock) on
                 the port base GIDE/base; ``options`` are ignored. Opens
                 the images from GIDE/hdd0_filepath and hdd1_filepath; one
                 that cannot be opened is left out (``inserted: false`` in
                 ``emu_media_state``).
        unicard - The Unicard card, like Connect in the Unicard menu;
                 ``options`` are ignored, ``type`` returns the firmware id.
                 With the SD runtime check on and a runtime of another
                 firmware on the SD card the card stays disconnected (error).
        gal5   - Not emulated; always an error (kept for compatibility).
        <id>   - An expansion device of the MZ-700 core by its id from
                 ``emu_get_devices`` (e.g. a character generator or an
                 80-column card); ``options`` are ignored. Errors: unknown
                 id, conflict with a connected device (ports, MMIO range,
                 video hook), the device failed to connect, or expansion
                 devices are not available on this platform.

    A state that already holds is not applied again (``changed: false``).

    Args:
        kind: Peripheral kind.
        options: Optional ``{"type": str}`` with the variant or unit.
        discard_unsaved: ``qd`` and ``unicard`` only. Switching the drive
            type closes the inserted image and saves its changes first;
            when they cannot be saved the command is refused with an error
            starting ``Unsaved changes:`` and nothing changes. The same
            holds for ``unicard``: connecting the card takes over the
            Quick Disk with its image, disconnecting closes the card's
            disks in the FDD drives. ``true`` = discard those changes; the
            response then has ``"discarded_unsaved": [str]``
            (e.g. ``["Quick Disk"]``, ``["FDD 0"]`` or ``[]``).

    Returns:
        JSON ``{"ok": true, "kind": str, "type": str, "changed": bool,
        "requires_restart": false, "result_code": 0}`` on success or
        ``{"error": "..."}`` on failure. ``unicard`` adds ``"warning": str``
        when the card refused its RAM disk image because another medium
        already writes to the file, or when its RAM disk keeps changes in
        memory only (see ``ramdisk`` in ``emu_media_state``).
    """
    if not isinstance(kind, str) or not kind:
        return json.dumps(
            {"error": "Invalid kind (allowed: "
                       + ", ".join(_VALID_PERIPH_KINDS)
                       + ", or a device id from emu_get_devices)"})
    args: dict = {"kind": kind}
    if options:
        args["options"] = options
    if discard_unsaved:
        args["discard_unsaved"] = True
    resp = await _send_request("periph_attach", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "periph_attach failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_periph_detach(
    kind: str, options: dict | None = None, discard_unsaved: bool = False
) -> str:
    """Detach a peripheral from the running emulator. WARNING: same as
    ``emu_periph_attach`` - the change applies immediately like the
    HW & Devices menu and is saved to the INI file on exit.

    Args:
        kind: Peripheral kind or device id (same set as
              ``emu_periph_attach``).
        options: Optional ``{"type": str}`` selecting the unit for
                 ``fdc`` ('fdc0' | 'fdc1') and ``ide8`` ('master' |
                 'slave'); ignored for ``memext`` and ``qd``.
        discard_unsaved: ``qd`` and ``unicard`` only, as in
                 ``emu_periph_attach``: without it, detaching a Quick Disk
                 whose image has changes that cannot be saved, or a Unicard
                 card whose disk in an FDD drive has such changes, is
                 refused (``Unsaved changes: ...``).

    Returns:
        JSON ``{"ok": true, "kind": str, "type": str, "changed": bool,
        "requires_restart": false, "result_code": 0}`` on success or
        ``{"error": "..."}`` on failure.
    """
    if not isinstance(kind, str) or not kind:
        return json.dumps(
            {"error": "Invalid kind (allowed: "
                       + ", ".join(_VALID_PERIPH_KINDS)
                       + ", or a device id from emu_get_devices)"})
    args: dict = {"kind": kind}
    if options:
        args["options"] = options
    if discard_unsaved:
        args["discard_unsaved"] = True
    resp = await _send_request("periph_detach", args)
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "periph_detach failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_unicard_rkey(codes: list[NumInt] | None = None, clear: bool = False,
                           expected_state_rev: NumInt | None = None,
                           on_history_change: Optional[str] = None) -> str:
    """Put key codes into the remote key queue of the Unicard card (UC API RKEY 9Ch).

    On the real card the queue is filled by the card's shell (command
    ``KEY hh ...`` over the serial line or telnet, ``KEY CLR`` empties it);
    a program on the MZ that asks the card for keys reads one code per RKEY
    command (write 9Ch to port 50h, read port 51h; 00h = queue empty). The
    MZ keyboard itself is not affected: programs that read only the keyboard
    (games) do not see these keys. This tool does what the shell does. Only
    firmware uc3-0.37 has the queue (64 codes); codes that do not fit are
    not taken (``added`` < ``requested``). A reset of the MZ empties the
    queue. The codes are the program's own key codes (the card passes them
    unchanged).

    WARNING: User input simulation. The insertion is an input of the machine:
    an input replay records it (at a frame boundary while running, or in a
    pause at a frame boundary; refused in a pause between frame boundaries)
    and plays it back. Without ``codes`` and without ``clear`` the call only
    returns the queue state: that is a read, not an input (nothing is
    recorded, ``state_rev`` does not change, it works in any pause and in the
    past of the step-back history; ``expected_state_rev`` and
    ``on_history_change`` are refused there).

    Args:
        codes: Key codes 0..255 in queue order (at most 256 per call).
        clear: Empty the queue first (like ``KEY CLR``), then add ``codes``.
        expected_state_rev: perform the command only if the state revision
            still equals this value (see ``emulator://docs/state_revision``).
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (see
            ``emulator://docs/time_travel``).

    Returns:
        JSON ``{"cleared": bool, "requested": int, "added": int, "queued":
        int, "capacity": int, "state_rev": int}`` (no ``state_rev`` for the
        state query) or ``{"error": "..."}`` (Unicard not connected, a
        firmware without the queue: uc1-rev60, uc3-0.26).
    """
    codes = list(codes or [])
    if len(codes) > 256:
        return json.dumps({"error": "at most 256 codes per call"})
    for c in codes:
        if not isinstance(c, int) or c < 0 or c > 255:
            return json.dumps({"error": "codes must be integers 0..255"})
    if not codes and not clear:
        # Jen stav fronty: čtení (unicard_rkey_status), ne zásah do stroje.
        if expected_state_rev is not None or on_history_change is not None:
            return json.dumps({"error": "expected_state_rev and on_history_change need codes "
                                        "or clear (a call without them only reads the queue state)"})
        resp = await _send_request("unicard_rkey_status", {})
        if not resp.get("success", False):
            return json.dumps({"error": resp.get("error", "unicard_rkey_status failed")})
        return json.dumps(_data_or_error(resp))
    resp = await _send_request(
        "unicard_rkey",
        _with_rev({"codes": codes, "clear": bool(clear)}, expected_state_rev, on_history_change))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "unicard_rkey failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_qd_dir() -> str:
    """List the files on the Quick Disk in the drive (MZ-1F11 image mode).

    Reads the image as the drive holds it, unsaved changes included; nothing
    changes (a read: nothing is recorded, ``state_rev`` does not change). A
    QDF image is a track the drive reads and writes as it is; it is listed
    from that track (``from_qdf``, ``size`` = the whole QDF file).

    Returns:
        JSON ``{"path": str, "from_qdf": bool, "size": int, "formatted":
        bool, "count": int, "count_invalid": bool, "files": [{"index",
        "ftype", "name", "name_raw_hex", "fsize", "fstrt", "fexec",
        "body_size", "body_flag", "problems": [str]}], "protected_blocks":
        int, "check": {"blocks", "missing_blocks", "bad_pairs",
        "extra_blocks", "bad_tails", "extra_bad_tails", "truncated"},
        "space": {"free_bytes", "max_body", "files_left"} | null}``.
        ``formatted`` = the track starts with the count block (an unformatted
        disk has no files). ``count`` = the block count the ROM reads (two
        blocks per file); ``count_invalid`` = odd or above 254 (protected
        disks). ``name`` = the name up to 0Dh, Sharp MZ ASCII (European set)
        in UTF-8; ``name_raw_hex`` = all 17 name bytes unchanged.
        ``problems``: ``header_kind``, ``header_tail`` (bad CRC),
        ``body_missing``, ``body_kind`` (body flag not 05h), ``body_tail``,
        ``size_mismatch`` (header size differs from the body).
        ``protected_blocks`` = blocks after the counted range (copy
        protection, leftovers). Or ``{"error": "..."}``: Quick Disk not
        connected, drive in the virtual or Unicard mode, no image.
    """
    resp = await _send_request("qd_dir", {})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "qd_dir failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_qd_save_as(path: str, format: str) -> str:
    """Save a copy of the Quick Disk image as MZQ, QDF, or its original QD variant.

    The copy holds the image as the drive holds it, unsaved changes included.
    The inserted image, its file and its unsaved-changes state stay; the
    drive keeps working with its own file. An existing file at ``path`` is
    replaced. The file of the inserted image itself is refused (use
    ``emu_media_eject`` / save for that).

    A copy in the format of the inserted image (``mzq`` of an MZQ image,
    ``qdf`` of a QDF image) holds the drive's bytes unchanged, ``report``
    is null. ``mzq`` of a QDF image (``from_qdf``) converts the track, and
    ``report`` describes the conversion: MZQ keeps no gap lengths, blocks
    with a bad CRC (``bad_tails``) get a valid end, a block running past
    the end of the track (``dropped``) and non-zero bytes outside blocks
    (``stray_bytes``) are left out. ``qdf`` of an MZQ image writes the
    blocks with canonical gaps and a real CRC-16 (16 + 81 920 bytes); it
    fails when they do not fit on the track.

    Args:
        path: The new file, as the emulator process sees it (an absolute
            path is safest).
        format: ``"mzq"``, ``"qdf"``, or ``"qd"`` for a mounted .qd image.

    Returns:
        JSON ``{"path": str, "format": str, "size": int, "from_qdf": bool,
        "lossy": bool, "report": {"blocks_in", "blocks_out", "dropped",
        "extra_dropped", "bad_tails", "extra_bad_tails", "raw_blocks",
        "stray_bytes", "layout_differs"} | null}``. ``lossy`` = the
        conversion changed what a program on the disk can read (``*_extra``
        values after the counted range and ``stray_bytes`` do not count).
        ``report`` is null for a copy in the format of the image. Or
        ``{"error": "..."}``.
    """
    if format not in ("mzq", "qdf", "qd"):
        return json.dumps({"error": 'format must be "mzq", "qdf" or "qd"'})
    if not path:
        return json.dumps({"error": "path must not be empty"})
    resp = await _send_request("qd_save_as", {"path": path, "format": format})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "qd_save_as failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_qd_new_image(path: str, format: str = "mzq", formatted: bool = True) -> str:
    """Create a new Quick Disk image file (MZQ or QDF).

    The file is only written; nothing is inserted into the drive (use
    ``emu_media_insert`` with ``slot="qd"`` for that). An existing file at
    ``path`` is replaced. The file of the inserted image and a file another
    medium (floppy, RAM disk, the second Quick Disk drive of the Unicard)
    writes to are refused.

    ``formatted=True`` gives a disk as the monitor's QF command formats it
    (a count block with 0 files); MZQ is then 61 454 bytes of format padded
    with zeros to 82 958 bytes. ``formatted=False`` gives an empty track
    that the monitor must format first (QF); a blank QDF can be inserted
    and formatted like a blank MZQ. MZQ is always 82 958 bytes, QDF
    16 + 81 920 bytes.

    Args:
        path: The new file, as the emulator process sees it (an absolute
            path is safest).
        format: ``"mzq"`` (default) or ``"qdf"``.
        formatted: True (default) = formatted, False = blank.

    Returns:
        JSON ``{"path": str, "format": str, "formatted": bool}`` or
        ``{"error": "..."}``.
    """
    if format not in ("mzq", "qdf"):
        return json.dumps({"error": 'format must be "mzq" or "qdf"'})
    if not path:
        return json.dumps({"error": "path must not be empty"})
    resp = await _send_request("qd_new_image",
                               {"path": path, "format": format, "formatted": bool(formatted)})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "qd_new_image failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_devices() -> str:
    """List the expansion devices of the MZ-700 core and their state.

    Read-only. Expansion devices are optional cards of the real MZ-700
    (for example a programmable character generator or an 80-column
    card) emulated through one generic device interface. Each device has
    an ``id`` used as ``kind`` in ``emu_periph_attach`` /
    ``emu_periph_detach``, an INI section whose options are read and
    changed with ``emu_settings_get`` / ``emu_settings_set``
    (``"<ini_section>/<key>"``; the ``connected`` key is changed only by
    ``emu_periph_*``), and optional memory regions (``kind: "device"`` in
    ``emu_regions_list``). Details: ``emulator://docs/devices``.

    Returns:
        JSON ``{"platform_supported": bool, "devices": [{"id": str,
        "name": str, "connected": bool, "ini_section": str, "options":
        [{"key", "label", "type": "bool"|"keyword"|"unsigned", "value",
        "default", "apply": "live"|"connect", "keywords" | "min"/"max"}],
        "ports": [{"first", "last", "read", "write"}], "mmio": [{"first",
        "last", "when": ["mapped", "dram"]}], "regions": [{"name", "kind",
        "sub_id", "size", "writable"}], "video": {"glyph_source",
        "render_row"}, "outputs": [{"id", "title", "width", "height"}]}]}``.
        On MZ-800 and MZ-1500 ``platform_supported`` is false and
        ``devices`` is empty; a build without registered devices returns
        an empty list too.
    """
    resp = await _send_request("get_devices", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_device_screenshot(output: str = "", path: str = "",
                                format: str = "png",
                                want_data: bool = True) -> str:
    """Picture of an expansion device's own video output (a second monitor).

    Read-only. Some expansion devices drive their own monitor, separate
    from the computer's picture (for example the K&P 80 column card,
    output ``kp80``, 640x250 dots); ``emu_screenshot_save_to_file`` and
    the ``emulator://frame/screenshot`` resources show only the
    computer's picture. The output ids are listed in ``emu_get_devices``
    (``outputs[].id``). The picture is the last frame the device drew
    (the emulator redraws it at the end of an emulated frame, and at once
    when paused).

    Args:
        output: output id; empty = the first output of a connected device.
        path: write the PNG to this file on the server host instead of
            returning ``data_b64`` (only with ``format="png"``).
        format: ``png`` (default) or ``indexed`` - one byte per dot (the
            palette index, row by row from the top) plus ``palette``.
        want_data: false = omit ``data_b64`` (hash and counts only).

    Returns:
        JSON ``{"available": true, "output": str, "device": str, "width":
        int, "height": int, "pixel_aspect": float, "seq": int,
        "image_sha256": str, "lit_pixels": int, "format": "png" |
        "indexed", "byte_size": int, "data_b64": str | "path": str,
        "palette": ["#RRGGBB", ...] (indexed)}``. ``image_sha256`` hashes
        the RGBA picture (so the phosphor colour counts); ``lit_pixels``
        counts dots with a non-zero palette index; ``seq`` grows with
        every frame the device draws. ``{"available": false, "reason":
        str}`` when the device is not connected or has not drawn yet. An
        unknown ``output`` or no connected device with an output is an
        error. For the text on the K&P 80 screen read the region
        ``K&P 80 VRAM (2 KB)`` (see ``emulator://docs/devices``).
    """
    data: dict[str, Any] = {"want_data": bool(want_data)}
    if output:
        data["output"] = output
    if path:
        data["path"] = path
    if format:
        data["format"] = format
    resp = await _send_request("device_screenshot", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_chars_read(codes: list[NumInt] | None = None, first: NumInt | None = None,
                             last: NumInt | None = None, filter: str = "all", want_bytes: bool = True,
                             want_pixels: bool = True, want_cells: bool = True) -> str:
    """Bytes and dot colour indexes of MZ-1500 PCG characters, and where they are on the screen.

    Read-only. MZ-1500 only (other machines return an error). The emulator
    copies the three PCG planes, VRAM and the palette at a frame boundary
    while running (at once when paused); ``palette_stable`` false (with
    ``warning``) means the palette or port 0F0h changed during the read -
    pause the emulator for an exact result. See ``emulator://docs/pcg``.

    Args:
        codes: character codes 0 to 1023 (1 to 1024 codes, no repeats); give
            either ``codes`` or both ``first`` and ``last``.
        first: first code of a range 0 to 1023 (with ``last``).
        last: last code of the range (``first <= last``).
        filter: ``all`` (default), ``defined`` (some plane byte is not 0) or
            ``used`` (shown in a cell of the first 1000 with PCG enabled).
        want_bytes: return ``blue``, ``red``, ``green`` (default true).
        want_pixels: return ``pixels`` (default true).
        want_cells: return ``cells`` (default true).

    Returns:
        JSON ``{"count", "defined_count", "used_count", "chars": [{"code",
        "code_hex" ("0x04C"), "defined", "used", "use_count", "cells",
        "blue", "red", "green", "pixels"}], "running", "frame", "port_f0",
        "palette", "palette_stable", "warning"?}``. ``blue``, ``red``,
        ``green`` are 16 hex digits each (8 bytes from the top row of the
        character, planes 1, 2, 3); ``pixels`` are 8 rows of 8 digits 0 to 7
        (dot index = blue + 2 * red + 4 * green, first digit = left dot);
        ``cells`` are the screen cells 0 to 999 showing the character
        (cell = row * 40 + column). ``chars`` keep the order of ``codes``
        (ascending for a range); the counts count the returned characters.
        ``running`` = the emulator was running, ``frame`` = frame number of
        the copy, ``port_f0`` = port 0F0h (bit 0 PCG layer, bit 1 PCG over
        text), ``palette`` = the 8 entries of palette 0F1h.
    """
    data: dict[str, Any] = {"filter": filter, "want_bytes": bool(want_bytes),
                            "want_pixels": bool(want_pixels), "want_cells": bool(want_cells)}
    if codes is not None:
        data["codes"] = list(codes)
    if first is not None:
        data["first"] = first
    if last is not None:
        data["last"] = last
    resp = await _send_request("pcg_chars_read", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_screen_map(col: NumInt = 0, row: NumInt = 0, cols: NumInt = 40, rows: NumInt = 25,
                             format: str = "text", image: bool = False, layers: str = "all",
                             palette_mode: str = "machine", scale: NumInt = 2, transparent: bool = False,
                             path: str = "", want_data: bool = True) -> str:
    """Map of the MZ-1500 screen 40 x 25: PCG code, PCG enable, text character and attribute per cell.

    Read-only. MZ-1500 only (other machines return an error). Read at a
    frame boundary while running (at once when paused); ``palette_stable``
    false (with ``warning``) means the palette or port 0F0h changed during
    the read - pause for an exact result. Optionally returns a picture of
    the map composed by the same rule as the PCG Editor window (text,
    background and PCG with palette 0F1h and priority of port 0F0h; no
    raster effects in the middle of a frame). See ``emulator://docs/pcg``.

    Args:
        col: left cell column 0 to 39 (default 0).
        row: top cell row 0 to 24 (default 0).
        cols: rectangle width in cells (default 40); the rectangle must lie
            within 40 x 25.
        rows: rectangle height in cells (default 25).
        format: ``text`` (default; one string per row) or ``cells`` (one
            object per cell).
        image: also return a PNG picture of the rectangle (default false).
        layers: picture layers ``all`` (default), ``pcg`` or ``text``.
        palette_mode: ``machine`` (palette 0F1h, default) or ``identity``.
        scale: picture zoom 1 to 8 (default 2); a map dot is scale x scale.
        transparent: dots without a colour in the ``pcg`` layer get alpha 0
            (default false = opaque black).
        path: write the PNG to this file on the server host instead of
            returning ``data_b64``; a non-empty path makes the picture even
            without ``image``.
        want_data: false = no ``data_b64`` (size and hash only).

    Returns:
        JSON ``{"col", "row", "cols", "rows", "format", "pcg_layer",
        "priority" ("pcg_over_text" | "text_over_pcg"), "pcg_cells",
        "distinct_codes", "pcg_rows", "text_rows", "attr_rows" (text) |
        "cells" (cells), "image"?, "running", "frame", "port_f0", "palette",
        "palette_stable", "warning"?}``. Text rows: PCG code as 3 hex digits
        or ``---`` (PCG not enabled), text character and attribute as 2 hex
        digits, separated by one space. A cell object: ``{"cell", "col",
        "row", "text_code", "attr", "fg", "bg", "text_set2", "pcg_enabled",
        "pcg_code", "pcg_code_hex"}`` (``pcg_code`` is filled even when PCG
        is not enabled). ``pcg_cells`` and ``distinct_codes`` count cells with
        PCG enabled and their different codes in the rectangle. ``image``:
        ``{"format": "png", "width", "height", "byte_size", "image_sha256"
        (SHA-256 of the RGBA picture), "layers", "palette_mode", "scale",
        "transparent", "data_b64" | "path"}``, size (cols * 8 * scale) x
        (rows * 8 * scale).
    """
    data: dict[str, Any] = {"col": col, "row": row, "cols": cols, "rows": rows, "format": format,
                            "image": bool(image), "layers": layers, "palette_mode": palette_mode,
                            "scale": scale, "transparent": bool(transparent),
                            "want_data": bool(want_data)}
    if path:
        data["path"] = path
    resp = await _send_request("pcg_screen_map", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_sheet_png(sheet_width: NumInt = 32, sections: str = "000:1x1", view: str = "color",
                            palette_mode: str = "machine", scale: NumInt = 2, grid: bool = False,
                            transparent: bool = False, first: NumInt = 0, last: NumInt = 1023,
                            want_codes: bool = True, path: str = "", want_data: bool = True) -> str:
    """Sheet of MZ-1500 PCG characters as a PNG picture, with the code of every position.

    Read-only. MZ-1500 only (other machines return an error). The sheet is
    arranged like in the PCG Editor window: ``sections`` has the same form
    as the window's INI and the ``.mzpcg`` project (``sheet.sections``), for
    example ``000:1x1;040:2x2r;050:1x1``. The picture shows the smallest
    rectangle of sheet positions holding the codes ``first`` to ``last``;
    other positions in it are empty. Read at a frame boundary while running
    (at once when paused); ``palette_stable`` false (with ``warning``) means
    the palette or port 0F0h changed during the read. Prefer ``path`` - a
    full sheet as ``data_b64`` is large. See ``emulator://docs/pcg``.

    Args:
        sheet_width: sheet width in characters 2 to 128 (default 32).
        sections: sections of the sheet (default ``000:1x1``); each section
            starts at a 3 digit hex code and has a block rule ``1x1``,
            ``2x2r``, ``2x2c`` or ``c<W>,<H>,<sx>,<sy>``.
        view: ``color`` (default), ``blue``, ``red`` or ``green`` (one plane).
        palette_mode: ``machine`` (palette 0F1h, default) or ``identity``.
        scale: zoom 1 to 8 (default 2); a character dot is scale x scale.
        grid: 1 dot grid line between characters (default false).
        transparent: dots with index 0 and empty positions get alpha 0
            (default false = opaque black).
        first: first code of the range 0 to 1023 (default 0).
        last: last code of the range (default 1023, ``first <= last``).
        want_codes: return ``code_rows`` (default true).
        path: write the PNG to this file on the server host instead of
            returning ``data_b64``.
        want_data: false = no ``data_b64`` (size and hash only).

    Returns:
        JSON ``{"format": "png", "width", "height", "byte_size",
        "image_sha256" (SHA-256 of the RGBA picture), "data_b64" | "path",
        "sheet_width", "sheet_rows", "sections" (normalised), "rect": {"col",
        "row", "cols", "rows"}, "first", "first_hex", "last", "last_hex",
        "chars" (last - first + 1), "view", "palette_mode", "scale", "grid",
        "transparent", "code_rows", "running", "frame", "port_f0", "palette",
        "palette_stable", "warning"?}``. ``code_rows[k]`` lists the codes of
        sheet row ``rect.row + k`` (3 hex digits, ``---`` for an empty
        position or a code outside the range); position (c, k) of the
        rectangle starts at dot (c * (8 * scale + g), k * (8 * scale + g)),
        g = 1 with ``grid``, else 0. A picture over 8388608 dots is an error.
    """
    data: dict[str, Any] = {"sheet_width": sheet_width, "sections": sections, "view": view,
                            "palette_mode": palette_mode, "scale": scale, "grid": bool(grid),
                            "transparent": bool(transparent), "first": first, "last": last,
                            "want_codes": bool(want_codes), "want_data": bool(want_data)}
    if path:
        data["path"] = path
    resp = await _send_request("pcg_sheet_png", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_suggest_layout(first: NumInt = 0, last: NumInt = 1023, sheet_width: NumInt = 32,
                                 sections: str = "000:1x1") -> str:
    """Suggest the block rule of MZ-1500 PCG codes ``first`` to ``last`` from the screen and return ready sheet sections.

    Read-only. MZ-1500 only (other machines return an error). Does what the
    suggest button of the PCG Editor window does: objects drawn from PCG
    characters usually have the code of the cell to the right larger by one
    step and the code of the cell below larger by another step; the
    emulator reads these steps and the block size from the screen (codes
    shown once only). Like the window, the tool suggests over one section:
    the range is cut to the section ``first`` falls in (``last`` in the
    result is the last code used, ``range_clamped`` is true when it was cut;
    call again with ``first`` = ``last + 1`` for the next section). The
    range gets section boundaries at ``first`` and the used ``last + 1``;
    the structure found gets its own section when it fits (at most 16
    sections). Pass the returned ``sheet_width`` and ``sections`` to
    ``emu_pcg_sheet_png``. Read at a frame boundary while running (at once
    when paused). See ``emulator://docs/pcg``.

    Args:
        first: first code of the range 0 to 1023 (default 0).
        last: last code of the range (default 1023, ``first <= last``); cut
            to the end of the section of ``first``.
        sheet_width: current sheet width 2 to 128 (default 32).
        sections: current sections (default ``000:1x1``), form as in
            ``emu_pcg_sheet_png``.

    Returns:
        JSON ``{"suggested", "first", "first_hex", "last", "last_hex",
        "range_clamped", "sheet_width", "sections", "gw", "gh", "step_x", "step_y",
        "samples_x", "samples_y", "pairs", "code_min", "code_min_hex",
        "code_max", "code_max_hex", "rule", "section", "no_room", "running",
        "frame", "port_f0", "palette", "palette_stable", "warning"?}``.
        ``gw`` x ``gh`` is the block size, ``step_x`` / ``step_y`` the code
        step to the right / down, ``samples_x`` / ``samples_y`` the cell pairs
        that decided the steps (``pairs`` = their sum), ``code_min`` to
        ``code_max`` the codes of the structure, ``rule`` the rule token of
        section index ``section``, ``no_room`` = the section was not split
        (16 sections) and the rule covers it all. Without a suggestion
        ``{"suggested": false, "reason", ...}`` with the sections split at the
        range only. A layout over 512 sheet rows is an error.
    """
    data: dict[str, Any] = {"first": first, "last": last, "sheet_width": sheet_width, "sections": sections}
    resp = await _send_request("pcg_suggest_layout", data)
    return json.dumps(_data_or_error(resp))


def _parse_pcg_chars(chars: Any) -> tuple[Any, Optional[str]]:
    """Převede ``code`` položek argumentu ``chars`` nástroje emu_pcg_chars_write na čísla.

    Kód položky smí být zapsaný řetězcem v soustavách jako ostatní celočíselné argumenty
    (``"0x4C"``, ``"04Ch"``); převod dělá _parse_num(). Ostatní členy položek ani položky
    bez ``code`` nebo jiného typu se nemění: tvar položek kontroluje emulátor (jediný zdroj
    textů chyb).

    Args:
        chars: hodnota argumentu ``chars`` (seznam objektů).

    Returns:
        ``(chars, None)`` s převedenými kódy (nový seznam, vstup se nemění), nebo
        ``(None, text chyby)``, když kód některé položky není číslo v povoleném tvaru
        (``chars[i].code: invalid number ...``); pak se emulátoru nepošle nic.
    """
    if not isinstance(chars, list):
        return chars, None
    out = []
    for i, item in enumerate(chars):
        if isinstance(item, dict) and "code" in item:
            try:
                item = dict(item, code=_parse_num(item["code"]))
            except ValueError as e:
                return None, f"chars[{i}].code: {e}"
        out.append(item)
    return out, None


@mcp.tool()
async def emu_pcg_chars_write(chars: list[dict], refresh: bool = True,
                              expected_state_rev: NumInt | None = None,
                              on_history_change: Optional[str] = None) -> str:
    """WARNING: This is a destructive operation. Write MZ-1500 PCG characters into all three planes at once.

    MZ-1500 only (other machines return an error). All characters are
    written in one step of the emulator (all or nothing; a running program
    never sees a half written set), and the input recording keeps the
    write as one event. Characters that are not listed stay as they are.
    See ``emulator://docs/pcg``.

    Args:
        chars: 1 to 1024 characters with different codes. Each item is
            ``{"code": 0..1023, "pixels": [8 strings of 8 digits 0-7]}``
            (dot index = blue + 2 * red + 4 * green, first digit = left
            dot, first string = top row) or ``{"code": ..., "blue": "16 hex
            digits", "red": ..., "green": ...}`` (8 bytes of each plane from
            the top row, bit 7 = left dot); nothing else in an item. ``code``
            may be a string in a number base like other integers
            (``"0x4C"``). An invalid item is an error and nothing is written.
        refresh: redraw the emulator picture right after the write (default
            true), so the change shows even while paused; false = the next
            emulated frame shows it.
        expected_state_rev: perform the write only if the state revision
            still equals this value (``state_rev`` from ``emu_get_state``,
            only while paused); otherwise nothing changes and the error
            starts with ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = write also when the machine is in
            the past of the step-back history (after ``emu_step_back``): the
            history after this point is dropped. Without it such a write is
            refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"written" (characters), "bytes" (24 per character), "items"
        (write items: 3 per run of consecutive codes), "refresh", "codes"
        (written codes ascending), "state_rev"}``. On error
        ``{"error": "..."}``.
    """
    parsed, err = _parse_pcg_chars(chars)
    if err:
        return json.dumps({"error": err})
    data: dict[str, Any] = {"chars": parsed, "refresh": bool(refresh)}
    resp = await _send_request("pcg_chars_write", _with_rev(data, expected_state_rev, on_history_change))
    return json.dumps(_data_or_error(resp))


def _given(**kwargs: Any) -> dict[str, Any]:
    """Jen zadané argumenty nástrojů okna PCG Editor (None = nezadáno, výchozí hodnoty určuje emulátor).

    Bool se pošle jako bool (``bool()``), ostatní hodnoty beze změny (``NumInt`` už je číslo).

    Args:
        kwargs: argumenty nástroje.

    Returns:
        Slovník argumentů s hodnotou jinou než None, v pořadí zadání.
    """
    return {k: v for k, v in kwargs.items() if v is not None}


def _opt_bool(v: Any) -> Optional[bool]:
    """Nepovinný bool nástrojů okna PCG Editor: None zůstane None (nezadáno), jinak ``bool(v)``."""
    return None if v is None else bool(v)


@mcp.tool()
async def emu_pcg_window_get() -> str:
    """State of the MZ-1500 PCG Editor window: tab, selection, layout, options, mode, sprites, undo depth.

    Read-only. MZ-1500 only, needs the emulator window (not --headless or
    --mcp-pipe). Works with the window closed too (``open`` false; the
    options and the sprites stay while the window is closed). See
    ``emulator://docs/pcg``.

    Returns:
        JSON ``{"open", "tab" ("characters" | "screen" | "sprites"),
        "chars_view" ("sheet" | "canvas"), "mode" ("live" | "project"),
        "project_name", "project_path", "project_has_screen", "frozen",
        "doc_dirty" (unsaved sprites), "planes_dirty" (unsaved project
        characters), "edit_blocked", "dialog" ("" or the name of an open
        dialog of the window), "canvas_busy", "sheet_width", "sections",
        "sheet_rows", "layout_error" (0 valid, 1 a block wider than the
        sheet, 2 more than 512 sheet rows), "selection": {"col", "row",
        "cols", "rows", "count", "codes", "first_code", "first_code_hex"},
        "cursor": {"col", "row", "code", "code_hex"}, "screen_selection":
        {"col", "row", "cols", "rows", "cursor_cell"}, "zoom", "screen_zoom",
        "sprites_zoom", "canvas_zoom", "view", "palette_mode", "hl_used",
        "hl_changed", "screen_layers", "screen_grid", "screen_hl_pcg",
        "canvas_grid", "tool", "color_a", "color_b", "invert_planes",
        "sprites": [{"index", "name", "w", "h"}], "active_sprite", "undo",
        "redo"}``. ``code`` / ``first_code`` is -1 (without ``_hex``) on an
        empty sheet place. On error ``{"error": "..."}``.
    """
    resp = await _send_request("pcg_window_get", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_window_set(open: bool | None = None, focus: bool | None = None, tab: str | None = None,
                             chars_view: str | None = None, sheet_width: NumInt | None = None,
                             sections: str | None = None, select_code: NumInt | None = None,
                             sel_col: NumInt | None = None, sel_row: NumInt | None = None,
                             sel_cols: NumInt | None = None, sel_rows: NumInt | None = None,
                             scr_cell: NumInt | None = None, scr_col: NumInt | None = None,
                             scr_row: NumInt | None = None, scr_cols: NumInt | None = None,
                             scr_rows: NumInt | None = None, zoom: str | None = None,
                             screen_zoom: str | None = None, sprites_zoom: str | None = None,
                             canvas_zoom: str | None = None, view: str | None = None,
                             palette_mode: str | None = None, hl_used: bool | None = None,
                             hl_changed: bool | None = None, screen_layers: str | None = None,
                             screen_grid: bool | None = None, screen_hl_pcg: bool | None = None,
                             canvas_grid: bool | None = None, freeze: bool | None = None,
                             tool: str | None = None, color_a: NumInt | None = None,
                             color_b: NumInt | None = None, invert_planes: NumInt | None = None,
                             active_sprite: str | None = None) -> str:
    """Open, close or set up the MZ-1500 PCG Editor window (all or nothing).

    MZ-1500 only, needs the emulator window (not --headless or --mcp-pipe).
    Changes only the window, never the machine. All or nothing: every
    argument is checked first (the selection against the sheet of the new
    layout, the sprite name, ...); an invalid one is an error and nothing
    changes. Arguments left out stay as they are. The window opens only
    with ``open`` or ``focus``. An open dialog of the window refuses the
    call. See ``emulator://docs/pcg``.

    Args:
        open: true opens, false closes the window.
        focus: true opens the window and brings it to the front (an error
            together with ``open=False``).
        tab: ``characters``, ``screen`` or ``sprites``.
        chars_view: ``sheet`` or ``canvas`` (tab Characters).
        sheet_width: sheet width in characters 2 to 128.
        sections: sheet sections, form as in ``emu_pcg_sheet_png``
            (``000:1x1;040:2x2r``); without ``sheet_width`` the current width.
        select_code: select one character 0 to 1023 on the sheet.
        sel_col: sheet selection rectangle: left column (give all four
            ``sel_*``; not together with ``select_code``).
        sel_row: top sheet row.
        sel_cols: width in characters (at least 1).
        sel_rows: height in characters (at least 1).
        scr_cell: select one screen cell 0 to 999 (row * 40 + column).
        scr_col: screen selection rectangle: left column (give all four
            ``scr_*``, within 40 x 25; not together with ``scr_cell``).
        scr_row: top row.
        scr_cols: width in cells.
        scr_rows: height in cells.
        zoom: sheet zoom ``fit``, ``fit_width`` or ``1`` to ``8``.
        screen_zoom: screen map zoom, values as ``zoom``.
        sprites_zoom: sprite preview zoom, values as ``zoom``.
        canvas_zoom: canvas zoom ``fit``, ``4``, ``8``, ``12``, ``16``,
            ``24``, ``32`` or ``48`` (screen pixels per dot).
        view: ``color``, ``blue``, ``red`` or ``green``.
        palette_mode: ``machine`` or ``identity``.
        hl_used: highlight characters used on the screen.
        hl_changed: highlight characters changed since the last frame.
        screen_layers: screen map layers ``all``, ``pcg`` or ``text``.
        screen_grid: grid on the screen map.
        screen_hl_pcg: dim screen cells without PCG.
        canvas_grid: dot grid on the canvas.
        freeze: freeze the view (Live mode only; in Project mode an error).
        tool: canvas tool ``pencil``, ``eraser``, ``fill``, ``rect``,
            ``line`` or ``pick``.
        color_a: canvas colour A 0 to 7.
        color_b: canvas colour B 0 to 7.
        invert_planes: planes for invert 1 to 7 (bit 0 blue, 1 red, 2 green).
        active_sprite: name of the sprite to make active.

    Returns:
        JSON window state as ``emu_pcg_window_get`` (after the change). On
        error ``{"error": "..."}``.
    """
    data = _given(open=_opt_bool(open), focus=_opt_bool(focus), tab=tab, chars_view=chars_view,
                  sheet_width=sheet_width, sections=sections, select_code=select_code, sel_col=sel_col,
                  sel_row=sel_row, sel_cols=sel_cols, sel_rows=sel_rows, scr_cell=scr_cell, scr_col=scr_col,
                  scr_row=scr_row, scr_cols=scr_cols, scr_rows=scr_rows, zoom=zoom, screen_zoom=screen_zoom,
                  sprites_zoom=sprites_zoom, canvas_zoom=canvas_zoom, view=view, palette_mode=palette_mode,
                  hl_used=_opt_bool(hl_used), hl_changed=_opt_bool(hl_changed), screen_layers=screen_layers,
                  screen_grid=_opt_bool(screen_grid), screen_hl_pcg=_opt_bool(screen_hl_pcg),
                  canvas_grid=_opt_bool(canvas_grid), freeze=_opt_bool(freeze), tool=tool, color_a=color_a,
                  color_b=color_b, invert_planes=invert_planes, active_sprite=active_sprite)
    resp = await _send_request("pcg_window_set", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_pcg_window_action(action: str, select_code: NumInt | None = None, sel_col: NumInt | None = None,
                                sel_row: NumInt | None = None, sel_cols: NumInt | None = None,
                                sel_rows: NumInt | None = None, scr_cell: NumInt | None = None,
                                scr_col: NumInt | None = None, scr_row: NumInt | None = None,
                                scr_cols: NumInt | None = None, scr_rows: NumInt | None = None,
                                sprite: str | None = None, name: str | None = None, path: str | None = None,
                                force: bool | None = None, what: str | None = None, format: str | None = None,
                                scale: NumInt | None = None, grid: bool | None = None,
                                transparent: bool | None = None, label: str | None = None,
                                include_map: bool | None = None, first: NumInt | None = None,
                                count: NumInt | None = None, palette_mode: str | None = None,
                                palette: bool | None = None, direction: str | None = None,
                                planes: NumInt | None = None, section: NumInt | None = None,
                                code: NumInt | None = None, cell: NumInt | None = None) -> str:
    """Run an action of the MZ-1500 PCG Editor window (sprites, export, project, undo, edits of the selection, ...).

    WARNING: some actions change the machine (edits in Live mode, undo,
    charset_load, write_to_machine) or files (export, project_save,
    charset_save).

    MZ-1500 only, needs the emulator window (not --headless or --mcp-pipe).
    The action goes the same way as a button or key of the window (same
    undo, same status bar message); a closed window opens (``opened``
    true). All or nothing: the inputs are checked first; an invalid one is
    an error and nothing changes. Confirmations of the window are replaced
    by ``force``; an existing file is overwritten only with ``force``. An
    open dialog of the window refuses the call. In the past of the
    step-back history an action that would write to the machine is refused
    (call ``emu_history_config(truncate_here=True)`` first). See
    ``emulator://docs/pcg``.

    Args:
        action: ``grab_from_screen``, ``sprite_from_selection``,
            ``sprite_rename``, ``sprite_delete``, ``sprite_duplicate``,
            ``export``, ``project_save``, ``project_open``, ``back_to_live``,
            ``write_to_machine``, ``charset_load``, ``charset_save``,
            ``undo``, ``redo``, ``flip_h``, ``flip_v``, ``rotate``, ``shift``,
            ``invert``, ``clear``, ``swap``, ``suggest_section`` or
            ``break_on_write``.
        select_code: select one sheet character 0 to 1023 before the action.
        sel_col: sheet selection rectangle before the action: left column
            (give all four ``sel_*``; not with ``select_code``).
        sel_row: top sheet row.
        sel_cols: width in characters.
        sel_rows: height in characters.
        scr_cell: select one screen cell 0 to 999 before the action.
        scr_col: screen selection rectangle before the action: left column
            (all four ``scr_*``, within 40 x 25; not with ``scr_cell``).
        scr_row: top row.
        scr_cols: width in cells.
        scr_rows: height in cells.
        sprite: sprite name (sprite_rename, sprite_delete, sprite_duplicate,
            export of a sprite); default the active sprite.
        name: new sprite name (required for sprite_rename; for
            grab_from_screen and sprite_from_selection default ``sprite_N``).
        path: file on the emulator host (required for export, project_save,
            project_open, charset_load, charset_save).
        force: overwrite an existing file; discard unsaved sprites or project
            characters (project_open, back_to_live). Default false.
        what: export source ``sheet``, ``selection`` or ``sprite`` (required
            for export).
        format: export ``png`` (default, the only one for ``sheet``),
            ``asm_char``, ``asm_plane`` or ``hex24``; charset_load and
            charset_save ``bin_planes``, ``bin_chars`` or ``png`` (load:
            default PNG by the file signature, else bin_planes; save: default
            bin_planes).
        scale: PNG zoom 1 to 8 (default 2).
        grid: PNG grid between characters (default false).
        transparent: PNG transparency of index 0 (default false).
        label: ASM label (default as the window).
        include_map: ASM export of a sprite with its cell map (default true).
        first: first code 0 to 1023 of a BIN charset (default 0).
        count: number of characters of charset_save BIN (default 1024 - first).
        palette_mode: ``machine`` or ``identity`` for a PNG charset (default
            the window option).
        palette: write_to_machine also writes the palette (default false).
        direction: shift ``left``, ``right``, ``up`` or ``down`` (required).
        planes: invert planes 1 to 7 (default the window option).
        section: suggest_section: section index (default the section of the
            character under the cursor; that needs a valid window layout).
        code: break_on_write: character code 0 to 1023 (give ``code`` or
            ``cell``).
        cell: break_on_write: screen cell 0 to 999.

    Returns:
        JSON ``{"action", "opened", ...output of the action..., "state":
        {window state as emu_pcg_window_get}}``. Output by action: sprite
        actions ``"sprite": {"index", "name", "w", "h"}`` (sprite_delete
        ``"deleted"``); export ``"path", "bytes", "format"`` and for PNG
        ``"width", "height"``; project_save ``"path", "bytes"``; project_open
        ``"sprites", "sheet_ignored"``; write_to_machine ``"written",
        "palette_written", "machine_written"``; charset_load ``"chars",
        "machine_written"``; charset_save ``"bytes"``; undo and redo
        ``"conflicts", "machine_written"``; flip_h, flip_v, rotate, shift,
        invert, clear and swap ``"changed", "machine_written"``;
        suggest_section ``"suggested"`` and with a suggestion ``"rule",
        "gw", "gh", "step_x", "step_y", "samples_x", "samples_y", "pairs",
        "code_min", "code_min_hex", "code_max", "code_max_hex", "section",
        "no_room", "sheet_width", "sections"`` (else ``"reason"``);
        break_on_write ``"bp_id", "bp_created"``. ``machine_written`` is true
        only when the action really wrote to the machine. On error
        ``{"error": "..."}``.
    """
    data = _given(action=action, select_code=select_code, sel_col=sel_col, sel_row=sel_row, sel_cols=sel_cols,
                  sel_rows=sel_rows, scr_cell=scr_cell, scr_col=scr_col, scr_row=scr_row, scr_cols=scr_cols,
                  scr_rows=scr_rows, sprite=sprite, name=name, path=path, force=_opt_bool(force), what=what,
                  format=format, scale=scale, grid=_opt_bool(grid), transparent=_opt_bool(transparent), label=label,
                  include_map=_opt_bool(include_map), first=first, count=count, palette_mode=palette_mode,
                  palette=_opt_bool(palette), direction=direction, planes=planes, section=section, code=code,
                  cell=cell)
    resp = await _send_request("pcg_window_action", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_chars_read(source: str | None = None, region: str | None = None,
                            region_sub_id: NumInt | None = None, region_offset: NumInt | None = None,
                            region_bit_order: str | None = None, set: NumInt | None = None,
                            codes: list[NumInt] | None = None, first: NumInt | None = None,
                            last: NumInt | None = None, filter: str | None = None,
                            bytes_bit_order: str | None = None, ascii: str | None = None,
                            want_bytes: bool | None = None, want_dots: bool | None = None,
                            want_cells: bool | None = None) -> str:
    """Characters of the character generator (CG-RAM, CG-ROM, PCG-700, any memory) as hex bytes and dots.

    Read-only. All machines (MZ-800, MZ-700, MZ-1500); works without the
    emulator window (--headless, --mcp-pipe). A character is 8 bytes, one
    per dot row from the top. Codes are display codes, not ASCII (see
    ``emulator://docs/sharp_display_code``). While the emulator runs the
    bytes may come from different moments of a frame (``warning``); pause
    for an exact result. See ``emulator://docs/cg``.

    Args:
        source: ``auto`` (default: the generator the machine draws text
            from), ``cgram`` (MZ-800), ``cgrom``, ``pcg700_ram``,
            ``pcg700_effective`` (MZ-700 with the PCG-700 card) or
            ``region`` (any memory region read as characters).
        region: region kind from ``emu_regions_list`` (only with source
            ``region``, then required).
        region_sub_id: region sub_id (default 0).
        region_offset: byte offset of the first character in the region
            (default 0).
        region_bit_order: where the left dot is stored in the region,
            ``bit0_left`` (default) or ``bit7_left``.
        set: character set 1 or 2 (default 1).
        codes: display codes to read (1 to 256 different codes); give either
            ``codes`` or ``first`` and ``last`` (default: the whole set).
        first: first code of a range.
        last: last code of the range.
        filter: ``all`` (default), ``nonblank``, ``used`` (shown on the text
            screen) or ``differs`` (differs from the CG-ROM).
        bytes_bit_order: bit order of the returned ``bytes``: ``bit0_left``
            or ``bit7_left`` (default: the stored order of the source).
        ascii: ASCII table for ``ascii``: ``eu`` (default) or ``jp``.
        want_bytes: return ``bytes`` (default true).
        want_dots: return ``dots`` (default true).
        want_cells: return ``cells`` (default true).

    Returns:
        JSON ``{"count", "set", "bytes_bit_order", "dots_order"
        ("left_to_right"), "chars": [{"index", "set", "code", "code_hex",
        "ascii" (or null), "ascii_char"?, "blank", "differs_from_cgrom"
        (or null), "use_count" (or null), "cells"?, "bytes"?, "dots"?}],
        "source": {"machine", "name", "sets", "chars_per_set", "first_code",
        "bytes", "stored_bit_order", "writable", "rom_comparable",
        "screen_source", "region"?, "region_sub_id"?, "region_offset"?,
        "bus_base"?, "bus_base_hex"?, "running", "dmd"?, "picture_mode"?,
        "pcg700_connected"?, "pcg700_display"?}, "warning"?}``. ``bytes``
        are 16 hex digits (top row first); ``dots`` are 8 strings of 8
        ``0`` / ``1``, left dot first. ``cells`` are screen cells 0 to 999
        (row * 40 + column) showing the character.
    """
    data = _given(source=source, region=region, region_sub_id=region_sub_id, region_offset=region_offset,
                  region_bit_order=region_bit_order, set=set, codes=list(codes) if codes is not None else None,
                  first=first, last=last, filter=filter, bytes_bit_order=bytes_bit_order, ascii=ascii,
                  want_bytes=_opt_bool(want_bytes), want_dots=_opt_bool(want_dots),
                  want_cells=_opt_bool(want_cells))
    resp = await _send_request("cg_chars_read", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_sheet_png(source: str | None = None, region: str | None = None,
                           region_sub_id: NumInt | None = None, region_offset: NumInt | None = None,
                           region_bit_order: str | None = None, set: NumInt | None = None,
                           sheet_width: NumInt | None = None, sets_place: str | None = None,
                           scale: NumInt | None = None, grid: bool | None = None, ink: NumInt | None = None,
                           paper: NumInt | None = None, want_codes: bool | None = None,
                           path: str | None = None, want_data: bool | None = None) -> str:
    """Picture (PNG) of a character generator source as a sheet of characters, with the code of every position.

    Read-only. All machines; works without the emulator window. The
    picture is composed like the export of the Character Generator window.
    See ``emulator://docs/cg``.

    Args:
        source: as in ``emu_cg_chars_read`` (default ``auto``).
        region: region kind (only with source ``region``).
        region_sub_id: region sub_id (default 0).
        region_offset: byte offset in the region (default 0).
        region_bit_order: ``bit0_left`` (default) or ``bit7_left``.
        set: 0 = both sets (default), 1 or 2.
        sheet_width: characters per row 4 to 64 (default 32).
        sets_place: with both sets, ``stacked`` (default) or ``side``.
        scale: zoom 1 to 8 (default 2).
        grid: 1-dot lines between characters (default false).
        ink: machine colour 0 to 7 of set dots (default 7).
        paper: machine colour 0 to 7 of clear dots (default 0; must differ
            from ``ink``).
        want_codes: return ``code_rows`` (default true).
        path: write the PNG to this file on the server host instead of
            returning ``data_b64``.
        want_data: false = no ``data_b64`` (size and hash only).

    Returns:
        JSON ``{"format": "png", "width", "height", "byte_size",
        "image_sha256" (SHA-256 of the RGBA picture), "data_b64" | "path",
        "set", "sheet_width", "sheet_cols", "sheet_rows", "sets_place",
        "scale", "grid", "ink", "paper", "chars", "code_rows"?, "source",
        "warning"?}``. ``code_rows``: one string per sheet row, positions
        separated by a space: ``set:code`` (``1:41``) for sources with two
        sets, a 3-digit code for one set, dashes for an empty position.
    """
    data = _given(source=source, region=region, region_sub_id=region_sub_id, region_offset=region_offset,
                  region_bit_order=region_bit_order, set=set, sheet_width=sheet_width, sets_place=sets_place,
                  scale=scale, grid=_opt_bool(grid), ink=ink, paper=paper, want_codes=_opt_bool(want_codes),
                  path=path, want_data=_opt_bool(want_data))
    resp = await _send_request("cg_sheet_png", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_screen_map(col: NumInt | None = None, row: NumInt | None = None, cols: NumInt | None = None,
                            rows: NumInt | None = None, format: str | None = None, ascii: str | None = None,
                            image: bool | None = None, scale: NumInt | None = None, path: str | None = None,
                            want_data: bool | None = None) -> str:
    """Text screen 40 x 25 as display codes, attributes and approximate ASCII, with an optional picture.

    Read-only. All machines; works without the emulator window. Uses the
    generator the machine draws text from and the row start addresses of
    the machine. On MZ-800 in the MZ-800 picture mode there is no text
    screen: ``available`` false with ``reason``. In display mode 0Ch to
    0Fh the machine draws cells differently (``warning``). See
    ``emulator://docs/cg``.

    Args:
        col: left cell column 0 to 39 (default 0).
        row: top cell row 0 to 24 (default 0).
        cols: rectangle width (default 40); must lie within 40 x 25.
        rows: rectangle height (default 25).
        format: ``text`` (default) or ``cells``.
        ascii: ASCII table ``eu`` (default) or ``jp``.
        image: also return a PNG picture of the rectangle (default false).
        scale: picture zoom 1 to 8 (default 2).
        path: write the PNG to this file on the server host (makes the
            picture even without ``image``; without a text screen no file
            is written and the answer has a ``warning``).
        want_data: false = no ``data_b64`` in ``image``.

    Returns:
        JSON ``{"available", "reason"? ("mz800_graphics_mode" | "no_data"),
        "machine", "mode"? ("text" | "mz800_dmd0c"), "generator"?, "dmd"?,
        "running", "rows_regular", "row_offsets", "device_draws_screen",
        "pcg_layer_on", "palette"? (MZ-1500: 8 screen colours for attribute
        colours 0 to 7), "col", "row", "cols", "rows", "format", "code_rows",
        "attr_rows", "text_rows" (text) | "cells" (cells), "image"?,
        "warning"?}``. Rows: two hex digits per cell separated by a space;
        ``text_rows`` one character per cell (``.`` without an ASCII
        equivalent). A cell: ``{"cell", "col", "row", "vram_offset", "addr",
        "addr_hex", "attr_addr", "attr_addr_hex", "code", "code_hex", "attr",
        "attr_hex", "set", "fg", "bg" (attribute colours), "fg_screen",
        "bg_screen" (colours on the screen after the MZ-1500 palette),
        "ascii"}``. ``image``: ``{"format":
        "png", "width", "height", "byte_size", "image_sha256", "scale",
        "data_b64" | "path"}``.
    """
    data = _given(col=col, row=row, cols=cols, rows=rows, format=format, ascii=ascii, image=_opt_bool(image),
                  scale=scale, path=path, want_data=_opt_bool(want_data))
    resp = await _send_request("cg_screen_map", data)
    return json.dumps(_data_or_error(resp))


def _parse_cg_chars(chars: Any) -> tuple[Any, Optional[str]]:
    """Převede ``set`` a ``code`` položek argumentu ``chars`` nástroje emu_cg_chars_write na čísla.

    Obdoba _parse_pcg_chars(): hodnota smí být řetězec v soustavách jako ostatní celočíselné
    argumenty (``"0x41"``); převod dělá _parse_num(). Ostatní členy a položky jiného typu se
    nemění, tvar položek kontroluje emulátor (jediný zdroj textů chyb).

    Args:
        chars: hodnota argumentu ``chars`` (seznam objektů).

    Returns:
        ``(chars, None)`` s převedenými čísly (nový seznam, vstup se nemění), nebo
        ``(None, text chyby)`` (``chars[i].set: ...`` / ``chars[i].code: invalid number ...``);
        pak se emulátoru nepošle nic.
    """
    if not isinstance(chars, list):
        return chars, None
    out = []
    for i, item in enumerate(chars):
        if isinstance(item, dict):
            item = dict(item)
            for key in ("set", "code"):
                if key in item:
                    try:
                        item[key] = _parse_num(item[key])
                    except ValueError as e:
                        return None, f"chars[{i}].{key}: {e}"
        out.append(item)
    return out, None


@mcp.tool()
async def emu_cg_chars_write(source: str, chars: list[dict], bytes_bit_order: str | None = None,
                             refresh: bool = True, expected_state_rev: NumInt | None = None,
                             on_history_change: Optional[str] = None) -> str:
    """WARNING: This is a destructive operation. Write whole characters into a character generator source in one step.

    All machines. Writes the memory the machine draws text from (all or
    nothing: an invalid item writes nothing; a running program never sees
    a half written set). Works without the emulator window; the
    Character Generator window does not record the write in its undo.
    ``code`` is a display code, not ASCII (see
    ``emulator://docs/sharp_display_code``). See ``emulator://docs/cg``.

    Args:
        source: target: ``cgram`` (MZ-800 CG-RAM), ``cgrom`` (the CG-ROM of
            the machine), ``pcg700_ram`` (RAM of the PCG-700 card on
            MZ-700, codes 80h to 0FFh). A read-only source is an error.
        chars: 1 to 512 characters with distinct set and code. Each item
            is ``{"set": 1 or 2 (default 1), "code": 0..255, "dots": [8
            strings of 8 characters 0 or 1]}`` (first character = left dot,
            first string = top row) or ``{"set", "code", "bytes": "16 hex
            digits"}`` (8 bytes from the top row). ``set`` and ``code`` may
            be strings in a number base like other integers (``"0x41"``).
        bytes_bit_order: bit order of ``bytes``: ``bit0_left`` (bit 0 =
            left dot) or ``bit7_left``; required when an item uses
            ``bytes``. The source keeps its own order (``stored_bit_order``
            in ``emu_cg_chars_read``); the emulator converts.
        refresh: redraw the emulator picture right after the write (default
            true), so the change shows even while paused.
        expected_state_rev: perform the write only if the state revision
            still equals this value (``state_rev`` from ``emu_get_state``);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = write also when the machine is in
            the past of the step-back history (the history after this point
            is dropped); without it such a write is refused there. See
            ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"written" (characters), "bytes", "items" (write items: one
        per run of consecutive characters), "refresh", "source", "chars":
        [{"set", "code", "code_hex"}], "state_rev"}``. On error
        ``{"error": "..."}``.
    """
    parsed, err = _parse_cg_chars(chars)
    if err:
        return json.dumps({"error": err})
    data: dict[str, Any] = {"source": source, "chars": parsed, "refresh": bool(refresh)}
    if bytes_bit_order is not None:
        data["bytes_bit_order"] = bytes_bit_order
    resp = await _send_request("cg_chars_write", _with_rev(data, expected_state_rev, on_history_change))
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_window_get() -> str:
    """State of the Character Generator window: source, view, sheet, selection, options, undo depth, open dialog.

    Read-only. All machines; needs the emulator window (not --headless or
    --mcp-pipe). Works with the window closed too (``open`` false; the
    options stay while the window is closed). See ``emulator://docs/cg``.

    Returns:
        JSON ``{"open", "machine", "source", "source_available",
        "source_writable", "view" ("sheet" | "canvas" | "screen"),
        "sheet": {"width", "sets_place", "cols", "rows"}, "selection":
        {"col", "row", "cols", "rows", "chars", "first": {"index", "set",
        "code", "code_hex"} | null}, "screen_cell": {"col", "row"}, "zoom",
        "canvas_zoom", "screen_zoom", "grid", "canvas_grid", "screen_grid",
        "ink", "paper", "hl_differs", "hl_changed", "hl_used",
        "hl_screen_selected", "ascii", "region": {"region",
        "region_sub_id", "region_offset", "region_bit_order"}, "frozen",
        "tool", "edit_blocked" ("" | "no_data" | "read_only" | "frozen"),
        "undo", "redo", "undo_label", "redo_label", "clipboard", "dialog"
        ("" or the name of an open dialog of the window)}``. On error
        ``{"error": "..."}``.
    """
    resp = await _send_request("cg_window_get", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_window_set(open: bool | None = None, focus: bool | None = None, source: str | None = None,
                            view: str | None = None, select_set: NumInt | None = None,
                            select_code: NumInt | None = None, select_index: NumInt | None = None,
                            sel_col: NumInt | None = None, sel_row: NumInt | None = None,
                            sel_cols: NumInt | None = None, sel_rows: NumInt | None = None,
                            screen_col: NumInt | None = None, screen_row: NumInt | None = None,
                            sheet_width: NumInt | None = None, sets_place: str | None = None,
                            zoom: str | None = None, canvas_zoom: str | None = None, screen_zoom: str | None = None,
                            grid: bool | None = None, canvas_grid: bool | None = None,
                            screen_grid: bool | None = None, ink: NumInt | None = None, paper: NumInt | None = None,
                            hl_differs: bool | None = None, hl_changed: bool | None = None,
                            hl_used: bool | None = None, hl_screen_selected: bool | None = None,
                            ascii: str | None = None, region: str | None = None,
                            region_sub_id: NumInt | None = None, region_offset: NumInt | None = None,
                            region_bit_order: str | None = None, freeze: bool | None = None,
                            tool: str | None = None) -> str:
    """Set options and the selection of the Character Generator window; open, focus or close it.

    All machines; needs the emulator window (not --headless or
    --mcp-pipe). Give at least one argument; only the given ones change.
    Everything is set or nothing: a wrong selection sets no other option
    either; a dialog open in the window refuses the call. See
    ``emulator://docs/cg``.

    Args:
        open: open (true) or close (false) the window; closing is the same
            as the close button (Freeze and a pending CG-ROM confirmation
            end); while the user draws on the canvas the call is refused.
        focus: bring the window to the front (opens it; not with open false).
        source: ``cgram``, ``cgrom``, ``pcg700_ram``, ``pcg700_effective`` or
            ``region`` (any memory as characters, see ``region``).
        view: ``sheet``, ``canvas`` or ``screen``.
        select_set: with ``select_code``: set 1 or 2 (default 1).
        select_code: select one character by display code (not ASCII).
        select_index: select one character by index 0 to 511 (set 2 = 256 + code).
        sel_col: select a rectangle of sheet places: left column.
        sel_row: top row (with ``sel_col``).
        sel_cols: width in places (default 1).
        sel_rows: height in places (default 1). Use one way of selecting only.
        screen_col: selected cell of the screen map, column 0 to 39.
        screen_row: row 0 to 24 (with ``screen_col``).
        sheet_width: characters per sheet row, 4 to 64.
        sets_place: ``stacked`` (set 2 below set 1) or ``side``.
        zoom: sheet zoom ``fit``, ``fit_width`` or ``1`` to ``8``.
        canvas_zoom: canvas zoom ``fit``, ``4``, ``8``, ``12``, ``16``,
            ``24``, ``32`` or ``48``.
        screen_zoom: screen map zoom ``fit``, ``fit_width`` or ``1`` to ``8``.
        grid: grid on the sheet.
        canvas_grid: grid on the canvas.
        screen_grid: grid on the screen map.
        ink: dot colour 0 to 7 (must differ from ``paper``).
        paper: background colour 0 to 7.
        hl_differs: highlight characters that differ from the CG-ROM.
        hl_changed: highlight characters changed in this session.
        hl_used: highlight characters used on the screen.
        hl_screen_selected: highlight on the screen map the cells with the
            selected characters.
        ascii: ASCII table of the screen map ``eu`` or ``jp``.
        region: source ``region``: region kind as in ``emu_regions_list``.
        region_sub_id: sub id of the region (default 0; needs ``region``).
        region_offset: offset of the first character in the region.
        region_bit_order: ``bit0_left`` or ``bit7_left``.
        freeze: freeze the view (editing is blocked while frozen).
        tool: canvas tool ``pencil``, ``eraser``, ``line``, ``rect`` or ``fill``.

    Returns:
        JSON window state as ``emu_cg_window_get`` after the change. On
        error ``{"error": "..."}``.
    """
    data = _given(open=_opt_bool(open), focus=_opt_bool(focus), source=source, view=view, select_set=select_set,
                  select_code=select_code, select_index=select_index, sel_col=sel_col, sel_row=sel_row,
                  sel_cols=sel_cols, sel_rows=sel_rows, screen_col=screen_col, screen_row=screen_row,
                  sheet_width=sheet_width, sets_place=sets_place, zoom=zoom, canvas_zoom=canvas_zoom,
                  screen_zoom=screen_zoom, grid=_opt_bool(grid), canvas_grid=_opt_bool(canvas_grid),
                  screen_grid=_opt_bool(screen_grid), ink=ink, paper=paper, hl_differs=_opt_bool(hl_differs),
                  hl_changed=_opt_bool(hl_changed), hl_used=_opt_bool(hl_used),
                  hl_screen_selected=_opt_bool(hl_screen_selected), ascii=ascii, region=region,
                  region_sub_id=region_sub_id, region_offset=region_offset, region_bit_order=region_bit_order,
                  freeze=_opt_bool(freeze), tool=tool)
    resp = await _send_request("cg_window_set", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_cg_window_action(action: str, select_set: NumInt | None = None, select_code: NumInt | None = None,
                               select_index: NumInt | None = None, sel_col: NumInt | None = None,
                               sel_row: NumInt | None = None, sel_cols: NumInt | None = None,
                               sel_rows: NumInt | None = None, dir: str | None = None, scope: str | None = None,
                               path: str | None = None, force: bool | None = None, what: str | None = None,
                               format: str | None = None, scale: NumInt | None = None,
                               grid: bool | None = None, from_set: NumInt | None = None,
                               from_code: NumInt | None = None, count: NumInt | None = None,
                               file_bit_order: str | None = None, read_as: str | None = None,
                               offset: NumInt | None = None, address: NumInt | None = None,
                               take: str | None = None, to_set: NumInt | None = None,
                               to_code: NumInt | None = None) -> str:
    """WARNING: This is a destructive operation. Run an action of the Character Generator window (edit, undo, Restore, files, export, CG-ROM).

    All machines; needs the emulator window (not --headless or
    --mcp-pipe). The action works like the button of the window on the
    window source and selection; edits write to the machine and go to the
    undo of the window. The optional selection arguments select first (as
    in ``emu_cg_window_set``) and are restored when the action fails; a
    failed action changes nothing. A successful action opens a closed
    window. A dialog open in the window blocks actions. In the past of
    the step-back history an action that writes is refused. See
    ``emulator://docs/cg``.

    Args:
        action: ``flip_h``, ``flip_v``, ``rotate`` (square selection),
            ``shift`` (needs ``dir``), ``invert``, ``clear``, ``swap`` (two
            characters), ``undo``, ``redo``, ``restore_from_cgrom`` (needs
            ``scope``), ``export`` (needs ``path``), ``revert_cgrom`` and
            ``copy_to_cgram`` (``scope`` ``selection`` or ``everything``;
            source ``cgrom`` except copy_to_cgram with ``everything``),
            ``save_as_rom`` (needs ``path``; the CG-ROM as
            a ROM file), ``save_characters`` (needs ``path``; Save
            characters of the window), ``load_characters`` (needs ``path``;
            Load characters of the window, writes to the machine).
        select_set: with ``select_code``: set 1 or 2 (default 1).
        select_code: select one character by display code first.
        select_index: select one character by index 0 to 511 first.
        sel_col: select a rectangle of sheet places first: left column.
        sel_row: top row (with ``sel_col``).
        sel_cols: width in places (default 1).
        sel_rows: height in places (default 1).
        dir: shift: ``left``, ``right``, ``up`` or ``down``.
        scope: restore_from_cgrom: ``character``, ``selection``, ``set`` or
            ``everything``; revert_cgrom, copy_to_cgram: ``selection`` or
            ``everything``.
        path: export, save_as_rom, save_characters, load_characters: file
            on the server host.
        force: export, save_as_rom, save_characters: overwrite an existing
            file.
        what: export: ``sheet`` (default) or ``selection``.
        format: export: ``png`` (default); save_characters: ``binary``
            (default) or ``png`` (sheet of the whole source; takes no
            ``from_*``, ``count`` or ``file_bit_order``).
        scale: export: zoom 1 to 8 (default 2).
        grid: export: draw the grid (default false).
        from_set: save_characters: with ``from_code``: set 1 or 2 (default 1).
        from_code: save_characters: first character (default: the first of
            the source).
        count: save_characters: characters 1 to 512 (default: to the end of
            the source); load_characters with ``take`` ``file_order``:
            characters (default: as many as the file and the target allow).
        file_bit_order: save_characters, load_characters (binary data):
            ``bit0_left`` or ``bit7_left`` (default: the window option, the
            last one used in the window or here).
        read_as: load_characters: ``raw`` (whole file, default) or
            ``mzf_body`` (body of an MZF file).
        offset: load_characters: byte offset in the file or MZF body
            (default 0).
        address: load_characters with ``mzf_body``: Z80 address in the body
            instead of ``offset``.
        take: load_characters: ``file_order`` (default; characters from
            ``to_*`` on) or ``by_code`` (each character to its display code).
        to_set: load_characters: with ``to_code``: set 1 or 2 (default 1).
        to_code: load_characters: first target character (default: the
            first of the source); also for a PNG sheet.

    Returns:
        JSON ``{"action", "opened" (the action opened the window),
        ...output of the action..., "state": {window state as
        emu_cg_window_get}}``. Output: edits and restore ``"changed"``
        (characters); undo and redo ``"changed", "conflicts", "label"``;
        export ``"path", "bytes", "width", "height"``; save_as_rom ``"path",
        "bytes"``; save_characters ``"path", "bytes", "chars", "format"``
        and for binary data ``"file_bit_order"``; load_characters
        ``"changed", "chars"`` (taken from the file), ``"format"`` and for
        binary data ``"file_bit_order"``. A PNG file is recognized by its
        signature; loading one with an option only for binary data is an
        error. Another argument than the action takes is an error. On error
        ``{"error": "..."}``.
    """
    data = _given(action=action, select_set=select_set, select_code=select_code, select_index=select_index,
                  sel_col=sel_col, sel_row=sel_row, sel_cols=sel_cols, sel_rows=sel_rows, dir=dir, scope=scope,
                  path=path, force=_opt_bool(force), what=what, format=format, scale=scale, grid=_opt_bool(grid),
                  from_set=from_set, from_code=from_code, count=count, file_bit_order=file_bit_order,
                  read_as=read_as, offset=offset, address=address, take=take, to_set=to_set, to_code=to_code)
    resp = await _send_request("cg_window_action", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_vram_view_png(view: str | None = None, mode: NumInt | None = None, scroll: str | None = None,
                            plane_mask: NumInt | None = None, palette: str | None = None,
                            plt: list[NumInt] | None = None, palgrp: NumInt | None = None,
                            raw_plane: NumInt | None = None, raw_width: NumInt | None = None,
                            scale: NumInt | None = None, path: str | None = None,
                            want_data: bool | None = None) -> str:
    """Picture (PNG) of the MZ-800 graphics memory, also in another display mode or palette than the machine uses.

    Read-only, MZ-800 only. Works without the emulator window and does not
    depend on the VRAM Viewer window. Planes and GDG registers are read in
    one moment, also while the emulator runs. The picture is a steady
    state: register changes in the middle of a frame do not show (for the
    real screen use the screenshot tools). See ``emulator://docs/vram``.

    Args:
        view: ``screen`` (default; the 640 x 200 or 320 x 200 picture),
            ``frames`` (frames A and B of the mode below each other),
            ``planes`` (planes I to IV as 1-bit pictures 320 x 200 in a
            2 x 2 table) or ``raw`` (all 8192 bytes of one plane).
        mode: display mode register DMD 0 to 15 instead of the one of the
            machine (screen and frames; 8 to 15 = MZ-700 text).
        scroll: ``machine`` (default) or ``off`` = without the HW scroll.
        plane_mask: drawn planes, bit 0 = I to bit 3 = IV (default 15;
            screen and frames in modes 0 to 7; others count as 0 bits).
        palette: ``machine`` (default), ``custom`` (``plt``, ``palgrp``),
            ``identity`` (colour = pixel code), ``basic`` (BASIC 1Z-016
            defaults) or ``gray``.
        plt: custom palette, 4 colours 0 to 15 for PLT0 to PLT3 (default
            the registers of the machine).
        palgrp: custom palette group 0 to 3 (default as the machine).
        raw_plane: plane of the raw view 0 to 3 (0 = I, default).
        raw_width: bytes per row of the raw view 8 to 128 (default 40).
        scale: zoom 1 to 4 (default 1; screen is then 640 x 400).
        path: write the PNG to this file on the server host instead of
            returning ``data_b64``.
        want_data: false = no ``data_b64`` (size and hash only).

    Returns:
        JSON ``{"format": "png", "width", "height", "byte_size",
        "image_sha256" (SHA-256 of the RGBA picture), "data_b64" | "path",
        "view", "scale", "dmd"?, "mode_name"?, "mode_from_machine"?,
        "scroll"?, "palette"? {"source", "plt", "palgrp"}, "raw_plane"?,
        "raw_width"?, "planes_used" (mask), "tiles": [{"x", "y",
        "dots_w", "dots_h", "dot_w", "dot_h", "dmd" + "mode_name" |
        "plane" + "plane_name"}], "machine": {"dmd", "mode_name", "plt",
        "palgrp", "border", "scroll_enabled", "vram_extension"},
        "running", "frame", "warning"?}``. On error ``{"error": "..."}``.
    """
    data = _given(view=view, mode=mode, scroll=scroll, plane_mask=plane_mask, palette=palette, plt=plt,
                  palgrp=palgrp, raw_plane=raw_plane, raw_width=raw_width, scale=scale, path=path,
                  want_data=_opt_bool(want_data))
    resp = await _send_request("vram_view_png", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_bus_map(include: list[str] | None = None,
                          only_mapped: bool = False) -> str:
    """Map of the Z80 bus: who owns each I/O port and MMIO address.

    Read-only, allowed during replay. For every port 00h-0FFh and every
    address of the MMIO window 0E000h-0E0FFh lists the owners: chips of
    the board and cards without a devbus slot (``kind: "static"``: PPI,
    CTC, memory mapper, FDC, the connected GIDE card, ...) and
    expansion devices (``kind: "devbus"``, see ``emu_get_devices``), with
    direction, output stage ``drive`` (``none`` = never drives the bus,
    ``tristate``, ``partial`` + ``drive_mask``, ``open_collector``,
    ``unknown`` = not documented), ``connected`` and the address range.
    Flags per address: ``unmapped`` (a read returns the undriven-bus
    model), ``dir_split``, ``potential_conflict`` (two drivers overlap),
    ``conflict_seen``, ``ghost_seen`` (the program touched an address
    without an owner). The header carries the bus model: ``conflict_policy``
    (``refuse`` / ``and`` / ``first``), ``bus_idle`` (``latch`` = last byte
    read from memory, ``const`` = ``bus_idle_value``) and the ``idle_byte``
    in effect. Details and recipes: ``emulator://docs/bus_map``.

    Args:
        include: parts to return, any of ``"ports"``, ``"mmio"``,
            ``"devices"``, ``"activity"``; None = all. ``activity`` adds
            per-port counters and last values (live only while
            ``tracking_active``, i.e. while the I/O Ports or Bus Map window
            is open in the GUI).
        only_mapped: True = omit ports and MMIO cells without any owner.

    Returns:
        JSON ``{"platform", "supported", "devbus_supported",
        "conflict_policy", "bus_idle", "bus_idle_value", "idle_byte",
        "tracking_active", "mmio_mapped_now", "frame", "devbus":
        {"registered", "connected"}, "ports": [{"port", "owners": [{"id",
        "name", "kind", "slot", "dir", "drive", "drive_mask", "connected",
        "range", "source_note"}], "flags", "last_in", "last_out",
        "hits_in_per_sec", "hits_out_per_sec", "total_in", "total_out",
        "ghost_hits", "conflict_hits"}], "mmio": [{"addr", "owners",
        "flags", "when", "last_write", "hits_out_per_sec"}], "devices":
        [{"id", "name", "kind", "connected", "slot", "ports", "mmio",
        "drive", "glyph_source", "render_row", "regions", "outputs"}]}``.
        ``supported`` is true on every core (static owner table of the
        board); ``devbus_supported`` (expansion devices, conflict policy,
        bus_idle settings) only on the MZ-700 core.
    """
    data: dict[str, Any] = {"only_mapped": bool(only_mapped)}
    if include is not None:
        data["include"] = list(include)
    resp = await _send_request("get_bus_map", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bus_peek(port: NumInt = -1, addr: NumInt = -1) -> str:
    """Read one bus address without side effects, with the bus resolution.

    Read-only, allowed during replay. Unlike ``emu_io_read`` (the real
    path: FDC status clears, CRTC strobes, device WAIT) it asks the
    expansion devices through their side-effect-free ``peek`` handlers,
    board chips through the register mirrors of the I/O catalog or the
    memory peek, and fills undriven bits from the undriven-bus model
    (``bus_idle``). Use it to see what the CPU would read at an address
    the Bus Map marks as owned, split or unmapped. Details:
    ``emulator://docs/bus_map``.

    Args:
        port: I/O port 0-65535 (decoded by the low byte; the high byte is
            what register B would carry). Exactly one of ``port`` / ``addr``.
        addr: MMIO address in the window 0xE000-0xE0FF.

    Returns:
        JSON ``{"port" | "addr": int, "value": int, "driven_mask": int,
        "source": "devbus" | "board" | "idle"}``. ``driven_mask`` 0 means
        nobody drives the bus and ``value`` is the idle model (latch or the
        configured constant); bits outside the mask are idle bits too.
        Errors: both or none of ``port`` / ``addr``, ``addr`` outside the
        window.
    """
    data: dict[str, Any] = {}
    if port >= 0:
        data["port"] = int(port)
    if addr >= 0:
        data["addr"] = int(addr)
    resp = await _send_request("bus_peek", data)
    return json.dumps(_data_or_error(resp))


# === V1.C.1 - HID input Tools ========================================
# Simulace klávesnice + joysticku přes PIO8255 VKBD matrix (= virtual
# keyboard matrix paralelní s fyzickou SDL scan). Klíčové pro user
# simulation use case z rozboru sekce 2.3.
#
# WARNING token v každé description je nutný (= AI klient může spustit
# nezamýšlené BASIC příkazy nebo přepsat BASIC program přes RUN+RETURN).
#
# Frame timing: frames / frame_per_key / hold_frames / gap_frames jsou
# snímky EMULACE (50 Hz PAL), nezávisle na rychlosti emulace (normal, MAX
# SPEED, zpomalení s CDL). Stisky a uvolnění provádí emu vlákno na
# hranicích snímků (backend hid_script.c). Default frames=3 (60 ms emulace)
# odpovídá realistické délce stisku. Pro precision timing použij
# emu_input_send_keys_with_delays. Timeout requestu roste s délkou
# sekvence (_hid_timeout_s).


@mcp.tool()
async def emu_input_send_key(key: str, frames: NumInt = 6) -> str:
    """Send a single keypress (press + hold N frames + release).
    WARNING: User input simulation can cause unexpected emulator
    behavior (= triggers BASIC commands, modifies running program
    state). Use with explicit user consent.

    Args:
        key: Key identifier. ONE name table is shared by
            emu_input_send_key, emu_input_send_keys (key_names),
            emu_input_press_key, emu_input_release_key and
            emu_input_send_keys_with_delays. Supported names
            (case-insensitive): RETURN/ENTER/CR, SPACE, BACKSPACE/DELETE/DEL,
            INSERT/INS/INST, ESC/ESCAPE/BREAK, TAB, SHIFT, CONTROL/CTRL,
            GRAPH, ALPHA, BLANK, LIBRA, F1..F9, cursor keys
            ARROW_UP/DOWN/LEFT/RIGHT = UP/DOWN/LEFT/RIGHT =
            CURSOR_UP/DOWN/LEFT/RIGHT, and the arrow-glyph character keys
            UP_ARROW / DOWN_ARROW (not cursor movement). See
            emulator://docs/mz800_keyboard.
            ASCII fallback: single-char string ("A", "1", "?") or
            explicit "ASCII:<char>" prefix. An unknown name returns
            "Unknown key '<name>'. Closest valid names: ...".
        frames: Number of EMULATED frames to hold the key (default 6 =
            120 ms of emulated time at 50 Hz PAL; the boot menu of the
            MZ-800 and the MZ-1500 misses a key held for 3 frames at
            some moments). Maximum 600 frames.

    Timing: ``frames`` counts emulated frames, independent of the
    emulation speed (normal, ``emu_set_speed(mode="max")``, or slower
    than real time e.g. with CDL). The emulator itself presses and
    releases the key on frame boundaries. If the emulator is paused, it
    runs exactly ``frames`` frames and pauses again; if it is running, it
    keeps running. The call returns after the key was released.

    Returns:
        JSON ``{"key": str, "col": int, "bit": int, "shift": bool,
        "frames": int, "sent": true, "landing_verified": bool,
        "emu_frames": int, "complete": bool, "interrupted": bool}`` or
        ``{"error": "..."}``. ``emu_frames`` = emulated frames that
        actually elapsed between press and release. ``interrupted:
        true`` = the hold was cut short (breakpoint hit, ``emu_pause``,
        GUI pause, reset or a stuck emulation); the key was released.

        NOTE: ``sent: true`` only means the host-side key injection was
        performed; it is NOT a guarantee the guest read the key.
        ``landing_verified`` is a real readback: while the key is held
        the emulator watches the PPI Port B reads, and the flag is
        ``true`` only if the guest scanned the key's column during the
        hold (i.e. it actually read the key), ``false`` otherwise. The
        guest may miss the key if it currently scans only a narrow
        subset of keyboard columns (e.g. a running program with the ROM
        unmapped) or if ``frames`` is 0. If a key does not land, hold it
        longer (``frames``), make sure the guest is at a prompt that
        scans the keyboard, or reset the emulator.
    """
    if not key:
        return json.dumps({"error": "key must be non-empty"})
    if frames < 0 or frames > 600:
        return json.dumps({"error": "frames must be 0..600"})
    resp = await _send_request(
        "input_send_key", {"key": key, "frames": frames},
        timeout_s=_hid_timeout_s(frames))
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "input_send_key failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_input_send_keys(
    text: str, encoding: str = "ascii", frame_per_key: NumInt = 6
) -> str:
    """Send a sequence of keys (= simulated typing).
    WARNING: User input simulation can cause unexpected emulator
    behavior. For typing into BASIC interpreter use carefully.

    Args:
        text: Text to type. Format depends on encoding.
        encoding: ``"ascii"`` (default, plain text e.g. ``"RUN\\r"``;
            ``"\\r"``, ``"\\n"`` and the pair ``"\\r\\n"`` type the CR key
            once; a character the keyboard cannot type is skipped and
            reported in ``skipped`` and ``warning``)
            or ``"key_names"`` (JSON array string of key names
            e.g. ``'["SHIFT","CURSOR_RIGHT","RETURN"]'``; same names
            as emu_input_send_key / emu_input_press_key, an unknown name
            fails the whole call before any key is sent).
        frame_per_key: EMULATED frames to hold each key (default 6).
            Consecutive keys are separated by 1 frame with no key
            pressed, so that repeated keys (e.g. "LL") register as two
            presses.

    Limit: at most 256 keys per call (skipped characters do not count, the
    pair ``"\\r\\n"`` is one key). The rest of the text is not typed: the
    result field ``truncated`` counts the characters (key names) left out
    and ``warning`` says "Text truncated: N character(s) after the first
    256 keys were not typed" (key_names: "N key name(s) after the first 256
    keys were not sent"). Split a longer text into several calls.

    Timing: frames are emulated frames, independent of the emulation
    speed; the emulator presses and releases the keys on frame
    boundaries. A paused emulator runs exactly the length of the
    sequence and pauses again; a running one keeps running.

    Returns:
        JSON ``{"keys_sent": int, "keys_landed": int,
        "total_frames": int, "encoding": str,
        "landing_verified": bool, "emu_frames": int,
        "complete": bool, "interrupted": bool, "skipped": int,
        "truncated": int}`` (with
        ``"warning": "Skipped N character(s) that cannot be typed: U+010D,
        ..."`` when ``skipped`` > 0; at most 16 code points are named) or
        ``{"error": "..."}``. ``skipped`` counts the characters of an
        ``ascii`` text that were not typed (always 0 for ``key_names``,
        where an unknown name is an error). ``truncated`` counts the
        characters (key names) after the limit of 256 keys; several warnings
        are joined by "; ". ``emu_frames`` = emulated frames that
        actually elapsed; ``interrupted: true`` = the sequence was cut
        short (breakpoint, pause, reset); ``keys_sent`` then counts only
        the keys that were fully pressed and released.

        NOTE: ``keys_sent`` counts host-side key injections into the
        virtual matrix, NOT keys the guest actually read.
        ``keys_landed`` is a real readback counting how many of them the
        guest actually read: while each key is held the emulator watches
        the PPI Port B reads, and a key lands only if the guest scanned
        its column during the hold. ``landing_verified`` is ``true``
        only when every sent key landed (``keys_landed == keys_sent``
        and ``keys_sent > 0``), ``false`` otherwise. The guest may miss
        keys if it currently scans only a narrow subset of keyboard
        columns (e.g. a running program with the ROM unmapped). If keys
        do not land, hold them longer (``frame_per_key``), make sure the
        guest is at a prompt that scans the keyboard, or reset the
        emulator.
    """
    if encoding not in ("ascii", "key_names"):
        return json.dumps({"error": f"Invalid encoding: {encoding}"})
    if frame_per_key < 0 or frame_per_key > 600:
        return json.dumps({"error": "frame_per_key must be 0..600"})
    # Horní odhad počtu kláves: backend napíše nejvýš 256 kláves a žádná
    # klávesa nemá méně než jeden znak textu (platí i pro key_names).
    max_keys = min(len(text), 256)
    resp = await _send_request(
        "input_send_keys",
        {"text": text, "encoding": encoding,
         "frame_per_key": frame_per_key},
        timeout_s=_hid_timeout_s(max_keys * (frame_per_key + 1)))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "input_send_keys failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_input_press_key(key: str) -> str:
    """Press and HOLD a key (no auto-release).
    WARNING: Key remains held until emu_input_release_key is called.
    Forgetting to release can permanently block keyboard input in
    the emulated program. Use with care.

    Useful for held modifiers (SHIFT, CONTROL) combined with other
    keypresses, or for sustained joystick-like input via cursor keys.

    Args:
        key: Key identifier (see emu_input_send_key for supported
            names and ASCII fallback).

    Returns:
        JSON ``{"key": str, "col": int, "bit": int, "shift": bool,
        "pressed": true}`` or ``{"error": "..."}``.
    """
    if not key:
        return json.dumps({"error": "key must be non-empty"})
    resp = await _send_request("input_press_key", {"key": key})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "input_press_key failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_input_release_key(key: str = "") -> str:
    """Release a held key, or release ALL keys if no name given.
    WARNING: User input simulation. If ``key`` is empty, releases
    EVERY pressed key in the virtual keyboard matrix.

    Args:
        key: Key identifier (empty string = release all keys).

    Returns:
        JSON ``{"key": str|null, "released_all": bool}`` or
        ``{"error": "..."}``.
    """
    resp = await _send_request("input_release_key", {"key": key})
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "input_release_key failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_input_send_joystick(
    port: NumInt, state: NumInt, frames: NumInt = 3
) -> str:
    """Send a joystick state (8-bit bitmask) + hold + release.
    WARNING: User input simulation. Bit assignments are Sharp MZ
    standard (active-HIGH on this MCP interface, native hardware
    is active-LOW; the bridge converts internally):

    - Bit 0: UP    Bit 1: DOWN   Bit 2: LEFT   Bit 3: RIGHT
    - Bit 4: FIRE1 Bit 5: FIRE2  Bit 6,7: unused

    The program sees the state whatever device the port has in the
    settings (JOY/joy1_type, joy2_type: NONE, numeric keypad or a host
    joystick); with a host joystick or the numeric keypad both inputs
    combine. Input recordings store what the program saw.

    Args:
        port: Joystick port (0 or 1).
        state: 8-bit bitmask (0 = no input, 0x01 = UP only,
            0x11 = UP + FIRE1).
        frames: Hold duration in EMULATED frames (default 3, max 600),
            independent of the emulation speed (see emu_input_send_key).

    Returns:
        JSON ``{"port": int, "state": int, "frames": int,
        "sent": true, "emu_frames": int, "complete": bool,
        "interrupted": bool}`` or ``{"error": "..."}``. An error is
        also returned by a platform without joystick (MZ-700).
    """
    if port not in (0, 1):
        return json.dumps({"error": "port must be 0 or 1"})
    if state < 0 or state > 255:
        return json.dumps({"error": "state must be 0..255"})
    if frames < 0 or frames > 600:
        return json.dumps({"error": "frames must be 0..600"})
    resp = await _send_request(
        "input_send_joystick",
        {"port": port, "state": state, "frames": frames},
        timeout_s=_hid_timeout_s(frames))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "input_send_joystick failed")})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_input_send_keys_with_delays(events: list) -> str:
    """Send a timing-controlled key sequence (precision replay).
    WARNING: User input simulation. Use for game speedrun replay,
    BASIC stress tests, or any scenario requiring exact frame timing
    between keypresses.

    Each event in the list is a dict:
    - ``key`` (str): key identifier (see emu_input_send_key)
    - ``hold_frames`` (int): how long to hold (default 3, max 600)
    - ``gap_frames`` (int): frames between this release and next
      press (default 0, max 600); the gap after the last event is
      waited too

    Timing: all frames are EMULATED frames, exact and independent of the
    emulation speed (normal, MAX SPEED, slowed down by CDL). The emulator
    itself presses and releases the keys on frame boundaries. A paused
    emulator runs exactly the length of the sequence and pauses again; a
    running one keeps running. The call returns when the sequence ends
    (its timeout grows with the sequence length).

    Args:
        events: List of event dicts (max 256 events).

    Returns:
        JSON ``{"events_processed": int, "total_frames": int,
        "emu_frames": int, "complete": bool, "interrupted": bool}``
        or ``{"error": "..."}``. ``total_frames`` = sum of hold+gap of
        the processed events, ``emu_frames`` = emulated frames that
        actually elapsed (equal when complete). ``interrupted: true`` =
        cut short by a breakpoint, pause or reset; the held key was
        released and ``events_processed`` counts finished events only.
    """
    if not isinstance(events, list) or not events:
        return json.dumps(
            {"error": "events must be a non-empty list"})
    if len(events) > 256:
        return json.dumps({"error": "max 256 events per call"})
    total = 0
    for ev in events:
        if isinstance(ev, dict):
            for name, default in (("hold_frames", 3), ("gap_frames", 0)):
                v = ev.get(name, default)
                if isinstance(v, int):
                    total += min(max(v, 0), 600)
    resp = await _send_request(
        "input_send_keys_with_delays", {"events": events},
        timeout_s=_hid_timeout_s(total))
    if not resp.get("success", False):
        return json.dumps(
            {"error": resp.get("error", "input_send_keys_with_delays failed")})
    return json.dumps(_data_or_error(resp))


# === V1.B.3 - hot-swap workflow Tools (pipe transport only) ==========
# AI dev cyklus stop -> rebuild mz800emu.exe -> start bez restartu
# Claude Code session. Nevolá emu_stop v TCP módu - vrátí error
# (= TCP attach k existující GUI session, kterou by hot-swap zabil).
#
# State preservation NENI automatický - AI klient musí explicit
# snapshot_save_buffer před emu_stop a snapshot_load_buffer po emu_start
# (= deferred do AI workflow, viz devdoc/mcp-server/hot-swap.md).


@mcp.tool()
async def emu_stop() -> str:
    """Gracefully terminate the emulator child process (pipe transport only).

    The mcp_server.py wrapper itself keeps running and remains attached
    to the Claude Code session. After stop the user can replace
    ``mz800emu.exe`` on disk (e.g. ``make mz800emu``), then invoke
    ``emu_start`` to spawn a fresh child without restarting Claude Code.

    WARNING: Emulator state (RAM, registers, breakpoints, watches) is
    discarded on stop. Call ``emu_snapshot_save_buffer`` first if you
    need to restore state via ``emu_snapshot_load_buffer`` after
    ``emu_start``. Hot-swap is rejected in TCP transport mode (the
    server would kill the user's live GUI session).

    Returns:
        JSON ``{"stopped": true, "transport": "pipe"}`` on success,
        or ``{"error": "..."}`` (TCP transport, transport not connected,
        ...).
    """
    if TRANSPORT_KIND != "pipe":
        return json.dumps(
            {"error": "hot-swap requires pipe transport "
                       "(current: " + TRANSPORT_KIND + ")"})

    global _transport, _reader_task

    if _transport is None or not _transport.is_alive():
        return json.dumps(
            {"error": "transport not connected (call any tool first "
                       "or invoke emu_start)"})

    # Konec backendu vyžádal wrapper - reader ho nesmí hlásit jako pád.
    _transport.expected_exit = True

    # Pošli emu_stop request. Backend response = success + trigger
    # shutdown callback. Po triggeru emu thread končí, child proces
    # se brzy ukončí.
    resp_data: dict[str, Any] = {}
    try:
        resp = await asyncio.wait_for(_send_request("emu_stop"),
                                       timeout=5.0)
        resp_data = resp.get("data", {}) if resp.get("success") else \
            {"error": resp.get("error", "emu_stop failed")}
    except asyncio.TimeoutError:
        # I tak posílíme s cleanup - child už pravděpodobně skončil.
        log.warning("emu_stop response timeout (child likely exited)")
        resp_data = {"stopped": True, "transport": "pipe",
                     "warning": "response timeout"}
    except Exception as e:
        log.warning("emu_stop request failed: %s", e)
        resp_data = {"error": f"emu_stop request failed: {e}"}

    # Lokální cleanup transportu - reader task se zastaví na EOF,
    # ale my proaktivně disconnect + reset state pro emu_start.
    try:
        await _transport.disconnect()
    except Exception as e:
        log.warning("transport disconnect after emu_stop failed: %s", e)
    _transport = None

    if _reader_task is not None:
        _reader_task.cancel()
        try:
            await _reader_task
        except (asyncio.CancelledError, Exception):
            pass
        _reader_task = None

    return json.dumps(resp_data)


@mcp.tool()
async def emu_start(binary_path: str = "") -> str:
    """Spawn a fresh emulator child process (pipe transport only).

    Counterpart to ``emu_stop`` for the hot-swap workflow. Re-spawns
    ``mz800emu.exe --mcp-pipe`` as a child subprocess, reads the hello
    message and the wrapper is ready to dispatch further tools.

    This is the only MCP Tool that lives purely in the Python wrapper
    (no C-side dispatch handler) - the emu binary cannot spawn itself,
    only the wrapper can manage subprocess lifecycle.

    Args:
        binary_path: Optional override path to mz800emu.exe. If empty
            (default), uses the path configured via the ``MZ800EMU_EXE``
            env var or the default location next to mcp_server.py.

    Returns:
        JSON ``{"started": true, "exe": "<path>", "commands": <int>}``
        on success, or ``{"error": "..."}`` (TCP transport, already
        running, binary not found).
    """
    if TRANSPORT_KIND != "pipe":
        return json.dumps(
            {"error": "hot-swap requires pipe transport "
                       "(current: " + TRANSPORT_KIND + ")"})

    global _transport, EMU_EXE, _last_exit, _restart_notice

    if _transport is not None and _transport.is_alive():
        return json.dumps(
            {"error": "emulator already running (call emu_stop first)"})

    # Explicitní start: případný předchozí pád se už klientovi neoznamuje
    # (nový proces si vyžádal sám).
    _last_exit = None
    _restart_notice = None

    # Override binární cesty (= explicit argument vždy vítězí nad env).
    if binary_path:
        EMU_EXE = binary_path
        log.info("emu_start: EMU_EXE override -> %s", EMU_EXE)

    if not Path(EMU_EXE).is_file():
        return json.dumps(
            {"error": f"mz800emu binary not found at {EMU_EXE} "
                       "(set MZ800EMU_EXE env or pass binary_path)"})

    # _ensure_connected provede spawn + reader task + hello payload.
    try:
        await _ensure_connected()
    except Exception as e:
        log.exception("emu_start: _ensure_connected failed")
        return json.dumps({"error": f"spawn failed: {e}"})

    return json.dumps({
        "started": True,
        "exe": EMU_EXE,
        "commands": len(_emu_hello.get("commands", [])),
    })


# === V1.E.2 - CPU control + details Tools ============================
# Vystavuje 9 backend dbgapi handlerů jako MCP Tools (5 jednoduchých +
# 2 CPU flags + 2 details). Wire descriptions anglicky, doplňují
# emu_get_registers / emu_set_register o per-register read, IM/IFF
# selektivní get/set, raster/cycle introspection a atomic batch snapshot
# pro UI/AI klienty potřebující synchronizovaný stav CPU panelu.


@mcp.tool()
async def emu_get_reg(reg: str) -> str:
    """Read the value of a single Z80 register.

    Cheaper than ``emu_get_registers`` when the caller only cares about
    one register (= 1 backend round-trip with a 16-bit result vs. all 14
    registers). Accepts the same case-insensitive register names returned
    by ``emu_get_registers``: ``AF``, ``BC``, ``DE``, ``HL``, ``AF_`` /
    ``AF2``, ``BC_`` / ``BC2``, ``DE_`` / ``DE2``, ``HL_`` / ``HL2``,
    ``IX``, ``IY``, ``SP``, ``PC``, ``WZ``, ``IR``. For the ``IR``
    register the backend returns the composite ``(I << 8) | R``.

    Args:
        reg: register name (case-insensitive).

    Returns:
        JSON ``{"reg": "PC", "value": <int>}`` on success, or
        ``{"error": "..."}`` for unknown names / dispatch failures.
    """
    resp = await _send_request("get_reg", {"reg": reg})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_force_pause() -> str:
    """Force-pause the emulator (bypass standard pause path).

    Same semantics as ``emu_pause`` in the current implementation - the
    distinction is reserved for future contexts that could block a
    regular pause (e.g. running BP handler). Use this when you want a
    stable snapshot from any thread without worrying about pause path
    interference.

    Returns:
        JSON ``{"paused": true}`` on success.
    """
    resp = await _send_request("force_pause")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_set_user_cycle_origin(value: NumInt = -1) -> str:
    """Reset the User cycle counter origin to a specific T-state snapshot.

    The User cycle counter is displayed in the CPU panel as
    ``total_cycles - user_cycle_origin``. Calling this tool re-baselines
    that counter at the supplied absolute T-state value, or at the
    current ``total_cycles`` if ``value`` is negative / omitted (=
    "Reset to 0" behaviour).

    Args:
        value: Absolute T-state snapshot to install as the new origin
            (0..0xFFFFFFFF). Pass -1 (default) to snapshot the current
            ``cpu->total_cycles``.

    Returns:
        JSON ``{"reset": true, "origin": <int>}`` on success.
    """
    payload: dict[str, int] = {}
    if value >= 0:
        if value > 0xFFFFFFFF:
            return json.dumps(
                {"error": "value must be in range 0..0xFFFFFFFF"})
        payload["value"] = value
    resp = await _send_request("set_user_cycle_origin", payload or None)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_im2_vector() -> str:
    """Return the Z80 IM 2 ISR vector snapshot (PIO-Z80 platforms only).

    Tool variant alongside the read-only Resource ``cpu/im2_vector``.
    Useful in a workflow where the AI client wants to assert the current
    IM 2 dispatch target without bringing in a separate Resource fetch.

    Returns:
        JSON ``{"available": bool, "im": int, "i": int, "vec": int,
        "isr_addr": int, "isr_target": int, "pio_irq_pending": bool,
        "pio_source": int}``. ``available`` is ``false`` on MZ-700 (no
        PIO-Z80 silicon); other fields are then meaningless.
        ``pio_source`` is ``0`` for PIO-A, ``1`` for PIO-B.
    """
    resp = await _send_request("get_im2_vector")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_raster_pos() -> str:
    """Return the current GDG raster position and Z80 cycle counters.

    Cheap read-only sample of where the GDG beam is and how many
    T-states have elapsed. Used by the CPU panel's "Cycles & raster"
    section; exposed to MCP for AI agents that synchronise actions to
    the raster (e.g. mid-frame palette swaps, BCOL effects).

    Returns:
        JSON ``{"frame_number": int, "scanline": int,
        "column_pixel": int, "total_cycles": int,
        "frame_cycles": int}``. ``scanline`` is in ``0..VIDEO_SCREEN_HEIGHT-1``
        (= 312 for MZ-800 PAL).
    """
    resp = await _send_request("get_raster_pos")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_cpu_flags() -> str:
    """Return the full auxiliary CPU state snapshot (IFF/IM/HALT/...).

    Returns the contents of ``st_DBGAPI_CPU_FLAGS`` in one round-trip:
    master and shadow interrupt enable, current Interrupt Mode, HALT
    state, INT/NMI pending lines, EI delay flag, internal Q register,
    cumulative and per-frame T-state counters, instruction T-state
    offset and the I / R registers.

    Returns:
        JSON ``{"iff1": bool, "iff2": bool, "im": int, "halted": bool,
        "int_pending": bool, "nmi_pending": bool, "ei_delay": bool,
        "q": int, "total_cycles": int, "frame_cycles": int,
        "op_tstate": int, "i": int, "r": int}``.
    """
    resp = await _send_request("get_cpu_flags")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_set_cpu_flags(iff1: NumInt = -1, iff2: NumInt = -1,
                            im: NumInt = -1, i: NumInt = -1,
                            r: NumInt = -1,
                            expected: Optional[dict[str, int]] = None,
                            expected_state_rev: NumInt | None = None,
                            on_history_change: Optional[str] = None) -> str:
    """Selectively update Z80 interrupt-related state (IFF1/IFF2/IM/I/R).

    WARNING: This is a destructive operation. Each argument is optional
    (pass ``-1`` / default to skip); only the fields that are explicitly
    provided are written. The emulator builds the ``update_mask`` from
    the present fields and applies them in a safepoint between
    instructions.

    Other ``st_DBGAPI_CPU_FLAGS`` members (HALT state, INT/NMI pending,
    Q register, cycle counters) are read-only via ``emu_get_cpu_flags``
    and cannot be mutated here - they are emulator-internal state.

    Args:
        iff1: master interrupt enable (0 or 1).
        iff2: shadow interrupt enable (0 or 1).
        im: Interrupt Mode (0, 1 or 2). Other values are rejected.
        i: Interrupt Vector register (0..255).
        r: Memory Refresh register (0..255). All 8 bits are written,
            including bit 7, the same as the LD R,A instruction (the
            refresh counter itself only increments bits 0-6).
        expected: conditional write - expected current values of the
            fields being written, e.g. ``{"iff1": 1}`` together with
            ``iff1=0`` (only fields this call writes; ``r`` compares the
            whole byte). On a mismatch nothing is written and the error
            starts with ``Precondition failed: cpu flags changed``.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"updated": ["iff1", "im", ...], "values": {...},
        "previous": {...}}`` where ``updated`` lists the field names that
        were written, ``values`` echoes their final values and
        ``previous`` their values before the write. ``{"error": "..."}``
        is returned when no field is provided or the IM value is out
        of range.
    """
    payload: dict[str, Any] = {}
    if iff1 >= 0:
        if iff1 not in (0, 1):
            return json.dumps({"error": "iff1 must be 0 or 1"})
        payload["iff1"] = iff1
    if iff2 >= 0:
        if iff2 not in (0, 1):
            return json.dumps({"error": "iff2 must be 0 or 1"})
        payload["iff2"] = iff2
    if im >= 0:
        if im not in (0, 1, 2):
            return json.dumps({"error": "im must be 0, 1 or 2"})
        payload["im"] = im
    if i >= 0:
        if not (0 <= i <= 0xFF):
            return json.dumps({"error": "i must be in range 0..255"})
        payload["i"] = i
    if r >= 0:
        if not (0 <= r <= 0xFF):
            return json.dumps({"error": "r must be in range 0..255"})
        payload["r"] = r
    if not payload:
        return json.dumps(
            {"error": "no field specified - provide at least one of "
                       "iff1/iff2/im/i/r"})
    if expected:
        payload["expected"] = dict(expected)
    resp = await _send_request("set_cpu_flags", _with_rev(payload, expected_state_rev, on_history_change))
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_last_instr() -> str:
    """Return the most recently completed Z80 instruction from the
    debugger history ring.

    No arguments. Looks up the newest slot in ``g_debugger_history``
    and returns the instruction's address, raw bytes and decoded
    length. The mnemonic is not included to keep the payload small;
    pass the returned ``addr`` to ``emu_dasm(addr, 1)`` if a textual
    mnemonic is needed.

    The history ring is recorded only while the debugger is active
    (``TEST_DEBUGGER_CPUHIST_ACTIVE``). If the ring is empty or the
    debugger has not yet executed an instruction, ``valid`` is ``false``
    and the other fields are zero / empty.

    Returns:
        JSON ``{"valid": bool, "addr": int, "bytes_hex": string,
        "length": int}``. ``bytes_hex`` is a space-separated hex string
        of 1..4 bytes; ``length`` is the instruction length in bytes.
    """
    resp = await _send_request("get_last_instr")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_get_cpu_panel_batch(want_im2: bool = False,
                                  want_raster: bool = False,
                                  want_last_instr: bool = False) -> str:
    """Atomically read registers + flags + raster + IM2 + last instruction.

    A single round-trip that synchronises the entire CPU panel: instead
    of 3-5 separate calls (``emu_get_registers`` + ``emu_get_cpu_flags``
    + ``emu_get_raster_pos`` + ``emu_get_im2_vector`` +
    ``emu_get_last_instr``) the emulator returns all of them sampled at
    the same safepoint. Removes visible jitter when the panel is
    refreshed while the emulator is running, and reduces UI thread
    blocking time.

    Args:
        want_im2: include ``im2`` sub-object (Z80 IM 2 ISR vector
            snapshot, PIO-Z80 platforms only). Defaults to ``False``.
        want_raster: include ``raster`` sub-object (GDG raster
            position + cycle counters). Defaults to ``False``.
        want_last_instr: include ``last_instr`` sub-object (newest
            history ring entry). Defaults to ``False``.

    Returns:
        JSON object with ``regs`` (14 Z80 registers), ``flags`` (same
        schema as ``emu_get_cpu_flags``), ``frame_number``,
        ``user_cycle_origin``, ``has_pioz80`` plus ``veca/vecb/isra/
        isrb`` and ``pio_int_vec_a/b`` (always populated as a schema;
        zero on MZ-700). Optional sub-objects ``im2``, ``raster`` and
        ``last_instr`` are present only when the corresponding
        ``want_*`` flag was set.
    """
    payload: dict[str, bool] = {}
    if want_im2:
        payload["want_im2"] = True
    if want_raster:
        payload["want_raster"] = True
    if want_last_instr:
        payload["want_last_instr"] = True
    resp = await _send_request("get_cpu_panel_batch", payload or None)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_state_observe(windows: list[dict[str, Any]],
                            include: list[str] | None = None,
                            hashes: list[str] | None = None,
                            want_data: bool = True,
                            if_state_rev_differs: NumInt | None = None) -> str:
    """Read registers, flags and several memory windows from ONE moment.

    Use this instead of ``emu_get_cpu_panel_batch`` + ``emu_mem_read``
    whenever registers and memory must belong together (a pointer and the
    data it points to, a counter and its register copy). Two separate
    calls always come from two different moments while the emulator runs;
    this tool reads everything in one pass of the emulator thread. While
    running the moment is the start of a video frame (the call waits up
    to one frame, about 20 ms); in pause it is the paused state.

    Each window is either a CPU address range read through the current
    memory map, ``{"addr": 0x3000, "len": 2}``, or a physical region from
    ``emu_regions_list`` addressed by kind and sub_id (not by region id,
    so it stays valid after a hardware change),
    ``{"region": {"kind": "vram_phys_plane", "sub_id": 0}, "offset": 0,
    "length": 256}``. Optional per window: ``name`` (echoed back, max 64
    characters) and ``want_data``. At most 16 windows and 65536 bytes in
    total. Reads have no side effects.

    Each returned window has ``sha256`` (same as ``emu_mem_read`` /
    ``emu_region_read`` of the same range - pass it as ``expected_sha256``
    to a conditional write) and ``data_b64`` unless ``want_data`` is
    false. A region that is not connected gives the window
    ``error: "region_unavailable"`` and ``complete: false``; the call
    still succeeds. Prefer ``want_data=False`` above a few KiB to keep the
    response small. See ``emulator://docs/state_observe``.

    Args:
        windows: list of 0..16 windows (see above).
        include: optional sections ``raster``, ``im2``, ``last_instr``
            (schema of ``emu_get_cpu_panel_batch``) and ``memory_map``
            (16 slots of 4 KiB with the page ``kind`` of the current
            banking).
        hashes: optional SHA-256 of whole state parts ``cpu``, ``ram``,
            ``vram``, ``memext``, ``pcg`` (same definition as replay and
            ``result.json``; a part that does not exist is ``null``).
        want_data: default for windows without their own ``want_data``.
        if_state_rev_differs: ``state_rev`` of your previous read; in
            pause, when the state revision still equals it, nothing is
            read and the reply is only ``{"not_modified": true,
            "state_rev", "run_seq", "running": false, "stable": true}``.
            While running the full answer always comes.

    Returns:
        JSON object with ``run_seq``, ``state_rev`` (revision of the
        machine state at the read; while paused equal revisions mean the
        state did not change, see ``emulator://docs/state_revision``),
        ``running``, ``stable`` (true only
        in pause), ``drain`` (``frame`` or ``paused``), ``time``
        (``frame``, ``frame_ticks``, ``ticks`` = absolute GDG time that
        never wraps, ``total_cycles``), ``regs``,
        ``flags``, ``windows``, ``complete`` and the requested optional
        sections.
    """
    payload: dict[str, Any] = {"windows": windows, "want_data": bool(want_data)}
    if include:
        payload["include"] = include
    if hashes:
        payload["hashes"] = hashes
    if if_state_rev_differs is not None:
        payload["if_state_rev_differs"] = if_state_rev_differs
    resp = await _send_request("state_observe", payload)
    return json.dumps(_data_or_error(resp))


# === V1.E.3 - Debugger control + PIO-Z80 IM2 vector ==================
# Programaticka kontrola debugger state (dosud jen z UI) a override IM2
# vektoru pro Z80 PIO porty A / B (= MZ-800 / MZ-1500; MZ-700 nema PIO-Z80
# a Tool vraci available=false).


@mcp.tool()
async def emu_debugger_activate() -> str:
    """Activate the internal debugger programmatically.

    Sets ``g_debugger.active = 1`` in the backend and recomputes the
    CPU callbacks, as opening the debug window does (the GUI window
    itself is not opened). CPU instruction history (``cpuhist``) and
    the memory heatmap (``mhmap``) then record if their mode is tied
    to the debugger window (WITH_WINDOW, or WITH_WINDOW_OR_BP for
    ``cpuhist``), so ``emu_get_last_instr`` and ``emu_history_get``
    start returning real data.

    Idempotent: calling on an already active debugger is a no-op
    beyond the response.

    Returns:
        JSON ``{"active": true}`` on success, ``{"error": "..."}``
        on backend failure.
    """
    resp = await _send_request("debugger_activate")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_debugger_deactivate() -> str:
    """Deactivate the internal debugger programmatically.

    Clears ``g_debugger.active`` in the backend and recomputes the
    CPU callbacks. CPU history and memory heatmap recording tied to
    the debugger window stop (in WITH_WINDOW_OR_BP ``cpuhist`` keeps
    recording while an enabled breakpoint exists). If the GUI debug
    window is open, it re-activates the debugger immediately.

    Idempotent. Use ``emu_is_debugger_active`` if the current state
    matters before deciding to call this.

    Returns:
        JSON ``{"active": false}`` on success, ``{"error": "..."}``
        on backend failure.
    """
    resp = await _send_request("debugger_deactivate")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_is_debugger_active() -> str:
    """Query whether the internal debugger is currently active.

    Cheap read-only probe. Returns the live value of
    ``TEST_DEBUGGER_ACTIVE``. Safe to call at any frequency; does
    not influence emulator state.

    Returns:
        JSON ``{"active": bool}``. ``true`` means that CPU history
        and heatmap recording tied to the debugger window
        (WITH_WINDOW, or the default WITH_WINDOW_OR_BP for CPU
        history) is running.
    """
    resp = await _send_request("is_debugger_active")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_set_pioz80_interrupt_vector(port: NumInt, vector: NumInt) -> str:
    """Override the Z80 PIO IM 2 interrupt vector for port A or B.

    WARNING: This is a destructive operation. Writes
    ``g_pioz80.port[port].interrupt_vector`` directly; bit 0 is masked
    out by the backend (Z80 PIO IVW spec - bit 0 is always 0 in a
    daisy chain). The write happens at an emulator safepoint between
    instructions; ``uint8_t`` atomicity is implicit, no extra lock
    is required.

    Platform: MZ-800 and MZ-1500 (= ``HAVE_PIOZ80 = 1``). On MZ-700
    the tool returns ``{"available": false, "reason": "platform has
    no Z80 PIO"}`` instead of an error, so a client can call it
    platform-agnostically.

    Args:
        port: 0 for PIOZ80 port A, 1 for port B. Other values are
            rejected with ``invalid params``.
        vector: 0..255. The byte that will be returned on the data
            bus during IM 2 acknowledge. The backend forces bit 0 to
            0 before writing.

    Returns:
        JSON ``{"available": bool, "port": int, "vector": int,
        "applied": bool}`` on success. ``vector`` echoes the final
        masked value. On MZ-700 the payload is ``{"available": false,
        "reason": "..."}``. ``{"error": "..."}`` for invalid params
        or backend failure.
    """
    if port not in (0, 1):
        return json.dumps({"error": "port must be 0 or 1"})
    if not (0 <= vector <= 0xFF):
        return json.dumps({"error": "vector must be in range 0..255"})
    payload = {"port": port, "vector": vector}
    resp = await _send_request("set_pioz80_interrupt_vector", payload)
    return json.dumps(_data_or_error(resp))


# === V1.E.4 - BP advanced + Stack analytics Tools ====================
# 6 BP advanced wrapperov nad existujucimi DBGAPI prikazmi (bp_update,
# bp_set_parent, bp_create_with_init, bpgrp_add/remove/update) + 6 stack
# analytics nad SP history a stack regions monitoring.


@mcp.tool()
async def emu_bp_create_with_init(addr: NumInt,
                                  fields: list[str] | None = None,
                                  values: dict | None = None) -> str:
    """Atomically create a breakpoint and initialise its fields.

    WARNING: This is a destructive operation. Combines
    ``breakpoints_add_auto(addr, name, parent)`` with a selective
    ``BP_UPDATE`` pass over ``fields``. Both happen inside a single
    DBGAPI safepoint, so other threads never observe the partially
    constructed breakpoint.

    Args:
        addr: Initial Z80 address for the breakpoint. Implicitly
            covered by the ``UM_ADDR`` bit (added to ``fields`` if
            omitted).
        fields: Names of payload fields to apply. Valid names match
            the ``DBGAPI_BP_UM_*`` mask bits, e.g. ``"enabled"``,
            ``"name"``, ``"type"``, ``"expr"``, ``"action"``,
            ``"hit_count"``, ``"bp_addr_space"``,
            ``"im2_vector_filter"``, ``"fwd_min_interval_ms"``,
            ``"fwd_max_fires"``, ...
        values: Map of field name to value. Only fields listed in
            ``fields`` are read from this map; surplus keys are
            ignored. Integer fields (``addr_end``, ``port``,
            ``addr_mask``, ...) accept a number or text such as
            ``"0xC0FF"`` (see ``emulator://docs/numbers``); a bad
            number returns ``{"error": "values.<field>: ..."}``. ``name`` / ``expr`` / ``action`` / ``event_name``
            accept ``None`` to clear the value. ``name`` without
            ``auto_name`` in ``fields`` turns the automatic name
            (``Addr: 0x....``, renamed on every address change) off;
            ``auto_name: true`` brings it back.
            ``bp_addr_space`` (``"cpu_view"`` default / ``"bank_offset"``)
            controls how ``addr`` is interpreted for a MEM_R / MEM_W
            breakpoint in the ``MMEXT_BANK`` zone (PEHU only):
            ``"bank_offset"`` matches an offset 0x0000-0x1FFF inside the
            bank regardless of the current CPU mapping.
            ``fwd_min_interval_ms`` (int ms; ``0`` = use the global /
            built-in default) and ``fwd_max_fires`` (int; ``0`` =
            unlimited) override the per-breakpoint rate limit for heavy
            forward actions (``snapshot`` / ``trace_save``); they guard
            against disk saturation on a hot breakpoint.

    See ``emulator://docs/bp_dsl`` for the ``expr`` condition syntax,
    ``emulator://docs/action_dsl`` for the action script syntax used
    by the ``action`` field, and ``emulator://docs/smart_vars`` for
    the ``$name`` variables written by the action.

    A range breakpoint needs both ``"addr_end"`` and
    ``"addr_match_mode"`` (value ``"RANGE"``) in ``fields``; a new
    breakpoint starts in ``SINGLE`` mode, where ``addr_end`` is ignored.

    Returns:
        JSON ``{"id": int, "created": bool, "addr_hex": "0xF633",
        "enabled": bool, "conflict_id": int}``. ``id`` is the newly
        allocated breakpoint ID or ``-1`` on failure. ``enabled`` is the
        state after all fields were applied (``enabled`` in ``fields`` is
        applied last, with the final type and address). A ``PC_EXEC``
        breakpoint on an address that another enabled ``PC_EXEC``
        breakpoint holds stays disabled: ``conflict_id`` is that
        breakpoint and the result carries ``warning``; the call still
        succeeds. When ``addr_end`` differs from ``addr`` but the match
        mode stays ``SINGLE``, the breakpoint is created anyway (it
        matches only ``addr``) and ``warning`` says so too.
    """
    if not (0 <= addr <= 0xFFFF):
        return json.dumps({"error": "addr must be in range 0..65535"})
    fields = list(fields or [])
    if "addr" not in fields:
        fields.append("addr")
    payload: dict = {"fields": fields, "addr": addr}
    try:
        values = _parse_bp_values(values)
    except ValueError as e:
        return json.dumps({"error": str(e)})
    if values:
        for k, v in values.items():
            if k not in payload:
                payload[k] = v
    resp = await _send_request("bp_create_with_init", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bp_set_parent(id: NumInt, parent_id: NumInt) -> str:
    """Reparent a breakpoint into another group (drag-drop semantics).

    Args:
        id: ID of an existing breakpoint.
        parent_id: Target group ID, or ``-1`` to move to root.

    Returns:
        JSON ``{"updated": bool}``. ``false`` indicates the breakpoint
        with ``id`` does not exist.
    """
    payload = {"id": id, "parent_id": parent_id}
    resp = await _send_request("bp_set_parent", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bp_update(id: NumInt,
                        fields: list[str],
                        values: dict | None = None) -> str:
    """Selectively update fields of an existing breakpoint.

    WARNING: This is a destructive operation. The backend iterates
    the ``update_mask`` bits assembled from ``fields`` and calls the
    matching ``breakpoints_set_*()`` setter for each. Fields not listed
    in ``fields`` are left untouched.

    Args:
        id: ID of an existing breakpoint.
        fields: Names of fields to apply (subset of
            ``DBGAPI_BP_UM_*``). An empty list is a successful no-op.
            Includes ``"fwd_min_interval_ms"`` / ``"fwd_max_fires"``
            for the per-breakpoint heavy-forward-action rate limit, and
            ``"bp_addr_space"`` (``"cpu_view"`` / ``"bank_offset"``) for
            a MEM_R / MEM_W breakpoint in the ``MMEXT_BANK`` zone
            (PEHU only).
        values: Map of field name to value. Same conventions as
            ``emu_bp_create_with_init``.

    See ``emulator://docs/bp_dsl`` for the ``expr`` condition syntax
    and ``emulator://docs/action_dsl`` for the action script syntax
    used by the ``action`` field.

    Returns:
        JSON ``{"updated": bool}``. ``false`` when the breakpoint
        ``id`` does not exist or an unknown enum value was supplied.
    """
    payload: dict = {"id": id, "fields": list(fields)}
    try:
        values = _parse_bp_values(values)
    except ValueError as e:
        return json.dumps({"error": str(e)})
    if values:
        for k, v in values.items():
            if k not in payload:
                payload[k] = v
    resp = await _send_request("bp_update", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bpgrp_add(name: str, parent: NumInt = -1) -> str:
    """Create a new breakpoint group.

    Args:
        name: Group label. Stored verbatim, max 31 chars + ``'\\0'``.
        parent: Parent group ID, or ``-1`` for root.

    Returns:
        JSON ``{"id": int}``. ``id`` is ``-1`` on failure (cyclic
        parent, missing parent ID, ...).
    """
    if not name:
        return json.dumps({"error": "name must be non-empty"})
    payload = {"name": name, "parent": parent}
    resp = await _send_request("bpgrp_add", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bpgrp_remove(id: NumInt) -> str:
    """Remove a breakpoint group by ID.

    WARNING: This is a destructive operation. Cascading delete /
    reparent of child breakpoints and sub-groups is handled by the
    backend (``breakpoints.c``).

    Args:
        id: ID of an existing group.

    Returns:
        JSON ``{"removed": bool}``.
    """
    payload = {"id": id}
    resp = await _send_request("bpgrp_remove", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_bpgrp_update(id: NumInt,
                           fields: list[str],
                           enabled: bool | None = None,
                           name: str | None = None,
                           bg_rgb: NumInt | None = None,
                           fg_rgb: NumInt | None = None,
                           parent: NumInt | None = None) -> str:
    """Selectively update fields of a breakpoint group.

    WARNING: This is a destructive operation. Fields not listed in
    ``fields`` are left untouched.

    Args:
        id: ID of an existing group.
        fields: Field names to apply: ``"enabled"``, ``"name"``,
            ``"colors"`` (= both ``bg_rgb`` and ``fg_rgb``),
            ``"parent"``.
        enabled: New enable flag (only when ``"enabled"`` in fields).
        name: New label (only when ``"name"`` in fields). ``None``
            clears the label.
        bg_rgb: New background RGB (only when ``"colors"`` in fields).
        fg_rgb: New foreground RGB (only when ``"colors"`` in fields).
        parent: New parent group ID, ``-1`` for root.

    Returns:
        JSON ``{"updated": bool}``. ``false`` if the group does not
        exist.
    """
    payload: dict = {"id": id, "fields": list(fields)}
    if enabled is not None:
        payload["enabled"] = bool(enabled)
    if name is not None:
        payload["name"] = name
    if bg_rgb is not None:
        payload["bg_rgb"] = int(bg_rgb)
    if fg_rgb is not None:
        payload["fg_rgb"] = int(fg_rgb)
    if parent is not None:
        payload["parent"] = int(parent)
    resp = await _send_request("bpgrp_update", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_history_enable(enabled: bool) -> str:
    """Enable or disable SP history recording.

    WARNING: This is a destructive operation. Disabling additionally
    flushes the ring buffer so the next enable starts with a clean
    state. The active flag wires into a hot-path call site in
    ``mzarch.c`` (= zero overhead while the default OFF state is in
    effect).

    Args:
        enabled: ``True`` to start recording, ``False`` to stop and
            flush.

    Returns:
        JSON ``{"enabled": bool}`` echoing the final state.
    """
    payload = {"enabled": bool(enabled)}
    resp = await _send_request("stack_history_enable", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_history_reset() -> str:
    """Flush the SP history ring buffer.

    WARNING: This is a destructive operation. Recording flag is
    preserved (= only the captured samples are dropped). Useful for
    the UI "Reset history" button before observing a specific code
    path.

    Returns:
        JSON ``{"reset": true}`` on success.
    """
    resp = await _send_request("stack_history_reset")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_regions_add(name: str, base: NumInt, limit: NumInt) -> str:
    """Add a new monitored stack region.

    Args:
        name: Region label, max 31 chars + ``'\\0'``.
        base: Top of the region (highest address).
        limit: Bottom of the region (must satisfy ``base > limit``).

    The backend rejects an invalid name (other characters than
    letters, digits and ``_``), a name another region already has,
    ``base <= limit`` and a ninth region (at most 8). It does NOT
    check whether the range overlaps another region: overlapping
    regions can be added, the SP and the push/pop counters are then
    credited to the first of them, and ``emu_stack_regions_edit``
    accepts for either of them only a range that no longer overlaps
    (a rename alone is refused).

    Returns:
        JSON ``{"index": int, "added": bool}``. ``index`` is the new
        slot 0..MAX-1 on success or ``-1`` on an invalid or duplicate
        name, an invalid range or a full list.
    """
    if not name:
        return json.dumps({"error": "name must be non-empty"})
    if not (0 <= base <= 0xFFFF) or not (0 <= limit <= 0xFFFF):
        return json.dumps({"error": "base and limit must be 0..65535"})
    payload = {"name": name, "base": base, "limit": limit}
    resp = await _send_request("stack_regions_add", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_regions_edit(index: NumInt, name: str,
                                 base: NumInt, limit: NumInt) -> str:
    """Edit an existing monitored stack region.

    WARNING: This is a destructive operation. On success the backend
    also resets the region watermark + push/pop counters (= old stats
    do not match the new range).

    Args:
        index: Region slot 0..count-1 to edit.
        name: New label.
        base: New top of region.
        limit: New bottom (``base > limit``).

    Returns:
        JSON ``{"updated": bool}``. ``false`` on invalid args, name
        conflict, range overlap or index out of bounds.
    """
    if not name:
        return json.dumps({"error": "name must be non-empty"})
    if index < 0:
        return json.dumps({"error": "index must be >= 0"})
    if not (0 <= base <= 0xFFFF) or not (0 <= limit <= 0xFFFF):
        return json.dumps({"error": "base and limit must be 0..65535"})
    payload = {"index": index, "name": name,
               "base": base, "limit": limit}
    resp = await _send_request("stack_regions_edit", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_regions_remove(index: NumInt) -> str:
    """Remove a monitored stack region.

    WARNING: This is a destructive operation.

    Args:
        index: Region slot to remove.

    Returns:
        JSON ``{"removed": bool}``. ``false`` if the index is out of
        range.
    """
    if index < 0:
        return json.dumps({"error": "index must be >= 0"})
    payload = {"index": index}
    resp = await _send_request("stack_regions_remove", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_stack_regions_reset_watermark(index: NumInt) -> str:
    """Reset watermark and push/pop counters of a single stack region.

    WARNING: This is a destructive operation. Region configuration
    (``name``, ``base``, ``limit``) is preserved; only the runtime
    statistics are zeroed.

    Args:
        index: Region slot whose stats should be reset.

    Returns:
        JSON ``{"reset": bool}``. ``false`` if the index is out of
        range.
    """
    if index < 0:
        return json.dumps({"error": "index must be >= 0"})
    payload = {"index": index}
    resp = await _send_request("stack_regions_reset_watermark", payload)
    return json.dumps(_data_or_error(resp))


# === V1.E.5 - Eventlog/TLOG Tools (6 Tools) =========================
# Wrappery nad Event Viewer ring bufferem. Backend je TLOG-style
# in-memory ring 24 B/event s 64-bit categories bitmask filter.
# Typický flow: set_mask -> start -> (emu run) -> stop -> iterate
# get_event(idx=0..count-1) -> clear.


@mcp.tool()
async def emu_regions_list() -> str:
    """List all physical memory regions of the current architecture.

    Returns a snapshot of regions (ROM lower/upper, CG-ROM, VRAM,
    CG-RAM/PCG, MemExt banks, Ramdisk banks, ...) with metadata. An
    ``id`` is an index into the list and stays valid until the hardware
    configuration changes (RAMdisk, MemExt, PEZIK, loading a snapshot
    with a different configuration). ``layout_gen`` identifies the
    layout of the list; ``emu_region_read`` / ``emu_region_write`` with
    an ``id`` from an older list fail with ``stale region id`` - call
    this tool again. To keep an address across such changes, store
    ``kind`` and ``sub_id``.

    Returns:
        JSON ``{"regions": [{id, kind, sub_id, name, logical_base,
        size, writable, connected, mapped_now}, ...], "count": int,
        "layout_gen": int}``.

        - ``kind`` is one of: ``logical, ram, rom_lower, rom_upper,
          cgrom, cgram_700, vram_700_char, vram_700_attr,
          vram_phys_plane, pcg_1500, memext_ram, memext_flash,
          ramdisk_std, ramdisk_pezik, prohibited_shadow``.
        - ``sub_id`` disambiguates regions of the same kind (plane
          index 0..3, bank index, PEZIK instance).
        - ``logical_base`` is the Z80 address where the region
          usually maps, or ``null`` if not in the Z80 view by default.
        - ``mapped_now`` indicates whether the region is currently
          visible in the Z80 address space (banking-aware).
    """
    resp = await _send_request("regions_list")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_region_read(region_id: NumInt, offset: NumInt = 0,
                          length: NumInt = 256, want_data: bool = True,
                          layout_gen: NumInt = 0) -> str:
    """Read raw bytes from a physical memory region (bypass Z80
    banking).

    No-side-effect read: no auto-inc latch, no GDG RF dispatch, no IRQ
    trigger. Reads directly from the physical RAM/ROM/VRAM/MemExt array
    of the emulator - exactly what the GUI Memory browser sees.

    Args:
        region_id: ID from a previous ``emu_regions_list`` call. Invalid
            after a hardware configuration change (error
            ``stale region id``).
        offset: Byte offset within the region (0..size-1).
        length: Number of bytes to read (1..65536). Clamps to region
            size if ``offset+length > size``.
        want_data: False = only ``sha256``, no ``data_b64``.
        layout_gen: ``layout_gen`` of the list ``region_id`` comes from;
            0 = the last ``emu_regions_list`` call of any client.

    Returns:
        JSON ``{"region_id": int, "offset": int, "length": int,
        "sha256": "...", "data_b64": "..."}``. ``length`` reflects the
        actual number of bytes read after clamping, ``sha256`` is the
        SHA-256 of those bytes. On error: ``{"error": "..."}``.
    """
    if region_id < 0:
        return json.dumps({"error": "region_id must be >= 0"})
    if offset < 0:
        return json.dumps({"error": "offset must be >= 0"})
    if length < 1 or length > 65536:
        return json.dumps({"error": "length must be in range 1..65536"})
    if layout_gen < 0:
        return json.dumps({"error": "layout_gen must be >= 0"})
    params = {"region_id": region_id, "offset": offset, "length": length,
              "want_data": bool(want_data)}
    if layout_gen:
        params["layout_gen"] = layout_gen
    resp = await _send_request("region_read", params)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_region_write(region_id: NumInt, offset: NumInt,
                           data_b64: str, layout_gen: NumInt = 0,
                           expected_sha256: Optional[str] = None,
                           want_hashes: bool = False,
                           expected_state_rev: NumInt | None = None,
                           on_history_change: Optional[str] = None) -> str:
    """Write raw bytes into a physical memory region (bypass Z80
    banking).

    WARNING: This is a destructive operation. The backend respects
    region writable flags - ``memext_flash`` and ``prohibited_shadow``
    are read-only and return an error. ROM regions ARE writable for
    debug fixtures (= patches do NOT persist across reset; the ROM
    file on disk is unchanged).

    For VRAM regions there is no automatic screen refresh - if the
    emulator runs while you write VRAM, the change becomes visible on
    the next frame; in pause mode the GUI needs an explicit refresh.

    Args:
        region_id: ID from a previous ``emu_regions_list`` call.
        offset: Byte offset within the region (0..size-1).
        data_b64: Base64-encoded bytes (max 65536 bytes per call).
        layout_gen: As for ``emu_region_read``; with an ``id`` from an
            older list nothing is written.
        expected_sha256: conditional write - write only if the SHA-256 of
            the bytes being overwritten (after clipping at the region
            end) still equals this value, e.g. the ``sha256`` of
            ``emu_region_read`` or of a ``emu_state_observe`` region window
            of the same range. Checked and written in one step in the
            emulator thread; on a mismatch nothing is written and the
            error starts with ``Precondition failed:``. A physical region
            is not affected by banking, so this is the safest conditional
            write. Errors of the id, ``layout_gen`` and read-only regions
            come first.
        want_hashes: also return ``before_sha256`` and ``after_sha256``.
        expected_state_rev: perform the command only if the state
            revision still equals this value (``state_rev`` from
            ``emu_get_state`` / ``emu_state_observe``, only while paused);
            otherwise nothing changes and the error starts with
            ``Precondition failed: state changed``. See
            ``emulator://docs/state_revision``.
        on_history_change: ``"truncate"`` = perform the command also when the
            machine is in the past of the step-back history (after
            ``emu_step_back``): the history after this point is dropped. Without
            it such a command is refused there. See ``emulator://docs/time_travel``.

    Returns:
        JSON ``{"region_id", "offset", "length", "written"}`` (plus
        ``before_sha256`` / ``after_sha256`` with a condition or
        ``want_hashes``). On error ``{"error": "..."}``.
    """
    if region_id < 0:
        return json.dumps({"error": "region_id must be >= 0"})
    if offset < 0:
        return json.dumps({"error": "offset must be >= 0"})
    if not data_b64:
        return json.dumps({"error": "data_b64 must be non-empty"})
    if layout_gen < 0:
        return json.dumps({"error": "layout_gen must be >= 0"})
    params: dict[str, Any] = {"region_id": region_id, "offset": offset,
                              "data_b64": data_b64}
    if layout_gen:
        params["layout_gen"] = layout_gen
    err = _write_cond_payload(params, expected_sha256, want_hashes)
    if err:
        return json.dumps({"error": err})
    resp = await _send_request("region_write", _with_rev(params, expected_state_rev, on_history_change))
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_file_load_to_region(path: str, region_id: NumInt,
                                  dest_offset: NumInt = 0,
                                  src_offset: NumInt = 0,
                                  length: NumInt = -1) -> str:
    """Composite: load file content into a memory region. WARNING:
    destructive.

    Python composite of file open + slice + ``emu_region_write``.
    Useful for prefill ramdisk, ROM patch, VRAM test fixture without
    base64-encoding on the client.

    Args:
        path: Source file path.
        region_id: Target region ID.
        dest_offset: Target region offset (default 0).
        src_offset: Skip N bytes at start of file (default 0).
        length: Bytes to copy (-1 = until EOF; hard cap 65536).
    """
    try:
        with open(path, "rb") as f:
            if src_offset:
                f.seek(src_offset)
            data = f.read() if length < 0 else f.read(length)
    except Exception as e:
        return json.dumps({"error": f"file read failed: {e}"})
    if not data:
        return json.dumps({"error": "no data to write"})
    if len(data) > 65536:
        return json.dumps({"error":
            f"length {len(data)} > 65536; split into multiple calls"})
    import base64
    b64 = base64.b64encode(data).decode("ascii")
    resp = await _send_request("region_write",
                               {"region_id": region_id,
                                "offset": dest_offset,
                                "data_b64": b64})
    # Augmented payload: na úspěch přidáme zdrojový soubor/offset.
    # Na chybu backendu MUSÍ projít error dict beze změny - jinak by
    # se src_file/src_offset vložily do error dictu a zamaskovaly by
    # selhání (bug 0011, augmented-{} varianta).
    out = _data_or_error(resp)
    if "error" in out:
        return json.dumps(out)
    out["src_file"] = path
    out["src_offset"] = src_offset
    return json.dumps(out)


@mcp.tool()
async def emu_file_save_from_region(path: str, region_id: NumInt,
                                    src_offset: NumInt = 0,
                                    length: NumInt = 4096) -> str:
    """Composite: read a memory region and save to file.

    Useful for ROM dumps, ramdisk backups, raw VRAM captures.

    Args:
        path: Destination file (overwritten).
        region_id: Source region ID.
        src_offset: Region offset (default 0).
        length: Bytes to read (default 4096, max 65536).
    """
    if length < 1 or length > 65536:
        return json.dumps({"error": "length must be in range 1..65536"})
    resp = await _send_request("region_read",
                               {"region_id": region_id,
                                "offset": src_offset,
                                "length": length})
    data = resp.get("data", {})
    if "data_b64" not in data:
        return json.dumps(
            {"error": "region_read returned no data", "detail": data})
    import base64
    raw = base64.b64decode(data["data_b64"])
    try:
        with open(path, "wb") as f:
            f.write(raw)
    except Exception as e:
        return json.dumps({"error": f"file write failed: {e}"})
    return json.dumps({
        "region_id": region_id,
        "src_offset": src_offset,
        "length": len(raw),
        "dest_file": path,
    })


@mcp.tool()
async def emu_eventlog_start() -> str:
    """Start Event Viewer recording.

    WARNING: This is a destructive operation. Subsequent events that
    pass the active categories mask are written into the ring buffer.

    Returns:
        JSON ``{"started": bool}``. Errors if the underlying ring
        buffer cannot be allocated.
    """
    resp = await _send_request("eventlog_start")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_eventlog_stop() -> str:
    """Stop Event Viewer recording. Ring buffer contents are preserved.

    WARNING: This is a destructive operation (toggles the active
    recording flag).

    Returns:
        JSON ``{"stopped": bool}``. Idempotent (= calling on an
        already-stopped log is a no-op).
    """
    resp = await _send_request("eventlog_stop")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_eventlog_clear() -> str:
    """Flush the Event Viewer ring buffer.

    WARNING: This is a destructive operation. The recording flag is
    preserved; only the captured events are dropped.

    Returns:
        JSON ``{"cleared": bool}``.
    """
    resp = await _send_request("eventlog_clear")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_eventlog_set_capacity(capacity: NumInt) -> str:
    """Resize the Event Viewer ring buffer.

    WARNING: This is a destructive operation. The existing ring
    contents are discarded (= the resize re-allocates and clears).

    Args:
        capacity: Requested ring size in events. The backend clamps
            the value to ``[EVENTLOG_MIN_CAPACITY..EVENTLOG_MAX_CAPACITY]``
            (= 10000..200000).

    Returns:
        JSON ``{"capacity_after": int}`` with the actual size after
        clamping.
    """
    if capacity < 0:
        return json.dumps({"error": "capacity must be >= 0"})
    payload = {"capacity": capacity}
    resp = await _send_request("eventlog_set_capacity", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_eventlog_set_mask(mask) -> str:
    """Atomically replace the categories filter mask.

    WARNING: This is a destructive operation (mutates active filter
    used by subsequent emits).

    See ``emulator://docs/eventlog_mask`` for category bit assignments
    and ready-to-use mask recipes (memory only, IRQ only, etc.).

    Args:
        mask: 64-bit bitmask, bit ``i`` enables category ``i`` per
            ``en_EVENTLOG_CATEGORY`` (CPU_INT=0, CPU_PIN_EDGE=1,
            IRQ_ACK_IM2=2, IORQ_IN=3, IORQ_OUT=4, MMIO_R=5,
            MMIO_W=6, GDG_MODE=7, GDG_BANKING=8, GDG_HWSCROLL=9,
            GDG_COLORS=10, GDG_VIDEO=11, PIO8255=12, CTC8253=13,
            PIOZ80=14, PSG=15, FDC=16, MEMEXT=17, BP_FIRE=18,
            USER_MARK=19, CPU_CTRL=20, GDG_WFRF=21, QD=22, RD=23,
            SYS=24). Bits beyond the defined count are ignored.

            Accepts two forms:
            - **int** (0..2^63-1): standard JSON number, max 63 bits
              (bit 63 unreliable due to signed gint64 interpretation)
            - **hex string** (e.g. ``"0xFFFFFFFFFFFFFFFF"``, ``"FFFF"``,
              ``"0xff_ff"``): full 64-bit range including bit 63;
              underscores are stripped as visual separators

    Returns:
        JSON ``{"mask_hex": "0xN..."}`` - the applied value as a
        16-digit zero-padded hex string for unambiguous round-trip.
    """
    if isinstance(mask, int):
        if mask < 0:
            return json.dumps({"error": "mask must be >= 0"})
        payload = {"mask": mask}
    elif isinstance(mask, str):
        payload = {"mask": mask}
    else:
        return json.dumps({"error": "mask must be int or hex string"})
    resp = await _send_request("eventlog_set_mask", payload)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_eventlog_get_event(idx: NumInt) -> str:
    """Read a single event from the Event Viewer ring buffer.

    Args:
        idx: Logical index (0 = oldest). Must be non-negative.

    Returns:
        JSON object. When the index is in range::

            {
              "available": true,
              "idx": int,
              "pxclk_total": int,
              "screens_total": int,
              "pxclk_in_screen": int,
              "category": int,
              "subtype": int,
              "pc": int,
              "payload": int
            }

        When ``idx >= count`` the response is
        ``{"available": false, "idx": int}``. Decoding of
        ``payload`` per ``category`` follows
        ``en_EVENTLOG_CATEGORY`` (see eventlog.h).
    """
    if idx < 0:
        return json.dumps({"error": "idx must be >= 0"})
    payload = {"idx": idx}
    resp = await _send_request("eventlog_get_event", payload)
    return json.dumps(_data_or_error(resp))


# === MCP Resources (V0.B.7 - 7 read-only Resources) ==================
# Resources mají sémanticky odlišnou roli než Tools (= viz rozbor sekce
# 4.5 "vše jako Tools" anti-pattern):
#
#   * Tool     = akce s vedlejšími efekty (= state-changing). AI klient
#                může před zavoláním ptát uživatele na potvrzení.
#   * Resource = read-only data identifikovaná URI. Levné na čtení,
#                idempotentní, AI klient si je smí cachovat.
#
# Resource descriptions jsou anglicky - MCP wire protocol je
# locale-agnostic (= klient zobrazí description uživateli).
#
# V0.B.7 vystavuje 7 URI; V1.D.1 přidalo 8 dalších = 15 celkem:
#   emulator://state                           - lightweight stav + last_user_action
#   emulator://cpu/registers                   - Z80 registry
#   emulator://memory/{addr_hex}/{length}      - template URI s params
#   emulator://breakpoints                     - aktivní BP
#   emulator://platform/info                   - stub V0 (V1.B dynamic)
#   emulator://config/mcp                      - INI hodnoty (V0.B.4)
#   emulator://config/peripherals              - stub V0 (V1.D per-chip)
#   --- V1.D.1 ---
#   emulator://config/settings                 - live cfgmain whitelist
#   emulator://media/state                     - CMT/FDC/QD/IDE8/GIDE mount info
#   emulator://cpu/im2_vector                  - IM2 vektor snapshot
#   emulator://cpu/interrupt_bus               - IRQ subsystem snapshot
#   emulator://cooperation/policy              - cooperation hint
#   emulator://security/profile                - MCP security profile + capabilities
#   emulator://memory/map                      - per-platform banking
#   emulator://memext/info                     - Luftner / PEHU info
#   --- V1.D.2.A (= 5 easy reuse Resources nad V1.A wrappery) ---
#   emulator://callstack                       - V1 shadow callstack snapshot
#   emulator://profiler                        - per-funkce profile data
#   emulator://symbols                         - sym_db list (capped 10k)
#   emulator://stack/history                   - SP ring buffer
#   emulator://stack/regions                   - definované stack regions
#
# Žádné Resources subscribe / `notifications/resources/updated`
# (= V1.A scope, vyžaduje EVENT infrastructure).


@mcp.resource("emulator://state")
async def resource_state() -> str:
    """Current emulator state (paused, frame, cycles, transport).

    Lightweight read-only snapshot. Returns JSON with the same fields as
    the ``emu_status`` tool plus a ``transport`` field naming the active
    backend transport (``pipe`` or ``tcp``). If the transport has not
    been connected yet, returns ``{"connected": false, "transport": ...}``.
    """
    # Pokud transport ještě nedrží konexi, vrátíme jen meta info -
    # nechceme triggerovat lazy spawn jen kvůli Resource readu (= AI
    # klient by mohl Resource číst opakovaně a nechtěně spustit emu).
    if _transport is None or not _transport.is_alive():
        return json.dumps({
            "connected": False,
            "transport": TRANSPORT_KIND,
        })
    resp = await _send_request("get_state")
    data = resp.get("data", {}) or {}
    data["transport"] = TRANSPORT_KIND
    return json.dumps(data)


@mcp.resource("emulator://run/history")
async def resource_run_history() -> str:
    """Newest stop records of the emulator (oldest first, up to 32).

    Same content as ``emu_get_stop_history``: why and where each run
    stopped, who started it and how long it ran.
    """
    resp = await _send_request("get_stop_history", {"limit": 32})
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://cpu/registers")
async def resource_cpu_registers() -> str:
    """Full Z80 register snapshot (PC, SP, AF, BC, DE, HL, IX, IY,
    alternate registers AF_/BC_/DE_/HL_, combined IR with I in the high
    byte). Reading the resource does NOT pause the emulator; for a
    coherent snapshot pause via the ``emu_pause`` tool first.
    """
    # Resource read mimo connected transport vrátí prázdný objekt -
    # AI klient se z chybějících polí dozví, že emu není dostupný.
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_registers")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://memory/{addr_hex}/{length}")
async def resource_memory(addr_hex: str, length: str) -> str:
    """Read bytes from Z80 memory at a hex address.

    URI template: ``emulator://memory/{addr_hex}/{length}``. Example:
    ``emulator://memory/4000/16`` reads 16 bytes starting at 0x4000.
    The address is interpreted via the current Z80 memory map (banking
    state applies). Returns JSON ``{"addr": <int>, "len": <int>,
    "data_b64": "..."}`` on success or ``{"error": "..."}`` on bad input.

    Args:
        addr_hex: hex string of the start address (e.g. ``"4000"`` or
            ``"E000"``; case-insensitive, no ``0x`` prefix).
        length: decimal byte count, range 1..4096.
    """
    # Resource URI parametry jsou stringy - parsujeme je lokálně před
    # transportem, aby zjevně malformovaný request šetřil roundtrip.
    try:
        addr = int(addr_hex, 16)
    except (TypeError, ValueError):
        return json.dumps({"error": "addr_hex must be a hex string"})
    try:
        n = int(length)
    except (TypeError, ValueError):
        return json.dumps({"error": "length must be a decimal integer"})
    if addr < 0 or addr > 0xFFFF:
        return json.dumps({"error": "addr must be in range 0..65535"})
    if n < 1 or n > 4096:
        return json.dumps({"error": "length must be in range 1..4096"})
    if _transport is None or not _transport.is_alive():
        return json.dumps({"error": "emulator not connected"})
    resp = await _send_request("mem_read", {"addr": addr, "len": n})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error", "mem_read failed")})
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://breakpoints")
async def resource_breakpoints() -> str:
    """List of active breakpoints with id, address, type, hit counter
    and enabled flag. Mirror of the ``emu_bp_list`` tool intended for
    AI clients that want to browse current debugger state without
    invoking a tool.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False, "breakpoints": []})
    resp = await _send_request("bp_list")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://platform/info")
async def resource_platform_info() -> str:
    """Platform metadata: MZ architecture, mode, clocks and scanline geometry.

    Returns top-level fields plus three sub-objects (``capabilities``,
    ``clocks``, ``scanline``) describing everything the client needs to
    reason about timing and HW after MCP connect.

    Top-level fields:

    - ``platform``: ``mz700-pal`` / ``mz700-ntsc`` / ``mz800`` / ``mz1500``
      (= compile-time MZARCH_NAME, includes PAL/NTSC variant for MZ-700)
    - ``full_name``: human-readable label (= "MZ-700 (PAL)", "MZ-800", ...)
    - ``mode``: ``native`` / ``compat700`` (= runtime from GDG regDMD bit;
      MZ-700 always native, MZ-800 bit 3 = 1 means compat700)
    - ``tv_system``: ``PAL`` / ``NTSC`` (= compile-time MZTVSYS)
    - ``framerate_hz``: 50 / 60 (= derived from TV system)
    - ``pxclk_hz``: GDG base clock (= simulated, integer multiple of frame)
    - ``mzarch``: same as ``platform`` (legacy V0.B.7 compat)
    - ``mzarch_numeric``: 700 / 800 / 1500 (= numeric platform variant)
    - ``rom_version``: ``unknown`` (= future V2 from ROM header)

    ``capabilities`` sub-object - compile-time HW support (what is in the
    binary, not what is runtime attached):

    - ``has_pioz80`` (bool), ``psg_count`` (int)
    - ``hwext_fdc`` / ``hwext_ide8`` / ``hwext_gide`` / ``hwext_ramdisk`` / ``hwext_qdisk``
    - ``cpu_model`` (= "Z80")

    ``clocks`` sub-object - per-platform Hz frequencies + dividers:

    - ``gdg_base_hz``, ``gdg_real_base_hz`` (= simulated vs crystal)
    - ``cpu_hz``, ``cpu_divider``
    - ``ctc0_input_hz``, ``ctc0_divider``
    - ``psg_input_hz``, ``psg_divider`` (null for MZ-700, HAVE_PSG=0)
    - ``ctc1_input_hz``, ``ctc2_input_hz`` = null (cascade-driven, read
      ``emulator://periph/i8253`` for runtime state)

    ``scanline`` sub-object - raster timing constants (= sync + porch +
    display, plus canvas + border geometry).

    Backed by the ``get_platform_info`` dispatch handler.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_platform_info")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://config/mcp")
async def resource_config_mcp() -> str:
    """MCP server configuration from the emulator INI ``[MCP]`` section.

    Backed by the dispatch ``get_mcp_config`` handler added in V0.B.7.
    Returns JSON with fields ``tcp_port``, ``bind_address``, ``profile``,
    ``auto_start_tcp`` and ``tcp_enabled`` (= false when the emulator
    was built without ``MZ800EMU_CFG_MCP_TCP_ENABLED``).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_mcp_config")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://config/peripherals")
async def resource_config_peripherals() -> str:
    """List of attached peripherals (V0.B.7 placeholder).

    Returns a stub payload with an empty ``attached`` array. The full
    per-peripheral state Resources (``emulator://periph/i8255``,
    ``emulator://periph/i8253``, FDC, GDG, ...) are deferred to V1.D
    when the emu backend exports a dedicated peripheral introspection
    API.
    """
    # Stub V0 - nepoužíváme transport ani _send_request, aby Resource
    # mohlo být přečteno i bez běžícího emu (= AI klient si přečte
    # `note` a ví, že full implementace přijde V1.D).
    return json.dumps({
        "attached": [],
        "note": "Placeholder in V0.B.7. Per-peripheral Resources in V1.D.",
    })


# === V1.D.1 - Core + CPU extras Resources (8 new endpoints) ==========
# Backed by dbgapi handlers added in V1.D.1; together with the 7 V0
# Resources above this gives 15 Resources total.


@mcp.resource("emulator://config/settings")
async def resource_config_settings() -> str:
    """Live emulator configuration values (audio, video, ...).

    Returns a hierarchical JSON ``{"profile": str, "filtered": bool,
    "sections": {section: {key: value}}}``. Section / key names mirror the
    cfgmain INI registry. Only a curated whitelist of live-settable keys
    is exposed (no filesystem paths, no boot-time keys).

    When the current MCP security profile is ``observer``, ``filtered`` is
    true and ``sections`` is an empty object - the AI client cannot read
    even the whitelisted keys.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_config_settings")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://media/state")
async def resource_media_state() -> str:
    """Current state of attached media devices (CMT, FDC, QD, IDE8, GIDE).

    Returns ``{"slots": [{slot, inserted, path, ro}, ...], "count": N,
    "ramdisk": [...], "unicard_ramdisk_refused": str, "note": "..."}``.
    The slot list and the RAM disk fields mirror the ``media_state`` Tool
    payload (V1.B.1). Extended fields such as motor state or head position
    are planned for V1.D.2 and indicated in ``note``.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_media_state")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://speed")
async def resource_speed() -> str:
    """Current emulation speed state (throttle / warp).

    Returns ``{"current_percent": int, "max_speed": bool, "mode": str,
    "status": str}`` where ``mode`` is ``"max"`` (warp), ``"custom"``
    (non-100% throttle) or ``"normal"`` (100%). ``status`` is an
    informational UI text. Read-only, no side effects.

    Use the ``emu_set_speed`` / ``emu_speed_step`` tools to change the
    speed (e.g. warp through a slow boot or tape load).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_speed")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://cpu/im2_vector")
async def resource_cpu_im2_vector() -> str:
    """Z80 Interrupt Mode 2 vector snapshot.

    Returns ``{"im": int, "i": int, "vec": int, "available": bool,
    "isr_addr": int, "isr_target": int}``. When the CPU is not in IM 2,
    ``available`` is false and ``isr_addr`` / ``isr_target`` are zero
    (the AI client should ignore them).

    ``isr_addr`` = ``(i << 8) | vec``; ``isr_target`` is the 16-bit
    little-endian word read from memory at ``isr_addr`` (= actual ISR
    entry point). No side effects on the emulator state.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_cpu_im2_vector")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://cpu/interrupt_bus")
async def resource_cpu_interrupt_bus() -> str:
    """Full IRQ subsystem snapshot (Z80 core + per-chip placeholders).

    Returns ``{"z80_state": {iff1, iff2, im, halted, int_line, nmi_line,
    i, ei_pending}, "platform_note": str, "daisy_chain": {available,
    reason}, "non_chain_sources": {...}, "nmi_sources": {...},
    "recent_acks": []}``.

    V1.D.1 ships with the Z80 core fields fully populated and a
    per-platform note; the per-chip sub-objects (daisy chain, non-chain
    sources, NMI sources) carry ``available=false`` plus a textual reason
    and will be implemented in V1.D.2. ``recent_acks`` is reserved for a
    ring buffer of recent IRQ acknowledgments (planned V1.D.2).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_cpu_interrupt_bus")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://cooperation/policy")
async def resource_cooperation_policy() -> str:
    """Cooperation hint policy currently set by the AI client.

    Returns ``{"mode": "free|read_only|paused_only", "until": str|null,
    "set_by": "ai", "set_at_us": int}``. The cooperation hint is a
    self-binding instruction the AI sets via the ``cooperation_hint_set``
    Tool; V1.A.1 stores it but does not enforce it.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_cooperation_policy")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://security/profile")
async def resource_security_profile() -> str:
    """MCP security profile + derived capabilities.

    Returns ``{"profile": "wild|confined|sandboxed|observer",
    "capabilities": [str, ...], "file_access_paths": [str, ...],
    "auth": {"required": bool}, "enforcement_note": str}``. V0.B.4 only
    stores the profile value; full enforcement (whitelist, capability
    gating, authentication) is deferred to V2 - the AI client is
    informed via ``enforcement_note``.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_security_profile")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://memory/map")
async def resource_memory_map() -> str:
    """Current 16 x 4 KB banking snapshot for the active platform.

    Returns ``{"platform": "mz700|mz800|mz1500", "mode_note": str,
    "slots": [{addr_start, addr_end, kind, source, ro_rw, slot_offset}, ...]}``.

    ``kind`` is the page kind by the current banking (the same as the
    write region check and ``memory_map`` in ``emu_state_observe``):
    ``ram / rom_low / rom_high / cgrom / vram_i / vram_ii / vram_text /
    cgram / pcg_1 / pcg_2 / pcg_3 / mapped_ports / prohibited / unmapped``.
    ``source`` follows from it: ``rom``, ``cgrom``, ``vram`` (also CG-RAM
    and PCG), ``ram``, for RAM with a connected memory expansion
    ``memext_ram`` / ``memext_flash`` (``slot_offset`` = offset in its
    bank), otherwise ``unknown``. ``ro_rw`` is ``"r"`` or ``"rw"``.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_memory_map")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://memext/info")
async def resource_memext_info() -> str:
    """Memory expansion adapter info (Luftner / PEHU / none).

    Returns ``{"type": str, "connected": bool, "ram_banks": int,
    "ram_bank_size": int, "flash_banks": int|null, "flash_bank_size":
    int|null, "current_map": [16 ints], "map_available": bool}``.

    For Luftner (= default MZ-800 memext) ``flash_banks`` and
    ``flash_bank_size`` are populated; for PEHU they are ``null`` (PEHU
    has no flash). ``current_map`` mirrors the live ``g_memext.map[]``
    register state - 16 raw bank indices currently mapped into the Z80
    address space.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_memext_info")
    return json.dumps(_data_or_error(resp))


# === V1.D.2.A - Easy reuse Resources (5 new endpoints) ===============
# Backed by dispatch handlers added in V1.D.2.A that wrap the existing
# DBGAPI_CMD_GET_CALLSTACK / GET_PROFILER / SYMBOL_LIST /
# STACK_HISTORY_GET / STACK_REGIONS_LIST commands shipped in V1.A. No
# new dbgapi enum entries; pure JSON serialization layer. Together with
# the 15 V0+V1.D.1 Resources this gives 20 Resources total.


@mcp.resource("emulator://callstack")
async def resource_callstack() -> str:
    """Current Z80 call stack snapshot from the V1 single-shadow tracker.

    Returns ``{"active": bool, "current_depth": int,
    "max_depth_reached": int, "divergence_count": int,
    "overflow_count": int, "cycles_now": int, "count": int,
    "frames": [{"depth", "return_addr", "call_site_addr", "target_addr",
    "sp_at_entry", "cycles_at_entry", "kind"}]}``.

    ``frames`` are ordered with ``depth=0`` at the top of the stack.
    ``kind`` is one of ``"call" | "rst" | "irq_im0" | "irq_im1" |
    "irq_im2" | "nmi" | "synthetic"``.

    The full callstack subsystem is gated by the cfgmain ``[CALLSTACK]
    active`` flag; when inactive, ``active=false`` and ``frames`` is
    empty. The Resource read is non-destructive and does not pause the
    emulator (snapshot is taken on an EMU safe-point).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_callstack")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://profiler")
async def resource_profiler() -> str:
    """Per-function profile aggregate (call count + inclusive / exclusive
    cycles per unique CALL target).

    Returns ``{"active": bool, "entry_count": int, "total_cycles_64": int,
    "total_calls": int, "irq_entries": int, "unmatched_returns": int,
    "max_depth_reached": int, "overflow_count": int, "entries": [{"addr",
    "kind", "calls", "excl_cycles", "incl_cycles", "min_cycles",
    "max_cycles", "avg_cycles"}]}``.

    ``entries`` is unsorted - the client may sort by any field. The
    profiler subsystem is gated by ``[PROFILER] active`` (cfgmain INI)
    or by the ``profiler_start`` Tool; when inactive, ``active=false``
    and ``entries`` is empty.

    The full unpaginated list is returned (capped by profiler hash map
    capacity); use the ``profiler_get`` Tool with an explicit ``limit``
    if you need pagination.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_profiler")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://symbols")
async def resource_symbols() -> str:
    """Symbol table snapshot (sym_db) - addresses, names, comments and
    source origin.

    Returns ``{"count": int, "truncated": bool, "max_returned": int,
    "symbols": [{"addr", "name", "comment", "source"}]}``. ``source`` is
    one of ``"user" | "map_file" | "noi_file" | "sym_file"`` matching the
    en_SYM_SOURCE values (3=user, 2=map, 1=noi, 0=sjasmplus sym).

    The Resource caps the response at 10000 symbols; ``truncated`` is
    true when the cap was hit and the client should fall back to the
    ``symbol_list`` Tool with an explicit ``prefix`` filter for full
    pagination.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_symbols")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://stack/history")
async def resource_stack_history() -> str:
    """SP (stack pointer) ring buffer for stack creep diagnostics.

    Returns ``{"enabled": bool, "count": int, "slope_window": int,
    "slope": float, "samples": [{"cycles", "sp"}]}``. Samples are ordered
    oldest first; ``slope`` is a linear regression of SP vs cycles over
    the last ``slope_window`` samples (default 256) - negative slope
    means SP is decreasing over time (= stack growing).

    Recording is gated by the ``[STACK_HISTORY] active`` cfgmain flag.
    When disabled, ``enabled=false`` and ``samples`` is empty. The ring
    buffer holds up to 4096 samples (= DBGAPI_STACK_HISTORY_MAX).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_stack_history")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://stack/regions")
async def resource_stack_regions() -> str:
    """List of user-defined stack regions with watermarks and counters.

    Returns ``{"count": int, "sp_now": int, "regions": [{"name", "base",
    "limit", "watermark", "push_count", "pop_count",
    "current_sp_in_region"}]}``. ``base`` is the top (highest address)
    and ``limit`` is the bottom of the region; the region matches when
    ``limit <= SP <= base``.

    Up to 8 regions can be defined at once (= DBGAPI_STACK_REGIONS_MAX).
    ``watermark`` tracks the lowest SP ever observed in the region since
    the last reset, useful for sizing stack allocations.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_stack_regions")
    return json.dumps(_data_or_error(resp))


# === V1.D.2.B medium debug Resources ==================================


@mcp.resource("emulator://watch")
async def resource_watch() -> str:
    """List of active watch rows (expression watches and address watches).

    Returns ``{"count": int, "watches": [{"index": int, "name": str|null,
    "mode": str, "type": str, "addr": int, "expr": str|null,
    "value": str}]}``. ``mode`` is ``"address"`` for literal addr+type
    watches and ``"expr_scalar"`` / ``"expr_deref"`` for expression-driven
    rows. ``type`` covers the supported integer / string flavours
    (``u8``, ``i8``, ``u16le``, ``u16be``, ``u32le``, ``ascii``,
    ``mzascii``, ``bytes`` etc.).

    ``value`` is the most recent formatted value (string form, exactly
    what the watch panel would render). ``addr`` is meaningful only for
    ``mode="address"`` rows. The list reflects the in-memory watch
    storage and is capped at 256 rows; clients needing more should use
    the ``watch_list`` Tool with explicit pagination.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_watch")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://watch/snapshot/{name}")
async def resource_watch_snapshot(name: str) -> str:
    """Per-watch snapshot statistics looked up by case-sensitive name.

    URI template: ``emulator://watch/snapshot/{name}``. Returns the
    EMU-side mirror snapshot for the watch row matching ``name``. The
    payload bundles snapshot baseline, current value, delta, observed
    min/max and the change counter as accumulated by the watch cache:

    - ``found`` (bool): true if a row with this exact name exists in
      the mirror; if false, the rest of the payload is omitted.
    - ``row_id`` (int): stable identifier from the watch storage.
    - ``type`` (str): the watch type at the time of last publish
      (``u8`` / ``i8`` / ``u16le`` / ... / ``ascii`` / ``bytes``).
    - ``snapshot_active`` (bool): true when a snapshot baseline is set
      (i.e. ``snap_int`` and ``delta_int`` are meaningful).
    - ``min_max_valid`` (bool): true only for integer-typed rows.
    - ``snap_int`` / ``cur_int`` / ``delta_int`` (int, sign-extended)
    - ``min_int`` / ``max_int`` (int): observed extremes since the
      last reset (only when ``min_max_valid``).
    - ``change_count`` (int): number of value changes recorded.

    The mirror is published by the UI thread once per frame, so the
    payload may be up to one frame stale relative to live emulation.
    Anonymous watch rows (no name) are intentionally not addressable
    via this URI - use ``emulator://watch`` for the full listing.

    Args:
        name: case-sensitive watch row name (e.g. ``"PLAYER_HP"``).
    """
    if name is None or name == "":
        return json.dumps({"error": "name must be a non-empty string"})
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_watch_snapshot", {"name": name})
    if not resp.get("success", False):
        return json.dumps({"error": resp.get("error",
                                              "get_watch_snapshot failed")})
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://stack")
async def resource_stack() -> str:
    """Hex dump of memory starting at the current Z80 stack pointer.

    Returns ``{"sp_now": int, "sp_odd": bool, "count_words": int,
    "words": [{"addr": int, "value": int}]}``. The default window covers
    32 words (= 64 bytes) starting at ``sp_now`` and growing towards
    higher addresses (= the order in which values were pushed; ``words[0]``
    is the most recent push, sitting at ``sp_now``).

    Each ``value`` is a little-endian 16-bit word read from
    ``mem[addr] | mem[addr+1] << 8``. When ``sp_odd`` is true, the SP is
    not word-aligned; clients should switch to a byte-oriented view or
    re-align before interpreting the data as call return addresses.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_stack")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://vars")
async def resource_vars() -> str:
    """List of user-defined ``$name`` variables from smart breakpoints.

    Returns ``{"count": int, "truncated": bool, "vars": [{"name": str,
    "value": int, "comment": str, "has_comment": bool,
    "persist_value": bool}]}``. The list reflects the in-memory ``bp_vars``
    storage that is updated by breakpoint action executors (``set $foo =
    expr`` and similar).

    ``value`` is a 32-bit signed integer; the default domain is plain
    counters / scalars. ``persist_value=true`` means the value survives
    save/load of the ``.bpt`` file; ``has_comment=true`` indicates a
    non-empty comment string. Capped at 256 records; if more exist,
    ``truncated=true``.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_vars")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://bookmarks")
async def resource_bookmarks() -> str:
    """List of named address bookmarks defined in the debugger.

    Returns ``{"count": int, "truncated": bool, "bookmarks": [{"id": int,
    "input": str, "comment": str, "has_comment": bool, "addr": int|null,
    "addr_resolved": bool, "owner": str}]}``. Each bookmark stores a
    ``user_input`` string (hex literal like ``0x1234`` or a symbol name);
    ``addr`` is the resolved 16-bit CPU address or ``null`` if the input
    cannot be resolved at snapshot time (= unknown symbol, malformed
    literal). ``addr_resolved`` mirrors that boolean.

    ``owner`` is the V1.C.3 cmd_origin tag of the bookmark
    (``"user"``, ``"mcp"``, ``"test"``, ``"internal"``). The snapshot is
    taken under an internal mutex, so concurrent UI mutations are safe.
    Capped at 1024 records.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_bookmarks")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/i8255")
async def resource_periph_i8255() -> str:
    """Intel 8255 PPI state snapshot.

    Returns ``{"port_a": int, "port_b": int, "port_c": int,
    "control_word": int, "cw_decoded": bool, "mode_group_a": int,
    "mode_group_b": int, "pa_dir": "input"|"output", "pb_dir": ...,
    "pc_upper_dir": ..., "pc_lower_dir": ..., "signal_pc00": int,
    "signal_pc01": int, "signal_pc02": int, "signal_pc03": int,
    "signal_pc04": int, "pa_keyboard_column": int,
    "pa_joy1_enabled": bool, "pa_joy2_enabled": bool}``.

    ``control_word`` is the last byte the CPU wrote to the PPI control
    port (8255 hardware cannot read it back; this is an emulator-side
    mirror). ``cw_decoded=true`` means the mirror byte was a Mode Set
    word (bit 7 = 1), so ``mode_group_*`` and ``*_dir`` fields are
    valid. When the last write was a Bit Set/Reset operation
    (``cw_decoded=false``) those fields stay at 0 and must not be
    interpreted.

    PC signal bits expose: ``pc00`` (CTC0 audio gate; MZ-700 always 1),
    ``pc01`` (CMT data out), ``pc02`` (CTC2 IRQ enable; 0 = blocked),
    ``pc03`` (CMT motor control), ``pc04`` (CMT motor status read).
    Reading this resource does not modify the chip.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_i8255")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/i8253")
async def resource_periph_i8253() -> str:
    """Intel 8253 CTC (three programmable counters) state snapshot.

    Returns ``{"last_cw_byte": int, "channels": [{"index": int,
    "value": int, "preset_value": int, "preset_latch": int,
    "read_latch": int, "out": int, "gate": int, "mode": str,
    "bcd": bool, "rlf": str, "state": str, "load_done": bool,
    "latch_op": bool, "rl_byte": int}]}``.

    ``channels`` always has three entries (CTC0, CTC1, CTC2 in
    ``index`` order). ``mode`` is one of ``"mode0".."mode5"`` per the
    8253 datasheet; ``rlf`` is ``"lsb"``/``"msb"``/``"lsb_msb"``/
    ``"none"`` (Read/Load Format selecting how many bytes the data
    port transfers); ``state`` is the internal sequencer state
    (``"init"``, ``"load_done"``, ``"countdown"``, ...).

    ``last_cw_byte`` is the last Control Word the CPU wrote to the
    CTC CWREG port; 8253 hardware cannot read it back, this is an
    emulator-side mirror useful for debugging Mode Set transitions.
    Reading this resource is side-effect free.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_i8253")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/z80_pio")
async def resource_periph_z80_pio() -> str:
    """Zilog Z80 PIO state snapshot (MZ-800 and MZ-1500 only).

    Returns ``{"available": bool, "reason": str?, "interrupt": str,
    "interrupt_port_id": int|null, "port_a": {...}, "port_b": {...}}``
    on platforms with the chip. On MZ-700 (no Z80 PIO present) the
    payload is just ``{"available": false, "reason": "platform has
    no Z80 PIO"}``; clients must check ``available`` before reading
    the port fields.

    Each port object contains: ``data_output`` (Data Output Register
    byte), ``masked_input`` (input snapshot after Mode 3 mask),
    ``io_mask`` (per-bit direction in Mode 3: 1=in, 0=out),
    ``mode`` (``"output"``/``"input"``/``"bidir"``/``"user"`` per
    en_PIOZ80_PORT_MODE), ``int_vec`` (IM2 vector base),
    ``icmask`` (interrupt control mask byte), ``int_enable``
    (boolean from ICW ENA bit), ``icfnc`` (0=OR, 1=AND),
    ``iclvl`` (0=LOW, 1=HIGH active), ``port_int``
    (``"none"``/``"pending"``/``"received"``/``"repending"``),
    ``last_ctrl_byte`` (sequencer mirror of the last CPU write to
    the control port).

    Top-level ``interrupt`` summarises the aggregate state
    (``"none"``/``"pending"``/``"received"``/``"nextprio_
    unemulated"``); ``interrupt_port_id`` points at the port that
    currently owns the pending interrupt (0 = Port A, 1 = Port B),
    or ``null`` when no port has pending IRQ. Reading is side-effect
    free.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_z80_pio")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/sn76489")
async def resource_periph_sn76489() -> str:
    """SN76489 PSG (programmable sound generator) state snapshot.

    Returns ``{"available": bool, "reason": str?, "psg_count": int,
    "stereo": bool, "psg0": {...}, "psg1": {...}?}`` on platforms with
    the chip. On MZ-700 (``HAVE_PSG=0`` at compile time) the payload is
    just ``{"available": false, "reason": "platform has no PSG"}``;
    clients must check ``available`` before reading further fields.

    ``psg_count`` is 1 (mono) or 2 (stereo). MZ-800 boots mono and may
    switch to stereo at runtime when the optional right PSG is enabled
    (``g_psg_module.stereo``); MZ-1500 is natively stereo. ``stereo``
    mirrors the boolean module flag for convenience.

    Each ``psg0`` / ``psg1`` object contains ``latch_cs`` (current
    channel select bits 6-5 of the last LATCH byte, 0..3),
    ``latch_attn`` (true = the next DATA byte updates attenuation,
    false = it updates the tone/noise divider) and ``channels`` array
    (four entries: ``index`` 0..2 are TONE generators, index 3 is the
    NOISE generator).

    Per-channel fields:

      - ``type``: ``"tone"`` or ``"noise"``
      - ``attenuation``: 0..15 (0 = max volume, 15 = silent)
      - ``tone_divider``: 10-bit period divider (meaningful only when
        ``type=="tone"``)
      - ``noise_div_type``: ``"div_16"`` / ``"div_32"`` / ``"div_64"``
        / ``"tone2_controlled"`` (meaningful only when
        ``type=="noise"``)
      - ``noise_type``: ``"periodic"`` or ``"white"`` (meaningful only
        when ``type=="noise"``)

    The PSG is write-only HW; this snapshot uses side-effect free
    ``psg_mirror_*`` accessors and is safe to poll from the MCP client.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_sn76489")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/ay3_8910")
async def resource_periph_ay3_8910() -> str:
    """AY-3-8910 PSG state snapshot (placeholder).

    The AY-3-8910 chip is **not implemented** in the current emulator
    build. This resource is provided as a forward-compatibility stub:
    clients querying the URI receive ``{"available": false, "reason":
    "AY-3-8910 not implemented in this emulator"}`` on every platform
    (MZ-700, MZ-800, MZ-1500). When the chip gets added in a future
    build, the schema will be extended with register fields; the
    ``available`` flag will switch to true and clients with proper
    feature detection will start receiving real state without a wire
    protocol break.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_ay3_8910")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/gdg")
async def resource_periph_gdg() -> str:
    """GDG custom video LSI state snapshot - per-platform palette layout.

    The GDG is the custom display LSI used in Sharp MZ-700, MZ-800 and
    MZ-1500. Each platform has its own ``st_GDG`` struct with shared
    fields (``regDMD``, raster state, ``regct53g7``, ``beam_row``) but
    different palette systems:

      - MZ-800: 16-color palette through ``regPALGRP`` + ``regPAL0..3``,
        plus ``regBOR`` (border color) and ``cksw`` (superimpose bit).
        ``palette_count = 16``, ``has_border_reg = true``,
        ``has_pal_group = true``, ``has_cksw = true``.
      - MZ-700: 8-entry palette via ``mode700_color[8]``, no
        ``regBOR``/``regPALGRP``/``cksw``. ``palette_count = 8``.
      - MZ-1500: 8-entry palette via ``mode1500_color[8]``, no
        ``regBOR``/``regPALGRP``/``cksw``. ``palette_count = 8``.

    Returns ``{"available": true, "platform": "mz800"|"mz700"|"mz1500",
    "palette_count": int, "palette": [int*n], "has_border_reg": bool,
    "has_pal_group": bool, "has_cksw": bool, "regDMD": int,
    "regBOR": int, "regPALGRP": int, "regct53g7": int, "beam_row": int,
    "total_screens": int, "total_ticks": int, "sts_vsync": int,
    "sts_hsync": int, "hbln": int, "vbln": int, "cksw": int,
    "line_ticks": int, "tempo": int, "tempo_divider": int}``.

    ``line_ticks`` is the length of the current scanline in pixel clock
    ticks. On the MZ-800 a line is 1136 ticks, or 1120 when the CKSW bit
    (port 0x07CF, bit 7) shortened it; the chip samples the bit once per
    line at column 790, so the value is final from there to the line end.

    For MZ-800 the four ``palette[0..3]`` entries are the raw
    ``regPAL0..3`` bytes; entries 4..15 are zero placeholders and the
    client should reconstruct the full 16-color table by combining
    ``regPAL0..3`` with ``regPALGRP`` (see hw/09-video-mz800-modes.md).
    For MZ-700/MZ-1500 entries 0..7 are the ``mode_color[]`` values
    directly.

    MZ-800 only (the keys are absent on MZ-700/MZ-1500):

      - ``vramctrl``: VRAM access registers of the 800 graphics modes,
        ``{"wf_mode": "single"|"exor"|"or"|"reset"|"replace"|"pset",
        "wf_mode_code": int, "wf_planes": int, "rf_planes": int,
        "rf_search": bool, "vbank": 0|1}``. Plane masks: bit 0 = plane I
        .. bit 3 = plane IV. WF is port 0CCh, RF port 0CDh; both are
        write-only on the real machine, these are mirrors.
      - ``hwscroll``: hardware scroll registers in the units the program
        writes to the ports, ``{"enabled": bool, "sof": 0..3FFh (01CFh +
        02CFh), "ssa": 0..7Fh (04CFh), "sea": 0..7Fh (05CFh), "sw": 0..7Fh
        (03CFh)}``. ``enabled`` is true when the register values activate
        the scroll.

    The handler is side-effect free; no GDG register read/write occurs
    during snapshot. Reading ``beam_row`` returns the instantaneous
    raster line, useful for raster-effect debugging.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_gdg")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/wd1793")
async def resource_periph_wd1793() -> str:
    """WD279x (WD1793) floppy disk controller state snapshot.

    Returns chip register snapshot plus per-drive mount metadata.
    Available on platforms with ``CFG_HWEXT_HAVE_FDC`` (default for all
    three platforms) and only when the chip is runtime connected; in
    other cases the payload is ``{"available": false, "reason": "FDC
    not compiled or detached"}``.

    The Sharp implementation inverts bus data and the SIDE signal
    relative to the WD279x datasheet (see hw/16-floppy.md). The
    ``bus_xlate_invert`` field surfaces whether the runtime translation
    layer is active (Sharp default = true).

    Returns ``{"available": true, "bus_xlate_invert": bool,
    "hd_patch": bool, "reg_status": int, "reg_command": int,
    "reg_track": int, "reg_sector": int, "reg_data": int, "motor": int,
    "side": int, "density": int, "multiblock_rw": int,
    "direction_latch": int, "intrq_active": int,
    "positioned_track": int, "positioned_sector": int,
    "positioned_side": int, "status_mode": int, "buffer_pos": int,
    "data_counter": int, "current_sector_size": int,
    "drives": [{...} x4]}``.

    Each ``drives[]`` entry has ``{"index": 0..3, "present": bool,
    "readonly": bool, "user_readonly": bool, "fs_readonly": bool,
    "storage_mode": 0|1|2, "tracks": int, "sides": int,
    "total_data_bytes": int, "image_basename": str}``. The
    ``image_basename`` is the filename portion only (no directory
    component) per the V1.D.1 security convention; clients that need
    the full host path must use a separate file-access mechanism.

    ``storage_mode`` values: 0=CACHED, 1=DIRECT, 2=DISCARD (see
    fdc.h::en_FDC_STORAGE_MODE). ``readonly`` is the effective state
    used by the chip; ``user_readonly`` and ``fs_readonly`` are the two
    independent inputs.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_wd1793")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/cmt")
async def resource_periph_cmt() -> str:
    """CMT (Cassette Tape) module state snapshot.

    The cassette interface is a standard Sharp MZ peripheral and is
    available on all three platforms (``available`` is always true).
    Returns ``{"available": true, "state": "stop"|"play"|"record",
    "paused": bool, "filled": bool, "polarity_inverted": bool,
    "external_recorder": bool, "sw4_on": bool, "read_inverted": bool,
    "cmtspeed": int, "cpu_boost": bool, "mzfsize_check": bool,
    "output": int, "playsts": int, "cmthack_enabled": bool,
    "direct_save": bool, "direct_save_enabled": bool,
    "motor_on": bool | null, "start_time": int,
    "paused_time": int, "image_basename": str,
    "default_pulses_us": [4 floats], "custom_pulses_us": [4 floats]}``.

    ``cmtspeed`` is the default tape speed (en_CMTSPEED, see
    ``emu_cmt_set_speed``; 10 = custom pulse lengths).
    ``default_pulses_us`` are the pulse lengths of the default speed in
    microseconds (long high, long low, short high, short low);
    ``custom_pulses_us`` are the stored custom lengths used when
    ``cmtspeed`` is 10.

    ``state`` and ``paused`` are orthogonal - PLAY + paused=true means
    the tape stands because the motor is off. The motor is switched by
    the program (each motor command toggles it) and by the user
    (``emu_cmt_pause``, the deck's Play / Pause button) alike.
    ``motor_on`` is that motor (in PLAY and RECORD the opposite of
    ``paused``; ``null`` = not known: without
    the cmthack while the tape is stopped). With the cmthack on it is only
    the motor sensor the hack shows to the program (each motor command
    toggles it, true already after the start without a tape) and says
    nothing about the deck: the tape does not follow it, ``paused`` tells
    whether the tape stands. ``filled`` is true when a tape
    is inserted (any tape, also a new empty one). ``output`` is the
    current outgoing bit on the PIO line. ``cmthack_enabled`` is the state
    of the cmthack ROM patch (``emu_cmt_hack_set``; the Direct loading
    mode of the Virtual CMT window). ``direct_save`` is true when the
    patch of the ROM write routines is in ROM now: a ROM SAVE then stores
    the file at once as a new MZF block at the end of the tape (no
    ``emu_cmt_record`` needed) and the ROM VERIFY compares memory with the
    open block. It is false without the cmthack, with the setting off,
    with a ROM that has no standard tape routines, and while the deck
    records (with ``emu_cmt_record`` everything is recorded as signal).
    ``direct_save_enabled`` is the setting ``CMTHACK/direct_save`` (see
    ``emu_settings_set``).

    ``polarity_inverted`` reflects the option Invert WAV signal (it
    inverts the signal of blocks imported from WAV, see
    ``emu_cmt_set_polarity``).
    ``external_recorder`` is true with an external tape recorder (see
    ``emu_cmt_set_external_recorder``): the program does not control the
    motor, ``motor_on`` is only the flip-flop the program reads on PC4.
    ``sw4_on`` is rear DIP switch 4 (see ``emu_cmt_set_sw4``) and
    ``read_inverted`` its effect: true when the level read on PC5 is
    the inverse of ``output`` (external recorder on and SW4 OFF).
    ``cpu_boost`` is the runtime acceleration flag for long tape loads.

    ``image_basename`` is the file name of the tape (or of the last opened
    tape file) without the directory; an empty string when there is none.
    The full path of the inserted tape is ``path`` in
    ``emulator://periph/cmt/tape``.

    ``start_time`` and ``paused_time`` are GDG total ticks captured at
    the corresponding state transitions; clients computing playback
    time should use the same ``GDGCLK_BASE`` reference.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_cmt")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/cmt/tape")
async def resource_periph_cmt_tape() -> str:
    """CMT tape block listing for the currently loaded tape.

    Lists the blocks of the loaded tape image. Every played tape is a
    container with blocks (a single .mzf or .wav is a tape with one
    block). Returns ``{"available": true, "container_type": 0|1,
    "current_block": int, "modified": bool, "path": str | null,
    "last_recording": {...} | null, "count": int, "truncated": bool,
    "position_s": float | null, "block_position_s": float | null,
    "blocks": [...], "profiles": [...]}`` where
    ``container_type`` is 1 (tape with a block list) and ``current_block``
    is the index of the open block (-1 if none, e.g. a tape with control
    blocks only or a new empty tape). ``count`` is the number of listed
    blocks: at most 256 are listed, ``truncated`` is true when the tape
    may have more. ``block_position_s`` is the position in the open block
    in seconds; ``position_s`` the position from the start of the tape (the
    Elapsed counter of the Virtual CMT window: the lengths of all blocks
    before the open one plus the position in it, also for blocks beyond
    the 256 listed). Either is ``null`` when unknown: while recording
    (unlike the window, whose counter shows the recording time there), and
    ``position_s`` also when the length of a playable block before the
    open one is not known yet. ``modified`` is true when the tape
    has changes not saved to its file (blocks appended by recording,
    deleted, moved or imported blocks, a changed block speed);
    ``path`` is the tape file, ``null`` for a new unnamed tape.
    ``last_recording`` is the outcome of the most recent recording that
    finished or was discarded since the emulator started (``null`` if
    none; inserting or ejecting a tape does not clear it): ``{"serial": int, "blocks": int, "mzf": int, "raw": int,
    "discarded": bool, "message": str}``. It also covers a recording that
    ended by itself (rec_autostop_s, length limit), which ``emu_cmt_stop``
    does not report; ``serial`` grows with every finished or discarded
    recording, so compare it to tell a new outcome. It is filled also
    without a tape (a recording discarded by an eject) and after a tape
    insertion that discarded the recording (open, new tape, snapshot).

    Each block: ``{"block_id": int, "name": str, "cmt_speed": int,
    "type": int, "is_current": bool, "playable": bool,
    "recordable": bool, "status": str, "size": int | null,
    "load_addr": int | null, "exec_addr": int | null,
    "file_type": int | null, "length_s": float | null, "unsaved": bool,
    "profile": str | null, "convertible": bool, "block_speed":
    "none"|"default"|"set", "pulses_us": [4 floats]}``. ``status`` is
    "ok", "not_decoded" (a raw signal block: WAV or an undecoded
    recording; it plays, see ``emu_cmt_tape_analyze``), "cannot_play" (a
    block the player cannot play; playback passes over it) or "control"
    (a control or information block without a signal). ``playable`` is
    true for a block that can be played and opened ("ok" and
    "not_decoded"); ``emu_cmt_tape_seek`` and ``emu_cmt_tape_step`` reach
    only such blocks. ``size``, ``load_addr``, ``exec_addr`` and
    ``file_type`` are the file size, load address, execution address and
    file type (1 = machine code, 2 = BASIC program, ...) from the MZF header of a
    block with an MZF file, ``null`` for other blocks. ``length_s`` is the
    length of the block signal in seconds (0 for a control block) once the
    emulator knows it (the block was opened or recorded, or the Virtual CMT
    window computed it), otherwise ``null``; reading the resource does not
    compute it. ``unsaved`` is
    true for a block that is not in the tape file (recorded or imported
    since the tape was opened or saved); moving and deleting blocks do not
    change it, saving the tape clears it. ``block_speed`` "default" follows the
    default tape speed, "set" has its own ``cmt_speed`` (the en_CMTSPEED
    value 1..9, or 10 = custom pulse lengths, see ``emu_cmt_set_speed``).
    ``pulses_us`` (MZ blocks only) are the effective pulse lengths in
    microseconds the block plays with (long high, long low, short high,
    short low). Blocks that follow a UniCMT CMTSPEED header in an .mzt
    have "set" speed with the header's pulse lengths; the header itself
    is not listed. ``type`` is the block type (0=WAV, 1=MZF,
    2=TAPHEADER, 3=TAPDATA, 4=TZX - other TZX / TMZ blocks with a signal,
    5=CONTROL - blocks without a signal: control and information blocks,
    Pause 0, stop-the-tape). Blocks the player cannot play stay in the
    list and are passed over during playback. ``recordable`` is a per-tape
    flag repeated on each block (always false: recording goes into the
    tape, not into a block). ``profile`` is the writer profile ID of a TMZ 0x46 block
    (e.g. "MZ800EMU-CMT", ``null`` for other blocks) and ``convertible``
    tells whether ``emu_cmt_tape_convert_block`` can rebuild the block with
    another profile.

    ``profiles`` (also without a tape) lists the writer profiles a block
    can be converted to: ``[{"id": str, "description": str,
    "accepts_speed": bool}]``; only profiles with ``accepts_speed`` take a
    ``speed`` in ``emu_cmt_tape_convert_block``.

    When no tape is loaded (or the container is missing) ``available`` is
    false, ``blocks`` is empty, ``count`` 0, ``current_block`` -1, ``path``,
    ``position_s`` and ``block_position_s`` null; ``modified``,
    ``last_recording`` and ``profiles`` are filled as with a tape. Seek
    with ``emu_cmt_tape_seek``, step over the blocks with
    ``emu_cmt_tape_step``, override per-block speed with
    ``emu_cmt_tape_set_block_speed``, edit the tape with
    ``emu_cmt_tape_delete_blocks``, ``emu_cmt_tape_move_block`` and
    ``emu_cmt_tape_import``, find files in a raw block with
    ``emu_cmt_tape_analyze``. See ``emulator://docs/cmt_workflow``
    for the full tape workflow.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("cmt_tape_list")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/qd")
async def resource_periph_qd() -> str:
    """Quick Disk (MZ-1F11) module state snapshot.

    Quick Disk is an optional drive available on all three platforms
    when compiled in (``CFG_HWEXT_HAVE_QDISK=1`` by default). Available
    only when the module is runtime connected; otherwise the payload is
    ``{"available": false, "reason": "QDisk not compiled or detached"}``.

    Returns ``{"available": true, "type": "image"|"virtual"|"unicard",
    "status": int, "readonly": bool, "user_readonly": bool,
    "fs_readonly": bool, "storage_mode": 0|1|2, "vrtsts": int,
    "image_position": int, "virt_files_count": int,
    "virt_file_num": int, "virt_mzfbody_size": int,
    "out_crc16": int, "image_basename": str}``.

    ``type`` selects the active QD backend: IMAGE = mounted .mzq image,
    VIRTUAL = on-the-fly synthesized from MZF files, UNICARD = SD card
    backed.

    ``status`` is the QDSIO status byte (``QDSTS_*`` bitfield;
    1=IMG_READY, 2=HEAD_HOME, 4=IMG_SYNC, 8=IMG_READONLY). ``vrtsts``
    is the VIRTUAL-mode state machine position (``st_QDISK_VRTSTS``
    enum: 0=QDHEADER, 1=MZFHEAD, 2=MZFBODY, 3=FREE_FILEAREA,
    4=WR_MZFHEAD, 5=WR_MZFBODY, 6=FORMATING).

    ``image_basename`` is the filename only (no directory component)
    per V1.D.1; for VIRTUAL mode the field is an empty string.
    ``storage_mode`` values match the FDC convention (0=CACHED,
    1=DIRECT, 2=DISCARD).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_qd")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://input/keyboard/state")
async def resource_input_keyboard_state() -> str:
    """Keyboard matrix snapshot (real + virtual + effective).

    Returns ``{"real_matrix": [int x 10], "virtual_matrix": [int x 10],
    "effective": [int x 10], "pressed_count": int,
    "pressed_truncated": bool, "pressed_keys": [{"col": int, "bit": int,
    "name": str}]}``.

    The Sharp MZ keyboard is wired as a 10-column x 8-row matrix (active-
    low: a pressed key clears the corresponding bit). The emulator
    maintains two parallel matrices:

      - ``real_matrix`` - the hardware-scanned state from the host
        keyboard (``g_pio8255.keyboard_matrix``).
      - ``virtual_matrix`` - the VKBD injection state (``g_pio8255.
        vkbd_matrix``) maintained by MCP HID Tools / autotype.

    ``effective`` is the bitwise AND of both (= what the Z80 sees at
    port read). ``pressed_keys`` decodes the active bit positions into
    symbolic names (``"SHIFT"``, ``"RETURN"``, ...) using the same
    table as ``input/keyboard/matrix_info``. Names are uppercase; if
    a position has no symbolic name, ``name`` is an empty string.

    ``pressed_truncated`` is set to true if more than 32 keys were
    simultaneously held (= ``pressed_keys`` array clipped).

    Reading is side-effect free. The matrix layout is identical across
    MZ-700/MZ-800/MZ-1500 (``iface_keyboard.c`` shares the table).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_input_keyboard_state")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://input/keyboard/matrix_info")
async def resource_input_keyboard_matrix_info() -> str:
    """Static keyboard matrix mapping table.

    Returns ``{"platform": "mz700"|"mz800"|"mz1500", "key_count": int,
    "keys": [{"name": str, "col": int, "bit": int, "needs_shift":
    bool}]}``.

    The mapping describes every symbolic key name supported by the
    emulator's VKBD layer (``RETURN``, ``ENTER``, ``SPACE``, ``ARROW_UP``,
    ``F1``..``F9``, ``SHIFT``, ``CONTROL``, ``GRAPH``, ``BREAK``, ...).
    Some keys have multiple aliases (RETURN/ENTER/CR) - they appear as
    separate entries pointing to the same (col, bit). ``needs_shift``
    is true for keys that require an implicit SHIFT modifier (e.g.
    ``LIBRA``).

    The table is currently shared across MZ-700/MZ-800/MZ-1500 (per
    ``hid_keymap.c``). The ``platform`` field reflects the build target
    so clients can label the data; if a future revision diverges, the
    backend will return per-platform contents under the same schema.

    The Resource value is static at runtime - clients typically read
    once and cache it.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_input_keyboard_matrix_info")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://input/joystick/state")
async def resource_input_joystick_state() -> str:
    """Per-port joystick state snapshot.

    Returns ``{"ports": [{"index": 0|1, "connected": bool,
    "state_bits": int, "native_state": int, "device_name": str}]}``.

    Two ports (index 0 and 1) are reported. ``connected`` is true when
    the runtime ``g_joy.dev[port].type`` is not ``JOY_TYPE_NONE``.
    Joystick hardware is standard on MZ-800 and MZ-1500; on MZ-700
    builds and on platforms compiled without ``HAVE_JOY`` both ports
    return ``connected=false``.

    ``state_bits`` is an active-HIGH 8-bit mask consistent with the
    HID Tools input API:

      - bit 0: UP
      - bit 1: DOWN
      - bit 2: LEFT
      - bit 3: RIGHT
      - bit 4: FIRE1
      - bit 5: FIRE2
      - bits 6, 7: reserved (= read back as 0)

    ``native_state`` is the active-LOW byte the decode starts from: the
    port state (numeric keypad, input playback; idle 0xFF on a port
    with ``none``) combined with what ``emu_input_send_joystick`` holds,
    which also shows on a port with ``connected=false``. A live host
    joystick is not included. ``device_name``
    is one of ``"none"`` / ``"num_keypad"`` / ``"joystick"`` (mapping
    of ``en_JOY_TYPE``).

    Note: the emulator does not currently expose analog axis values or
    deadzone configuration; the digital state above is the full
    runtime model.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_input_joystick_state")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://frame/framebuffer/info")
async def resource_frame_framebuffer_info() -> str:
    """Active framebuffer shape and palette metadata.

    Returns ``{"width": int, "height": int, "last_screen_id": int,
    "framebuffer_state": int, "dirty": bool, "pixel_format": "index8",
    "bytes_per_pixel": 1, "has_palette": true, "palette": [int x N],
    "palette_size": int}``.

    The Sharp MZ framebuffer is INDEX8 - each pixel byte is a palette
    index into a 16-entry color map (``DISPLAY_MZCOLORS``). The palette
    values are 24-bit RGB packed as ``0x00RRGGBB``. Clients that want
    decoded RGBA pixels should read ``emulator://frame/screenshot.raw``
    instead, which performs the INDEX8 -> RGBA expand server-side.

    ``last_screen_id`` is a monotonically increasing frame counter
    (``fbsnapshot_screen_id``) updated each time the emulator finishes
    a screen. ``framebuffer_state`` is an ``en_FBSTATE`` bitmask
    (1=SCREEN_CHANGED, 2=BORDER_CHANGED, 0=NOT_CHANGED). ``dirty`` is
    a convenience flag (``state != NOT_CHANGED``).

    Width / height are compile-time constants per ``MZARCH``; MZ-800
    builds report 928 x 288 (left/right borders 154/134, canvas 640 x
    200, top/bottom borders 46/42).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_frame_framebuffer_info")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://frame/screenshot.raw")
async def resource_frame_screenshot_raw() -> str:
    """Raw RGBA pixel buffer of the latest framebuffer (base64).

    Returns ``{"available": true, "width": int, "height": int,
    "bytes_per_pixel": 4, "pixel_format": "rgba8888",
    "downscale_factor": 1|2|4, "source_screen_id": int, "data_b64":
    str}`` or ``{"available": false, "reason": str}``.

    The backend reads the INDEX8 framebuffer snapshot under the
    ``fbsnapshot_pixels_mutex`` and expands each pixel via the current
    palette to RGBA8888. For MZ-800 at native 928x288 the payload is
    roughly 1.0 MB raw / 1.4 MB base64. If the per-message MCP wire
    budget is exceeded by a future caller, the backend may auto-bump
    ``downscale_factor`` to 2 or 4 (= every Nth pixel in each axis)
    and reports the value actually used.

    ``source_screen_id`` is the frame counter at the moment of the
    snapshot - lets the client deduplicate identical screenshots. The
    reply also carries ``image_sha256``, ``vram_sha256``, ``beam`` and
    ``paused`` (see ``emu_frame_hash``).

    ``available=false`` is returned only when the emulator has not yet
    emitted a single frame (``fbsnapshot_pixels`` is NULL).
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_frame_screenshot_raw")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://frame/screenshot")
async def resource_frame_screenshot() -> str:
    """Framebuffer snapshot as PNG (base64).

    Returns ``{"available": true, "format": "png", "width": int,
    "height": int, "byte_size": int, "area": "full",
    "scale": "framebuffer", "data_b64": str}`` where
    ``data_b64`` is the base64-encoded PNG file stream. The image is the
    full framebuffer (= same content as ``emulator://frame/screenshot.raw``
    at downscale 1, just a PNG container instead of raw RGBA bytes).
    For a cut-out or another scale use ``emu_screenshot_save_to_file``
    (the underlying JSONL command accepts the same area/scale/crop).

    Returns ``{"available": false, "reason": str}`` only when the
    framebuffer has not yet been rendered, the display is not initialized,
    or the encoder failed.

    The PNG is encoded by ``stb_image_write.h`` (public domain, vendored)
    on the emulator thread - no runtime DLL dependency. For raw RGBA
    pixels (no encoder) use ``emulator://frame/screenshot.raw``.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_frame_screenshot")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_frame_hash() -> str:
    """SHA-256 of the screen picture and of the video memory, without the data.

    ``image_sha256`` hashes the picture from the same source as a
    screenshot: the palette index of every pixel (row by row), then the
    16 palette colours as R, G, B. ``vram_sha256`` hashes the video
    memory (MZ-800: all four planes; MZ-700 / MZ-1500: character and
    attribute VRAM). The picture also depends on GDG registers (palette,
    mode, border), the VRAM hash does not - compare both when needed.

    Paused in the middle of a frame, part of the picture is still from
    the previous frame and the hash depends on the beam position
    (``beam``: ``frame``, ``scanline``, ``column``); compare pictures at a
    frame boundary (after ``emu_run(frames)`` or ``deadline_frames``).
    The screenshot resources return the same ``image_sha256``.

    Returns:
        JSON ``{"available": <bool>, "image_sha256": str, "vram_sha256":
        str, "source_screen_id": int, "image_source": "sdl_snapshot" |
        "gdg_live", "width": int, "height": int, "beam": {...},
        "paused": <bool>}``.
    """
    resp = await _send_request("frame_hash")
    return json.dumps(_data_or_error(resp))


# ---------------------------------------------------------------------------
# Replay: record inputs once, play them back exactly (replay-core)
# ---------------------------------------------------------------------------

#: Seconds the wrapper waits for a replay request (the emulator waits up
#: to 10 s for the emulation thread, a start also saves / loads a snapshot).
_REPLAY_TIMEOUT_S = 20.0


@mcp.tool()
async def emu_replay_record_start(path: str, hash_interval: NumInt = 50,
                                  description: Optional[str] = None,
                                  checkpoint_interval: Optional[NumInt] = None,
                                  checkpoint_count: Optional[NumInt] = None,
                                  checkpoint_budget_mb: Optional[NumInt] = None) -> str:
    """Start recording the emulator inputs into a replay file (``.mzr``).

    The recording starts from a complete snapshot of the machine (always
    with the RAM disk) plus the contents of the mounted disks and tape
    (up to 64 MB together; the image of a connected ROM Disk always whole,
    otherwise the recording does not start, and such a replay has format
    version 2, which older builds refuse) and stores every change of the keyboard matrix
    and joystick state at a frame boundary (host joystick read once per
    frame), resets, autotype, tape control (``emu_cmt_play`` / ``_stop`` /
    ``_pause`` / ``_eject``, ``emu_cmt_tape_seek``, ``emu_cmt_record``)
    and debugger writes (``emu_mem_write``, ``emu_set_register``,
    ``emu_io_write``, region writes, IRQ / NMI injection), plus SHA-256
    hashes of the CPU, RAM, MemExt, VRAM, PCG and peripherals every
    ``hash_interval`` frames. Play it back with ``emu_replay_play``: the
    run repeats exactly, also in a new process without the media files
    and at any speed, so you can repeat a bug with other breakpoints,
    trace or ramlog.

    While recording:

    * keyboard input from the GUI is taken at the next frame boundary,
    * a write or input change while paused **between** frame boundaries
      (after a step or a breakpoint) is refused - pause at a boundary
      with ``emu_run(frames=N)`` or a ``deadline`` first; while running,
      writes are taken at the frame boundary automatically,
    * tape control is recorded like a write (refused between boundaries),
    * loading a snapshot, media, inserting a tape, tape speed / polarity,
      the CMT hack, settings and Freeze Bytes are refused (they cannot be
      repeated).

    When the emulation runs, it pauses at the next frame boundary, the
    recording starts and the emulation runs on; when paused it stays
    paused.

    Every ``checkpoint_interval`` frames a checkpoint (the machine state
    in memory) is kept; when there are more than ``checkpoint_count`` of
    them or they take more than ``checkpoint_budget_mb``, older ones are
    thinned out (the newest stay dense, the gaps grow into the past, the
    first one stays). Go back to one with ``emu_replay_rewind`` and record
    a different path from there.

    A writable IDE8 disk image over the limit is stored only as a hash and
    the result has ``warning``: playback needs the image exactly as it was
    at the start, so copy the file before the program writes to it.

    Args:
        path: Replay file on the emulator host (overwritten on stop).
        hash_interval: Frames between state hashes (1..100000).
        description: Optional text stored in the manifest.
        checkpoint_interval: Frames between checkpoints (0..100000, 0 = no
            checkpoints); default from the ``[REPLAY]`` INI section (50).
        checkpoint_count: Most checkpoints kept (1..1000); default from the
            INI (60).
        checkpoint_budget_mb: Most memory for checkpoints in MB
            (1..4096); default from the INI (64).

    Returns:
        JSON with the replay status (see ``emu_replay_status``) and an
        optional ``warning``, or an
        error (``recording or playback is already running``, ``autotype
        is running``, ``Freeze Bytes are active``, ``the tape is
        recording``, ...).
    """
    data: dict[str, Any] = {"path": path, "hash_interval": hash_interval}
    if description is not None:
        data["description"] = description
    if checkpoint_interval is not None:
        data["checkpoint_interval"] = checkpoint_interval
    if checkpoint_count is not None:
        data["checkpoint_count"] = checkpoint_count
    if checkpoint_budget_mb is not None:
        data["checkpoint_budget_mb"] = checkpoint_budget_mb
    resp = await _send_request("replay_record_start", data, timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_record_stop() -> str:
    """Stop recording and save the replay file.

    Stopped at a frame boundary (running, or paused after
    ``emu_run(frames=N)``), the replay ends with a final state hash.
    Stopped in a pause between boundaries, it ends at the last boundary.

    Returns:
        JSON status with ``outcome: "recorded"`` and ``outcome_message``
        (frames, events, file), or an error (``no recording is
        running``, a write error).
    """
    resp = await _send_request("replay_record_stop", timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_play(path: str, pause_after_load: bool = False,
                          checkpoint_interval: Optional[NumInt] = None,
                          checkpoint_count: Optional[NumInt] = None,
                          checkpoint_budget_mb: Optional[NumInt] = None) -> str:
    """Play a replay file back from its start snapshot.

    Live input (GUI keyboard, virtual keyboard, MCP keys) is ignored
    during playback. Every recorded hash is compared; the first frame
    where the state differs stops the playback (pause reason
    ``replay_desync``, ``outcome: "desync"``, ``desync_parts`` such as
    ``cpu``, ``ram``, ``vram``, ``periph``, ``time``). The stored disks
    and tape are mounted from copies (original files and INI unchanged,
    the INI media return after the end). At the end the emulation
    pauses with reason ``replay_end`` (``outcome: "ended"``); wait for it
    with ``emu_wait_stop`` or poll ``emu_replay_status``.

    Breakpoints, trace and ramlog may stay on. A write to the machine
    during playback (``emu_mem_write``, a breakpoint ``poke`` / ``set``
    action, Freeze Bytes, reset, loading a snapshot, tape control) marks
    the playback as ``deviated``: it goes on, but hashes are no longer
    checked.

    Jump to any frame with ``emu_replay_seek`` (back via the checkpoints
    kept during this playback).

    Args:
        path: Replay file on the emulator host.
        pause_after_load: True = stay paused after loading the start
            snapshot (set breakpoints, then ``emu_resume``); False = run.
        checkpoint_interval: Frames between checkpoints of this playback
            (0..100000, 0 = none: every seek back starts from the
            beginning); default from the INI (50).
        checkpoint_count: Most checkpoints kept (1..1000, older ones are
            thinned out); default from the INI (60).
        checkpoint_budget_mb: Most memory for checkpoints in MB
            (1..4096); default from the INI (64).

    Returns:
        JSON status (``mode: "playing"``, ``frames``), or an error (file
        not readable, other platform or TV system, replay with debugger
        events in a build without the debugger, a joystick port connected
        only in one of the two, the CMT hack set differently, an image not
        stored in the replay that differs from the mounted one).
    """
    data: dict[str, Any] = {"path": path, "pause_after_load": pause_after_load}
    if checkpoint_interval is not None:
        data["checkpoint_interval"] = checkpoint_interval
    if checkpoint_count is not None:
        data["checkpoint_count"] = checkpoint_count
    if checkpoint_budget_mb is not None:
        data["checkpoint_budget_mb"] = checkpoint_budget_mb
    resp = await _send_request("replay_play", data, timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_play_stop() -> str:
    """Stop a running playback (``outcome: "stopped"``); live input works again.

    Returns:
        JSON status, or an error (``no playback is running``).
    """
    resp = await _send_request("replay_play_stop", timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_rewind(frames: NumInt = 0) -> str:
    """Go back to a checkpoint of the running recording or playback.

    While recording: the machine returns to the checkpoint, the inputs and
    hashes after it are dropped, ``rerecord_count`` grows by one and the
    recording goes on from there (the emulation stays paused at the
    checkpoint frame boundary; ``emu_resume`` to continue). While playing:
    the same as ``emu_replay_seek`` to that checkpoint.

    A checkpoint after which a disk (FDC, Quick Disk, IDE8, GIDE) or the tape was
    written or the tape ejected cannot be used: checkpoints do not hold
    media contents. While recording the rewind is then refused; while
    playing the seek starts the playback again from the beginning.

    Args:
        frames: 0 = one checkpoint back (the newest one before the current
            frame; call again to go further); N = the newest checkpoint at
            least N frames back.

    Returns:
        JSON status (``frame`` = checkpoint frame, ``rerecord_count``,
        ``checkpoints``; while playing and the seek runs also ``run_seq``
        for ``emu_wait_stop``), or an error (``checkpoints are off``, ``no
        checkpoint at or before frame N``, ``a disk or the tape was written
        or ejected after frame N``, ``nothing is recording or playing``).
    """
    resp = await _send_request("replay_rewind", {"frames": frames}, timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_seek(frame: NumInt) -> str:
    """Jump the running playback to a frame.

    Forward: the playback runs on at MAX SPEED and stops at the frame
    boundary of ``frame`` (pause reason ``replay_seek``; wait with
    ``emu_wait_stop``). Back: the newest usable checkpoint at or before
    ``frame`` is loaded (otherwise the playback starts again from the
    beginning with clean copies of the media) and the rest is played at
    MAX SPEED. Hashes are checked all the way; breakpoints stay active and
    may stop the seek early. The speed before the seek returns at the end.
    A frame past the end of the replay is limited to the end.

    Args:
        frame: Target frame counted from the start of the replay.

    Returns:
        JSON status right after the start: ``seeking: true`` = running to
        ``seek_target``, ``false`` = already standing at the frame; when
        the seek runs also ``run_seq`` - wait with
        ``emu_wait_stop(run_seq=...)`` (without it the previous stop may
        come back before the seek starts); or an error (``seek works only
        during playback``).
    """
    resp = await _send_request("replay_seek", {"frame": frame}, timeout_s=_REPLAY_TIMEOUT_S)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_goto(t: NumInt | None = None,
                          frame: NumInt | None = None,
                          frame_ticks: NumInt | None = None,
                          trace: dict | None = None,
                          observe: dict | None = None,
                          breakpoints: str = "suppress",
                          checkpoint: bool = False,
                          timeout_ms: NumInt = 20000) -> str:
    """Machine state at any moment of the playing replay (time travel).

    The playback jumps to the nearest usable checkpoint (or starts again
    from the beginning), plays on at MAX SPEED and the emulator stops
    itself at the start of the first instruction whose time is >= the
    target. Then the tool reads the state like ``emu_state_observe``.
    A target ahead in the current frame is reached without a seek. Works
    only while a replay is playing (``emu_replay_play``).

    Give exactly one target:

    - ``t``: time in GDG ticks (the ``t`` column of ``emu_trace_read``,
      ``time.ticks`` of ``emu_state_observe``, ``stop_ticks`` of stop
      records, ``Cycle`` in breakpoint conditions);
    - ``frame`` + ``frame_ticks``: absolute frame and tick in the frame as
      ``time.frame`` / ``time.frame_ticks`` of ``emu_state_observe``. The
      tick is counted from the real start of that frame (frames can be
      shorter than nominal on the MZ-800 while the CKSW bit is set). A
      tick at or beyond the end of the frame gives ``reached: false`` and
      ``out_of_range: true``; the stop record of that run carries
      ``out_of_range: true`` too (also with ``timeout_ms=0`` and a later
      ``emu_wait_stop``) and its reason is ``replay_goto_out_of_range``,
      or ``replay_end`` when the run reached the end of the recording; a
      target before the start point of the recording is refused;
    - ``trace``: ``{"seq": N, "at": "before" | "after", "channel":
      "cputrack"}`` - a record of the current cputrack segment (without a
      PC filter, which removes the time): the state before (default) or
      after that record. Record a trace of any part of the replay during
      playback; the playback produces the same trace as the original run.

    The stop is always at an instruction start. An interrupt acknowledge
    is not a stop point: a target right before it returns the state after
    the acknowledge (``after_int_ack: true`` for ``trace``). With a
    ``trace`` target on a register trace (``regs: true``) the answer has
    ``trace_check``: registers from the trace compared with the reached
    state (``match``, ``mismatch`` ``{reg: [expected, got]}``).

    Args:
        t: Target time in GDG ticks.
        frame: Absolute frame number (with ``frame_ticks``).
        frame_ticks: GDG ticks from the start of ``frame``.
        trace: Target record ``{"seq", "at", "channel"}``.
        observe: ``emu_state_observe`` parameters for the reached state
            (``windows``, ``want_data``, ``include``, ``hashes``); default
            registers and time only.
        breakpoints: ``"suppress"`` (default) = user breakpoints neither
            stop the seek nor run their actions (no ``bplog`` lines);
            ``"keep"`` = they stay active and may stop it early
            (``stopped_by: "breakpoint"``).
        checkpoint: Save a checkpoint at the frame boundary where the
            approach starts, so that further jumps nearby are fast
            (``checkpoint_saved``); newer checkpoints stay.
        timeout_ms: How long to wait for the stop (0..25000, default
            20000). ``0`` or a timeout returns ``done: false`` with
            ``run_seq``; then ``emu_wait_stop`` and ``emu_state_observe``.

    Returns:
        JSON ``{"done": bool, "reached": bool, "stopped_by": str,
        "target_t": int, "t": int, "exact": bool, "after_int_ack": bool,
        "seek_from": "checkpoint" | "restart" | "none", "seek_from_frame":
        int, "checkpoint_saved": bool, "replay_frame": int, "run_seq": int,
        "observe": {...}, "trace_check": {...}}`` or an error (no playback,
        target before the start or after the end of the replay, trace
        record not in the current segment). ``exact`` = an instruction
        started exactly at the target. A running trace keeps recording
        during the jump and starts a new chunk at the time jump.
    """
    data: dict[str, Any] = {"breakpoints": breakpoints, "checkpoint": bool(checkpoint),
                            "timeout_ms": timeout_ms}
    if t is not None:
        data["t"] = t
    if frame is not None:
        data["frame"] = frame
        data["frame_ticks"] = 0 if frame_ticks is None else frame_ticks
    if trace is not None:
        data["trace"] = trace
    if observe is not None:
        data["observe"] = observe
    resp = await _send_request("replay_goto", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, timeout_ms) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_machine_hash(parts: list[str] | None = None,
                           include_media: bool = False) -> str:
    """Content fingerprint of the whole machine, part by part (SHA-256).

    Answers "is the machine in the same state as before?" - compare two
    fingerprints taken in pause (``stable: true``) with the same
    parameters. Unlike ``state_rev`` it sees only content: a change undone
    gives the same fingerprint (ABA), so for conditional writes use
    ``expected_state_rev``. Details: ``emulator://docs/state_revision``.

    Parts: ``cpu`` (registers and hidden Z80 state), ``ram``, ``memext``
    (MemExt RAM, only when connected), ``vram``, ``pcg`` (MZ-1500),
    ``periph`` (chips and controllers), ``memmap`` (memory mapping, mode
    switch, MemExt map and configuration), ``rom`` (sees the CMT hack
    patch), ``media`` (inserted media identity and the media write
    counter), ``inputs`` (effective keyboard matrix, joysticks, running
    autotype), ``ramdisk`` (RAM disk state), ``cmt`` (tape transport,
    position, settings), ``unicard`` (Unicard card: connection, firmware,
    pending command, open files and directories with positions, caches).

    Args:
        parts: Part names to compute; default all.
        include_media: Also hash the content of disk, Quick Disk, IDE8,
            GIDE and tape images, MemExt FLASH and RAM disks (parts ``media`` and
            ``ramdisk``). Can be slow with big IDE8 and GIDE images.

    Returns:
        JSON ``{"sha256": str, "parts": {name: hex | null}, "covered":
        [names], "not_covered": [names], "include_media": bool,
        "state_rev": int, "run_seq": int, "running": bool, "stable": bool,
        "elapsed_us": int}``. ``null`` = the part does not exist in this
        build or configuration. ``not_covered`` lists what the fingerprint
        never sees (screen, audio, plotter, ...).
    """
    data: dict[str, Any] = {"include_media": bool(include_media)}
    if parts is not None:
        data["parts"] = list(parts)
    resp = await _send_request("machine_hash", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_step_back(count: NumInt = 1, mode: str = "into", timeout_ms: NumInt = 5000,
                        max_frames: NumInt = 500) -> str:
    """Step back: undo steps (``into``), or step back over a call (``over``) or out of a routine (``out``).

    ``into`` undoes the last ``count`` steps, the exact inverse of
    ``emu_step_into``: one step is one instruction (one iteration of LDIR
    and friends, 4 T in HALT) together with an interrupt accepted right
    after it; N steps forward and N steps back end in the same state.
    ``over`` is the mirror of ``emu_step_over``: right after a return from a
    subroutine it lands on the CALL / RST that called it (after a return
    from an interrupt routine on the interrupted instruction), right after
    a DJNZ loop or LDIR-like block instruction on its first execution of the
    run, otherwise it is one step back. ``out`` lands on the call of the
    current routine (in an interrupt routine on the interrupted
    instruction). ``over`` and ``out`` search the history backwards in
    segments up to ``max_frames`` frames; the rules use SP, so a program
    that switches stacks can fool them (then ``fallback_step`` or
    ``tt_timeout``). Works while a replay plays or on the background history
    of debugging. Needs a paused emulator. Details:
    ``emulator://docs/time_travel``.

    Args:
        count: ``into`` only: number of steps back, 1 .. 1000000. A count
            past the start of the history stops at the start
            (``stop_reason`` ``history_begin``).
        mode: ``into`` (default), ``over`` or ``out``.
        timeout_ms: How long to wait for the landing, 1 .. 20000 ms. When
            it is not enough, ``done`` is false; wait with
            ``emu_wait_stop(run_seq)`` and read the position with
            ``emu_history_info``.
        max_frames: ``over`` and ``out``: how many frames of history to
            search at most, 1 .. 100000 (default 500).

    Returns:
        JSON ``{"done": bool, "run_seq": int, "mode": str, "requested": int
        (into), "stop_reason": "step_back" | "history_begin" | "tt_timeout" |
        "tt_interrupted" | "interrupted" | "diverged", "history_reason": str,
        "moved": bool, "steps_done": int, "flags": [...], "cost":
        {"replayed_steps", "elapsed_ms", "short_checkpoint", "passes",
        "frames_scanned"}, "position": {"step", "t", "frame", "frame_ticks"},
        "pc": int, "history": {...}}``. Flags: ``int_ack`` (the undone steps
        contained an accepted interrupt), ``over_call`` (over skipped a
        call), ``skipped_interrupt`` (the frame was an interrupt),
        ``series`` (over skipped a DJNZ loop or block instruction),
        ``plain_step`` (over was a plain step back), ``fallback_step`` (over
        found nothing within ``max_frames`` or the history: plain step
        back). ``tt_timeout`` / ``tt_interrupted``: ``out`` found nothing
        within ``max_frames`` / the search was paused; the machine is back
        where it started.
    """
    data: dict[str, Any] = {"count": int(count), "mode": mode, "timeout_ms": int(timeout_ms),
                            "max_frames": int(max_frames)}
    resp = await _send_request("step_back", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_run_back_to(addr: NumInt, timeout_ms: NumInt = 5000, max_frames: NumInt = 500) -> str:
    """Run back to an address: land on the last time the CPU was at ``addr`` before now.

    The reverse of Run to Cursor. Searches the history backwards (the
    playing replay or the background history of debugging) up to
    ``max_frames`` frames and lands on the boundary before the instruction
    at ``addr``. When ``addr`` was not passed within that range, the machine
    stays where it was (``stop_reason`` ``tt_timeout``, or ``history_begin``
    at the start of the history). Needs a paused emulator. Details:
    ``emulator://docs/time_travel``.

    Args:
        addr: Address 0 .. 0xFFFF.
        timeout_ms: How long to wait for the landing, 1 .. 20000 ms.
        max_frames: How many frames of history to search, 1 .. 100000
            (default 500).

    Returns:
        JSON like ``emu_step_back`` (``mode`` ``to_addr``).
    """
    data: dict[str, Any] = {"addr": int(addr), "timeout_ms": int(timeout_ms), "max_frames": int(max_frames)}
    resp = await _send_request("run_back_to", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_reverse_continue(timeout_ms: NumInt = 5000, max_frames: NumInt = 3000) -> str:
    """Run backwards to the last breakpoint hit before now (reverse continue).

    Searches the history backwards (the playing replay or the background
    history of debugging) and lands before the instruction at which an
    enabled breakpoint last hit: PC breakpoints on the boundary at their
    address, memory and I/O watchpoints before the accessing instruction,
    IRQ before the instruction after which the interrupt was accepted. A
    hit exactly at the current point does not count. Breakpoints are
    evaluated silently: no actions, no change of ``hits``, ``skip_count``,
    ``hit_count``, edges or variables, no ``breakpoint_hit`` event;
    ``skip_count`` and ``hit_count`` do not apply, HW_EVENT and IRQ_SIG are
    ignored. Without a hit within ``max_frames`` the machine stays where it
    was (``stop_reason`` ``tt_timeout``); at the start of the history it
    lands there (``history_begin``). Needs a paused emulator. Details:
    ``emulator://docs/time_travel``.

    Args:
        timeout_ms: How long to wait for the landing, 1 .. 20000 ms.
        max_frames: How many frames of history to search, 1 .. 100000
            (default 3000).

    Returns:
        JSON like ``emu_step_back`` (``mode`` ``reverse``) plus ``reverse``,
        ``found``, ``hit`` (``bp_id``, ``type``, ``addr``, ``pc``,
        ``value_before``, ``value_after``, ``step``, ``t``, ``frame``),
        ``complete`` and ``searched``.
    """
    data: dict[str, Any] = {"timeout_ms": int(timeout_ms), "max_frames": int(max_frames)}
    resp = await _send_request("reverse_continue", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_last_write(addr: NumInt, len: NumInt = 1, only_changes: bool = False, before_step: NumInt = 0,
                         seek: bool = False, source: str = "auto", timeout_ms: NumInt = 5000,
                         max_frames: NumInt = 3000) -> str:
    """Who wrote to an address last, and when (without moving in time unless ``seek``).

    Answers from the RAM write log (``emu_ramlog_*``) when it runs and
    covers the range (``source`` ``ramlog``); otherwise searches the history
    backwards with a silent write watch and returns the machine to where it
    was (``source`` ``scan``, one run). CPU writes only, by CPU address.
    ``found`` false always comes with the range searched (``searched``,
    ``complete`` false = the search stopped at ``max_frames``). With
    ``seek`` the machine lands before the writing instruction (a step
    forward performs the write). Needs a paused emulator. Details:
    ``emulator://docs/time_travel``.

    Args:
        addr: First address 0 .. 0xFFFF.
        len: Number of bytes (default 1); ``addr + len - 1`` <= 0xFFFF.
        only_changes: Skip writes of the value the cell already had.
        before_step: Only writes before this step number (default: now).
        seek: Land before the writing instruction.
        source: ``auto`` (ramlog if it can answer) or ``scan`` (always
            search the history).
        timeout_ms: How long to wait for the answer, 1 .. 20000 ms.
        max_frames: How many frames of history to search, 1 .. 100000
            (default 3000).

    Returns:
        JSON with ``found``, ``hit`` (``addr``, ``pc`` of the writing
        instruction, ``value_before``, ``value_after``, ``step`` (scan
        only), ``t``, ``frame``), ``source``, ``complete``, ``searched`` and
        the fields of ``emu_step_back``.
    """
    data: dict[str, Any] = {"addr": int(addr), "len": int(len), "only_changes": bool(only_changes),
                            "seek": bool(seek), "source": source, "timeout_ms": int(timeout_ms),
                            "max_frames": int(max_frames)}
    if int(before_step):
        data["before_step"] = int(before_step)
    resp = await _send_request("last_write", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_history_bookmark(action: str = "list", name: str = "", timeout_ms: NumInt = 5000) -> str:
    """Named positions on the step-back history: set, list, delete, go to.

    ``set`` names the current position (the same name replaces the old
    bookmark), ``goto`` lands on it (also forward in the past and across
    the soft boundaries of writes in a pause; answer like ``emu_step_back``,
    ``mode`` ``goto``), ``delete`` removes it, ``list`` lists them. A
    bookmark keeps only the step and its history axis: a cut that drops
    the axis makes it invalid (``valid`` false). Needs a paused emulator for
    ``goto``. Details: ``emulator://docs/time_travel``.

    Args:
        action: ``set``, ``list``, ``delete`` or ``goto``.
        name: Bookmark name, 1 .. 31 characters (not for ``list``).
        timeout_ms: ``goto``: how long to wait for the landing, 1 .. 20000 ms.

    Returns:
        JSON ``bookmarks`` (``name``, ``step``, ``t``, ``valid``) and
        ``back_depth``; for ``goto`` the answer of ``emu_step_back``.
    """
    data: dict[str, Any] = {"action": action, "timeout_ms": int(timeout_ms)}
    if name:
        data["name"] = name
    resp = await _send_request("history_bookmark", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_history_back(timeout_ms: NumInt = 5000) -> str:
    """Go back to the position before the last command that moved the machine in time.

    Every step back, backward search, ``emu_reverse_continue``,
    ``emu_last_write(seek=True)`` and bookmark ``goto`` that moved the
    machine pushes the position it left (up to 32); this pops the newest one
    still in the history. Useful when ``emu_reverse_continue`` went too far.
    Empty: ``stop_reason`` ``no_previous``, ``moved`` false. Needs a paused
    emulator. Details: ``emulator://docs/time_travel``.

    Args:
        timeout_ms: How long to wait for the landing, 1 .. 20000 ms.

    Returns:
        JSON like ``emu_step_back`` (``mode`` ``back``).
    """
    data: dict[str, Any] = {"timeout_ms": int(timeout_ms)}
    resp = await _send_request("history_back", data,
                               timeout_s=_REPLAY_TIMEOUT_S + max(0, int(timeout_ms)) / 1000.0)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_history_info() -> str:
    """Where the machine is in the history that step back can use.

    The history is the playing replay (``source`` ``mzr_play``) or the
    background history of debugging (``source`` ``history``: inputs kept
    in memory while the debugger is active, INI ``[REPLAY] history``, or
    switched on by ``emu_history_config``). Without either, ``available``
    is false and ``reason`` says why (``disabled``, ``freeze`` = Freeze
    Bytes are set, ``mzr`` = a replay is recorded, ``waiting`` = autotype or
    a tape recording runs, ``no_history``). Positions are step numbers
    (``position.step``, the same as ``time.step`` in ``emu_state_observe``):
    every step forward adds 1.

    The background history ends and a new one starts at a change it cannot
    replay (``begin_reason``: ``state_changed`` = a write in a pause between
    frame boundaries, ``device_changed``, ``settings_changed``,
    ``snapshot_loaded``, ``bp_action``, ``media_written``, ``reset``,
    ``freeze``); a step back cannot cross it. ``past`` = the machine is in the
    past (after ``emu_step_back``): live input is ignored and a change drops
    the history after this point (MCP commands need
    ``on_history_change="truncate"``, or ``emu_history_config(truncate_here=True)``).
    Continue in the past replays to ``end_t`` and goes on live.

    Returns:
        JSON ``{"position": {"step", "t", "frame", "frame_ticks"}, "pc": int,
        "history": {"source": "mzr_play" | "history" | "none", "available":
        bool, "reason": str, "begin_step": int, "begin_t": int, "frame": int,
        "end_frame": int, "checkpoints": int, "busy": bool, "setting": "off" |
        "debugger" | "always", "mcp_enabled": bool, "active": bool, "past":
        bool, "at_end": bool, "begin_reason": str, "end_step": int, "end_t":
        int, "end_frame_history": int, "off_reason": str, "interval": int,
        "bytes": int, "budget_bytes": int, "short": int, "events": int,
        "cuts": int}}``. The fields after ``busy`` describe the background
        history (``begin_reason`` and ``end_*`` only while it is active).
    """
    resp = await _send_request("history_info", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_history_config(enabled: Optional[bool] = None,
                             budget_mb: Optional[NumInt] = None,
                             interval: Optional[NumInt] = None,
                             truncate_here: bool = False) -> str:
    """Configure the background step-back history.

    By default (INI ``[REPLAY] history = DEBUGGER``) the history runs while
    the debugger is active; ``enabled=True`` keeps it running for this MCP
    client also without the debugger (``False`` takes that back).

    Args:
        enabled: True = run the history also without the debugger,
            False = only as the INI setting says, None = unchanged.
        budget_mb: memory limit of its checkpoints in MB (1..4096), None =
            unchanged (INI ``history_budget_mb``, 64).
        interval: frames between its checkpoints (1..100000), None =
            unchanged (INI ``history_interval``, 50).
        truncate_here: in the past of the history (after ``emu_step_back``,
            paused): take control here, drop the history after this point
            and go on live.

    Returns:
        JSON like ``emu_history_info``, or an error (nothing changed).
    """
    data: dict[str, Any] = {"truncate_here": bool(truncate_here)}
    if enabled is not None:
        data["enabled"] = bool(enabled)
    if budget_mb is not None:
        data["budget_mb"] = budget_mb
    if interval is not None:
        data["interval"] = interval
    resp = await _send_request("history_config", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_replay_status() -> str:
    """Status of recording and playback.

    Returns:
        JSON ``{"mode": "off" | "recording" | "playing", "frame": int,
        "frames": int (replay length while playing), "events": int,
        "hashes": int, "hash_interval": int, "warnings": int,
        "deviated": bool, "deviation": str, "path": str, "outcome":
        "none" | "recorded" | "ended" | "desync" | "stopped" | "error",
        "outcome_frame": int, "outcome_message": str, "desync_parts":
        [str], "rerecord_count": int, "seeking": bool, "seek_target": int,
        "goto_active": bool, "goto_target_t": int (last emu_replay_goto),
        "checkpoints": {"interval": int, "capacity": int, "count": int,
        "short": int, "first_frame": int, "last_frame": int, "bytes": int,
        "budget_bytes": int}}``.
        ``outcome*`` describe the last finished recording or playback;
        ``first_frame`` / ``last_frame`` are present only with ``count`` > 0.
        ``bytes`` is the memory of all checkpoints (pages shared between
        checkpoints counted once), ``budget_bytes`` its limit (0 = none);
        ``short`` counts the short checkpoints a step back keeps near the
        position (inside a frame, not used by seek and rewind).
        ``history`` describes the background step-back history (as in
        ``emu_history_info``); the fields above never include it and
        ``mode`` stays ``off`` while only the history runs.
    """
    resp = await _send_request("replay_status")
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_screenshot_save_to_file(path: str, format: str = "png",
                                      area: str = "full",
                                      scale: str = "framebuffer",
                                      crop: Optional[dict] = None) -> str:
    """Render the current frame as PNG and save it directly to a file on the server host.

    This is the robust, self-service path for visual verification. Unlike the
    ``emulator://frame/screenshot`` Resource (which returns base64 PNG into the
    context), this writes the PNG straight to disk server-side, so it avoids
    the large transport payload entirely. The AI client then reads the written
    file from disk.

    The framebuffer has one pixel per GDG clock horizontally and one per
    picture line vertically; the picture area (canvas) is 640 framebuffer
    pixels wide, so in the 320-dot modes one dot is two framebuffer pixels.

    Args:
        path: destination file path on the server host. An absolute path is
            recommended; relative paths resolve against the server process
            working directory.
        format: image format, currently only ``png`` (default). Any other
            value is rejected with an error.
        area: ``full`` (default) - the whole frame including the border;
            ``canvas`` - the picture only, without the border.
        scale: ``framebuffer`` (default) - framebuffer pixels 1:1 (MZ-800
            full frame 928x288); ``native`` - one image pixel per dot of
            the computer: width halved when all pairs of framebuffer
            pixels are equal (320-dot modes, MZ-800 canvas 320x200),
            otherwise kept (640x200), lines 1:1; ``"1"`` to ``"4"`` - the
            aspect ratio of the emulator window, ``"2"`` equals the window
            at 100 % (MZ-800 full frame 928x576). Scale 1 drops every
            second column in the 640-dot modes.
        crop: optional rectangle ``{"x": int, "y": int, "width": int,
            "height": int}`` in output pixels, only with ``framebuffer``
            or ``native``. For a 256x192 ZX Spectrum style viewport in the
            middle of a 320x200 canvas use ``area="canvas"``,
            ``scale="native"``, ``crop={"x": 32, "y": 4, "width": 256,
            "height": 192}``.

    Returns:
        ``{"available": true, "path": str, "format": "png", "width": int,
        "height": int, "byte_size": int, "area": str, "scale": str}`` on
        success (plus ``"hires": bool`` for ``scale="native"``), or
        ``{"available": false, "reason": str}`` when the framebuffer has not
        been rendered yet. Invalid ``area``, ``scale`` or ``crop`` (also a
        crop outside the image) returns an error.

    Note:
        Path access is unrestricted under the V0 ``wild`` security profile;
        path whitelisting lands in V1.A.
    """
    data: dict[str, Any] = {"path": path}
    if format:
        data["format"] = format
    if area:
        data["area"] = area
    if scale:
        data["scale"] = scale
    if crop is not None:
        data["crop"] = crop
    resp = await _send_request("screenshot_save_to_file", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_screenshot_series_start(dir: str = "", area: str = "full",
                                      scale: str = "native",
                                      crop: Optional[dict] = None,
                                      only_changed: bool = True,
                                      frames: NumInt = 0,
                                      max_files: NumInt = 0) -> str:
    """Start saving a PNG of every changed emulated frame - for finding animation bugs.

    At the end of every emulated frame the emulator compares the picture
    (within ``area``, ``scale`` and ``crop``) with the last saved one and
    writes ``frame_NNNNNNN.png`` when it differs. NNNNNNN is the number of
    the emulated frame since the start of the series, so gaps in the
    numbering are unchanged frames; ``index.csv`` lists ``frame,file,
    gdg_screen``. Frames are taken in emulated time - also at MAX SPEED no
    frame is skipped; when writing cannot keep up, the emulation waits.
    The series only captures while the emulation runs (combine with
    ``emu_run(frames=N)`` for an exact stretch).

    Args:
        dir: series directory on the server host; empty = a new
            ``<platform>_frames_<date>_<time>`` folder in the screenshot
            output folder.
        area: ``full`` (default, with border) or ``canvas`` (picture only).
        scale: ``native`` (default) - one image pixel per dot of the
            computer (320 or 640 wide); ``framebuffer``; ``"1"`` to ``"4"``
            (aspect ratio of the emulator window). Same as
            ``emu_screenshot_save_to_file``.
        crop: optional ``{"x", "y", "width", "height"}`` in output pixels
            (``framebuffer`` or ``native`` only). Only changes inside the
            crop count - useful to follow one sprite.
        only_changed: ``True`` (default) = save only frames that differ
            from the last saved one; ``False`` = every frame.
        frames: stop automatically after this many emulated frames
            (0 = until ``emu_screenshot_series_stop``).
        max_files: safety limit of written files (0 = 10000).

    Returns:
        Series status ``{"active", "writing", "frames_seen", "files",
        "unchanged", "dir", "stop_reason", "last_error", "area", "scale",
        "only_changed"}``, or an error (series already running, invalid
        parameters, directory cannot be created).
    """
    data: dict[str, Any] = {"area": area, "scale": scale,
                            "only_changed": only_changed,
                            "frames": frames, "max_files": max_files}
    if dir:
        data["dir"] = dir
    if crop is not None:
        data["crop"] = crop
    resp = await _send_request("screenshot_series_start", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_screenshot_series_stop(wait: bool = True) -> str:
    """Stop the frame series started by ``emu_screenshot_series_start``.

    Args:
        wait: ``True`` (default) = wait (at most 30 s) until all queued
            frames are written; then ``writing`` is false and ``files`` is
            final.

    Returns:
        Series status (see ``emu_screenshot_series_status``), or an error
        when no series is running.
    """
    resp = await _send_request("screenshot_series_stop", {"wait": wait})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_screenshot_series_status() -> str:
    """Status of the running or the last frame series.

    Returns:
        ``{"active": bool (capturing), "writing": bool (files still being
        written), "frames_seen": int (emulated frames observed), "files":
        int (PNG written), "unchanged": int (frames skipped as unchanged),
        "dir": str, "stop_reason": str ("Stopped", "Frame count reached",
        "File limit reached", "Error" or "" while running), "last_error":
        str}``.
    """
    resp = await _send_request("screenshot_series_status", {})
    return json.dumps(_data_or_error(resp))


# ---------------------------------------------------------------------------
# Profiler podle PC - počet vykonání, T-stavy a WAIT pro každou adresu
# instrukce. Data i API v emulátoru: src/emulator/debugger/profiler_pc.h,
# příkaz DBGAPI_CMD_PROFILER_PC.
# ---------------------------------------------------------------------------

@mcp.tool()
async def emu_profiler_pc_start(reset: bool = True) -> str:
    """Start the per-PC profiler: for every instruction address it counts
    executions, T-states (including wait states) and wait states (VRAM and
    PSG WAIT) - to find where a program spends its time.

    Unlike ``emu_profiler_start`` (per function, via the call stack) it
    sees every instruction, also code that is jumped to, not called. The
    key is the logical PC (banks are not told apart). The overhead is one
    function call per instruction while it runs; with the profiler off the
    emulation is not slowed down.

    Time not spent in instructions is counted separately: ``halt_idle``
    (CPU waiting in HALT) and ``other_tstates`` (mainly interrupt
    acknowledge), so ``tstates + halt_idle + other_tstates ==
    elapsed_tstates``.

    Typical use: ``emu_profiler_pc_start()``, ``emu_run(frames=N)``,
    ``emu_profiler_pc_get()``.

    Args:
        reset: ``True`` (default) = clear previous data first; ``False`` =
            continue adding to it.

    Returns:
        Summary ``{"active", "instructions", "tstates", "wait",
        "halt_idle", "other_tstates", "elapsed_tstates", "unique_pcs"}``.
    """
    resp = await _send_request("profiler_pc_start", {"reset": reset})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_pc_stop() -> str:
    """Stop the per-PC profiler. The data stays for ``emu_profiler_pc_get``
    and ``emu_profiler_pc_export``.

    Returns:
        Summary ``{"active", "instructions", "tstates", "wait",
        "halt_idle", "other_tstates", "elapsed_tstates", "unique_pcs"}``.
    """
    resp = await _send_request("profiler_pc_stop", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_pc_reset() -> str:
    """Clear the per-PC profiler data. Whether it runs is not changed.

    Returns:
        Summary ``{"active", "instructions", "tstates", "wait",
        "halt_idle", "other_tstates", "elapsed_tstates", "unique_pcs"}``.
    """
    resp = await _send_request("profiler_pc_reset", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_pc_get(sort: str = "tstates", limit: NumInt = 50,
                              from_addr: NumInt = 0, to_addr: NumInt = 0xFFFF) -> str:
    """Get the busiest instruction addresses of the per-PC profiler.

    Works while it runs and after ``emu_profiler_pc_stop``.

    Args:
        sort: ``tstates`` (default, where time is spent), ``count``
            (executions), ``wait`` (wait states) or ``addr`` (by address).
        limit: rows to return, 1-1000 (default 50).
        from_addr: lowest address (default 0).
        to_addr: highest address, inclusive (default 65535).

    Returns:
        Summary plus ``{"sort", "total_rows" (addresses executed in the
        range), "rows": [{"pc", "count", "tstates", "wait", "tstates_pct"
        (share of all instruction T-states), "avg_tstates", "symbol"
        (nearest symbol at or below pc, "" = none), "sym_offset"}]}``.
    """
    resp = await _send_request("profiler_pc_get",
                               {"sort": sort, "limit": limit,
                                "from": from_addr, "to": to_addr})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_pc_export(path: str, sort: str = "addr") -> str:
    """Write all executed addresses of the per-PC profiler to a CSV file.

    Columns ``pc,count,tstates,wait,tstates_pct`` (pc as 4 hex digits,
    tstates_pct = share of all instruction T-states in %).

    Args:
        path: output file on the server host (overwritten); the folder
            must exist.
        sort: ``addr`` (default), ``tstates``, ``count`` or ``wait``.

    Returns:
        Summary plus ``{"path", "rows"}``, or an error when the file
        cannot be written.
    """
    resp = await _send_request("profiler_pc_export", {"path": path, "sort": sort})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_profiler_pc_bitmap() -> str:
    """Get the executed instruction addresses of the per-PC profiler as a
    compact 8 KiB bitmap - code coverage for frequent reads, e.g. after
    every step of an automated run.

    Bit ``(addr & 7)`` of byte ``(addr >> 3)`` is set when at least one
    instruction starting at ``addr`` was executed - the same addresses as
    the rows of ``emu_profiler_pc_get`` / ``emu_profiler_pc_export``, so
    the number of set bits equals ``unique_pcs``. Operand bytes get no
    bit, an idle HALT adds nothing, block instructions (LDIR, ...) mark
    their start. The key is the logical PC: memory banks and versions of
    self-modified code at one address are not told apart.

    Works while the profiler runs and after ``emu_profiler_pc_stop``; it
    neither pauses nor advances the emulation. Start collecting with
    ``emu_profiler_pc_start``.

    Returns:
        Summary plus ``{"format": "pc-bitset-lsb0", "map_bytes": 8192,
        "bitmap_base64": str}``.
    """
    resp = await _send_request("profiler_pc_bitmap", {})
    return json.dumps(_data_or_error(resp))


# ---------------------------------------------------------------------------
# Zachycení zvuku do složky - události kanálů, zápisy do PSG, reference.wav
# a sdl.wav. Jádro: src/emulator/audio_capture.h, příkaz DBGAPI_CMD_AUDIO_CAPTURE.
# ---------------------------------------------------------------------------

@mcp.tool()
async def emu_audio_capture_start(dir: str = "", frames: NumInt = 0,
                                  events: bool = True, psg_writes: bool = True,
                                  reference_wav: bool = True,
                                  sdl_wav: bool = True, memory: bool = True,
                                  pcm: list[str] | None = None,
                                  memory_minutes: NumInt = 10,
                                  pcm_seconds: NumInt = 60) -> str:
    """Start capturing what the sound hardware does - for finding sound bugs.

    Files written into ``dir`` in emulated time:

    * ``events.csv`` - ``ticks,time_us,frame,channel,level``: every change
      of the output level (0-15) of a sound channel: ``ctc0`` (speaker,
      0 or 15), ``psg0_0``..``psg0_3`` and on the MZ-1500 or an MZ-800 with
      the second PSG ``psg1_0``..``psg1_3`` (channel 3 = noise). Level
      16-30 = 0.49 of the swing of step ``level - 15`` (a PSG tone channel
      with divider 1, a constant level). The first rows (ticks 0) are the
      levels at the start.
    * ``psg_writes.csv`` - ``ticks,time_us,frame,psg,byte,channel,reg,value``:
      every write to the PSG (psg = target mask: 1 = PSG0, 2 = PSG1,
      3 = both), decoded from the PSG state after the write: reg
      ``tone_lo`` (latch byte, low 4 bits of the divider), ``tone`` (the
      10-bit divider), ``volume`` (attenuation 0-15, 15 = off) or ``noise``
      ((type << 2) | rate).
    * ``reference.wav`` - the sound rendered exactly in emulated time (the
      renderer of the video recording).
    * ``sdl.wav`` - the sound as produced by the emulator's real audio
      output path (what the user hears). Same format as reference.wav
      (44100 Hz, 16 bit, stereo), but one frame later (without an audio
      device; with a device the lag depends on its buffer). Comparing the
      two shows defects of the output path.
    * ``capture.json`` - platform, clock, channel names, counts, stop
      reason (written at the end).

    With ``memory`` (default) the capture also keeps rings in memory that
    can be read while it runs and after it ends, until the next start -
    no file access needed (also for a remote client): ``emu_trace_read``
    channels ``audio_psg_writes``, ``audio_levels`` (the CSV rows) and
    ``audio_frames`` (one summary per audio frame),
    ``emu_audio_capture_summary`` (what happened: silence, notes, speaker
    tone or PCM, reference vs output path) and ``emu_audio_capture_pcm``
    (a short PCM window). A capture to memory only (all four files off)
    creates no folder.

    ``ticks`` are GDG clock ticks since the start; real time follows the
    crystal (``real_clk_hz`` in capture.json, a frame has 881.36 WAV
    samples PAL, 735.95 NTSC), ``frame`` is the audio frame (one video
    frame) since the start. The capture begins at the end of the next audio frame; with
    ``sdl_wav`` after 6 more frames that warm up the output path. It
    captures only while the emulation runs - combine with
    ``emu_run(frames=N)``.

    Args:
        dir: folder on the server host (created); empty = a new
            ``<platform>_audio_<date>_<time>`` folder in the audio capture
            output folder (default ``audio_captures`` next to the
            emulator, Tools -> Audio Capture -> Settings...).
        frames: stop automatically after this many audio frames (0 = until
            ``emu_audio_capture_stop``, at most one hour).
        events, psg_writes, reference_wav, sdl_wav: which files to write.
        memory: keep the capture memory (rings of PSG writes, level
            changes and frame summaries; levels 1M records = 16 MiB,
            PSG writes 256k = 6 MiB).
        pcm: PCM rings in memory: ``["reference"]`` (default), ``["sdl"]``,
            both (needed for ``ref_vs_sdl`` in the summary) or ``[]``;
            10.6 MB per minute and source.
        memory_minutes: length of the frame summary ring (1-120).
        pcm_seconds: length of the PCM rings (1-3600); older audio is
            dropped.

    Returns:
        Capture status (see ``emu_audio_capture_status``) with
        ``pending: true``, or an error (already running, nothing selected,
        folder cannot be created, not enough memory).
    """
    data: dict[str, Any] = {"frames": frames, "events": events,
                            "psg_writes": psg_writes,
                            "reference_wav": reference_wav,
                            "sdl_wav": sdl_wav, "memory": memory,
                            "pcm": ["reference"] if pcm is None else list(pcm),
                            "memory_minutes": memory_minutes,
                            "pcm_seconds": pcm_seconds}
    if dir:
        data["dir"] = dir
    resp = await _send_request("audio_capture_start", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_audio_capture_stop() -> str:
    """Stop the audio capture and finish its files (WAV headers,
    capture.json).

    Returns:
        Final capture status, or an error when no capture is running.
    """
    resp = await _send_request("audio_capture_stop", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_audio_capture_status() -> str:
    """Status of the running or the last audio capture.

    Returns:
        ``{"pending": bool (waiting for the start), "active": bool,
        "frames": int (captured audio frames), "events": int,
        "psg_writes": int, "reference_samples": int, "sdl_blocks": int
        (blocks of the output path; fewer than frames = it skipped frames,
        e.g. at MAX SPEED with an audio device), "sdl_samples": int,
        "dir": str, "stop_reason": str ("Stopped", "Frame count reached",
        "Safety limit reached", "Emulation timeline restarted (reset or
        snapshot load)", "Error", "Emulator exit" or "" while running),
        "last_error": str, "segment": int (capture number since the
        emulator start; a new start replaces the memory), "origin_ticks":
        int | null (absolute GDG ticks of time 0), "channels": [names in
        the order of the audio_frames arrays], "stereo": bool, "memory":
        null | {"bytes": int, "streams": {"psg_writes" | "levels" |
        "frames" | "pcm_reference" | "pcm_sdl": {"record_size",
        "capacity", "first_seq", "next_seq"}}}}``. ``first_seq`` > 0 means
        the ring dropped its oldest records; PCM ``seq`` = sample index
        (44100 Hz) since the start.
    """
    resp = await _send_request("audio_capture_status", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_audio_capture_summary(frame_from: NumInt = 0, frame_to: NumInt = -1,
                                    silence_rms: NumInt = 64,
                                    max_notes: NumInt = 200,
                                    lag_frames: NumInt = -1,
                                    max_lag_frames: NumInt = 8) -> str:
    """Summary of the audio capture memory - what the sound did, as text.

    Needs a capture started with ``memory=True`` (the default of
    ``emu_audio_capture_start``); works while it runs and after it ends.

    Returns ``frames`` [from, to] (audio frames since the capture start),
    ``frames_available``, ``fps`` (nominal), ``fps_real`` and
    ``real_clk_hz`` (the crystal; Hz, us and seconds below follow it),
    ``platform``, ``stereo``;
    ``sound_spans`` / ``silent_spans`` ([[from, to], ...], at most 50
    each, ``*_total`` = all; silent = reference RMS below
    ``silence_rms``, ``silence_rule``); ``channels`` (per channel:
    ``active_frames``, ``edges``, ``max_level``, ``on_pct``,
    ``est_hz_median`` = level changes / 2 per second); ``psg_notes``
    (``ch``, ``note`` such as ``"A4"`` or ``"noise"``, ``cents``, ``hz``,
    ``divider``, ``from_frame``, ``to_frame``, ``max_level``; replayed
    from the PSG writes with the emulator's PSG formula;
    ``psg_state_incomplete`` = the oldest writes were dropped, notes at the
    start may be wrong); ``ctc0`` (speaker: ``edges``,
    ``edge_interval_hist_us`` [[bucket_from_us, count]], ``likely``
    ``tone`` / ``pcm`` / ``irregular`` / ``silent`` - a heuristic
    estimate, see ``likely_rule``); ``ref_vs_sdl`` (needs
    ``pcm=["reference", "sdl"]``: ``status`` ``ok`` / ``no_overlap`` /
    ``not_comparable``, without numbers always ``error`` and ``reason``;
    ``window`` [from, to) = sample window of the frames in reference
    indexes from the stored frame boundaries, the same as
    ``frame_range.samples_requested`` of ``emu_audio_capture_pcm``; with
    ``ok`` ``lag_samples`` (a searched delay is an estimate:
    ``lag_ambiguous`` false only means no equally good rival was found;
    decide about a regression with a fixed ``lag_frames``),
    ``lag_frames``, ``lag_ambiguous`` (the data do not determine the delay:
    steady tone, silence or constant level, also in a short part, or
    another delay fits as well, also two exact copies close to each other,
    or a short part the alignment does not explain; pass ``lag_frames``
    then),
    ``from_sample`` / ``compared_samples`` (first compared
    reference index, number of pairs), ``sdl_from_sample`` (first compared
    audio output index), ``diff_rms`` / ``diff_max`` (-1..1
    units, mono), ``reference_rms``, ``worst_frames`` [[frame, diff_rms]]
    (as in the released version; every frame rated on its compared part,
    also a partly held one), ``worst_frames_detail`` (same frames and
    order as ``{frame, diff_rms, compared_samples}``);
    always ``sdl_missing_blocks``; at most 2 s are compared; only pairs
    both PCM memories still hold inside the window are compared, a window
    one stream no longer holds gives ``no_overlap`` with a ``reason``;
    when the delay search has no common start at the oldest end of the
    memory (the output path holds only later indexes) ``no_overlap`` comes
    with ``fixed_lag_min_samples`` and ``fixed_lag_min_frames`` (smallest
    fixed ``lag_frames`` that pairs held samples, or null; larger values
    may not pair) and the delay is not estimated;
    ``not_comparable`` = a frame of the range or
    before it ran at a custom speed, the reference and the output path then
    have a different time scale, or so did a frame the fixed lag reaches or
    the delay search can reach (whole ``max_lag_frames`` range;
    ``first_off_nominal_frame``, use a smaller reach), or audio output blocks are missing in the
    compared part or where the delay reaches (skipped by the audio device in
    MAX SPEED; ``sdl_shift_frame``, ``sdl_empty_frames``), so there is a
    ``reason`` instead of numbers).

    Args:
        frame_from: First frame (default 0 = oldest kept).
        frame_to: Last frame (-1 = newest).
        silence_rms: Silence threshold, int16 RMS of the reference (0-32767).
        max_notes: Max notes listed (1-2000).
        lag_frames: Output path delay in frames; -1 = search it.
        max_lag_frames: Largest delay searched (1-60).
    """
    data = {"frame_from": frame_from, "frame_to": frame_to,
            "silence_rms": silence_rms, "max_notes": max_notes,
            "lag_frames": lag_frames, "max_lag_frames": max_lag_frames}
    resp = await _send_request("audio_capture_summary", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_audio_capture_pcm(source: str = "reference", frame_from: NumInt = 0,
                                frames: NumInt = 25, sample_from: NumInt = -1,
                                samples: NumInt = 0, rate: NumInt = 11025,
                                stereo: bool = False,
                                encoding: str = "wav_b64",
                                max_bytes: NumInt = 32768) -> str:
    """A short PCM window from the audio capture memory (WAV or raw, base64).

    Needs ``pcm`` with the source at ``emu_audio_capture_start``
    (``reference`` is kept by default). The default window (25 frames,
    11025 Hz mono, 32 KiB) stays below 50 000 characters. Resampling is
    averaging (an analysis preview); ``rate=44100, stereo=True`` returns
    exactly the samples of reference.wav / sdl.wav. Page through longer
    audio with ``sample_from=next_sample``.

    Args:
        source: ``"reference"`` (render in emulated time) or ``"sdl"``
            (output path).
        frame_from: Start at this audio frame (used when ``sample_from``
            < 0). The window then runs from the first sample of frame
            ``frame_from`` to the first sample of frame ``frame_from +
            frames`` of the chosen stream: the sample ranges of windows
            frame by frame join exactly (the data are byte-equal to one
            window only with ``rate=44100, stereo=True``; another rate is
            resampled per window). An audio frame is one synchronisation
            event (a picture frame at 100 %); the output path delivers one
            block per frame at any speed, the reference the samples of the
            emulated time. The boundaries are exact for as long as the PCM
            is kept (also after the frame summary was dropped and after a
            speed change). Only closed frames are covered; ``frame_range``
            in the answer says what was returned (``status`` complete /
            partial / empty, ``reasons`` such as
            ``start_after_last_closed_frame``: read further PCM with
            ``sample_from``). ``status`` covers the frame boundaries; the
            sound may already be overwritten: the window is fixed and only
            its samples still held are returned, never samples of the next
            frame (``frame_range.audio_status`` complete / partial / lost /
            none, ``samples_requested``, ``samples_held``,
            ``audio_reasons``; ``gap`` = overwritten part inside the
            window; the end of ``samples_requested`` is capped at
            INT64_MAX, never negative). With ``sample_from`` an overwritten start is skipped
            and ``samples`` samples come from the oldest held one.
        frames: Length in frames (used when ``samples`` is 0; with
            ``sample_from`` the length is ``frames`` frames after the
            crystal).
        sample_from: Start sample (44100 Hz) since the capture start.
        samples: Length in 44100 Hz samples.
        rate: Output rate 1000-44100 Hz.
        stereo: Two channels (default mono = average of L and R).
        encoding: ``"wav_b64"`` (WAV file) or ``"pcm_b64"`` (raw int16
            little endian).
        max_bytes: Data limit before base64 (1024-4194304); a longer window
            is cut (``truncated: true``).

    Returns:
        ``{"source", "segment", "live", "rate", "channels", "from_sample",
        "samples", "frames_out", "next_sample", "end_of_data",
        "truncated", "available": [first, next], "gap", "frame_range",
        "encoding", "data_b64"}`` or ``{"error": ...}``.
    """
    data: dict[str, Any] = {"source": source, "frame_from": frame_from,
                            "frames": frames, "rate": rate, "stereo": stereo,
                            "encoding": encoding, "max_bytes": max_bytes}
    if sample_from >= 0:
        data["sample_from"] = sample_from
    if samples > 0:
        data["samples"] = samples
    resp = await _send_request("audio_capture_pcm", data)
    return json.dumps(_data_or_error(resp))




@mcp.resource("emulator://video/text_dump")
async def resource_video_text_dump() -> str:
    """40x25 text VRAM dump (MZ-700 layout).

    Returns ``{"available": true, "platform": str, "cols": 40,
    "rows": 25, "cell_count": 1000, "chars_b64": str,
    "attributes_b64": str}`` when the emulator is in a text mode that
    matches the MZ-700 D000-D3FF (chars) + D800-DBFF (attributes)
    layout. Returns ``{"available": false, "platform": str, "reason":
    str}`` otherwise.

    Availability per build:

      - MZ-700: always available (text mode is the only mode).
      - MZ-1500: always available (the 700-compat layout is present).
      - MZ-800: available when ``GDG.regDMD`` MZ700-flag is set
        (= running in 700-compat mode). In 800 graphics mode the
        Resource returns ``available=false`` and the reason
        ``"MZ-800 in 800 graphics mode (not text)"``.

    ``chars_b64`` and ``attributes_b64`` are base64-encoded raw byte
    streams (1000 bytes each). ``chars`` is Sharp display code - clients
    can convert to standard ASCII / UTF-8 via the mapping tables. See
    ``emulator://docs/sharp_display_code`` for decoding (display code,
    Sharp MZ ASCII, attribute byte semantics).
    Attribute byte semantics depend on the platform; clients should
    consult the GDG documentation for interpretation.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_video_text_dump")
    return json.dumps(_data_or_error(resp))


@mcp.resource("emulator://periph/beeper")
async def resource_periph_beeper() -> str:
    """Beeper / CTC0 audio path snapshot.

    Returns ``{"available": true, "level": 0|1, "ctc0_out": 0|1,
    "gate0": 0|1, "pc0": 0|1, "source": "PC0"}``.

    The Sharp MZ machines do **not** have a dedicated 1-bit beeper
    like the ZX Spectrum. Instead, audio is routed from the Intel 8253
    CTC channel 0 output through two AND gates (``GATE0`` and
    ``PC0``) to the speaker / audio mixer:

        audible = ctc0_out AND gate0 AND pc0

    ``GATE0`` source depends on the current platform/mode:

      - MZ-800 in 800 mode (``DMD3=0``): GATE0 is hardwired to 1 and
        cannot be changed by software.
      - MZ-700 / MZ-1500 / MZ-800 in 700 mode: GATE0 is bit 0 of the
        memory-mapped register at 0xE008 (mirrored as
        ``g_gdg.regct53g7``).

    ``pc0`` is bit 0 of the 8255 PPI port C (``signal_pc00``). The
    backend returns the raw bits so clients can correlate audio
    silence with which gate is closed. ``source`` is the fixed string
    ``"PC0"`` identifying the primary control bit (kept as a field for
    future extension when alternative audio paths might exist).

    Reading is side-effect free. Note that ``ctc0_out`` is a single
    snapshot - the actual square wave at the speaker is generated by
    CTC0 toggling at the programmed frequency; clients that need the
    audio frequency should read CTC0 ``preset_value`` from
    ``emulator://periph/i8253`` instead.
    """
    if _transport is None or not _transport.is_alive():
        return json.dumps({"connected": False})
    resp = await _send_request("get_periph_beeper")
    return json.dumps(_data_or_error(resp))


# === memsearch - Freeze Bytes a postupné hledání proměnných ============
# Freeze Bytes přes MCP (dřív jen GUI) a stavový vyhledávač proměnných:
# sezení drží kandidáty a vzorky paměti, filtr je zužuje. Kandidát se pak
# řeší existujícími nástroji (emu_watch_add, emu_bp_create_with_init,
# emu_freeze_add) podle polí z emu_memsearch_list.


@mcp.tool()
async def emu_freeze_add(kind: str, offset: NumInt, value: NumInt = -1,
                         bytes: list[NumInt] | None = None, sub_id: NumInt = 0) -> str:
    """Freeze a byte (or consecutive bytes) of a memory region.

    WARNING: This is a destructive operation (it writes into emulated
    memory). The frozen value is written back once per emulated frame
    (Freeze Bytes, at most 256 bytes in total), so the program can see its
    own write until the end of the frame: a game that decrements lives and
    tests them in the same frame still sees the change. An existing entry
    only gets the new value.

    Args:
        kind: Region kind as in ``emu_regions_list`` (``"ram"``,
            ``"memext_ram"``, ``"vram_phys_plane"``, ...). The region must be
            present and writable; ``"cgrom"`` is refused (Freeze does not
            support the CG-ROM).
        offset: Offset inside the region (the ``region_offset`` of an
            ``emu_memsearch_list`` item).
        value: Byte value 0-255 (give either ``value`` or ``bytes``).
        bytes: Values 0-255 from ``offset`` on (1-64 items), e.g. both bytes
            of a 16-bit counter in address order.
        sub_id: Region disambiguator (bank, plane), default 0.

    Returns:
        JSON ``{"added": n, "frozen": total}`` or ``{"error": ...}``.
    """
    data: dict[str, Any] = {"kind": kind, "sub_id": sub_id, "offset": offset}
    if bytes is not None:
        data["bytes"] = list(bytes)
    else:
        data["value"] = value
    resp = await _send_request("freeze_add", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_freeze_remove(kind: str = "", offset: NumInt = -1, length: NumInt = 1,
                            sub_id: NumInt = 0, all: bool = False) -> str:
    """Unfreeze bytes frozen by ``emu_freeze_add`` or the GUI.

    Args:
        kind: Region kind as in ``emu_regions_list``.
        offset: First offset inside the region.
        length: Number of consecutive bytes (1-256).
        sub_id: Region disambiguator, default 0.
        all: True = unfreeze everything (other arguments are ignored).

    Returns:
        JSON ``{"removed": n}`` or ``{"error": ...}``.
    """
    if all:
        data: dict[str, Any] = {"all": True}
    else:
        data = {"kind": kind, "sub_id": sub_id, "offset": offset, "length": length}
    resp = await _send_request("freeze_remove", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_freeze_list() -> str:
    """List the frozen bytes (also those frozen in the GUI Memory Browser).

    Returns:
        JSON ``{"count", "max": 256, "entries": [{"kind", "sub_id",
        "offset", "value"}]}``.
    """
    resp = await _send_request("freeze_list", {})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_start(space: str | list[dict[str, Any]] = "ram",
                              type: str = "u8", width: NumInt = 0,
                              endian: str = "", aligned: bool = False,
                              digit_encoding: str = "display",
                              leading_space: bool = True,
                              op: str = "", value: NumInt | None = None,
                              value2: NumInt | None = None, mask: NumInt | None = None,
                              negate: bool = False,
                              allow_large: bool = False) -> str:
    """Start a variable search (cheat search): take a memory sample, every
    position is a candidate, optionally keep only those equal to a value.

    The search finds lives, score, timers and coordinates by narrowing:
    change the value in the game (``emu_input_send_keys``, ``emu_run``),
    then ``emu_memsearch_filter`` (e.g. ``op="dec_by", value=1`` after
    losing a life) until few candidates remain, then ``emu_memsearch_list``.
    Samples are taken by the emulator thread at the next frame boundary
    (or at once when paused), consistently for the whole space. Sessions
    are separate from the GUI Memory Search window; at most 8 are open.

    Args:
        space: Preset ``"ram"`` (User RAM 64 KB, default), ``"logical"``
            (what the CPU sees now, incl. ROM and VRAM), ``"vram"`` (VRAM
            700 text/attributes and MZ-800 VRAM planes), ``"memext"``,
            ``"ramdisk"``, ``"all_writable"``; or a list of
            ``{"kind", "sub_id", "offset", "length"}`` (kinds as in
            ``emu_regions_list``, length defaults to the region end).
            With a MemExt that switches banks, User RAM shows whatever is
            mapped at sample time - search the ``memext`` banks instead.
        type: ``u8`` (default), ``s8``, ``u16``, ``s16``, ``u24``, ``s24``,
            ``u32``, ``s32``, ``bcd`` (packed, 2 digits per byte, a nibble
            above 9 = not a candidate) or ``digits`` (one digit per byte).
        width: Bytes for ``bcd`` (1-4, default 2) and ``digits`` (1-8,
            default 4); integers take the width from the type name.
        endian: ``"le"`` (default for integers and BCD, Z80 order) or
            ``"be"`` (default for digits = print order, highest first).
        aligned: Only offsets divisible by the width.
        digit_encoding: ``"raw"`` (00h-09h), ``"ascii"`` (30h-39h) or
            ``"display"`` (Sharp MZ display code 20h-29h, default).
        leading_space: Digits: leading spaces count as zeros (ASCII 20h,
            display code 00h).
        op, value, value2, mask, negate: Optional first filter, it can only
            compare with a value (e.g. ``op="eq", value=3``). See
            ``emu_memsearch_filter``.
        allow_large: Allow a space over 4 MiB (up to 32 MiB; the session
            keeps three samples plus undo history).

    Returns:
        JSON ``{"session_id", "space_size", "spans": [{"kind", "sub_id",
        "offset", "length", "connected"}], "candidates", "step",
        "sample_frame", "undo_depth", "redo_depth"}`` or ``{"error": ...}``.
    """
    data: dict[str, Any] = {"space": space, "type": type, "aligned": aligned,
                            "digit_encoding": digit_encoding,
                            "leading_space": leading_space,
                            "allow_large": allow_large}
    if width:
        data["width"] = width
    if endian:
        data["endian"] = endian
    if op:
        data["op"] = op
        data["negate"] = negate
        for k, v in (("value", value), ("value2", value2), ("mask", mask)):
            if v is not None:
                data[k] = v
    resp = await _send_request("memsearch_start", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_filter(session_id: NumInt, op: str, value: NumInt | None = None,
                               compare_to: str = "", value2: NumInt | None = None,
                               mask: NumInt | None = None, negate: bool = False,
                               sample: bool = True) -> str:
    """Narrow the candidates of a search session.

    By default a new sample is taken first and compared with the previous
    sample (``compare_to="previous"``), with the first sample of the search
    (``"first"``) or with ``value`` (``"value"``). ``sample=False`` compares
    the last sample with the one before it (e.g. after
    ``emu_memsearch_sample``). Arithmetic is on the decoded values without
    wrap-around: an u8 going 00h -> FFh is not ``dec_by 1``. Candidates in a
    region that got disconnected stay unchanged.

    Args:
        session_id: From ``emu_memsearch_start``.
        op: ``eq``, ``ne``, ``lt``, ``le``, ``gt``, ``ge``, ``between``
            (``value`` <= x <= ``value2``), ``inc``, ``dec``, ``inc_by``,
            ``dec_by``, ``changed``, ``unchanged``, ``changed_by``
            (difference ``value``), ``mask_eq`` (bits under ``mask``,
            integer types only).
        value: Value, difference or lower bound.
        compare_to: ``"value"``, ``"previous"`` or ``"first"``. Default:
            ``"previous"`` for inc/dec/changed/..., otherwise ``"value"``
            when ``value`` is given.
        value2: Upper bound for ``between``.
        mask: Bit mask for ``mask_eq``.
        negate: Invert the condition (an invalid BCD / digit value is
            removed anyway).
        sample: Take a new sample first (default True).

    Returns:
        JSON ``{"removed", "candidates", "step", "sample_frame",
        "undo_depth", "redo_depth"}`` or ``{"error": ...}``.
    """
    data: dict[str, Any] = {"session_id": session_id, "op": op,
                            "negate": negate, "sample": sample}
    if compare_to:
        data["compare_to"] = compare_to
    for k, v in (("value", value), ("value2", value2), ("mask", mask)):
        if v is not None:
            data[k] = v
    resp = await _send_request("memsearch_filter", data)
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_sample(session_id: NumInt) -> str:
    """Take a new sample without filtering (it becomes the "previous" value
    for the next filter with ``sample=False``).

    Args:
        session_id: From ``emu_memsearch_start``.

    Returns:
        JSON session state (``candidates``, ``step``, ``sample_frame``, ...).
    """
    resp = await _send_request("memsearch_sample", {"session_id": session_id})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_undo(session_id: NumInt) -> str:
    """Undo the last step of a search session (candidates and the reference
    samples; undoing the start leaves the session without a sample).

    Args:
        session_id: From ``emu_memsearch_start``.

    Returns:
        JSON session state with ``started`` or ``{"error": "nothing to undo"}``.
    """
    resp = await _send_request("memsearch_undo", {"session_id": session_id})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_redo(session_id: NumInt) -> str:
    """Redo a step undone by ``emu_memsearch_undo``.

    Args:
        session_id: From ``emu_memsearch_start``.

    Returns:
        JSON session state or ``{"error": "nothing to redo"}``.
    """
    resp = await _send_request("memsearch_redo", {"session_id": session_id})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_list(session_id: NumInt, offset: NumInt = 0, limit: NumInt = 100) -> str:
    """List candidates of a search session (one page).

    Each item tells where the value lives and how to act on it:
    ``kind`` / ``sub_id`` / ``region_offset`` (for ``emu_freeze_add`` and
    ``emu_region_read``), ``z80_addr`` (CPU address for ``emu_watch_add``,
    null when the cell is not mapped to the CPU or is a VRAM plane /
    RAM disk) and ``bp_hint`` (``addr``, ``fields``, ``values`` ready for
    ``emu_bp_create_with_init`` - a write breakpoint in the right zone:
    ``RAM`` for User RAM, ``VRAM_FB`` for VRAM 700, ``MMEXT_BANK`` with
    ``bank_offset`` for a PEHU bank; null where a write breakpoint cannot
    match the cell). ``cur`` / ``prev`` / ``first`` are the decoded values
    (null = invalid BCD / digits or disconnected region), ``cur_hex`` the
    bytes in address order.

    Args:
        session_id: From ``emu_memsearch_start``.
        offset: Index of the first candidate.
        limit: Items per page (1-1000).

    Returns:
        JSON ``{"total", "offset", "items": [{"index", "space_offset",
        "kind", "sub_id", "region_offset", "connected", "cur", "prev",
        "first", "cur_hex", "z80_addr", "bp_hint"}], "candidates", "step",
        ...}``.
    """
    resp = await _send_request("memsearch_list", {"session_id": session_id,
                                                  "offset": offset, "limit": limit})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_eliminate(session_id: NumInt, space_offsets: list[NumInt]) -> str:
    """Remove chosen candidates by hand (undoable).

    Args:
        session_id: From ``emu_memsearch_start``.
        space_offsets: ``space_offset`` values from ``emu_memsearch_list``
            (at most 1000).

    Returns:
        JSON ``{"removed", "candidates", "step", ...}``.
    """
    resp = await _send_request("memsearch_eliminate", {"session_id": session_id,
                                                       "space_offsets": list(space_offsets)})
    return json.dumps(_data_or_error(resp))


@mcp.tool()
async def emu_memsearch_close(session_id: NumInt) -> str:
    """Close a search session and free its memory.

    Args:
        session_id: From ``emu_memsearch_start``.

    Returns:
        JSON ``{"closed": true}`` or ``{"error": ...}``.
    """
    resp = await _send_request("memsearch_close", {"session_id": session_id})
    return json.dumps(_data_or_error(resp))


# === MCP docs Resources (autoregistrace) =============================
# AI-reference dokumenty se registrují AUTOMATICKY ze složek - žádná
# ruční ``@mcp.resource`` funkce per soubor (dříve to bylo duplikováno
# na 4 místech a snadno se zapomnělo zaregistrovat nový dokument). Dva
# zdroje, oba volitelné a tolerantní k chybějícím cestám:
#
#   1. Built-in projektová reference: ``docs/agent/*.md`` (sourozenec
#      mcp-server/, verzováno v gitu, kopíruje se do dist přes make dist).
#      Každý soubor kromě README.md -> ``emulator://docs/<stem>``.
#      Plochá struktura (bez rekurze do podsložek).
#
#   2. Uživatelská knowledge base: volitelná složka MIMO repo, nastavená
#      přes env ``MZ800EMU_USER_KB_DIR`` (wrapper-side konfigurace,
#      typicky v ``env`` bloku ``.mcp.json``; NE v [MCP] sekci INI - tu
#      vlastní C jádro a přepisuje). Rekurzivně všechny ``*.md`` ->
#      ``emulator://kb/<relativní cesta bez .md>`` (oddělovač ``/``).
#      Nenastaveno / neexistuje = žádné kb resources (bez chyby).
#
# Title + description Resource se získají z dokumentu (viz
# ``_docs_extract_meta``): volitelný frontmatter má přednost, jinak
# fallback na H1 nadpis + první textový odstavec. Discovery
# (``resources/list``) je instantní = jen lokální čtení adresářů při
# startu serveru, žádné volání emu transportu.

_DOCS_DIR = Path(__file__).resolve().parent.parent / "docs" / "agent"

# Maximální délka auto-generovaného description (ve znacích) pro
# resources/list. Delší úvodní odstavce se oříznou.
_DOCS_DESC_MAXLEN = 600


def _docs_extract_meta(text: str, fallback_name: str) -> tuple[str, str]:
    """Získá ``(title, description)`` z markdown dokumentu pro MCP Resource.

    Args:
        text: Celý obsah markdown souboru (UTF-8).
        fallback_name: Náhradní title, pokud dokument nemá H1 nadpis ani
            frontmatter ``title:`` (typicky stem názvu souboru).

    Returns:
        Dvojici ``(title, description)``. Title = frontmatter ``title:``,
        jinak první ``# H1`` nadpis, jinak ``fallback_name``. Description =
        frontmatter ``description:``, jinak první textový odstavec za H1
        (řádky spojené mezerou, oříznuto na ``_DOCS_DESC_MAXLEN`` znaků).
        Frontmatter má vždy přednost před tělem dokumentu.

    Note:
        Frontmatter parser je záměrně minimalistický (řádky ``key: value``
        mezi úvodními ``---`` na prvním neprázdném řádku), bez závislosti
        na PyYAML. Rozpoznává jen klíče ``title`` a ``description``;
        hodnoty se neescapují a ``#`` v hodnotě není komentář.
    """
    lines = text.splitlines()
    fm_title = ""
    fm_desc = ""
    body_start = 0
    # Volitelný frontmatter: první řádek souboru je přesně '---'.
    if lines and lines[0].strip() == "---":
        for i in range(1, len(lines)):
            s = lines[i].strip()
            if s == "---":
                body_start = i + 1
                break
            key, sep, val = s.partition(":")
            if sep:
                key = key.strip().lower()
                if key == "title":
                    fm_title = val.strip()
                elif key == "description":
                    fm_desc = val.strip()
    # H1 nadpis + první textový odstavec z těla dokumentu.
    h1 = ""
    para: list[str] = []
    in_para = False
    for ln in lines[body_start:]:
        s = ln.strip()
        if not h1:
            if s.startswith("# "):
                h1 = s[2:].strip()
            continue
        if not in_para:
            if s:
                in_para = True
                para.append(s)
        elif s:
            para.append(s)
        else:
            break
    title = fm_title or h1 or fallback_name
    desc = fm_desc or " ".join(para)
    if len(desc) > _DOCS_DESC_MAXLEN:
        desc = desc[: _DOCS_DESC_MAXLEN - 3].rstrip() + "..."
    return title, desc


def _docs_add_resource(uri: str, path: Path) -> None:
    """Zaregistruje jeden .md soubor jako ``TextResource`` pod daným URI.

    Args:
        uri: Cílový MCP resource URI (např. ``emulator://docs/bp_dsl``).
        path: Absolutní cesta k existujícímu markdown souboru.

    Side effects:
        Volá ``mcp.add_resource``. Při chybě čtení souboru se resource
        přeskočí a chyba zaloguje (start serveru nesmí spadnout kvůli
        jednomu nečitelnému dokumentu).

    Note:
        Obsah se načte VŽDY jako UTF-8 a předá ``TextResource`` jako text
        (drží se v paměti). Záměrně se nepoužívá ``FileResource``, který
        čte v locale kódování (na Windows cp1250) a padá na UTF-8 znaky
        v dokumentech (např. šipkové glyfy v keyboard referenci).
        Dokumenty jsou malé (jednotky až desítky KB), takže eager držení
        v RAM je zanedbatelné; obsah se zafixuje při startu serveru.
    """
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as e:
        log.warning("docs resource skip %s: %s", path, e)
        return
    name = path.stem
    title, desc = _docs_extract_meta(text, name)
    mcp.add_resource(TextResource(
        uri=uri,
        name=name,
        title=title,
        description=desc,
        mime_type="text/markdown",
        text=text,
    ))


def _register_docs_resources() -> None:
    """Autoregistrace AI-reference dokumentů jako MCP Resources.

    Built-in: ``docs/agent/*.md`` (mimo README.md) ->
    ``emulator://docs/<stem>`` (ploše).
    User KB: rekurzivně ``<user_kb_dir>/**/*.md`` ->
    ``emulator://kb/<relativní cesta>``. ``user_kb_dir`` je čistě
    wrapper-side konfigurace přes env ``MZ800EMU_USER_KB_DIR`` (typicky
    nastavená v ``env`` bloku ``.mcp.json``, kterým MCP klient spouští
    server). Záměrně se NEčte z [MCP] sekce ``mz800emu.ini`` - tu vlastní
    C cfgmain a při uložení přepisuje (truncate), takže neregistrovaný
    klíč by zmizel. Nenastaveno / neexistující adresář = jen built-in docs.

    Volá se jednou při importu modulu (po vytvoření ``mcp`` instance).
    Tolerantní: chybějící adresáře jen zaloguje, nikdy nevyhodí výjimku.
    """
    # 1. Built-in projektová reference (plochá, verzovaná v gitu).
    if _DOCS_DIR.is_dir():
        for p in sorted(_DOCS_DIR.glob("*.md")):
            if p.name.lower() == "readme.md":
                continue
            _docs_add_resource(f"emulator://docs/{p.stem}", p)
    else:
        log.warning("docs/agent dir not found: %s", _DOCS_DIR)

    # 2. Uživatelská knowledge base (rekurzivní, volitelná, mimo repo).
    kb_dir_str = os.environ.get("MZ800EMU_USER_KB_DIR", "").strip()
    if not kb_dir_str:
        return
    kb_dir = Path(kb_dir_str).expanduser()
    if not kb_dir.is_dir():
        log.warning("user_kb_dir is not a directory: %s", kb_dir)
        return
    for p in sorted(kb_dir.rglob("*.md")):
        if not p.is_file():
            continue
        rel = p.relative_to(kb_dir).with_suffix("")
        topic = "/".join(rel.parts)
        _docs_add_resource(f"emulator://kb/{topic}", p)
    log.info("user KB resources registered from %s", kb_dir)


_register_docs_resources()


def _forbid_unknown_tool_args() -> None:
    """Nastaví všem nástrojům odmítání neznámých argumentů.

    FastMCP 1.x skládá model argumentů nástroje přes pydantic s výchozím
    ``extra="ignore"``, takže překlep ve jméně argumentu (``max_frames``
    místo ``deadline_frames``) se tiše zahodil a nástroj běžel s výchozí
    hodnotou. Po registraci všech nástrojů přepne model argumentů každého
    nástroje na ``extra="forbid"`` (neznámý argument = chyba validace,
    kterou FastMCP vrátí klientovi jako chybu nástroje, nástroj se
    nespustí) a do schématu pro klienta doplní
    ``additionalProperties: false``.

    Používá vnitřní ``mcp._tool_manager`` FastMCP 1.x (requirements.txt
    drží ``mcp<2``). Když ho jiná verze nemá, jen zaloguje varování;
    test ``tests/mcp/test_wrapper_unknown_args.py`` to pak zachytí.

    Vedlejší efekt: mění třídy modelů argumentů (``model_config`` a
    ``model_rebuild``) a slovník ``parameters`` nástrojů. Volá se jednou
    při importu modulu, po definici všech nástrojů.
    """
    manager = getattr(mcp, "_tool_manager", None)
    if manager is None or not hasattr(manager, "list_tools"):
        log.warning("FastMCP without _tool_manager: unknown tool arguments "
                    "stay silently ignored")
        return
    for tool in manager.list_tools():
        model = getattr(getattr(tool, "fn_metadata", None), "arg_model", None)
        if model is None:
            log.warning("tool %s has no argument model, unknown arguments "
                        "stay silently ignored", tool.name)
            continue
        model.model_config = {**model.model_config, "extra": "forbid"}
        model.model_rebuild(force=True)
        if isinstance(tool.parameters, dict):
            tool.parameters["additionalProperties"] = False


_forbid_unknown_tool_args()


def _add_hex_to_tool_results() -> None:
    """Obalí funkci každého nástroje, aby výsledek nesl ``<klíč>_hex`` (viz _hex_result()).

    Obal mění jen výsledek (JSON objekt nebo pole v řetězci); argumenty,
    validace i chyby jdou dál beze změny. Synchronní nástroj dostane
    synchronní obal, asynchronní asynchronní, takže ``tool.is_async``
    zůstává pravdivé.

    Používá vnitřní ``mcp._tool_manager`` FastMCP 1.x jako
    _forbid_unknown_tool_args(); když ho jiná verze nemá, jen zaloguje
    varování a výsledky zůstanou bez ``_hex`` polí (zachytí to
    ``tests/mcp/test_wrapper_numbase.py``).

    Vedlejší efekt: přepíše ``tool.fn`` všech nástrojů. Volá se jednou při
    importu modulu, po definici všech nástrojů; opakované volání obal
    nezdvojí (příznak ``_mz_hex_wrapped``).
    """
    manager = getattr(mcp, "_tool_manager", None)
    if manager is None or not hasattr(manager, "list_tools"):
        log.warning("FastMCP without _tool_manager: tool results get no "
                    "_hex fields")
        return
    for tool in manager.list_tools():
        fn = tool.fn
        if getattr(fn, "_mz_hex_wrapped", False):
            continue
        if tool.is_async:
            @functools.wraps(fn)
            async def wrapped(*args, _fn=fn, **kwargs):
                return _hex_result(await _fn(*args, **kwargs))
        else:
            @functools.wraps(fn)
            def wrapped(*args, _fn=fn, **kwargs):
                return _hex_result(_fn(*args, **kwargs))
        wrapped._mz_hex_wrapped = True
        tool.fn = wrapped


_add_hex_to_tool_results()


# === Entry point =====================================================

def main() -> None:
    """Spustí FastMCP server na stdio MCP transportu.

    FastMCP řídí vlastní asyncio event loop. Transport bridge state je
    inicializován lazily při prvním tool callu (= ``_ensure_connected``).

    Cleanup transportu při exit-u je best-effort - FastMCP ``run()``
    blokuje až do EOF na stdinu, takže shutdown se provede až Claude
    klient ukončí MCP session.
    """
    log.info("mcp_server.py starting, TRANSPORT=%s, EMU_EXE=%s, "
             "TCP=%s:%d", TRANSPORT_KIND, EMU_EXE, TCP_HOST, TCP_PORT)
    try:
        mcp.run()
    except KeyboardInterrupt:
        log.info("interrupted, exiting")
    finally:
        # Best-effort cleanup. Pokud transport žije, pokusíme se ho
        # v separate event loopu uzavřít.
        if _transport is not None and _transport.is_alive():
            try:
                asyncio.run(_shutdown_emu())
            except Exception as e:
                log.warning("cleanup _shutdown_emu failed: %s", e)
        log.info("mcp_server.py exited")


if __name__ == "__main__":
    main()
