/*
 * dbgapi_cmdrq.h — CMDRQ kanál: příkazy z UI do Emulátoru
 *
 * Synchronní request/response komunikace přes kruhový buffer (frontu).
 * UI vlákno vkládá příkazy, emulátorové vlákno je zpracovává a vrací odpovědi.
 *
 * Vlastnictví paměti:
 * - data_ptr a result_ptr alokuje a vlastní volající (UI strana)
 * - emulátor pouze čte z data_ptr a zapisuje do result_ptr
 * - po návratu z submit_cmd_sync() je klient zodpovědný za uvolnění
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */
#ifndef DBGAPI_CMDRQ_H
#define DBGAPI_CMDRQ_H

#include <stdint.h>
#include <stdbool.h>
#include "app/app_thread.h"
#include "screenshot/screenshot.h"
#include "screenshot/screenshot_series.h"
#include "debugger/profiler_pc.h"
#include "audio_capture.h"
#include "debugger/trace/tlog_common.h"
#include "debugger/trace/ramlog.h"
#include "debugger/trace/bplog.h"
#include "hw-generic/devbus/devbus.h"
#include "machine_hash.h"
#include "debugger/trace/cputrack.h"
#include "debugger/coverage/coverage.h"
#include "debugger/timetravel/timetravel.h"
#include "replay.h"
#include "hw-generic/cmt/cmt_tmz_analyze.h"
#include "hw-generic/cmt/cmt_tmz_meta.h"
#include "mzarch/bootstrap_device.h"
#include "hw-generic/romdisk/romdisk_image.h"
#include "libs/qd/qd_qdf.h"
#include "libs/qd/qd_dir.h"
#include "libs/mzf/mzf_tools.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * PŘÍKAZY (CMDRQ)
 *
 * Plochý enum — bez hierarchie. Nové příkazy se přidávají na konec.
 * Horní bit (31) je rezervovaný pro BLOCKING flag.
 * ============================================================================ */

typedef enum en_DBGAPI_CMD
{
    /* --- Řízení emulace --- */
    DBGAPI_CMD_NONE = 0,            /* Bez efektu — ping */
    DBGAPI_CMD_IS_DEBUGGER_ACTIVE,  /* Dotaz na stav debuggeru — result_ptr: bool* */
    DBGAPI_CMD_DEBUGGER_ACTIVATE,   /* Aktivovat debugger + přepočet CPU callbacků (WITH_WINDOW záznam začne) */
    DBGAPI_CMD_DEBUGGER_DEACTIVATE, /* Deaktivovat debugger + přepočet CPU callbacků */
    DBGAPI_CMD_PAUSE,               /* Pozastavit emulaci — data_ptr: st_DBGAPI_PAUSE_PARAM* (podmínka if_run_seq) nebo NULL */
    DBGAPI_CMD_FORCE_PAUSE,         /* Vynuceně pozastavit (nepřeskočitelné) */
    DBGAPI_CMD_RUN,                 /* Spustit emulaci — result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */
    DBGAPI_CMD_IS_RUNNING,          /* Dotaz na stav emulace — result_ptr: bool* */
    DBGAPI_CMD_STEP_INTO,           /* Jeden krok (Step Into) — result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */
    DBGAPI_CMD_STEP_OVER,           /* Step Over (přes CALL, blokové instrukce) — result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */
    DBGAPI_CMD_RUN_TO,              /* Běh do adresy — data_ptr: uint16_t* (cílová adresa), result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */
    DBGAPI_CMD_RESET,               /* Reset CPU */

    /* --- CPU registry --- */
    DBGAPI_CMD_GET_REG,      /* Čtení registru — data_ptr: uint8_t* (reg_id), result_ptr: uint16_t* */
    DBGAPI_CMD_SET_REG,      /* Zápis registru — data_ptr: st_DBGAPI_REG_PARAM* */
    DBGAPI_CMD_GET_ALL_REGS, /* Čtení všech registrů — result_ptr: uint16_t[DBGAPI_REG_COUNT] */

    /* --- Paměť --- */
    DBGAPI_CMD_MEM_READ,  /* Čtení bloku paměti — data_ptr: st_DBGAPI_MEM_PARAM*, result_ptr: uint8_t* */
    DBGAPI_CMD_MEM_WRITE, /* Zápis bloku paměti — data_ptr: st_DBGAPI_MEM_PARAM* (včetně dat) */

    /* --- Breakpointy --- */
    DBGAPI_CMD_BP_ADD,    /* Přidání breakpointu — data_ptr: st_DBGAPI_BP_PARAM* */
    DBGAPI_CMD_BP_REMOVE, /* Odebrání breakpointu — data_ptr: st_DBGAPI_BP_PARAM* */
    DBGAPI_CMD_BP_LIST,   /* Seznam breakpointů — result_ptr: st_DBGAPI_BP_LIST_RESULT* */
    /* --- Breakpointy CRUD (V1.7+ migrace UI -> dbgapi) --- */
    DBGAPI_CMD_BP_UPDATE,            /* Selektivní update polí existujícího BP — data_ptr: st_DBGAPI_BP_UPDATE_PARAM* (update_mask řídí co přepsat) */
    DBGAPI_CMD_BP_SET_ENABLED,       /* Quick toggle enabled/disabled — data_ptr: st_DBGAPI_BP_SET_ENABLED_PARAM* */
    DBGAPI_CMD_BP_SET_PARENT,        /* Quick reparent (drag-drop) — data_ptr: st_DBGAPI_BP_SET_PARENT_PARAM* */
    DBGAPI_CMD_BP_CREATE_WITH_INIT,  /* Atomický create + init polí (= add_auto + UPDATE) — data_ptr: st_DBGAPI_BP_UPDATE_PARAM* (id=-1 vstup, naplní handler) */

    /* --- Breakpoint groups CRUD (V1.7+ migrace UI -> dbgapi) --- */
    DBGAPI_CMD_BPGRP_ADD,            /* Přidání nové skupiny — data_ptr: st_DBGAPI_BPGRP_ADD_PARAM* (name + parent, handler naplní id) */
    DBGAPI_CMD_BPGRP_REMOVE,         /* Odebrání skupiny podle ID — data_ptr: st_DBGAPI_BPGRP_REMOVE_PARAM* */
    DBGAPI_CMD_BPGRP_UPDATE,         /* Selektivní update polí skupiny — data_ptr: st_DBGAPI_BPGRP_UPDATE_PARAM* (update_mask) */

    /* --- Disassembly --- */
    DBGAPI_CMD_DASM,        /* Disassembly na adrese — data_ptr: st_DBGAPI_DASM_PARAM*, result_ptr: st_DBGAPI_DASM_RESULT* */
    DBGAPI_CMD_HISTORY_GET, /* Čtení historie instrukcí - result_ptr: buffer pro historii, data_ptr (volitelný): st_DBGAPI_HISTORY_INFO* ze stejného okamžiku */

    /* --- CPU rozšířený stav (CPU window) --- */
    DBGAPI_CMD_GET_CPU_FLAGS,   /* Čtení doplňkového CPU stavu — result_ptr: st_DBGAPI_CPU_FLAGS* */
    DBGAPI_CMD_SET_CPU_FLAGS,   /* Selektivní zápis CPU stavu (IFF1/IFF2/IM/I/R) — data_ptr: st_DBGAPI_CPU_FLAGS* */
    DBGAPI_CMD_GET_IM2_VECTOR,  /* Čtení IM2 ISR vektoru (PIO-Z80) — result_ptr: st_DBGAPI_IM2_VECTOR* */
    DBGAPI_CMD_GET_RASTER_POS,  /* Čtení pozice rastru a frame counteru — result_ptr: st_DBGAPI_RASTER_POS* */
    DBGAPI_CMD_GET_LAST_INSTR,  /* Poslední dokončená instrukce z history ringu — result_ptr: st_DBGAPI_LAST_INSTR* */
    DBGAPI_CMD_GET_CPU_PANEL_BATCH, /* Agregovaný batch pro CPU panel — data_ptr: uint32_t* (which-mask), result_ptr: st_DBGAPI_CPU_PANEL_BATCH* */
    DBGAPI_CMD_SET_USER_CYCLE_ORIGIN, /* Nastavení počátku User cycle counteru — data_ptr: uint32_t* (= absolutní total_cycles snapshot) */
    DBGAPI_CMD_SET_PIOZ80_INTERRUPT_VECTOR, /* Zápis PIO-Z80 interrupt_vector — data_ptr: st_DBGAPI_PIOZ80_VEC_PARAM* */
    DBGAPI_CMD_MEM_WRITE_CHECKED,   /* Zápis paměti s region check — data_ptr: st_DBGAPI_MEM_WRITE_CHECKED_PARAM* */

    /* --- Stack monitor --- */
    DBGAPI_CMD_STACK_DUMP,          /* Hex dump paměti zásobníku kolem zadané adresy — data_ptr: st_DBGAPI_STACK_DUMP_PARAM* */
    DBGAPI_CMD_STACK_REGIONS_LIST,            /* Snapshot definovaných stack regionů — data_ptr: st_DBGAPI_STACK_REGIONS_LIST_PARAM* */
    DBGAPI_CMD_STACK_REGIONS_ADD,             /* Přidat region — data_ptr: st_DBGAPI_STACK_REGIONS_ADD_PARAM* */
    DBGAPI_CMD_STACK_REGIONS_REMOVE,          /* Odebrat region — data_ptr: st_DBGAPI_STACK_REGIONS_REMOVE_PARAM* */
    DBGAPI_CMD_STACK_REGIONS_RESET_WATERMARK, /* Reset watermark + counters — data_ptr: st_DBGAPI_STACK_REGIONS_REMOVE_PARAM* (sdílí pole index) */
    DBGAPI_CMD_STACK_REGIONS_EDIT,            /* V7: edit existujícího regionu (name/base/limit) — data_ptr: st_DBGAPI_STACK_REGIONS_EDIT_PARAM* */
    DBGAPI_CMD_STACK_HISTORY_ENABLE, /* Zapnout/vypnout SP history recording — data_ptr: st_DBGAPI_STACK_HISTORY_ENABLE_PARAM* */
    DBGAPI_CMD_STACK_HISTORY_GET,    /* Bulk snapshot SP history ring bufferu — data_ptr: st_DBGAPI_STACK_HISTORY_GET_PARAM* */
    DBGAPI_CMD_STACK_HISTORY_RESET,  /* Vyprázdnit ring buffer (recording flag zachován) — bez paramu */

    /* --- Event Viewer (mutant event-viewer, Vlna 1) --- */
    DBGAPI_CMD_EVENTLOG_START,       /* Spustit recording — bez paramu, result: rq->success */
    DBGAPI_CMD_EVENTLOG_STOP,        /* Zastavit recording — bez paramu */
    DBGAPI_CMD_EVENTLOG_CLEAR,       /* Vyprázdnit ring — bez paramu */
    DBGAPI_CMD_EVENTLOG_SET_CAPACITY,/* Změnit capacity ringu — data_ptr: st_DBGAPI_EVENTLOG_CAPACITY_PARAM* */
    DBGAPI_CMD_EVENTLOG_SET_MASK,    /* Změnit categories bitmask — data_ptr: st_DBGAPI_EVENTLOG_MASK_PARAM* */
    DBGAPI_CMD_EVENTLOG_GET_EVENT,   /* Načíst event[idx] z ringu — data_ptr: st_DBGAPI_EVENTLOG_GET_EVENT_PARAM* */

    /* --- Callstack (mutant callstack, Fáze 2B) --- */
    DBGAPI_CMD_GET_CALLSTACK,        /* Snapshot shadow stacku + stats — data_ptr: st_DBGAPI_CALLSTACK_GET_PARAM* */

    /* --- Profiler (mutant profiler V1, fáze F2) --- */
    DBGAPI_CMD_GET_PROFILER,         /* Snapshot agregátoru + stats - data_ptr: st_DBGAPI_PROFILER_GET_PARAM* */
    DBGAPI_CMD_PROFILER_SET_ACTIVE,  /* Set active flag - data_ptr: st_DBGAPI_PROFILER_SET_ACTIVE_PARAM* */
    DBGAPI_CMD_PROFILER_RESET,       /* Reset agregátoru - data_ptr: NULL (no payload) */
    DBGAPI_CMD_PROFILER_EXPORT,      /* Export agregátoru do souboru (mutant mcp-server V1.A.7) - data_ptr: st_DBGAPI_PROFILER_EXPORT_PARAM* */

    /* --- Snapshot (mutant mcp-server V1.A.1) ---
     * MCP klient (= AI agent) potřebuje uložit/načíst .mzs jak na disk, tak
     * inline (= bytes_b64 v JSONL). Dbgapi vrstva delegátem snapshot.h API,
     * volání musí proběhnout v emu vlákně (= safe-point, snapshot vyžaduje
     * paused state).
     *
     * Všechny 4 příkazy sdílí st_DBGAPI_SNAPSHOT_PARAM payload (= rozlišení
     * file vs buffer dělá handler v dbgapi.c podle CMD). */
    DBGAPI_CMD_SNAPSHOT_SAVE_FILE,   /* Uložit snapshot do souboru - data_ptr: st_DBGAPI_SNAPSHOT_PARAM* (filepath + description) */
    DBGAPI_CMD_SNAPSHOT_SAVE_BUFFER, /* Uložit snapshot do bufferu - data_ptr: st_DBGAPI_SNAPSHOT_PARAM* (description, handler vyplní buffer + buffer_size) */
    DBGAPI_CMD_SNAPSHOT_LOAD_FILE,   /* Načíst snapshot ze souboru - data_ptr: st_DBGAPI_SNAPSHOT_PARAM* (filepath) */
    DBGAPI_CMD_SNAPSHOT_LOAD_BUFFER, /* Načíst snapshot z bufferu - data_ptr: st_DBGAPI_SNAPSHOT_PARAM* (buffer + buffer_size) */

    /* --- Symbol DB (mutant mcp-server V1.A.2) ---
     * MCP klient (= AI agent) vystavuje sym_db CRUD přes Tools. Handlery
     * delegují na sym_db_add_user_label / sym_db_remove_user_label /
     * sym_db_lookup_by_name / sym_db_lookup_by_addr / sym_db_iter_*
     * z src/emulator/debugger/symbols/sym_db.h.
     *
     * Reálné sym_db API (V1.7+) pracuje výhradně s SYM_SOURCE_LBL při
     * user-driven přidávání (= žádný kind/source enum se v MCP neukládá).
     * Pole `kind` v MCP payloadu je echo-only (= klient ho dostane zpět
     * v lookup/list response jako "LABEL"), neovlivňuje storage. */
    DBGAPI_CMD_SYMBOL_ADD,           /* Přidat user-defined symbol - data_ptr: st_DBGAPI_SYMBOL_PARAM* */
    DBGAPI_CMD_SYMBOL_REMOVE,        /* Odebrat symbol (by name nebo by addr) - data_ptr: st_DBGAPI_SYMBOL_PARAM* */
    DBGAPI_CMD_SYMBOL_LOOKUP,        /* Vyhledat symbol (by name nebo by addr) - data_ptr: st_DBGAPI_SYMBOL_PARAM* */
    DBGAPI_CMD_SYMBOL_LIST,          /* Iterovat symbols s prefix filterem - data_ptr: st_DBGAPI_SYMBOL_PARAM* */

    /* --- Step out (mutant mcp-server V1.A.3) ---
     * Vyhledá top frame v shadow callstacku (callstack.h API), získá
     * return_addr a nastaví temporary breakpoint + run_to. Asynchronní:
     * po úspěšném submit emu běží, klient pollí get_state. Pokud
     * callstack tracking neaktivní (g_callstack_active == 0) nebo
     * current_depth == 0, handler vrátí success=false a vyplní
     * out_status pro diagnostiku.
     *
     * data_ptr = st_DBGAPI_STEP_OUT_PARAM* (IN: max_cycles informativní,
     * OUT: return_addr + status). */
    DBGAPI_CMD_STEP_OUT,             /* Run until RET z aktuální subroutine - data_ptr: st_DBGAPI_STEP_OUT_PARAM* */

    /* === mutant mcp-server V1.A.5: chip-level Tools ============================
     *
     * Doplnění fault-injection / state-manipulation cmd pro MCP klienta.
     * Volání jdou výhradně přes dbgapi frontu (= EMU thread vykoná), takže
     * nedochází k race condition s běžící Z80 emulací. Z80 IRQ / NMI
     * injekce využívá public API knihovny `libs/cpu-z80/z80.h`.
     */
    DBGAPI_CMD_IO_READ,              /* Z80 IN side-effect read - data_ptr: st_DBGAPI_IO_PARAM* (port IN, value OUT) */
    DBGAPI_CMD_IO_WRITE,             /* Z80 OUT side-effect write - data_ptr: st_DBGAPI_IO_PARAM* */
    DBGAPI_CMD_IRQ_INJECT,           /* Force maskable IRQ z konkrétního zdroje - data_ptr: st_DBGAPI_IRQ_INJECT_PARAM* */
    DBGAPI_CMD_NMI_INJECT,           /* Force NMI - bez parametrů */
    DBGAPI_CMD_MEM_WRITE_FORCE,      /* Raw memory write bez region checku (= ROM override) - data_ptr: st_DBGAPI_MEM_PARAM* */

    /* === mutant mcp-server V1.A.6: Watch + CDL Tools ==========================
     *
     * Watch (4) - wrapper kolem watch.h storage + bp_expr evaluator. Watch je
     * primárně UI-vlákno owned (storage drží UI), proto handlery zde nedělají
     * dlouhé EMU-side operace - pouze proxy. Watch_eval ale potřebuje běžet
     * pod dbgapi sync handlerem, protože konstruuje bp_expr_ctx_t s aktuálním
     * cpu stavem.
     *
     * CDL (4) - wrapper kolem mhmap.{c,h} Memory Heatmap subsystému (FCEUX-style
     * CDL bitmap = counter > 0). Start/Stop modifikuje g_debugger.mhmap_mode,
     * Reset volá mhmap_reset, Export volá mhmap_export(meta_path).
     */
    DBGAPI_CMD_WATCH_ADD,            /* Přidat watch řádek (mode=ADDRESS nebo EXPR_*) - data_ptr: st_DBGAPI_WATCH_ADD_PARAM* */
    DBGAPI_CMD_WATCH_REMOVE,         /* Odebrat watch podle indexu - data_ptr: st_DBGAPI_WATCH_REMOVE_PARAM* */
    DBGAPI_CMD_WATCH_LIST,           /* Vypsat všechny watche - data_ptr: st_DBGAPI_WATCH_LIST_PARAM* (caller alokuje pole) */
    DBGAPI_CMD_WATCH_EVAL,           /* Vyhodnotit watch nebo ad-hoc výraz - data_ptr: st_DBGAPI_WATCH_EVAL_PARAM* */

    DBGAPI_CMD_CDL_START,            /* Spustit CDL recording (mhmap_mode = ALWAYS) - bez paramu */
    DBGAPI_CMD_CDL_STOP,             /* Zastavit CDL recording (mhmap_mode = OFF) - bez paramu */
    DBGAPI_CMD_CDL_RESET,            /* Vynulovat CDL countery (mhmap_reset) - bez paramu */
    DBGAPI_CMD_CDL_EXPORT,           /* Exportovat CDL data do souborů - data_ptr: st_DBGAPI_CDL_EXPORT_PARAM* */

    /* === mutant mcp-server V1.B.1: Media Tools =========================
     *
     * Sjednocený přístup k media operacím (CMT pásek, FDC disk, QD disk,
     * IDE8 HDD obraz). MCP dispatch převede jméno slotu na
     * en_DBGAPI_MEDIA_SLOT, handler v dbgapi.c volá hw-generic API
     * (INSERT / EJECT; STATE jen čte stav mechanik):
     *   - cmt   -> dbgapi_cmt_open_file (cmt_open_file) / dbgapi_cmt_eject
     *   - load_mzf -> cmthack (instant load hlavičky a těla do RAM)
     *   - run_mzf  -> mzarch_main_reset_and_run_mzf (reset a spuštění
     *                 jako CLI --run-mzf)
     *   - fdc0/fdc1 -> fdc_mount_dskfile (s keep_cfg
     *                  fdc_mount_dskfile_keep_cfg) / fdc_umount
     *   - qd    -> qdisk_apply_connection (přepnutí na MZ-1F11),
     *              qdisk_set_write_protected + qdisk_mount_path (s keep_cfg
     *              qdisk_mount_image_keep_cfg) / qdisk_umount
     *   - ide8  -> ide8_drive_insert_image (s keep_cfg
     *              ide8_drive_open_image, s filepath_is_temp
     *              ide8_drive_open_temp_image - IDE8 dočasný soubor
     *              převezme a smaže) / ide8_drive_close_image
     *   - gide0, gide1 -> gide_drive_insert (s filepath_is_temp
     *              gide_drive_open_temp) / gide_drive_eject
     * Vložení s cestou ukládá cestu do INI jako výběr v GUI (zápis při
     * ukončení), do historie médií [RECENT_MEDIA] MCP nezapisuje
     * (recent_media_suspend()).
     *
     * Pro buffer (bytes_b64) load: MCP dispatch dekóduje base64 do dočasného
     * souboru mcp-media-XXXXXX, předá filepath a u INSERT nastaví keep_cfg
     * (nastavení mechaniky se nemění, viz st_DBGAPI_MEDIA_PARAM). Media
     * subsystem nemá in-memory load API.
     */
    DBGAPI_CMD_MEDIA_LOAD_MZF,       /* CMT hack instant load MZF do RAM - data_ptr: st_DBGAPI_MEDIA_PARAM* (slot ignorován, filepath povinný) */
    DBGAPI_CMD_MEDIA_LOAD_BINARY,    /* Raw bytes do Z80 paměti na addr - data_ptr: st_DBGAPI_MEDIA_PARAM* (filepath + load_addr) */
    DBGAPI_CMD_MEDIA_INSERT,         /* Insert obraz do slotu - data_ptr: st_DBGAPI_MEDIA_PARAM* (slot + filepath + ro) */
    DBGAPI_CMD_MEDIA_EJECT,          /* Eject obraz ze slotu - data_ptr: st_DBGAPI_MEDIA_PARAM* (slot) */
    DBGAPI_CMD_MEDIA_STATE,          /* Snapshot stavu všech slotů - data_ptr: st_DBGAPI_MEDIA_STATE_PARAM* */

    /* === mutant mcp-server V1.B.2: Platform + Config Tools =============
     *
     * SETTINGS_GET / SETTINGS_SET vystavují cfgmain INI registry. Klíč
     * má tvar "MODULE/element" (case sensitive). Handler v dbgapi.c
     * dispatchuje na cfgroot_get_module_by_name +
     * cfgmodule_get_element_by_name + cfgelement_get/set_*_value.
     *
     * Whitelist live-settable klíčů a coercion stringu na typ elementu
     * (UNSIGNED/BOOL/TEXT/KEYWORD/FLOAT) řeší MCP dispatch vrstva, ne
     * handler v dbgapi.c (= dbgapi pouze provede operaci na známém
     * elementu typu).
     *
     * PLATFORM_SET záměrně vrací error - mz800/mz700/mz1500 jsou
     * separátní binárky (= compile-time MZARCH). Runtime switch
     * vyžaduje restart s jinou binárkou. Handler v dbgapi.c naplní
     * out_result = -10 a out_active_kind ze stávajícího
     * g_mzarch_platform_numeric.
     *
     * PERIPH_ATTACH / DETACH připojí nebo odpojí periferii za běhu
     * (jako menu Devices), viz st_DBGAPI_PERIPH_PARAM.
     */
    DBGAPI_CMD_SETTINGS_GET,         /* Čte INI element - data_ptr: st_DBGAPI_SETTINGS_PARAM* (key vstup, out_value výstup) */
    DBGAPI_CMD_SETTINGS_SET,         /* Zapíše INI element - data_ptr: st_DBGAPI_SETTINGS_PARAM* (key + value vstup, out_value zachytí předchozí hodnotu) */
    DBGAPI_CMD_PLATFORM_SET,         /* Pokus o runtime platform switch - data_ptr: st_DBGAPI_PLATFORM_PARAM* (out_result vždy -10 pro V1.B.2) */
    DBGAPI_CMD_PERIPH_ATTACH,        /* Připojit periferii (zápis INI + reset request) - data_ptr: st_DBGAPI_PERIPH_PARAM* */
    DBGAPI_CMD_PERIPH_DETACH,        /* Odpojit periferii (zápis INI + reset request) - data_ptr: st_DBGAPI_PERIPH_PARAM* */

    /* === mutant mcp-server V1.C.1: HID Tools ===========================
     *
     * Injekce klávesnice + joysticku přes PIO8255 vkbd_matrix a g_joy
     * subsystém. Klávesnice press/release operuje nad VIRTUAL keyboard
     * matrix (paralelní k fyzické), takže nekoliduje s reálným SDL
     * scan v iface_keyboard.c. Joystick state se nastavuje přímo do
     * g_joy.dev[].state byte (Sharp MZ active-LOW konvence interně,
     * MCP rozhraní používá user-friendly active-HIGH masku).
     *
     * INPUT_PRESS_KEY a INPUT_RELEASE_KEY drží klávesu trvale (až do
     * dalšího release). INPUT_RELEASE_ALL vyplní celou vkbd matrix
     * 0xff (= vše uvolněné). INPUT_JOY_SET nastaví state, INPUT_JOY_CLEAR
     * uvolní vše. Frame timing a sekvence (= send_keys s delay) řeší
     * MCP dispatch vrstva nad těmito primitivy.
     */
    DBGAPI_CMD_INPUT_PRESS_KEY,      /* Press klávesy ve vkbd matrix - data_ptr: st_DBGAPI_HID_KEY_PARAM* */
    DBGAPI_CMD_INPUT_RELEASE_KEY,    /* Release klávesy - data_ptr: st_DBGAPI_HID_KEY_PARAM* */
    DBGAPI_CMD_INPUT_RELEASE_ALL,    /* Release všech kláves - bez paramu */
    DBGAPI_CMD_INPUT_JOY_SET,        /* Nastavit joystick state - data_ptr: st_DBGAPI_HID_JOY_PARAM* */
    DBGAPI_CMD_INPUT_JOY_CLEAR,      /* Uvolnit joystick - data_ptr: st_DBGAPI_HID_JOY_PARAM* (jen port) */

    /* === mutant mcp-server V1.D.1: Core + CPU extras Resources =========
     *
     * Read-only snapshoty pro Resource endpointy. Všechny jsou pure read
     * (= žádný side effect na emu state). Handlery v dbgapi.c čtou
     * g_emulator / g_memory / g_memext / z80 register přímo se safe-point
     * záruky (= sync submit z UI vlákna do emu vlákna). MCP dispatch
     * vrstva pak data zabalí do JSON odpovědi pro Resource read.
     */
    DBGAPI_CMD_GET_CPU_IM2_VECTOR,   /* Z80 IM2 vector snapshot - data_ptr: st_DBGAPI_CPU_IM2_VECTOR_PARAM* */
    DBGAPI_CMD_GET_CPU_INTERRUPT_BUS,/* Z80 + chip IRQ bus snapshot - data_ptr: st_DBGAPI_CPU_IRQ_BUS_PARAM* */
    DBGAPI_CMD_GET_MEMORY_MAP,       /* Per-platform banking snapshot - data_ptr: st_DBGAPI_MEMORY_MAP_PARAM* */
    DBGAPI_CMD_GET_MEMEXT_INFO,      /* Memory expansion info - data_ptr: st_DBGAPI_MEMEXT_INFO_PARAM* */

    /* === mutant mcp-server V1.D.2.B: Medium debug Resources backing ====
     *
     * Snímky bp_vars a bookmarks pro Resource read. Handlery alokuje
     * caller (= dispatch.c), backend kopíruje obsah úložiště do
     * predalokovaného pole. Truncated flag říká, zda se nevešlo vše.
     *
     * Pozn. bookmarks: backend bookmarks_snapshot() interně serializuje
     * volání pod GMutexem, takže CMD lze submitovat z dispatch (= MCP
     * I/O thread) bezpečně i přes to, že bookmark CRUD storage byl
     * single-thread UI guarantee (viz devdoc/mcp-server/resources-v1d2b).
     */
    DBGAPI_CMD_BP_VARS_LIST,         /* Snapshot bp_vars storage - data_ptr: st_DBGAPI_BP_VARS_LIST_PARAM* */
    DBGAPI_CMD_BOOKMARKS_LIST,       /* Snapshot bookmarks storage - data_ptr: st_DBGAPI_BOOKMARKS_LIST_PARAM* */

    /* === mutant mcp-server V1.D.3.A: IRQ chip Resources backing ========
     *
     * Read-only snapshoty stavu tří IRQ-relevantních chipů: Intel 8255
     * PPI (klávesnice + CMT + PSG audio gate), Intel 8253 CTC (3 časovače,
     * audio + interrupt zdroj) a Zilog Z80 PIO (jen u MZ-800 a MZ-1500;
     * joystick + parallel + IM2 daisy chain). Handlery jen kopírují
     * fixní fields z globálních struktur, žádný side effect.
     *
     * Z80 PIO není přítomen na MZ-700 (HAVE_PIOZ80 == 0); handler v
     * takovém případě vyplní available=false + ostatní fields = 0 a
     * vrátí success=true (klient dostane validní JSON s flagem).
     */
    DBGAPI_CMD_GET_PERIPH_I8255,     /* PPI snapshot - data_ptr: st_DBGAPI_PERIPH_I8255_PARAM* */
    DBGAPI_CMD_GET_PERIPH_I8253,     /* CTC snapshot - data_ptr: st_DBGAPI_PERIPH_I8253_PARAM* */
    DBGAPI_CMD_GET_PERIPH_Z80_PIO,   /* Z80 PIO snapshot - data_ptr: st_DBGAPI_PERIPH_Z80_PIO_PARAM* */

    /* === mutant mcp-server V1.D.3.B: audio chip Resources backing ======
     *
     * Read-only snapshoty audio chipů: SN76489 PSG (mono u MZ-700 -
     * platforma chip nemá; mono nebo stereo u MZ-800 podle runtime
     * stereo flagu; nativně stereo u MZ-1500), AY-3-8910 (= placeholder,
     * chip v emulátoru aktuálně neimplementován) a beeper (= audio
     * cesta CTC0 OUT přes GATE0 + PC0 hradla; není to dedikovaný
     * 1-bit chip jako u ZX Spectra, jen agregovaný snapshot).
     *
     * AY-3-8910 vrátí available=false napříč platformami; klient musí
     * check available před čtením registrů. Beeper vrátí available=true
     * vždy (= signální cesta existuje u všech platforem) plus level a
     * raw bity ctc0_out / gate0 / pc0.
     */
    DBGAPI_CMD_GET_PERIPH_SN76489,   /* PSG snapshot - data_ptr: st_DBGAPI_PERIPH_SN76489_PARAM* */
    DBGAPI_CMD_GET_PERIPH_AY3_8910,  /* AY snapshot (placeholder, chip not implemented) - data_ptr: st_DBGAPI_PERIPH_AY3_8910_PARAM* */
    DBGAPI_CMD_GET_PERIPH_BEEPER,    /* Beeper snapshot - data_ptr: st_DBGAPI_PERIPH_BEEPER_PARAM* */

    /* === mutant mcp-server V1.D.3.C: storage + display Resources backing ===
     *
     * Read-only snapshoty GDG (= per-platforma struct: MZ-800 má 16-color
     * palette přes regPALGRP/regPAL0..3; MZ-700 a MZ-1500 mají 8-entry
     * palette přes mode700_color/mode1500_color), WD279x FDC (status,
     * regs, 4 drives s mount metadaty), CMT (motor/play state, image
     * filename, polarita) a Quick Disk (motor, virt status, header/body
     * sizes).
     *
     * Per-platforma availability:
     *   - GDG: dostupný u všech tří platforem, ale různý layout palette
     *     a chybějící regBOR/regPALGRP u MZ-700/MZ-1500.
     *   - FDC: CFG_HWEXT_HAVE_FDC=1 u všech tří platforem (default),
     *     ale lze runtime detach.
     *   - CMT: vždy dostupný u všech tří platforem.
     *   - QDisk: CFG_HWEXT_HAVE_QDISK=1 u všech tří platforem (default),
     *     ale lze runtime detach.
     *
     * Image path (CMT + FDC + QD) se vrací jen jako basename (= bez
     * adresářové cesty), security per V1.D.1 precedent.
     */
    DBGAPI_CMD_GET_PERIPH_GDG,       /* GDG snapshot - data_ptr: st_DBGAPI_PERIPH_GDG_PARAM* */
    DBGAPI_CMD_GET_PERIPH_WD1793,    /* WD1793 FDC snapshot - data_ptr: st_DBGAPI_PERIPH_WD1793_PARAM* */
    DBGAPI_CMD_GET_PERIPH_CMT,       /* CMT snapshot - data_ptr: st_DBGAPI_PERIPH_CMT_PARAM* */
    DBGAPI_CMD_GET_PERIPH_QD,        /* Quick Disk snapshot - data_ptr: st_DBGAPI_PERIPH_QD_PARAM* */

    /* === mutant mcp-server V1.D.4: input + frame Resources backing ===
     *
     * Read-only snapshoty input subsystému (klávesnice, joystick) a video
     * framebufferu. Klávesnice: real_matrix (HW scan) + virtual_matrix
     * (vkbd injection) + effective (AND obou) + decode pressed_keys.
     * Joystick: per-port (0 a 1) connected + state bits. Framebuffer:
     * shape metadata (width/height/frame counter/state). Screenshot:
     * raw RGBA buffer (= dispatch expanduje INDEX8 -> RGBA z palety) a
     * volitelný PNG (= aktuálně defer, není PNG knihovna). Text dump:
     * VRAM read pro MZ-700 mode (D000-D3FF text + D800-DBFF attr).
     *
     * Per-platforma availability:
     *   - keyboard_state: vždy dostupný (klávesová matrix existuje
     *     u všech platforem).
     *   - keyboard_matrix_info: vždy dostupný (statický popis tabulky).
     *   - joystick_state: per-port available = (type != JOY_TYPE_NONE);
     *     na MZ-700 jsou joystick porty obvykle NONE.
     *   - framebuffer_info / screenshot_raw: vždy dostupné (framebuffer
     *     existuje u všech platforem).
     *   - screenshot (PNG): aktuálně vždy available=false (= chybí PNG
     *     encoder dependency). Klient používá screenshot_raw.
     *   - video_text_dump: jen pro MZ-700 / MZ-1500 v textovém režimu
     *     (kompilační i runtime detekce); pro MZ-800 v 800 mode
     *     available=false.
     */
    DBGAPI_CMD_GET_INPUT_KEYBOARD_STATE,       /* data_ptr: st_DBGAPI_INPUT_KBD_STATE_PARAM* */
    DBGAPI_CMD_GET_INPUT_KEYBOARD_MATRIX_INFO, /* data_ptr: st_DBGAPI_INPUT_KBD_MATRIX_INFO_PARAM* */
    DBGAPI_CMD_GET_INPUT_JOYSTICK_STATE,       /* data_ptr: st_DBGAPI_INPUT_JOY_STATE_PARAM* */
    DBGAPI_CMD_GET_FRAME_FRAMEBUFFER_INFO,     /* data_ptr: st_DBGAPI_FRAME_FB_INFO_PARAM* */
    DBGAPI_CMD_GET_FRAME_SCREENSHOT_RAW,       /* data_ptr: st_DBGAPI_FRAME_SCREENSHOT_RAW_PARAM* */
    DBGAPI_CMD_GET_FRAME_SCREENSHOT_PNG,       /* data_ptr: st_DBGAPI_FRAME_SCREENSHOT_PNG_PARAM* */
    DBGAPI_CMD_GET_VIDEO_TEXT_DUMP,            /* data_ptr: st_DBGAPI_VIDEO_TEXT_DUMP_PARAM* */

    /* === mutant mcp-server V1.D.2.C: per-watch snapshot Resource =========
     *
     * Lookup statistik jednoho watch řádku (snap baseline, current, delta,
     * min/max, change_count) podle jména. Handler nečte storage primárně -
     * čte EMU-side thread-safe zrcadlo `watch_emu_cache`, do kterého UI
     * vlákno publikuje jednou per frame. 1-frame stale akceptováno.
     */
    DBGAPI_CMD_GET_WATCH_SNAPSHOT,             /* data_ptr: st_DBGAPI_WATCH_SNAPSHOT_PARAM* */

    /* === mutant mcp-server mzdos-support 0007: Direct memory region read ==
     *
     * Tenké MCP wrappery existujících dbgapi_regions_* funkcí. Klient
     * (= AI agent debug session) potřebuje non-destructive read všech
     * fyzických pamětí (ROM, VRAM, CG-ROM, CG-RAM, MemExt banks, ...)
     * bypass aktuálního Z80 banking. Backend `dbgapi_regions_enumerate`
     * + `dbgapi_regions_read` jsou no-side-effect a bezpečné z emu vlákna.
     */
    DBGAPI_CMD_REGIONS_ENUMERATE,              /* data_ptr: st_DBGAPI_REGIONS_ENUM_PARAM* */
    DBGAPI_CMD_REGIONS_READ,                   /* data_ptr: st_DBGAPI_REGIONS_READ_PARAM* */
    DBGAPI_CMD_REGIONS_WRITE,                  /* data_ptr: st_DBGAPI_REGIONS_WRITE_PARAM* */

    /* === mutant mcp-server (BACKLOG D): emulation speed control =========
     *
     * Read + write emulační rychlosti (= warp pro rychlý boot/load).
     * Speed funkce (emulator_*, customspeed_*) jsou emu-thread owned,
     * proto MUSÍ projít CMDRQ frontou (nikoliv přímé volání z dispatch).
     *
     * GET_SPEED je pure read (= žádný side effect). SET_SPEED je viditelná
     * změna chování (= MCP_ACTION broadcast do Activity logu).
     */
    DBGAPI_CMD_GET_SPEED,                      /* Snapshot rychlosti - data_ptr: st_DBGAPI_GET_SPEED_PARAM* */
    DBGAPI_CMD_SET_SPEED,                      /* Nastavit rychlost - data_ptr: st_DBGAPI_SET_SPEED_PARAM* */

    /* === mutant mcp-server (BACKLOG B): bookmark write =================
     *
     * Write přístup k bookmark storage přes MCP. Dosud existoval jen
     * DBGAPI_CMD_BOOKMARKS_LIST (= read-only snapshot). ADD vytvoří novou
     * záložku a propaguje cmd_origin (= MCP) do storage; REMOVE smaže
     * záložku podle ID. Obě jsou viditelná změna stavu -> MCP_ACTION
     * broadcast do Activity logu (pro cmd_origin == MCP).
     *
     * Bookmark storage CRUD je sice interně mutex-chráněný (viz
     * bookmarks.h Threading), ale CMDRQ pattern držíme kvůli konzistenci
     * s ostatními write cmd a kvůli cmd_origin propagaci + MCP_ACTION.
     */
    DBGAPI_CMD_BOOKMARK_ADD,                   /* Přidat záložku - data_ptr: st_DBGAPI_BOOKMARK_WRITE_PARAM* */
    DBGAPI_CMD_BOOKMARK_REMOVE,                /* Smazat záložku - data_ptr: st_DBGAPI_BOOKMARK_WRITE_PARAM* */

    /* === mutant mcp-server CMT-A: CMT transport + recording + hack ====
     *
     * Ovládání reálné páskové emulace (transport, WAV recording) a
     * okrajového cmthack ROM-patch instant-load toggle. Všechny tři
     * cmd modifikují stav -> MCP_ACTION broadcast pro origin == MCP
     * (Activity log). Funkce cmt_ a cmthack_ běží na emu vlákně, proto
     * jdou výhradně přes CMDRQ frontu.
     *
     * Transport sdružuje play/play_paused/stop/pause/eject do jednoho
     * cmd s action enum (= méně cmd). Record a hack_set samostatně,
     * protože nesou odlišný payload (path / enabled).
     */
    DBGAPI_CMD_CMT_TRANSPORT,                  /* Transport pásky - data_ptr: st_DBGAPI_CMT_TRANSPORT_PARAM* */
    DBGAPI_CMD_CMT_RECORD,                     /* Zahájit WAV nahrávání - data_ptr: st_DBGAPI_CMT_RECORD_PARAM* */
    DBGAPI_CMD_CMT_HACK_SET,                   /* Zapnout/vypnout cmthack ROM patch - data_ptr: st_DBGAPI_CMT_HACK_SET_PARAM* */

    /* === mutant mcp-server CMT-B: vlastnosti CMT + práce s páskou =====
     *
     * Vlastnosti (rychlost, polarita, cpu boost, mzfsize check) sjednoceny
     * do jednoho SET_PROPERTY cmd s property enum (= méně boilerplate).
     * Open je CMT-specifický (= respektuje play_immediately). Práce s
     * páskou (seek, per-blok speed) pro SIMPLE_TAPE multi-blok containery.
     * Tape list je read-only (= backing pro resource emulator://periph/
     * cmt/tape). Všechny funkce cmt a cmtext běží na emu vlákně, proto
     * jdou výhradně přes CMDRQ frontu.
     */
    DBGAPI_CMD_CMT_SET_PROPERTY,               /* Nastavit vlastnost CMT - data_ptr: st_DBGAPI_CMT_SET_PROPERTY_PARAM* */
    DBGAPI_CMD_CMT_OPEN,                       /* Otevřít CMT soubor (+ play) - data_ptr: st_DBGAPI_CMT_OPEN_PARAM* */
    DBGAPI_CMD_CMT_TAPE_SEEK,                  /* Seek na blok pásky - data_ptr: st_DBGAPI_CMT_TAPE_SEEK_PARAM* */
    DBGAPI_CMD_CMT_TAPE_BLOCK_SPEED,           /* Per-blok cmt speed - data_ptr: st_DBGAPI_CMT_TAPE_BLOCK_SPEED_PARAM* */
    DBGAPI_CMD_CMT_TAPE_LIST,                  /* Výpis bloků pásky (read) - data_ptr: st_DBGAPI_CMT_TAPE_LIST_PARAM* */

    /* === mutant mcp-debug-control 0017 FÁZE 1: Tracking lifecycle ======
     *
     * Zrcadlí DBGAPI_CMD_CDL_* pro trace-suite subsystémy (cputrack/iorqlog/
     * intlog/hwlog). Volba kanálu je v st_DBGAPI_TRACE_PARAM.channel. START
     * nastaví mode kanálu na ALWAYS a triggerne callback recompute (analogie
     * mhmap_set_mode), STOP nastaví OFF, RESET uzavře+znovuotevře segment
     * (+ collapse reset u cputrack), SAVE uzavře/přesměruje segment na path.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot existujících
     * příkazů. */
    DBGAPI_CMD_TRACE_START,                    /* Spustit trace recording kanálu - data_ptr: st_DBGAPI_TRACE_PARAM* */
    DBGAPI_CMD_TRACE_STOP,                     /* Zastavit trace recording kanálu - data_ptr: st_DBGAPI_TRACE_PARAM* */
    DBGAPI_CMD_TRACE_RESET,                    /* Vynulovat trace segment kanálu - data_ptr: st_DBGAPI_TRACE_PARAM* */
    DBGAPI_CMD_TRACE_SAVE,                     /* Uložit/přesměrovat trace segment - data_ptr: st_DBGAPI_TRACE_PARAM* */

    /* === mutant mcp-debug-control request 0021: deterministický frame-bounded run ===
     *
     * Spustí emulaci s cílem zastavit ji DETERMINISTICKY přesně na N-té frame
     * hranici. Na rozdíl od dvojice RUN + async PAUSE z dispatch vlákna (= emu
     * mezi "counter dosáhl N" a zpracováním PAUSE běžel dál o wall-clock-závislý
     * počet instrukcí -> nedeterministický cycle bod) se emu pausne sám v hot
     * loopu, jakmile g_gdg.total_elapsed.screens dosáhne cíle. Vzor je
     * g_debugger.step_call (deterministický stop po N instrukcích).
     *
     * Handler nastaví g_debugger.run_frames_target = screens + N a
     * run_frames_active = 1, pak unpausne emulaci. Volitelný result_ptr
     * (st_DBGAPI_RUN_FRAMES_RESULT*) dostane výchozí hodnotu screens, od
     * které se cíl počítá (= základ pro actual_frames u volajícího), a číslo
     * běhu, na jehož konec volající čeká (run_log_wait()). Přidáno na KONEC
     * enumu kvůli stabilitě číselných hodnot existujících příkazů. */
    DBGAPI_CMD_RUN_FRAMES,                     /* Frame-bounded run (deterministický stop po N framech) - data_ptr: int* (N >= 1), result_ptr: st_DBGAPI_RUN_FRAMES_RESULT* nebo NULL */

    /* Přepočet debugger callbacků + active flagů (= mzarch_platform_fn_debugger_state_changed)
     * na EMU vlákně (per-frame safe-point), aby ho UI vlákno nevolalo přímo.
     * Nutné pro trace-suite: stop kanálu uvolní writer buffer (tlog_writer_close);
     * pokud to běží na UI vlákně souběžně s emu-thread tlog_writer_append, vznikne
     * use-after-free race (memcpy do uvolněné paměti). UI si předem nastaví
     * mode/flagy (atomický int zápis) a pak submitne tento příkaz. Bez parametru. */
    DBGAPI_CMD_DEBUGGER_STATE_RECOMPUTE,

    /* === video-capture Task 15: video záznam přes MCP ===================
     *
     * Jeden příkaz s operací (vzor CMT_TRANSPORT = méně cmd): start, stop,
     * record-pause, marker a stav nahrávání (videorec.h). Běží na emu vlákně
     * (mimo hooky modulu videorec), takže kontrola "nahrává se?" a vlastní
     * požadavek nejsou v souběhu se zpracováním konce snímku. Každá operace
     * vrací v parametru i aktuální souhrnný stav. Přidáno na KONEC enumu
     * kvůli stabilitě číselných hodnot existujících příkazů. */
    DBGAPI_CMD_VIDEOREC,                       /* Video záznam (start/stop/pauza/marker/stav) - data_ptr: st_DBGAPI_VIDEOREC_PARAM* */

    /* === ui-thread-writes T1: historie a aktivita I/O (okno I/O Ports) ===
     *
     * Mutace ringu io_history a tabulky g_io_activity, do kterých emu vlákno
     * zapisuje v port_*_with_logging_cb / memory_*_with_logging_cb. Okno
     * I/O Ports je dřív volalo přímo z UI vlákna (změna kapacity = free +
     * calloc ringu souběžně s io_history_record -> zápis do uvolněné paměti;
     * clear a reset souběžně s inkrementací čítačů). Nově je vykoná emu
     * vlákno v drainu fronty, tedy mezi instrukcemi. Přidáno na KONEC enumu
     * kvůli stabilitě číselných hodnot existujících příkazů. */
    DBGAPI_CMD_IO_HISTORY_SET_CAPACITY,        /* Změnit kapacitu ringu historie I/O (zahodí data) - data_ptr: st_DBGAPI_IO_HISTORY_CAPACITY_PARAM* */
    DBGAPI_CMD_IO_HISTORY_CLEAR,               /* Vyprázdnit ring historie I/O - bez paramu */
    DBGAPI_CMD_IO_ACTIVITY_RESET,              /* Vynulovat čítače aktivity všech portů (io_activity_reset_all) - bez paramu */

    /* === ui-thread-writes T2: hromadné operace s breakpointy (okno Breakpoints) ===
     *
     * Smazání všech BP a načtení BP ze souboru přestaví pole
     * g_breakpoints.breakpoints / .groups (uvolní stringy a AST podmínek
     * a akcí), uložiště $vars a bptmap (bpmap[], per-typ listy). To vše
     * emu vlákno čte při vyhodnocení BP v CPU smyčce a v logging
     * callbaccích paměti / portů. Okno Breakpoints je dřív volalo přímo
     * z UI vlákna; nově je vykoná emu vlákno v drainu fronty, tedy mezi
     * instrukcemi. Handler po operaci přepočítá gating logging callbacků
     * (jako ostatní BP mutace). Přidáno na KONEC enumu kvůli stabilitě
     * číselných hodnot existujících příkazů. */
    DBGAPI_CMD_BP_CLEAR_ALL,                   /* Smazat všechny BP, skupiny a $vars (breakpoints_clear_all) - bez paramu */
    DBGAPI_CMD_BP_LOAD_FILE,                   /* Nahradit BP obsahem souboru (breakpoints_load_from_filepath) - data_ptr: st_DBGAPI_BP_LOAD_FILE_PARAM* */

    /* === ui-thread-writes T3: Memory Heatmap (okno Memory Heatmap) ===
     *
     * Countery g_mhmap inkrementuje emu vlákno v logging callbaccích
     * paměti / portů. Okno Memory Heatmap je dřív mazalo (Reset region
     * only) a sčítalo / odčítalo s importovanými daty (Add / Sub) přímo
     * z UI vlákna; nově to vykoná emu vlákno v drainu fronty. Reset všech
     * counterů používá existující DBGAPI_CMD_CDL_RESET, přepnutí režimu
     * zápis g_debugger.mhmap_mode + DBGAPI_CMD_DEBUGGER_STATE_RECOMPUTE.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_MHMAP_RESET_REGION,             /* Vynulovat countery jednoho regionu (mhmap_reset_region) - data_ptr: st_DBGAPI_MHMAP_RESET_REGION_PARAM* */
    DBGAPI_CMD_MHMAP_MERGE,                    /* Přičíst / odečíst mapu k živým counterům (mhmap_merge) - data_ptr: st_DBGAPI_MHMAP_MERGE_PARAM* */

    /* === ui-thread-writes T4: Memory Map (banking a DMD) ===
     *
     * g_memory.map (banking flagy) a g_gdg.regDMD (MZ-800) čte emu vlákno
     * při každém přístupu do paměti a mění je samo (OUT / IN E0-E6,
     * OUT CEh). Okno Memory Map je dřív přepisovalo přímo z UI vlákna
     * a z UI volalo memory_reconnect_ram() (přepojení memram_read/write
     * a na MZ-800 přepočet RAM fast-path tabulky CPU) i vynucený refresh
     * framebufferu. Nově to vše vykoná emu vlákno v drainu fronty, tedy
     * mezi instrukcemi. Přidáno na KONEC enumu kvůli stabilitě číselných
     * hodnot. */
    DBGAPI_CMD_MEMMAP_SET,                     /* Upravit banking bity (clear/set maska) a volitelně nastavit DMD (jako OUT CEh) - data_ptr: st_DBGAPI_MEMMAP_SET_PARAM* */

    /* === ui-thread-writes T5a: Event Viewer (režim záznamu a import) ===
     *
     * Ring g_eventlog plní emu vlákno v eventlog_record() a příznak
     * g_eventlog_active čte v gate každého zápisu. Okno Events dřív z UI
     * vlákna přepisovalo g_eventlog_config.mode + volalo
     * eventlog_recompute_active() a hlavně eventlog_import_from_file()
     * (eventlog_set_capacity = free + calloc ringu, fread přímo do ringu
     * souběžně s eventlog_record -> zápis do uvolněné paměti / promíchaná
     * data). Nově obojí vykoná emu vlákno v drainu fronty, tedy mezi
     * instrukcemi. Kategorie používají existující EVENTLOG_SET_MASK.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_EVENTLOG_SET_MODE,              /* Nastavit režim záznamu + eventlog_recompute_active - data_ptr: st_DBGAPI_EVENTLOG_MODE_PARAM* */
    DBGAPI_CMD_EVENTLOG_IMPORT_FILE,           /* Nahradit ring obsahem souboru (eventlog_import_from_file) - data_ptr: st_DBGAPI_EVENTLOG_IMPORT_PARAM* */

    /* === ui-thread-writes T6a: Freeze Bytes (Memory Browser) ===
     *
     * Tabulku zafrozených bajtů (freeze.c) čte emu vlákno jednou za snímek
     * ve freeze_apply_all() a podle ní zapisuje do paměti. Kontextové menu
     * Memory Browseru dřív volalo freeze_add() / freeze_remove() přímo
     * z UI vlákna - zápis polí slotu a příznaku in_use bez jakékoli
     * synchronizace, takže apply mohl vidět napůl vyplněný (recyklovaný)
     * slot a zapsat hodnotu na starou adresu. Nově tabulku mění jen emu
     * vlákno v drainu fronty. Přidáno na KONEC enumu kvůli stabilitě
     * číselných hodnot. */
    DBGAPI_CMD_FREEZE_ADD,                     /* Zafrozit / aktualizovat bajt (freeze_add) - data_ptr: st_DBGAPI_FREEZE_PARAM* */
    DBGAPI_CMD_FREEZE_REMOVE,                  /* Uvolnit zafrozený bajt (freeze_remove) - data_ptr: st_DBGAPI_FREEZE_PARAM* (value se ignoruje) */

    /* === ui-thread-writes T6b: reset počítadla zásahů BP (editační panel BP) ===
     *
     * bpt->hits inkrementuje emu vlákno při každém zásahu BP
     * (breakpoints.c, krok 4 vyhodnocení) a hned ho porovnává s hit_count
     * ("spustit až na N. zásah"). Tlačítko Reset v editačním panelu dřív
     * volalo breakpoints_reset_hits() přímo z UI vlákna - souběžný hits++
     * mohl reset ztratit (read-modify-write hits i g_breakpoints.version
     * na dvou vláknech). Nově reset vykoná emu vlákno v drainu fronty.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_BP_RESET_HITS,                  /* Vynulovat počítadlo zásahů BP (breakpoints_reset_hits) - data_ptr: const int* (ID BP) */

    /* === ui-thread-writes T6c: Callstack (panel Callstack debuggeru) ===
     *
     * Shadow stack (g_shadow, g_depth) a statistiky mění emu vlákno
     * v Z80 CALL/RET hoocích a v IRQ/RETI fan-outu. Panel Callstack dřív
     * volal callstack_set_active() a callstack_reset() přímo z UI vlákna:
     * reset nuluje g_depth souběžně s push/pop (pop po souběžném nulování
     * může g_depth snížit pod nulu a další push pak píše mimo pole),
     * set_active přepisuje Z80 call/ret callbacky běžícího CPU. Nově obojí
     * vykoná emu vlákno v drainu fronty. Přidáno na KONEC enumu kvůli
     * stabilitě číselných hodnot. */
    DBGAPI_CMD_CALLSTACK_SET_ACTIVE,           /* Zapnout / vypnout callstack (callstack_set_active) - data_ptr: st_DBGAPI_CALLSTACK_SET_ACTIVE_PARAM* */
    DBGAPI_CMD_CALLSTACK_RESET,                /* Vyprázdnit shadow stack + statistiky (callstack_reset) - bez paramu */

    /* === ui-thread-writes T6d: vynucený refresh obrazovky (Ctrl+R, menu) ===
     *
     * mzarch_forced_full_screen_refresh() přegeneruje celý framebuffer
     * z VRAM a dokončí snímek (framebuffer_screen_done = výměna
     * g_framebuffer.pixels / pixels_id). Framebuffer jinak plní a snímky
     * dokončuje emu vlákno. Ctrl+R v okně debuggeru a položka menu
     * "Forced Full Screen Refresh" to dřív volaly přímo z UI vlákna bez
     * kontroly pauzy - za běhu souběžně s vykreslováním řádků a výměnou
     * bufferů na emu vlákně, v pauze souběžně s příkazy MCP, které refresh
     * také volají (snapshot load, zápis do VRAM). Nově refresh vykoná emu
     * vlákno v drainu fronty (paused smyčka frontu obsluhuje, takže
     * v pauze proběhne hned). Přidáno na KONEC enumu kvůli stabilitě
     * číselných hodnot. */
    DBGAPI_CMD_SCREEN_REFRESH,                 /* Vynucený plný refresh obrazovky (mzarch_forced_full_screen_refresh) - bez paramu */

    /* === ui-thread-writes T1b: reset aktivity jednoho portu (okno I/O Ports) ===
     *
     * Kontextové menu portu "Reset activity counter" dřív volalo
     * io_activity_reset_port() / io_activity_reset_port_8bit() přímo z UI
     * vlákna - memset slotů g_io_activity souběžně s io_activity_record_hit()
     * a io_activity_advance_frame() na emu vlákně (roztržené čítače). Nově
     * reset vykoná emu vlákno v drainu fronty, stejně jako
     * DBGAPI_CMD_IO_ACTIVITY_RESET. Přidáno na KONEC enumu kvůli stabilitě
     * číselných hodnot. */
    DBGAPI_CMD_IO_ACTIVITY_RESET_PORT,         /* Vynulovat čítače aktivity jednoho portu (io_activity_reset_port / _8bit) - data_ptr: st_DBGAPI_IO_ACTIVITY_RESET_PORT_PARAM* */

    /* === ui-thread-writes T5c: triggery okna Events (Pause / Auto-mark on match) ===
     *
     * Filtr triggeru vyhodnocuje callback v eventlog_record() na emu vlákně.
     * Okno Events dřív z UI vlákna uvolňovalo filtr a parsovalo nový
     * (use-after-free, pokud callback zrovna vyhodnocoval), přepínalo gate
     * a ImGui editovalo jméno markeru v bufferu, který callback četl. Nově
     * stav triggerů vlastní eventlog_trigger.c: UI naparsuje nový filtr do
     * nového objektu a předá ho příkazem, emu vlákno vymění filtr, jméno
     * a gate (eventlog_trigger_set) a vrátí starý filtr, který UI uvolní po
     * návratu synchronního submitu. Přidáno na KONEC enumu kvůli stabilitě
     * číselných hodnot. */
    DBGAPI_CMD_EVENTLOG_TRIGGER_SET,           /* Nastavit / vypnout trigger (eventlog_trigger_set) - data_ptr: st_DBGAPI_EVENTLOG_TRIGGER_PARAM* */
    DBGAPI_CMD_EVENTLOG_TRIGGER_CLEAR_MATCHES, /* Vymazat počítadla shod triggeru (eventlog_trigger_clear_matches) - data_ptr: const uint32_t* (en_EVENTLOG_TRIGGER_KIND) */

    /* Reset + zavedení MZF stejně jako CLI --run-mzf
     * (mzarch_main_reset_and_run_mzf). Na rozdíl od MEDIA_LOAD_MZF jde
     * o start programu v definovaném stavu, ne o load do běžícího stroje.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_MEDIA_RUN_MZF,        /* Reset + bootstrap --run-mzf - data_ptr: st_DBGAPI_MEDIA_PARAM* (filepath povinný) */

    /* === mcp-inbox-fixes: sekvence vstupu odměřená snímky emulace ===
     *
     * Klávesové a joystickové nástroje MCP (input_send_key, input_send_keys,
     * input_send_keys_with_delays, input_send_joystick) dřív mezi stiskem
     * a uvolněním čekaly v MCP vlákně na čítač VYKRESLENÝCH snímků. Ten při
     * MAX SPEED roste nejvýš jednou za 20 ms reálného času a na statické
     * obrazovce vůbec, takže "frames" neodpovídaly snímkům emulace. Nově
     * dostane celou sekvenci emu vlákno (hid_script.c) a stisky/uvolnění
     * provádí samo na hranicích snímků. Přidáno na KONEC enumu kvůli
     * stabilitě číselných hodnot. */
    DBGAPI_CMD_HID_SCRIPT_START,     /* Spustit sekvenci vstupu - data_ptr: st_DBGAPI_HID_SCRIPT* (vlastník = volající, viz kontrakt struktury) */
    DBGAPI_CMD_HID_SCRIPT_CANCEL,    /* Zrušit běžící sekvenci (uvolní drženou klávesu/joystick) - data_ptr: st_DBGAPI_HID_SCRIPT* (zruší jen tuto sekvenci) */

    /* === screenshot-series: série PNG každého (změněného) emulovaného snímku ===
     *
     * Jeden příkaz s operací (vzor DBGAPI_CMD_VIDEOREC): start, stop a stav
     * série (screenshot_series.h). Start a stop jsou thread-safe i bez fronty,
     * průchod emu vláknem drží MCP ve stejném modelu jako ostatní příkazy
     * a dispatch test build je přes stub. Přidáno na KONEC enumu kvůli
     * stabilitě číselných hodnot. */
    DBGAPI_CMD_SCREENSHOT_SERIES,    /* Série screenshotů (start/stop/stav) - data_ptr: st_DBGAPI_SCREENSHOT_SERIES_PARAM* */

    /* pc-stats - profiler podle PC (profiler_pc.h)
     *
     * Jeden příkaz s operací (vzor DBGAPI_CMD_SCREENSHOT_SERIES): start,
     * stop, reset, výběr řádků a export do CSV. Data zapisuje emu vlákno,
     * proto čtení i export jdou přes frontu. Přidáno na KONEC enumu kvůli
     * stabilitě číselných hodnot. */
    DBGAPI_CMD_PROFILER_PC,          /* Profiler podle PC - data_ptr: st_DBGAPI_PROFILER_PC_PARAM* */

    /* audio-capture - zachycení zvuku do složky (audio_capture.h)
     *
     * Jeden příkaz s operací (vzor DBGAPI_CMD_SCREENSHOT_SERIES): start, stop
     * a stav. Stav zachycení patří emu vláknu, proto vše přes frontu.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_AUDIO_CAPTURE,        /* Zachycení zvuku (start/stop/stav) - data_ptr: st_DBGAPI_AUDIO_CAPTURE_PARAM* */

    /* mcp-trace-read - stránkované čtení proudu záznamů
     * (devdoc/trace/stream-read.md)
     *
     * TRACE_SNAPSHOT pořídí v emu vlákně snímek segmentu trace kanálu
     * (metadata + kopie záznamů z RAM bufferu); chunky na disku čte až
     * dispatch vlákno. TRACE_RESOLVE dávkově najde nejbližší symboly adres
     * a jména značek marklog (databáze symbolů i registr značek se čtou jen
     * v emu vlákně).
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_TRACE_SNAPSHOT,       /* Snímek segmentu trace kanálu - data_ptr: st_DBGAPI_TRACE_SNAPSHOT_PARAM* */
    DBGAPI_CMD_TRACE_RESOLVE,        /* Symboly adres a jména značek pro řádky trace - data_ptr: st_DBGAPI_TRACE_RESOLVE_PARAM* */

    /* ramlog (M2 debug-gaps) - záznam zápisů do paměti */
    DBGAPI_CMD_RAMLOG,               /* Start/stop/clear/stav a dotazy kdo zapsal - data_ptr: st_DBGAPI_RAMLOG_PARAM* */

    /* memsearch (M3 debug-gaps) - postupné hledání proměnných
     *
     * MEMSEARCH_SAMPLE zkopíruje všechny spany prostoru hledání v jednom
     * okamžiku (drain fronty = hranice snímku nebo pauza), filtr pak běží
     * na vlákně žadatele (memsearch/memsearch.h). FREEZE_LIST zkopíruje
     * tabulku zafrozených bajtů, kterou mění jen emu vlákno (MCP
     * freeze_list). Přidáno na KONEC enumu kvůli stabilitě číselných
     * hodnot. */
    DBGAPI_CMD_MEMSEARCH_SAMPLE,     /* Vzorek prostoru hledání - data_ptr: st_DBGAPI_MEMSEARCH_SAMPLE_PARAM* */
    DBGAPI_CMD_FREEZE_LIST,          /* Kopie tabulky Freeze Bytes - data_ptr: st_DBGAPI_FREEZE_LIST_PARAM* */

    /* run-control (M5 debug-gaps) - deadline běhu v emulovaném čase a hash
     * obrazu/VRAM bez přenosu dat (run_control/run_control.h). Přidáno na
     * KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_RUN_DEADLINE,         /* Nastavit / zrušit deadline běhu - data_ptr: st_DBGAPI_RUN_DEADLINE_PARAM* */
    DBGAPI_CMD_FRAME_HASH,           /* SHA-256 obrazu (INDEX8 + paleta) a VRAM, pozice paprsku - data_ptr: st_DBGAPI_FRAME_HASH_PARAM* */

    /* ui-thread-rest (M7 debug-gaps) - Test Eval editačního panelu BP
     *
     * Panel dřív vyhodnocoval výraz v UI vlákně (registry, paměť a porty
     * souběžně s emu vláknem, `[addr]!` spouštělo MEM_R BP z UI vlákna).
     * Nově výraz vyhodnotí emu vlákno v drainu fronty s kontextem
     * breakpoints_fill_global_ctx() a příznakem no_side_effects (znak `!`
     * se ignoruje). Přidáno na KONEC enumu kvůli stabilitě číselných
     * hodnot. */
    DBGAPI_CMD_BP_TEST_EVAL,         /* Test Eval výrazu BP bez vedlejších efektů - data_ptr: st_DBGAPI_BP_TEST_EVAL_PARAM* */

    /* observe-cas (M10 debug-gaps) - registry, příznaky, čas a okna
     * paměti z jednoho průchodu fronty (MCP state_observe). Přidáno na
     * KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_STATE_OBSERVE,        /* Konzistentní čtení stavu - data_ptr: st_DBGAPI_STATE_OBSERVE_PARAM* */

    /* coverage (M11 debug-gaps) - pokrytí kódu: start/stop přepínají
     * callbacky CPU a masku háčků po instrukci, proto jen v emu vlákně.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_COVERAGE,             /* Start/stop/reset/značka/stav/snímek pokrytí - data_ptr: st_DBGAPI_COVERAGE_PARAM* */

    /* bp-log-mcp (M15 debug-gaps) - ring výstupu akcí BP `log` / `stop`
     * (trace/bplog.h). Zapisuje ho jen emu vlákno, proto vyčištění také.
     * Přidáno na KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_BPLOG,                /* Vyčištění a stav ringu bplog - data_ptr: st_DBGAPI_BPLOG_PARAM* */

    /* replay-goto (M17 debug-gaps) - běh do času v taktech GDG se zastavením
     * v emu vlákně (run_control_stop_at_arm()). Přidáno na KONEC enumu
     * kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_RUN_UNTIL_TICKS,      /* Běh do času - data_ptr: st_DBGAPI_RUN_UNTIL_TICKS_PARAM*, result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */

    /* machine-hash (M19 debug-gaps) - obsahový otisk stroje po částech
     * (machine_hash.h), čte stav bez zámku, proto v emu vlákně. Přidáno na
     * KONEC enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_MACHINE_HASH,         /* Otisk stroje po částech - data_ptr: st_DBGAPI_MACHINE_HASH_PARAM* */

    /* dev-api (D1 mz700-devices) - výpis zařízení devbus (registr je po
     * startu neměnný, dynamický stav čte emu vlákno). Na KONCI enumu. */
    DBGAPI_CMD_DEVBUS_LIST,          /* Zařízení devbus a jejich stav - data_ptr: st_DBGAPI_DEVBUS_LIST_PARAM* */

    /* kp80 (D4 mz700-devices) - kopie posledního snímku sekundárního video
     * výstupu zařízení devbus (druhý monitor) pro MCP device_screenshot.
     * Čte emu vlákno přes devbus_vout_read_last(). Na KONCI enumu. */
    DBGAPI_CMD_DEVBUS_VOUT_READ,     /* Snímek výstupu zařízení - data_ptr: st_DBGAPI_DEVBUS_VOUT_READ_PARAM* */

    /* bus-model (D6 mz700-devices) - snímek Bus Map (vlastníci adres,
     * příznaky, aktivita; bus_map.h) a čtení adresy bez vedlejších efektů
     * s rezolucí sběrnice. Čte emu vlákno. Na KONCI enumu. */
    DBGAPI_CMD_BUS_MAP,              /* Snímek Bus Map - data_ptr: st_DBGAPI_BUS_MAP_PARAM* */
    DBGAPI_CMD_BUS_PEEK,             /* Peek portu / MMIO adresy s maskou buzených bitů - data_ptr: st_DBGAPI_BUS_PEEK_PARAM* */

    /* Uložení pásky, export bloku, nová páska (Virtual CMT).
     * Na KONCI enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_CMT_SAVE,             /* Uložit pásku (cmttmz_save) - data_ptr: st_DBGAPI_CMT_SAVE_PARAM* */
    DBGAPI_CMD_CMT_EXPORT_BLOCK,     /* Export bloku pásky (cmttmz_export_block) - data_ptr: st_DBGAPI_CMT_EXPORT_BLOCK_PARAM* */
    DBGAPI_CMD_CMT_NEW_TAPE,         /* Nová prázdná páska (cmt_new_tape) - data_ptr: st_DBGAPI_CMT_NEW_TAPE_PARAM* */

    /* Úpravy pásky (mazání, přesun, import) a export celé
     * pásky do WAV. Na KONCI enumu kvůli stabilitě číselných hodnot. */
    DBGAPI_CMD_CMT_TAPE_DELETE_BLOCKS, /* Smazání bloků (cmt_tape_remove_blocks) - data_ptr: st_DBGAPI_CMT_TAPE_DELETE_BLOCKS_PARAM* */
    DBGAPI_CMD_CMT_TAPE_MOVE_BLOCK,    /* Přesun bloku (cmt_tape_move_block) - data_ptr: st_DBGAPI_CMT_TAPE_MOVE_BLOCK_PARAM* */
    DBGAPI_CMD_CMT_TAPE_IMPORT,        /* Import souboru jako bloků (cmt_tape_import_file) - data_ptr: st_DBGAPI_CMT_TAPE_IMPORT_PARAM* */
    DBGAPI_CMD_CMT_EXPORT_TAPE,        /* Export celé pásky do WAV (cmttmz_export_tape_wav) - data_ptr: st_DBGAPI_CMT_EXPORT_TAPE_PARAM* */

    /* Analýza surového bloku, informace o pásce, kontrola
     * pásky, převod profilu. Čtení a změna jsou samostatné příkazy (třída
     * záznamu vstupů ALLOW / FORBIDDEN). Na KONCI enumu. */
    DBGAPI_CMD_CMT_TAPE_ANALYZE,       /* Analýza surového bloku bez změny pásky - data_ptr: st_DBGAPI_CMT_TAPE_ANALYZE_PARAM* */
    DBGAPI_CMD_CMT_TAPE_ANALYZE_APPLY, /* Analýza a uplatnění Add / Replace (cmt_tape_analysis_apply) - data_ptr: st_DBGAPI_CMT_TAPE_ANALYZE_PARAM* */
    DBGAPI_CMD_CMT_TAPE_INFO_GET,      /* Informace o pásce (cmttmz_tape_info_get) - data_ptr: st_DBGAPI_CMT_TAPE_INFO_PARAM* */
    DBGAPI_CMD_CMT_TAPE_INFO_SET,      /* Čtení, sloučení a zápis informací o pásce (cmt_tape_info_set) - data_ptr: st_DBGAPI_CMT_TAPE_INFO_PARAM* */
    DBGAPI_CMD_CMT_TAPE_CHECK,         /* Kontrola pásky (cmttmz_tape_check) - data_ptr: st_DBGAPI_CMT_TAPE_CHECK_PARAM* */
    DBGAPI_CMD_CMT_TAPE_CONVERT_BLOCK, /* Převod bloku 0x46 na profil (cmt_tape_convert_block) - data_ptr: st_DBGAPI_CMT_TAPE_CONVERT_BLOCK_PARAM* */

    /* Kazeta: Load directly a krok po přehratelných blocích jako okno Virtual
     * CMT (tytéž funkce jádra). Na KONCI enumu kvůli stabilitě čísel. */
    DBGAPI_CMD_CMT_LOAD_DIRECTLY,      /* Výběr bloku a režim Direct najednou (cmt_load_directly_apply) - data_ptr: st_DBGAPI_CMT_LOAD_DIRECTLY_PARAM* */
    DBGAPI_CMD_CMT_TAPE_STEP,          /* Krok na další / předchozí / první přehratelný blok (cmt_tape_step_block, cmt_tape_seek_block) - data_ptr: st_DBGAPI_CMT_TAPE_STEP_PARAM* */

    /* Uložení INI za běhu, první fáze (dbgapi_ui_cfg_save_runtime()): sběr
     * hodnot modulů konfigurace jádra na vlákně emulátoru
     * (cfgmain_runtime_collect_core()). Stav stroje nemění. Bez dat. */
    DBGAPI_CMD_CFG_COLLECT_CORE,       /* Sběr konfigurace jádra pro uložení INI za běhu - data_ptr: NULL */

    /* Krokování zpět (timetravel.h) */
    DBGAPI_CMD_STEP_BACK,              /* Krok zpět o N kroků, zpětný Step Over / Step Out / Run to Cursor, Reverse Continue, last_write (mode) - data_ptr: st_DBGAPI_STEP_BACK_PARAM*, result_ptr: st_DBGAPI_RUN_START_RESULT* nebo NULL */
    DBGAPI_CMD_HISTORY_INFO,           /* Stav osy pro krok zpět - data_ptr: st_DBGAPI_HISTORY_INFO_PARAM* */
    DBGAPI_CMD_HISTORY_CONFIG,         /* Režim historie: zapnutí z MCP, rozpočet, interval, převzetí řízení v minulosti - data_ptr: st_DBGAPI_HISTORY_CONFIG_PARAM* */
    DBGAPI_CMD_HISTORY_BOOKMARK,       /* Záložky poloh na ose (timetravel_bookmark_*): nastavení, smazání, výpis, čtení - data_ptr: st_DBGAPI_HISTORY_BOOKMARK_PARAM* */

    /* Dávkový zápis do regionů jedním vyřízením (okno PCG Editor: tři roviny
     * znaku atomicky vůči programu), volitelně s vynuceným překreslením obrazu. */
    DBGAPI_CMD_REGIONS_WRITE_MULTI,    /* Dávka položek region + offset + data, vše nebo nic - data_ptr: st_DBGAPI_REGIONS_WRITE_MULTI_PARAM* */

    /* Karta Unicard: fronta vzdálených kláves (příkaz RKEY 9Ch), kterou na
     * kartě plní její shell (KEY); vnější vstup, záznam vstupů ho ukládá. */
    DBGAPI_CMD_UNICARD_RKEY,           /* Vyprázdnit frontu a / nebo vložit kódy (unicard_rkey_shell()) - data_ptr: st_DBGAPI_UNICARD_RKEY_PARAM* */
    DBGAPI_CMD_UNICARD_RKEY_STATUS,    /* Jen stav fronty, bez změny (čtení; clear a codes se nepoužijí) - data_ptr: st_DBGAPI_UNICARD_RKEY_PARAM* */

    /* Quick Disk (knihovna qd): výpis souborů na disku v hlavní mechanice
     * a uložení kopie obrazu do souboru MZQ nebo QDF. Stav emulovaného
     * stroje ani vložený obraz nemění. */
    DBGAPI_CMD_QD_DIR,                 /* Výpis souborů obrazu mechaniky (qd_dir_open()) - data_ptr: st_DBGAPI_QD_DIR_PARAM* */
    DBGAPI_CMD_QD_SAVE_AS,             /* Kopie obrazu do nového souboru (qdisk_save_image_as()) - data_ptr: st_DBGAPI_QD_SAVE_AS_PARAM* */
    DBGAPI_CMD_QD_NEW_IMAGE,           /* Nový soubor obrazu MZQ nebo QDF (qdisk_create_image_kind_ex()) - data_ptr: st_DBGAPI_QD_NEW_IMAGE_PARAM* */

    /* Zarážka: počet příkazů, sama není příkaz. Nové příkazy patří PŘED
     * ni. Každý příkaz musí mít řádek v tabulce vlastností
     * (dbgapi_cmd_props.c: druh pro revizi stavu, třída záznamu vstupů);
     * test tests/debugger/test_replay_dbg_classify.c prochází celý rozsah
     * 0..DBGAPI_CMD_COUNT-1 a nezařazený příkaz neprojde. */
    DBGAPI_CMD_COUNT

} en_DBGAPI_CMD;

/* ============================================================================
 * BLOCKING FLAG
 *
 * Pokud je nastaven v horním bitu příkazu, emulátor po zpracování tohoto
 * příkazu nepřechází zpět do normálního režimu, ale okamžitě kontroluje
 * frontu na další příkaz. Umožňuje transakční dávky:
 *
 *   CMD_GET_REG | BLOCKING  →  CMD_GET_REG | BLOCKING  →  CMD_GET_REG
 *
 * Poslední příkaz v dávce nemá BLOCKING flag — emulátor se vrátí do normálu.
 * ============================================================================ */

#define DBGAPI_CMDFLAG_BLOCKING ((int) (1u << 31))

/* Maska pro extrakci příkazu bez flagů */
#define DBGAPI_CMD_MASK 0x0000FFFF

/* ============================================================================
 * STAVY ZPRACOVÁNÍ PŘÍKAZU
 * ============================================================================ */

typedef enum en_DBGAPI_CMDSTATE
{
    DBGAPI_CMDSTATE_NONE = 0,  /* Slot je volný */
    DBGAPI_CMDSTATE_PENDING,   /* Příkaz čeká na zpracování emulátorem */
    DBGAPI_CMDSTATE_PROCESSED, /* Příkaz byl zpracován — odpověď je připravena */
    DBGAPI_CMDSTATE_CANCELLED, /* Odesílatel příkaz po timeoutu zrušil dřív, než ho
                                  emu vyzvedlo; emu ho při vyzvednutí přeskočí
                                  a NEprovede (viz dbgapi_emu_dequeue) */
} en_DBGAPI_CMDSTATE;

/* ============================================================================
 * VÝSLEDEK SYNCHRONNÍHO SUBMITU
 *
 * Podrobný výsledek dbgapi_ui_submit_cmd_sync_ex(). Rozlišuje, zda se
 * příkaz provedl, aby klient (např. MCP) mohl bezpečně rozhodnout
 * o opakování: stavy TIMEOUT, QUEUE_FULL a ENDING zaručují, že emu příkaz
 * NEprovedlo (a už neprovede).
 * ============================================================================ */

typedef enum en_DBGAPI_SUBMIT_STATUS
{
    DBGAPI_SUBMIT_OK = 0,       /* Emu příkaz provedlo, handler vrátil úspěch */
    DBGAPI_SUBMIT_FAILED,       /* Emu příkaz provedlo, handler vrátil neúspěch
                                   (např. neexistující ID, neplatná data) */
    DBGAPI_SUBMIT_TIMEOUT,      /* Emu příkaz do timeoutu nevyzvedlo; příkaz byl
                                   zrušen a NEprovede se */
    DBGAPI_SUBMIT_QUEUE_FULL,   /* Fronta plná, příkaz nebyl zařazen */
    DBGAPI_SUBMIT_ENDING,       /* Emulátor se ukončuje, příkaz nebyl zařazen */
} en_DBGAPI_SUBMIT_STATUS;

/* ============================================================================
 * STAV ODPOVĚDI — ochranný příznak
 *
 * Emulátor nastaví ENDING, když se chystá ukončit.
 * UI vlákno pak ví, že nemá smysl posílat další příkazy.
 * ============================================================================ */

typedef enum en_DBGAPI_CMDREPLY_STATE
{
    DBGAPI_CMDREPLY_STATE_NONE = 0,
    DBGAPI_CMDREPLY_STATE_ENDING, /* Emulátor se ukončuje - nekomunikovat */
} en_DBGAPI_CMDREPLY_STATE;

/* ============================================================================
 * ZDROJ PŘÍKAZU (CMD_ORIGIN) - audit + cooperative UX
 *
 * Identifikace odesílatele konkrétního CMDRQ. Pro budoucí cooperative UX
 * vrstvu mezi GUI uživatelem a MCP klientem (= AI agent / external tool),
 * která musí rozlišit kdo akci inicioval (zobrazit notifikaci, logovat
 * do action logu, podléhá policy ohledně auto-pause atd.).
 *
 * Pro pouhý dbgapi refactor v V-1.3 stačí přidat field a propagovat ho
 * frontou; samotná akce (= broadcast MSG_MCP_ACTION) se dnes triggeruje
 * jen pro origin = MCP. Ostatní origin jsou dnes equivalentní (= bez
 * vedlejšího efektu), ale GUI panel "Activity Log" v budoucnosti smí
 * je rozlišit.
 *
 * Hodnoty:
 *   USER     - GUI user interakce (klik, hotkey, menu) - default backward compat
 *   MCP      - MCP klient přes wrapper (= AI agent / external tool)
 *   TEST     - Test framework (ctest, integration tests)
 *   INTERNAL - Emu sám (= reset z fatal error, auto-init, post-load fixup)
 * ============================================================================ */

typedef enum en_DBGAPI_CMD_ORIGIN
{
    DBGAPI_CMD_ORIGIN_USER = 0,     /* Default - GUI user akce (klik, hotkey, menu) */
    DBGAPI_CMD_ORIGIN_MCP = 1,      /* MCP klient přes wrapper (= AI agent, external tool) */
    DBGAPI_CMD_ORIGIN_TEST = 2,     /* Test framework (ctest, integration tests) */
    DBGAPI_CMD_ORIGIN_INTERNAL = 3, /* Emu sám (reset z fatal error, auto-init, post-load fixup) */
} en_DBGAPI_CMD_ORIGIN;

/* ============================================================================
 * SLOT CMDRQ — jeden příkaz ve frontě
 *
 * Každý slot má vlastní mutex a condition variable pro synchronizaci
 * mezi UI vláknem (čekající na odpověď) a emulačním vláknem (zpracovávající
 * příkaz).
 *
 * Životní cyklus:
 * 1. UI zamkne queue_mutex i slot->mutex, nastaví cmd/data_ptr/result_ptr,
 *    cmd_state=PENDING, dequeued=false
 * 2. UI čeká na slot->cond ve smyčce, dokud cmd_state != PROCESSED
 * 3. EMU slot vyzvedne (dequeued=true pod queue_mutex), zpracuje příkaz,
 *    zapíše result_ptr/success, cmd_state=PROCESSED
 * 4. EMU signalizuje slot->cond → UI se probudí
 * 5. UI přečte výsledek, nastaví cmd_state=NONE → slot volný
 *
 * Timeout (UI): pod queue_mutex + slot->mutex rozhodne podle `dequeued`:
 *  - dequeued == false → cmd_state=CANCELLED, EMU slot přeskočí a příkaz
 *    NEprovede; data klienta už nikdo nečte,
 *  - dequeued == true  → EMU příkaz právě zpracovává; UI čeká bez limitu
 *    na PROCESSED (slot se nikdy neopouští rozpracovaný, jinak by EMU
 *    pracovalo s daty klienta po jejich zániku). Varianta
 *    dbgapi_ui_submit_cmd_sync_watched() po dalším limitu jen ohlásí
 *    zaseknutí callbackem (MCP pak odpoví z jiného vlákna), čekání na
 *    slot ale pokračuje stejně.
 *
 * Výběr mimo pořadí (dbgapi_emu_dequeue_matching(), drain na hranici akce
 * BP): EMU vyzvedne slot uprostřed fronty (dequeued=true, done_early=true),
 * head se neposune. Slot se vykoná a dokončí jako obvykle; až k němu head
 * dojde, dbgapi_emu_dequeue() ho jen přeskočí a done_early vynuluje. Slot
 * mezi head a tail nemůže znovu obsadit enqueue (tail ho nepředběhne).
 *
 * Invarianty:
 *  - `dequeued` a `done_early` se čtou i zapisují jen pod queue_mutex.
 *  - Přechod PENDING → CANCELLED nastává jen pod queue_mutex i slot->mutex
 *    a jen pokud dequeued == false.
 *  - done_early == true jen u slotu mezi head a tail, který už EMU vyzvedlo.
 *  - data_ptr/result_ptr vlastní odesílatel; platné jsou od zařazení do
 *    návratu submitu.
 * ============================================================================ */

/**
 * @brief Podmínka revize stavu stroje u příkazu (st_DBGAPI_SUBMIT_OPTS).
 */
typedef enum en_DBGAPI_REV_COND
{
    DBGAPI_REV_COND_NONE = 0,     /**< Bez podmínky. */
    DBGAPI_REV_COND_EXPECT_EQUAL, /**< Provést jen v pauze a při revizi rovné rev_value (MCP `expected_state_rev`). */
    DBGAPI_REV_COND_SKIP_IF_EQUAL /**< V pauze při revizi rovné rev_value příkaz přeskočit (MCP `if_state_rev_differs`). */
} en_DBGAPI_REV_COND;

/**
 * @brief Volby a doplňkové výstupy jednoho příkazu fronty (revize stavu).
 *
 * Volající (MCP) ji předá přes dbgapi_ui_submit_cmd_sync_opts(); emu vlákno
 * vyhodnotí podmínku před bránou záznamu vstupů a před obsluhou příkazu
 * a výstupy vyplní na konci dbgapi_emu_dispatch(), takže pocházejí z téhož
 * okamžiku jako výsledek příkazu.
 *
 * Vlastnictví: patří volajícímu (typicky na jeho zásobníku), platí do
 * návratu submitu jako data_ptr. GUI a ostatní volající předávají NULL.
 *
 * @invariant rev_failed a rev_skipped nejsou současně true.
 */
typedef struct st_DBGAPI_SUBMIT_OPTS
{
    uint8_t rev_cond;         /**< IN: en_DBGAPI_REV_COND. */
    uint64_t rev_value;       /**< IN: revize pro podmínku. */
    bool rev_failed;          /**< OUT: EXPECT_EQUAL nesplněna (emulace běží nebo jiná revize); příkaz se neprovedl, success false. */
    bool rev_skipped;         /**< OUT: SKIP_IF_EQUAL splněna; příkaz se neprovedl, success true. */
    uint64_t state_rev_after; /**< OUT: revize po příkazu (g_state_rev). */
    uint64_t run_seq_after;   /**< OUT: číslo běhu po příkazu (run_log_current()). */
    bool running_after;       /**< OUT: emulace po příkazu běží (stejný okamžik jako state_rev_after a run_seq_after). */
} st_DBGAPI_SUBMIT_OPTS;

typedef struct st_DBGAPI_CMDRQ
{
    en_DBGAPI_CMDSTATE cmd_state;     /* Stav zpracování příkazu */
    en_DBGAPI_CMD cmd;                /* Příkaz + případný BLOCKING flag v horním bitu */
    en_DBGAPI_CMD_ORIGIN cmd_origin;  /* Zdroj příkazu (USER/MCP/TEST/INTERNAL) - audit + cooperative UX */
    void *data_ptr;                   /* Vstupní data od klienta (vlastní klient) */
    void *result_ptr;                 /* Buffer pro odpověď (vlastní klient) */
    bool success;                     /* Výsledek: true = úspěch, false = chyba */
    bool dequeued;                    /* EMU slot vyzvedlo (chráněno queue_mutex) */
    bool done_early;                  /* EMU slot vyzvedlo mimo pořadí, head ho přeskočí (chráněno queue_mutex) */
    st_DBGAPI_SUBMIT_OPTS *opts;      /* Volby a výstupy revize stavu (vlastní klient) nebo NULL */
    app_mutex_t *mutex;               /* Per-slot mutex */
    app_cond_t *cond;                 /* Per-slot condition variable */
} st_DBGAPI_CMDRQ;

/* ============================================================================
 * FRONTA CMDRQ — kruhový buffer
 *
 * Implementace: ring buffer s pevnou velikostí.
 * Přístup k head/tail je chráněn queue_mutex.
 * Čekající emulátor (v pause) se probudí přes queue_cond.
 *
 * head = pozice dalšího příkazu ke zpracování (EMU čte)
 * tail = pozice pro vložení nového příkazu (UI zapisuje)
 * Fronta je prázdná pokud head == tail.
 * Fronta je plná pokud (tail + 1) % SIZE == head.
 * ============================================================================ */

#define DBGAPI_CMDRQ_QUEUE_SIZE 16

typedef struct st_DBGAPI_CMDRQ_QUEUE
{
    st_DBGAPI_CMDRQ cmdrq[DBGAPI_CMDRQ_QUEUE_SIZE]; /* Pole slotů */
    int head;                                       /* Index čtení (EMU) */
    int tail;                                       /* Index zápisu (UI) */
    app_mutex_t *queue_mutex;                       /* Mutex pro přístup k head/tail */
    app_cond_t *queue_cond;                         /* Signalizace: nový příkaz ve frontě */
    en_DBGAPI_CMDREPLY_STATE reply_state;           /* Ochranný příznak pro ukončení */
} st_DBGAPI_CMDRQ_QUEUE;

/* ============================================================================
 * PARAMETRICKÉ STRUKTURY PRO PŘÍKAZY
 *
 * Struktury, které klient alokuje a předává přes data_ptr/result_ptr.
 * Definovány zde, protože je potřebují obě strany (UI i EMU).
 * ============================================================================ */

/**
 * @brief Počet Z80 registrů v poli pro CMD_GET_ALL_REGS.
 *
 * Odpovídá počtu hodnot enum z80_reg_t (Z80_REG_AF..Z80_REG_IR).
 * Pořadí v poli je dle z80_reg_t (= 0=AF, 1=BC, 2=DE, 3=HL,
 * 4=AF', 5=BC', 6=DE', 7=HL', 8=IX, 9=IY, 10=SP, 11=PC, 12=WZ,
 * 13=IR). Caller musí alokovat uint16_t[DBGAPI_REG_COUNT].
 */
#define DBGAPI_REG_COUNT 14

/**
 * @brief Podmínka a hashe podmíněného zápisu paměti (observe-cas M10, V1).
 *
 * Volitelná příloha parametrů MEM_WRITE_CHECKED, MEM_WRITE_FORCE
 * (st_DBGAPI_MEM_PARAM) a REGIONS_WRITE. Emu vlákno v tomtéž příkazu
 * přečte přepisovaný rozsah bez vedlejších efektů, spočítá jeho SHA-256
 * a s `has_expected` zapíše jen při shodě s `expected`. Při neshodě nic
 * nezapíše, nastaví `precondition_failed` a příkaz skončí neúspěchem
 * (rq->success = false), takže ho záznam vstupů nezaznamená a Activity
 * ho ukáže jako odmítnutý.
 *
 * Hash je přesně přes bajty, které zápis přepíše (u REGIONS_WRITE po
 * ořezu na konec regionu), stejnou definicí jako `sha256` u čtení
 * (mem_read, region_read, okna state_observe). Kontrola regionu
 * (MEM_WRITE_CHECKED, zapisovatelnost u REGIONS_WRITE) má přednost:
 * zápis, který by neprošel kontrolou, skončí její chybou a podmínka se
 * nevyhodnotí.
 *
 * @invariant Výstupy platí jen po vyhodnocení podmínky (hashes_valid).
 * @note Strukturu vlastní odesílatel (synchronní submit); NULL = zápis
 *       bez podmínky a bez hashů (dosavadní chování).
 */
typedef struct st_DBGAPI_WRITE_COND
{
    uint8_t has_expected;        /**< (IN) 1 = zapsat jen při shodě hashe rozsahu s `expected`. */
    uint8_t want_hashes;         /**< (IN) 1 = vrátit `before` a `after` i bez podmínky. */
    uint8_t expected[ 32 ];      /**< (IN) Očekávaný SHA-256 přepisovaného rozsahu (binárně). */
    uint8_t precondition_failed; /**< (OUT) 1 = hash nesouhlasil, nic se nezapsalo. */
    uint8_t hashes_valid;        /**< (OUT) 1 = `before` platný, po provedeném zápisu i `after`. */
    uint8_t written;             /**< (OUT) 1 = zápis proběhl a `after` platí. */
    uint8_t before[ 32 ];        /**< (OUT) SHA-256 rozsahu před zápisem. */
    uint8_t after[ 32 ];         /**< (OUT) SHA-256 rozsahu po zápisu. */
} st_DBGAPI_WRITE_COND;

/**
 * @brief Parametr pro CMD_SET_REG.
 *
 * S `has_expected` je zápis podmíněný (observe-cas M10, V1): emu vlákno
 * porovná aktuální hodnotu registru s `expected` a při neshodě nic
 * nezapíše, nastaví `precondition_failed` a příkaz skončí neúspěchem.
 * `previous` je hodnota před zápisem (i bez podmínky).
 *
 * @note Odesílatel musí strukturu vynulovat (nebo inicializovat
 *       agregátem), jinak by `has_expected` nesl náhodnou hodnotu.
 */
typedef struct st_DBGAPI_REG_PARAM
{
    uint8_t reg_id;              /**< (IN) Identifikátor registru (z80_reg_t). */
    uint16_t value;              /**< (IN) Nová hodnota. */
    uint8_t has_expected;        /**< (IN) 1 = zapsat jen, když má registr hodnotu `expected`. */
    uint16_t expected;           /**< (IN) Očekávaná stará hodnota. */
    uint16_t previous;           /**< (OUT) Hodnota registru před zápisem. */
    uint8_t precondition_failed; /**< (OUT) 1 = registr měl jinou hodnotu, nic se nezapsalo. */
} st_DBGAPI_REG_PARAM;

/**
 * @brief Parametr pro CMD_MEM_READ / CMD_MEM_WRITE / CMD_MEM_WRITE_FORCE.
 *
 * `cond` platí jen pro MEM_WRITE_FORCE (podmíněný zápis, viz
 * st_DBGAPI_WRITE_COND); ostatní příkazy ho ignorují.
 *
 * Invariant: `len` <= 0x10000 (celý adresní prostor CPU). Adresa bajtu
 * `i` je `(uint16_t)(addr + i)`, takže blok přes konec prostoru
 * pokračuje od 0000h; MCP takový blok odmítá (`addr + len` <= 0x10000).
 *
 * @note Odesílatel musí strukturu vynulovat (nebo inicializovat
 *       agregátem), jinak by `cond` byl neplatný ukazatel.
 */
typedef struct st_DBGAPI_MEM_PARAM
{
    uint16_t addr; /**< Počáteční adresa */
    uint32_t len;  /**< Délka bloku v bajtech, 0..0x10000 (uint32_t, aby se vešel celý prostor 64 KiB) */
    uint8_t *buf;  /**< Buffer pro data (pro WRITE: vstupní data, pro READ: výstup) */
    st_DBGAPI_WRITE_COND *cond; /**< (IN/OUT) Podmínka zápisu (jen MEM_WRITE_FORCE), NULL = bez podmínky. */
} st_DBGAPI_MEM_PARAM;

/**
 * @brief Parametr pro CMD_BP_ADD / CMD_BP_REMOVE.
 *
 * Vstup: @c addr (ADD), @c id (REMOVE). Výstup CMD_BP_ADD: @c id přiděleného
 * breakpointu, @c enabled a @c conflict_id. Výstupní pole CMD_BP_REMOVE
 * nečte ani nepíše.
 */
typedef struct st_DBGAPI_BP_PARAM
{
    uint16_t addr;   /**< Adresa breakpointu */
    int id;          /**< ID breakpointu (kladné číslo) */
    bool enabled;    /**< Výstup ADD: skutečný stav po přidání (false = adresu drží jiný PC_EXEC BP) */
    int conflict_id; /**< Výstup ADD: ID breakpointu, který adresu drží (breakpoints_pc_conflict_id()), 0 = žádný */
} st_DBGAPI_BP_PARAM;

/* Parametr pro CMD_DASM */
typedef struct st_DBGAPI_DASM_PARAM
{
    uint16_t addr; /* Počáteční adresa disassembly */
    int count;     /* Počet instrukcí k disassemblování */
} st_DBGAPI_DASM_PARAM;

/* Výsledek CMD_DASM — jedna instrukce */
typedef struct st_DBGAPI_DASM_RESULT
{
    uint16_t addr;     /* Adresa instrukce */
    uint8_t bytes[4];  /* Bajty instrukce */
    int num_bytes;     /* Délka instrukce (1–4) */
    char mnemonic[64]; /* Textová mnemonika */
} st_DBGAPI_DASM_RESULT;

/**
 * @brief Doplňkový stav CPU pro CPU window (over GET_ALL_REGS).
 *
 * Drží interrupt flip-flops, IM mód, HALT stav, čekající přerušení,
 * EI delay flag, interní Q registr a cycle countery. Pole nejsou
 * pokryta v Z80_REG_* enumu - GET_ALL_REGS je nedoručuje.
 *
 * Update_mask je rezervováno pro budoucí SET_CPU_FLAGS (selektivní zápis
 * vybraných fieldů). V V0 (read-only refresh) se neevaluuje.
 *
 * @invariant im je vždy 0, 1 nebo 2 po dispatch.
 * @invariant iff1, iff2, halted, int_pending, nmi_pending, ei_delay
 *            jsou 0 nebo 1.
 */
typedef struct st_DBGAPI_CPU_FLAGS
{
    uint8_t iff1;          /**< Master interrupt enable (0/1) */
    uint8_t iff2;          /**< Shadow IFF1 - kopie pro NMI/RETN (0/1) */
    uint8_t im;            /**< Interrupt mode (0/1/2) */
    uint8_t halted;        /**< CPU v HALT instrukci (0/1) */
    uint8_t int_pending;   /**< Čekající INT (0/1) */
    uint8_t nmi_pending;   /**< Čekající NMI (0/1) */
    uint8_t ei_delay;      /**< Odklad INT o 1 instrukci (po EI a po RETN / RETI s IFF1 0 -> 1) */
    uint8_t q;             /**< Interní Q registr (F z poslední ALU operace) */
    uint32_t total_cycles; /**< Celkové T-stavy od resetu */
    uint32_t cycles;       /**< T-stavy v aktuálním frame */
    int32_t op_tstate;     /**< T-stavy od začátku aktuální instrukce */
    uint16_t update_mask;  /**< Bity DBGAPI_CPU_FLAGS_UM_* - selektivní SET */
    uint8_t i_reg;         /**< Interrupt Vector register I (8-bit) */
    uint8_t r_reg;         /**< Memory Refresh register R (8-bit) */

    /* --- Podmíněný SET (observe-cas M10, V1); GET a panel je nevyplňují --- */
    uint16_t expect_mask;  /**< (IN, SET) Bity DBGAPI_CPU_FLAGS_UM_* polí s podmínkou; UM_R_FULL porovná celý R, UM_R jen bity 0-6. */
    uint8_t exp_iff1;      /**< (IN, SET) Očekávaný IFF1 (0/1). */
    uint8_t exp_iff2;      /**< (IN, SET) Očekávaný IFF2 (0/1). */
    uint8_t exp_im;        /**< (IN, SET) Očekávaný IM (0/1/2). */
    uint8_t exp_i;         /**< (IN, SET) Očekávaný I. */
    uint8_t exp_r;         /**< (IN, SET) Očekávaný R. */
    uint8_t prev_iff1;     /**< (OUT, SET) IFF1 před zápisem. */
    uint8_t prev_iff2;     /**< (OUT, SET) IFF2 před zápisem. */
    uint8_t prev_im;       /**< (OUT, SET) IM před zápisem. */
    uint8_t prev_i;        /**< (OUT, SET) I před zápisem. */
    uint8_t prev_r;        /**< (OUT, SET) R před zápisem. */
    uint8_t precondition_failed; /**< (OUT, SET) 1 = některé pole z expect_mask nesouhlasilo, nic se nezapsalo. */
} st_DBGAPI_CPU_FLAGS;

/**
 * @brief Bity update_mask pro DBGAPI_CMD_SET_CPU_FLAGS.
 *
 * Caller v UI naplní jen ty fieldy struct, které chce zapsat, a v
 * update_mask nastaví odpovídající bity. Handler v dbgapi.c projde mask
 * a aplikuje jen vyžádané změny. Ostatní fieldy struktury jsou ignorovány.
 *
 * Bezpečnost: zápis IFF/IM/I/R během běžící emulace je v principu race
 * (modifikuje CPU stav mezi instrukcemi). Caller (= UI) ručí za pause
 * stav (typicky přes dbg_autopause_silent před commit). Handler sám
 * neguarduje - běží v emu vlákně v safepointu mezi instrukcemi, takže
 * atomicita zápisu je zajištěna implicitně.
 */
#define DBGAPI_CPU_FLAGS_UM_IFF1 (1u << 0)  /**< Zapsat iff1 (0/1) */
#define DBGAPI_CPU_FLAGS_UM_IFF2 (1u << 1)  /**< Zapsat iff2 (0/1) */
#define DBGAPI_CPU_FLAGS_UM_IM   (1u << 2)  /**< Zapsat im (0/1/2 - jine hodnoty rejected) */
#define DBGAPI_CPU_FLAGS_UM_I    (1u << 3)  /**< Zapsat i_reg (8-bit) */
/** Zapsat dolních 7 bitů r_reg (refresh čítač), bit 7 R zachovat - editace v okně CPU. */
#define DBGAPI_CPU_FLAGS_UM_R    (1u << 4)
/** Zapsat celý r_reg včetně bitu 7, jako instrukce LD R,A (MCP set_cpu_flags). Přednost před UM_R. */
#define DBGAPI_CPU_FLAGS_UM_R_FULL (1u << 5)

/**
 * @brief IM2 ISR vektor pro CPU window (jen platformy s PIO-Z80).
 *
 * Drží stav potřebný k dekódování, kam by Z80 skočil v případě IM 2
 * interruptu obslouženého PIO-Z80 (MZ-800, MZ-1500). Platforma bez
 * PIO-Z80 (MZ-700) vrátí `available = 0` a ostatní fieldy nejsou
 * definované.
 *
 * Composition v IM 2:
 *   - I  ............ horní byte adresy
 *   - vector_byte ... dolní byte (PIO-Z80 dá na bus přes IORQ/INT)
 *   - isr_table_addr = (I << 8) | vector_byte
 *   - isr_target_addr = MEM[isr_table_addr] | (MEM[isr_table_addr+1] << 8)
 *
 * Vector_byte je definován jen pokud `pio_irq_pending == 1`. Bez
 * čekajícího interruptu PIO-Z80 sice vrátí 0x00 (viz pioz80.c
 * `pioz80_interrupt_ack_im2_cb`), ale je to implementačně specifické -
 * UI to musí signalizovat ("no IRQ pending").
 *
 * PIO-Z80 IRQ chain priorita: port A nad port B (= pioz80.c iteruje
 * `for port_id = PORT_A; port_id < PORT_COUNT`). pio_source signalizuje,
 * který port by vektor poskytl.
 *
 * @invariant Pokud available == 0, ostatní pole se nezkoumají.
 * @invariant im in {0, 1, 2}.
 * @invariant pio_source in {0=PIO-A, 1=PIO-B}; význam jen při
 *            pio_irq_pending == 1.
 */
typedef struct st_DBGAPI_IM2_VECTOR
{
    uint8_t  available;        /**< 0 = arch nemá PIO-Z80 (MZ-700) */
    uint8_t  im;               /**< Aktuální IM mód (0/1/2) */
    uint8_t  i_register;       /**< Horní byte vektoru = registr I */
    uint8_t  vector_byte;      /**< Dolní byte = co by PIO-Z80 dal na bus */
    uint16_t isr_table_addr;   /**< (I << 8) | vector_byte */
    uint16_t isr_target_addr;  /**< Dereferenced = MEM[isr_table_addr] little-endian */
    uint8_t  pio_irq_pending;  /**< 0/1 - PIO-Z80 IRQ pending? */
    uint8_t  pio_source;       /**< 0=PIO-A, 1=PIO-B (jen pokud pending) */
} st_DBGAPI_IM2_VECTOR;


/**
 * @brief Pozice rastru a frame counter pro CPU window "Cycles & raster".
 *
 * Drží aktuální stav GDG rasteru a Z80 cycle counterů, aby UI mohlo
 * vykreslit kde právě paprsek stojí a kolik T-states uplynulo.
 *
 * @field frame_number  Pořadové číslo aktuálního snímku
 *                       (= g_gdg.total_elapsed.screens).
 * @field scanline      Aktuální raster row = g_gdg.beam_row
 *                       (0..VIDEO_SCREEN_HEIGHT-1, pro MZ-800 PAL 312).
 * @field column_pixel  Pixel sloupec v aktuálním scanline
 *                       (= VIDEO_GET_SCREEN_COL z `g_gdg.total_elapsed.ticks`).
 * @field total_cycles  Kumulativní T-stavy Z80 od resetu
 *                       (= cpu->total_cycles).
 * @field frame_cycles  T-stavy v rámci aktuálního snímku
 *                       (= cpu->cycles).
 */
typedef struct st_DBGAPI_RASTER_POS
{
    uint32_t frame_number;
    uint16_t scanline;
    uint16_t column_pixel;
    uint32_t total_cycles;
    uint32_t frame_cycles;
} st_DBGAPI_RASTER_POS;


/**
 * @brief Poslední dokončená Z80 instrukce z debugger history ringu.
 *
 * Vrací nejnovější záznam g_debugger_history.row[position & POSMASK] +
 * délku instrukce dopočítanou disassemblerem. Pokud history není
 * aktivní (= TEST_DEBUGGER_CPUHIST_ACTIVE = 0) nebo zatím nezaznamenala
 * žádnou instrukci, vrací valid=0.
 *
 * @field valid        1 = záznam je platný, 0 = history prázdná/neaktivní
 * @field addr         Adresa instrukce (PC v okamžiku M1 startu)
 * @field bytes        Bajty instrukce (až 4) - obsah row.byte[]
 * @field length       Délka instrukce (1..4), dopočítaná z disassembleru
 */
typedef struct st_DBGAPI_LAST_INSTR
{
    uint8_t  valid;
    uint8_t  length;
    uint16_t addr;
    uint8_t  bytes[4];
} st_DBGAPI_LAST_INSTR;


/**
 * @brief Bitová pole pro CMD_GET_CPU_PANEL_BATCH which-mask.
 *
 * Caller alokuje uint32_t mask, OR'd flagy podle toho které sekce panelu
 * potřebují aktuální data, a předá pres data_ptr. Emu handler vrací jen
 * vyžádané fieldy do st_DBGAPI_CPU_PANEL_BATCH (per-section valid flagy
 * indikují co bylo skutečně naplněno).
 *
 * Účel: per-section gating - pokud je v UI sekce (IM2/raster/last_instr)
 * collapsed, nemusí jít do baseline batch payloadu, čímž se zredukuje
 * práce na emu straně.
 *
 * Registry + flags se ptají vždy (= core panel, levný read), proto pro
 * ně samostatný flag neexistuje - jsou součástí každého batch volání.
 */
#define DBGAPI_CPU_PANEL_WANT_IM2          (1u << 0) /**< IM2 ISR vector */
#define DBGAPI_CPU_PANEL_WANT_RASTER       (1u << 1) /**< Cycles & raster pos */
#define DBGAPI_CPU_PANEL_WANT_LAST_INSTR   (1u << 2) /**< Last instruction */


/**
 * @brief Agregovaný snapshot dat pro CPU panel v jediném round-tripu.
 *
 * Eliminuje 5 separátních sync requestů (= 5 čekání na emu safepoint
 * při běžící emulaci) za 1 batch call. UI vlákno tak ztratí jen 1× čas
 * na safepoint místo 5×, což odstraňuje viditelný lag CPU panelu při
 * běžícím emulátoru a zrychluje paint i v pauze (= drain zpoždění
 * proti UI tickeru se kumuluje pomaleji).
 *
 * Caller:
 *  - Alokuje strukturu (typicky stack lokál)
 *  - Předá pres result_ptr
 *  - Předá uint32_t mask přes data_ptr (DBGAPI_CPU_PANEL_WANT_*)
 *  - Po návratu čte regs + flags vždy, ostatní jen pokud
 *    odpovídající *_valid je 1
 *
 * Per-section valid flagy reflektují obě podmínky:
 *  1. Sekce byla vyžádána ve which-mask
 *  2. Handler ji úspěšně naplnil (analogie current per-cmd success
 *     samostatných GET_* příkazů)
 *
 * @invariant regs[] je vždy naplněn, regs_valid = 1.
 * @invariant flags je vždy naplněn, flags_valid = 1.
 * @invariant Pokud byl bit DBGAPI_CPU_PANEL_WANT_X = 0 ve which masce,
 *            x_valid bude 0 a obsah x je nedefinovaný (zachová caller
 *            cache).
 */
typedef struct st_DBGAPI_CPU_PANEL_BATCH
{
    uint32_t which;                 /**< Kopie which-masky (echo pro debug) */

    /* Vždy naplněné (core panel) */
    uint16_t regs[14];              /**< Z80 registry, indexace dle z80_reg_t. Velikost = DBGAPI_REG_COUNT */
    st_DBGAPI_CPU_FLAGS flags;      /**< IFF/IM/HALT/.../cycles */
    uint8_t  regs_valid;            /**< 1 = regs naplněny */
    uint8_t  flags_valid;           /**< 1 = flags naplněny */

    /* V3.1 core fieldy (vždy naplněné, levné čtení). Umístěné mimo
     * st_DBGAPI_RASTER_POS aby UI mohlo počítat Frame cyc / User cyc
     * i pokud "Cycles & raster" sekce není expandovaná (bez ní by
     * raster substruct zůstal valid=0 a frame_number nedostupný). */
    uint32_t frame_number;          /**< Pořadové číslo aktuálního snímku (g_gdg.total_elapsed.screens) */
    uint32_t user_cycle_origin;     /**< Snapshot total_cycles z g_debugger.user_cycle_origin pro UI Frame/User cyc */

    /* Volitelné (per-section gating) */
    st_DBGAPI_IM2_VECTOR im2;       /**< Naplněno jen pokud WANT_IM2 a im2_valid=1 */
    uint8_t              im2_valid;
    st_DBGAPI_RASTER_POS raster;    /**< Naplněno jen pokud WANT_RASTER a raster_valid=1 */
    uint8_t              raster_valid;
    st_DBGAPI_LAST_INSTR last_instr;/**< Naplněno jen pokud WANT_LAST_INSTR a last_instr_valid=1 */
    uint8_t              last_instr_valid;

    /* === V3.3 core fieldy: PIO-Z80 interrupt vector + ISR target ===
     *
     * Vždy plněné při HAVE_PIOZ80 (= MZ-800, MZ-1500). Pro MZ-700
     * (HAVE_PIOZ80 == 0) zůstává has_pioz80 = 0 a ostatní fieldy = 0.
     *
     * Účel: CPU panel zobrazuje pod IFF2 dva řádky VECA/ISRA a VECB/ISRB.
     * UI sekce existuje jen pro architektury s PIO-Z80 - has_pioz80
     * řídí viditelnost.
     *
     * Composition (pro každý port):
     *   - VEC*  = (cpu->i << 8) | (port[*].interrupt_vector & 0xFE)
     *   - ISR*  = MEM[VEC*] | (MEM[VEC*+1] << 8)
     *
     * pio_int_vec_a/b drží surovou hodnotu interrupt_vector registru
     * jednotlivých portů (bez & 0xFE maskování) - UI ji nepotřebuje k
     * zobrazení (VEC* už je hotová), ale slouží jako baseline při edit
     * commitu k otestování že se hodnota nezměnila mezi refreshem a
     * submitem (zatím nepoužité, rezerva). */
    uint8_t  has_pioz80;            /**< 1 = arch má PIO-Z80, plní VEC/ISR */
    uint8_t  pio_int_vec_a;         /**< Raw g_pioz80.port[A].interrupt_vector */
    uint8_t  pio_int_vec_b;         /**< Raw g_pioz80.port[B].interrupt_vector */
    uint16_t veca;                  /**< (i_reg<<8) | (pio_int_vec_a & 0xFE) */
    uint16_t vecb;                  /**< (i_reg<<8) | (pio_int_vec_b & 0xFE) */
    uint16_t isra;                  /**< MEM[veca] little-endian */
    uint16_t isrb;                  /**< MEM[vecb] little-endian */
} st_DBGAPI_CPU_PANEL_BATCH;


/**
 * @brief Parametr pro CMD_SET_PIOZ80_INTERRUPT_VECTOR.
 *
 * Zápis hodnoty interrupt_vector registru pro vybraný port PIO-Z80
 * (A nebo B). Handler v dbgapi.c maskuje bit 0 ven (= IVW spec: bit 0
 * vždy 0). Pokud port_id mimo {0, 1}, handler vrátí success = false.
 *
 * Na MZ-700 (HAVE_PIOZ80 == 0) handler vrátí success = false (= PIO-Z80
 * v této architektuře neexistuje).
 *
 * @field port_id      0 = PIOZ80_PORT_A, 1 = PIOZ80_PORT_B
 * @field vector_byte  Nová hodnota (bit 0 se vynuluje handlerem)
 */
typedef struct st_DBGAPI_PIOZ80_VEC_PARAM
{
    uint8_t port_id;
    uint8_t vector_byte;
} st_DBGAPI_PIOZ80_VEC_PARAM;

/**
 * @brief Parametr pro CMD_MEM_WRITE_CHECKED.
 *
 * Zápis bloku do paměti s ověřením, že každá dotčená adresa je v
 * zapisovatelném regionu. Pokud kterákoliv adresa padne do ROM
 * (ROM_LOW/HIGH), CG-ROM, prohibited nebo unmapped (případně MZ-800
 * native VRAM_I/II - viz handler), žádný bajt se nezapíše a handler
 * vrátí success = 0 + first_failed_addr. Příkaz pak skončí neúspěchem
 * (rq->success = false, u odesílatele DBGAPI_SUBMIT_FAILED), aby ho
 * Activity ani záznam vstupů nebraly jako provedený zápis; zamítnutí
 * od selhání odeslání (timeout) odliší DBGAPI_SUBMIT_FAILED.
 *
 * Použití: editor ISR target v CPU panelu chce zapsat 2 bajty na adresu
 * VEC*. Pokud VEC* ukazuje do ROM (typické tabulky vektorů!), zápis by
 * tiše propadl - banking memory_write_byte ROM regiony ignoruje. Místo
 * toho UI dostane explicit failure a může uživateli ukázat warning.
 *
 * @field addr               Počáteční adresa zápisu
 * @field length             Počet bajtů, 1..0x10000 (uint32_t, aby se vešel
 *                           celý adresní prostor 64 KiB; 0 = chyba)
 * @field data               Vstupní data (caller vlastní; handler jen čte)
 * @field success            (OUT) 1 = celý blok zapsán, 0 = žádný bajt zapsán
 * @field first_failed_addr  (OUT) Adresa, na které check selhal (pouze při success=0)
 * @field first_failed_kind  (OUT) en_MEMMAP_REGION_KIND padlé adresy
 *                                 (uint8_t, pouze při success=0)
 * @field cond               (IN/OUT) Podmínka zápisu (st_DBGAPI_WRITE_COND),
 *                                 NULL = bez podmínky. Vyhodnotí se až po
 *                                 kontrole regionu.
 */
typedef struct st_DBGAPI_MEM_WRITE_CHECKED_PARAM
{
    uint16_t addr;
    uint32_t length;
    const uint8_t *data;
    uint8_t  success;
    uint16_t first_failed_addr;
    uint8_t  first_failed_kind;
    st_DBGAPI_WRITE_COND *cond;
} st_DBGAPI_MEM_WRITE_CHECKED_PARAM;

/**
 * @brief Typ disasm-back dekódování pro jeden slot stacku (V3).
 *
 * Určuje, jakou instrukci handler předpokládá těsně před danou
 * 16-bit hodnotou, tedy zda by hodnota mohla být návratovou adresou
 * po CALL/RST. Heuristika - bez záruky, že před adresou opravdu CALL
 * leží (= mohou to být náhodná data).
 */
typedef enum en_DBGAPI_STACK_DECODE_TYPE
{
    DBGAPI_STACK_DECODE_NONE    = 0, /* Žádný match (= prázdná decode buňka) */
    DBGAPI_STACK_DECODE_CALL    = 1, /* CALL nn (opcode 0xCD) na W-3 */
    DBGAPI_STACK_DECODE_CALL_CC = 2, /* CALL cc,nn (opcody C4/CC/D4/DC/E4/EC/F4/FC) na W-3 */
    DBGAPI_STACK_DECODE_RST     = 3, /* RST n (opcody C7/CF/D7/DF/E7/EF/F7/FF) na W-1 */
} en_DBGAPI_STACK_DECODE_TYPE;


/**
 * @brief Informace o jednom decoded slotu stacku (V3, disasm-back heuristika).
 *
 * Vyplněno handlerem CMD_STACK_DUMP, pokud byl předán `decode_buf` pole
 * o velikosti `decode_count`. Pole je indexované per řádek hex dump
 * tabulky (= shoda s buf semantikou: index 0 = nejvyšší adresa).
 *
 * Decode platí jen pro word-oriented zobrazení (lichý SP = byte mode,
 * decode_buf se nevyplňuje, type zůstane NONE).
 *
 * @field type    Druh detekované call/rst instrukce (viz enum). NONE = ne.
 * @field target  Cílová adresa CALL/RST (= operand 16-bit nn nebo RST n*8).
 *                Platí jen při type != NONE.
 * @field opcode  Hodnota opcode bajtu nalezeného před návratovou adresou
 *                (= W-3 pro CALL, W-1 pro RST). Slouží UI pro tooltipy.
 */
typedef struct st_DBGAPI_STACK_DECODE_INFO
{
    uint8_t  type;
    uint8_t  opcode;
    uint16_t target;
} st_DBGAPI_STACK_DECODE_INFO;


/**
 * @brief Parametr pro CMD_STACK_DUMP - hex dump paměti zásobníku.
 *
 * Handler vyplní `buf` čtením paměti přes debugger_memory_read_byte
 * (banking-aware, bez side effects).
 *
 * Adresování okna - dva režimy podle `lines_above`:
 *  - `lines_above > 0` (= SP-anchored mode, preferovaný pro stack panel):
 *    Handler ignoruje vstupní `addr` a sám spočítá
 *    `base = sp + lines_above * 2`, takže okno je vždy konzistentní
 *    s aktuálním SP v témž ticku (= žádný 1-tick lag oproti `sp_now`).
 *    Vypočtenou base zapíše zpět do `addr` jako OUT hodnotu - UI tak
 *    má jistotu kde okno začíná. Buffer je naplněn DESC: `buf[0]` je
 *    bajt na adrese `base`, `buf[i]` na adrese `base - i`. Velikost
 *    okna je dána `len`.
 *  - `lines_above == 0` (= absolute mode, legacy): Handler použije
 *    `addr` jak ji caller předal a naplní buf ASC od této adresy
 *    (`buf[i] = read(addr + i)`). Vhodné pro fixní inspekci konkrétní
 *    adresy bez návaznosti na SP.
 *
 * Dodatečně handler do `sp_now` zapíše aktuální hodnotu SP v okamžiku
 * zpracování (= UI nemusí dělat zvláštní GET_REG round-trip). Bit
 * `sp_odd` říká, zda je SP lichý (= UI přepne na byte-oriented zobrazení
 * místo word-oriented default).
 *
 * Buffer `buf` vlastní caller (= UI alokuje pole o velikosti `len`).
 * Handler ho jen naplňuje, neuvolňuje.
 *
 * Limity:
 *  - len bývá 256 B (= V0 hex dump 40 řádků × 2 B + rezerva). Větší
 *    hodnoty handler neodmítá, ale UI by si měla cap nastavit (= zbytečně
 *    drahá round-trip data).
 *  - addr je 16-bit, adresování přes banking respektuje aktuální mapping.
 *    Wrap kolem 0xFFFF (= addr+len > 0xFFFF) přečte z 0x0000 (= dáno
 *    debugger_memory_read_byte cast na uint16_t).
 *
 * @field addr        (INOUT) Počáteční adresa okna (= nejvyšší zobrazená;
 *                    stack roste dolů, tabulka řazena addr DESC). V SP-anchored
 *                    mode (lines_above > 0) je hodnota přepsána handlerem.
 *                    V absolute mode (lines_above == 0) je vstupní hodnota
 *                    použita beze změny.
 * @field len         Počet bajtů ke čtení.
 * @field lines_above (IN) Pokud > 0, SP-anchored mode: handler spočítá
 *                    `addr = sp + lines_above * 2`. Pokud == 0, absolute
 *                    mode (= legacy chování).
 * @field buf         Buffer alokovaný caller-em pro výstupní data.
 * @field sp_now      (OUT) Aktuální hodnota SP v okamžiku zpracování.
 * @field sp_odd      (OUT) 1 = SP je lichý (UI fallback na byte-oriented).
 * @field decode_buf  (INOUT) Volitelné pole st_DBGAPI_STACK_DECODE_INFO o
 *                    velikosti `decode_count`. Pokud != NULL a SP je sudý
 *                    (word-mode), handler pro každý řádek tabulky (index
 *                    odpovídá indexu v `buf` v krocích step=2) zjistí
 *                    word kandidát `W = mem[addr] | (mem[addr-1] << 8)` a
 *                    udělá disasm-back lookup (W-3 pro CALL, W-1 pro RST).
 *                    Při NONE se vyplní type=NONE. Pokud NULL, handler
 *                    decode přeskočí. Caller vlastní buffer.
 * @field decode_count (IN) Velikost pole `decode_buf` (= obvykle počet řádků
 *                    hex dump tabulky). Pokud > len/2, handler omezí na len/2.
 */
typedef struct st_DBGAPI_STACK_DUMP_PARAM
{
    uint16_t addr;
    uint16_t len;
    uint16_t lines_above;
    uint8_t *buf;
    uint16_t sp_now;
    uint8_t  sp_odd;
    st_DBGAPI_STACK_DECODE_INFO *decode_buf;
    uint16_t decode_count;
} st_DBGAPI_STACK_DUMP_PARAM;


/**
 * @brief Snapshot info o jednom stack regionu pro UI.
 *
 * Cache friendly POD - UI alokuje pole o velikosti DBGAPI_STACK_REGIONS_MAX
 * a handler v dbgapi.c ho naplní podle aktuálního g_stack_regions[].
 *
 * @field name                 Jméno regionu ('\0'-terminated, max 32 B).
 * @field base                 Vrchol (nejvyšší adresa).
 * @field limit                Dno (nejnižší adresa).
 * @field watermark            Nejnižší SP zaznamenaný v regionu.
 * @field push_count           Počet PUSH-like událostí v regionu.
 * @field pop_count            Počet POP-like událostí v regionu.
 * @field current_sp_in_region 1 = aktuální SP padá do <limit..base>.
 */
typedef struct st_DBGAPI_STACK_REGION_INFO
{
    char     name[ 32 ];
    uint16_t base;
    uint16_t limit;
    uint16_t watermark;
    uint64_t push_count;
    uint64_t pop_count;
    uint8_t  current_sp_in_region;
} st_DBGAPI_STACK_REGION_INFO;


/**
 * @brief Maximální počet regionů přenosný v jednom LIST snapshotu.
 *
 * Musí odpovídat STACK_REGIONS_MAX v stack_regions.h (= 8). Duplikace
 * tady kvůli izolaci dbgapi_cmdrq.h od EMU-specifických headerů
 * (caller UI nemusí includovat stack_regions.h jen kvůli velikosti
 * pole).
 */
#define DBGAPI_STACK_REGIONS_MAX 8


/**
 * @brief Parametr pro CMD_STACK_REGIONS_LIST.
 *
 * Caller alokuje strukturu a předá pres data_ptr. Handler v dbgapi.c
 * naplní `count` (= aktuální počet platných regionů) a `regions[0..count-1]`
 * snapshot daty z g_stack_regions[]. Pole nad count je nedotčené.
 *
 * Navíc handler vyplní `sp_now` (= aktuální SP) - UI s tím dopočte
 * "current_sp_in_region" markery v dropdownu.
 *
 * @field count      (OUT) Počet platných regionů (0..DBGAPI_STACK_REGIONS_MAX).
 * @field sp_now     (OUT) Aktuální SP v okamžiku snapshotu.
 * @field regions    (OUT) Pole snapshotů jednotlivých regionů.
 */
typedef struct st_DBGAPI_STACK_REGIONS_LIST_PARAM
{
    int                          count;
    uint16_t                     sp_now;
    st_DBGAPI_STACK_REGION_INFO  regions[ DBGAPI_STACK_REGIONS_MAX ];
} st_DBGAPI_STACK_REGIONS_LIST_PARAM;


/**
 * @brief Parametr pro CMD_STACK_REGIONS_ADD.
 *
 * Validace name + base/limit dělá stack_regions_add (= core API).
 * Handler předá výsledek (index nebo -1) zpět přes `result_index`.
 *
 * @field name             (IN)  Jméno regionu, '\0'-terminated.
 * @field base             (IN)  Vrchol regionu.
 * @field limit            (IN)  Dno regionu (base > limit).
 * @field result_index     (OUT) Index 0..MAX-1 při úspěchu, -1 při chybě.
 */
typedef struct st_DBGAPI_STACK_REGIONS_ADD_PARAM
{
    char     name[ 32 ];
    uint16_t base;
    uint16_t limit;
    int      result_index;
} st_DBGAPI_STACK_REGIONS_ADD_PARAM;


/**
 * @brief Parametr pro CMD_STACK_REGIONS_EDIT (V7).
 *
 * Edituje existující region na indexu @c idx. Validace + overlap detekce
 * proti ostatním regionům probíhá v stack_regions_edit (= core API).
 * Při úspěšné editaci handler resetuje watermark + counters (= staré stats
 * neplatí pro nový rozsah).
 *
 * @field idx     (IN)  Index editovaného regionu (0..count-1).
 * @field name    (IN)  Nový label, '\0'-terminated.
 * @field base    (IN)  Nový vrchol regionu.
 * @field limit   (IN)  Nové dno (base > limit).
 * @field success (OUT) true = editace OK, false = invalid args / duplicate
 *                      name / overlap / idx mimo rozsah. Stejnou informaci
 *                      handler signalizuje i přes rq->success (= konzistentní
 *                      s ostatními STACK_REGIONS_* příkazy).
 */
typedef struct st_DBGAPI_STACK_REGIONS_EDIT_PARAM
{
    uint8_t  idx;
    char     name[ 32 ];
    uint16_t base;
    uint16_t limit;
    bool     success;
} st_DBGAPI_STACK_REGIONS_EDIT_PARAM;


/**
 * @brief Parametr pro CMD_STACK_REGIONS_REMOVE a CMD_STACK_REGIONS_RESET_WATERMARK.
 *
 * Sdílená struktura - oba příkazy potřebují jen index. Úspěch handler
 * signalizuje přes rq->success.
 *
 * @field index  (IN) Index regionu k odebrání / resetu.
 */
typedef struct st_DBGAPI_STACK_REGIONS_REMOVE_PARAM
{
    int index;
} st_DBGAPI_STACK_REGIONS_REMOVE_PARAM;


/**
 * @brief Vzorek SP history pro přenos UI <-> EMU.
 *
 * Stejný layout jako st_STACK_HISTORY_SAMPLE v stack_history.h, ale
 * duplikovaný tady aby UI nemuselo includovat emu-specifický header.
 *
 * @field cycles  Snapshot cpu->total_cycles v okamžiku samplování.
 * @field sp      Hodnota SP.
 */
typedef struct st_DBGAPI_STACK_HISTORY_SAMPLE
{
    uint32_t cycles;
    uint16_t sp;
    uint16_t _pad;
} st_DBGAPI_STACK_HISTORY_SAMPLE;


/**
 * @brief Maximální počet vzorků přenosný v jednom GET snapshotu.
 *
 * Musí odpovídat STACK_HISTORY_SIZE v stack_history.h (= 4096). Duplikace
 * tady kvůli izolaci dbgapi_cmdrq.h od EMU-specifických headerů.
 */
#define DBGAPI_STACK_HISTORY_MAX 4096


/**
 * @brief Parametr pro CMD_STACK_HISTORY_ENABLE.
 *
 * Při enable = 0 handler navíc vyprázdní ring buffer (= clean state pro
 * další zapnutí). Při enable = 1 jen nastaví flag.
 *
 * @field enable  (IN) 0 = vypnout recording, 1 = zapnout.
 */
typedef struct st_DBGAPI_STACK_HISTORY_ENABLE_PARAM
{
    uint8_t enable;
} st_DBGAPI_STACK_HISTORY_ENABLE_PARAM;


/**
 * @brief Parametr pro CMD_STACK_HISTORY_GET - bulk snapshot ring bufferu.
 *
 * Caller alokuje pole `samples` o velikosti `max_count`, předá pres
 * data_ptr a po návratu čte `count` (= kolik vzorků handler skutečně
 * naplnil). Vzorky jsou v pořadí "oldest first" (= samples[0] je nejstarší
 * zaznamenaný vzorek v okénku, samples[count-1] nejnovější).
 *
 * Doplňkové výstupy:
 *  - `active`  = aktuální stav recording flagu (= UI ho používá pro
 *               synchronizaci s checkboxem v sticky headeru).
 *  - `slope`   = lineární regrese SP/cycle přes posledních `slope_window`
 *               vzorků (= "stack creep" indikátor). Záporná hodnota = SP
 *               v čase klesá.
 *  - `slope_window` (IN) = velikost okénka pro slope; pokud > count, použije
 *               se count.
 *
 * @field max_count     (IN)  Velikost samples pole.
 * @field slope_window  (IN)  Window pro slope (typicky 256).
 * @field count         (OUT) Počet skutečně naplněných vzorků (0..max_count).
 * @field active        (OUT) 1 = recording aktivní, 0 = vypnutý.
 * @field slope         (OUT) Slope (SP/cycle). 0 = nedostatek dat.
 * @field samples       (OUT) Pole vzorků, caller-allocated.
 */
typedef struct st_DBGAPI_STACK_HISTORY_GET_PARAM
{
    uint32_t max_count;
    uint32_t slope_window;
    uint32_t count;
    uint8_t  active;
    float    slope;
    st_DBGAPI_STACK_HISTORY_SAMPLE *samples;
} st_DBGAPI_STACK_HISTORY_GET_PARAM;


/**
 * @brief Plochý snapshot st_BPT pro CMD_BP_UPDATE / CMD_BP_CREATE_WITH_INIT.
 *
 * Selektivní zápis: caller naplní jen ty fieldy, které chce přepsat, a v
 * `update_mask` nastaví odpovídající bity DBGAPI_BP_UM_*. Handler v
 * dbgapi.c projde mask a aplikuje jen vyžádané změny voláním existujících
 * `breakpoints_set_*()` setterů (= single source of truth pro mutaci
 * `g_breakpoints`).
 *
 * Pro CMD_BP_UPDATE: `id` musí ukazovat na existující BP. Pokud
 * `breakpoints_find_by_id(id) == NULL`, handler vrátí success = false a
 * žádnou změnu neaplikuje.
 *
 * Pro CMD_BP_CREATE_WITH_INIT: caller předává `id = -1` na vstupu, handler
 * volá `breakpoints_add_auto(addr, name, parent)` a po úspěchu naplní `id`
 * přiděleným ID + aplikuje update_mask. Pokud `breakpoints_add_auto`
 * selže, handler vrátí success = false a id zůstane -1.
 *
 * String lifetime: `name`, `event_name`, `expr`, `action` jako `const
 * char*` mají lifetime trvání sync cmd (= UI strana drží alokaci do
 * návratu `dbgapi_ui_submit_cmd_sync`). Handler uvnitř setterů provede
 * `g_strdup`. NULL = "nastav prázdnou hodnotu" (= legitimní pro
 * action/expr/name = clear).
 *
 * Enum fieldy uloženy jako uint8_t pro minimalizaci závislosti
 * dbgapi_cmdrq.h na breakpoints.h. Handler valid-checkuje rozsah +
 * castuje na konkrétní enum při volání setteru. Mimo rozsah = success
 * false (= nemodifikuje, vrací chybu).
 *
 * Color fieldy bg_rgb / fg_rgb jsou aplikovány společně přes
 * `breakpoints_set_colors(bg, fg)` - 1 bit UM_COLORS pokrývá oba.
 *
 * Match modes a IM filter fieldy uplatňují stejnou logiku co UI: aplikuj
 * všechny vyžádané pole bez ohledu na BPT_TYPE (= zachová hodnoty při
 * přepnutí typu - viz `working_copy_apply` komentář v bpt_edit_panel.cpp).
 *
 * @invariant Pokud update_mask == 0, handler nic neaplikuje a vrátí
 *            success = true (= no-op je validní).
 */
typedef struct st_DBGAPI_BP_UPDATE_PARAM
{
    /* === Cíl / výsledek === */
    int id;                  /**< UPDATE: vstupní ID existujícího BP. CREATE: -1 vstup, naplní handler. */
    uint64_t update_mask;    /**< Bity DBGAPI_BP_UM_* - které fieldy aplikovat */

    /* === Identifikace (5 bitů) === */
    bool enabled;            /**< UM_ENABLED */
    bool auto_name;          /**< UM_AUTO_NAME */
    const char *name;        /**< UM_NAME (NULL = clear) */
    uint32_t bg_rgb;         /**< UM_COLORS - aplikuje s fg_rgb společně */
    uint32_t fg_rgb;         /**< UM_COLORS */
    int parent;              /**< UM_PARENT (-1 = root, jinak group ID) */

    /* === Smart core (14 bitů) === */
    uint8_t type;            /**< UM_TYPE - cast na en_BPT_TYPE */
    uint16_t addr;           /**< UM_ADDR */
    uint16_t addr_end;       /**< UM_ADDR_END */
    uint8_t zone;            /**< UM_ZONE - cast na en_BP_ZONE */
    uint8_t bank_id;         /**< UM_BANK_ID */
    uint16_t port;           /**< UM_PORT */
    const char *event_name;  /**< UM_EVENT_NAME (NULL = clear) */
    uint8_t event_trigger;   /**< UM_EVENT_TRIGGER - cast na en_BP_EVENT_TRIGGER */
    uint16_t sp_threshold;   /**< UM_SP_THRESHOLD */
    const char *expr;        /**< UM_EXPR (NULL = clear) */
    const char *action;      /**< UM_ACTION (NULL = clear) */
    uint32_t hit_count;      /**< UM_HIT_COUNT */
    uint32_t skip_count;     /**< UM_SKIP_COUNT */
    bool edge_triggered;     /**< UM_EDGE_TRIGGERED */

    /* === Match modes (11 bitů) === */
    uint8_t addr_match_mode; /**< UM_ADDR_MATCH_MODE - cast na en_BP_MATCH_MODE */
    uint16_t addr_mask;      /**< UM_ADDR_MASK */
    uint8_t port_match_mode; /**< UM_PORT_MATCH_MODE - cast na en_BP_MATCH_MODE */
    uint16_t port_end;       /**< UM_PORT_END */
    uint16_t port_mask;      /**< UM_PORT_MASK */
    uint8_t port_mode;       /**< UM_PORT_MODE - cast na en_BP_PORT_MODE */
    uint8_t bank_match_mode; /**< UM_BANK_MATCH_MODE - cast na en_BP_MATCH_MODE */
    uint8_t bank_id_end;     /**< UM_BANK_ID_END */
    uint8_t bank_id_mask;    /**< UM_BANK_ID_MASK */
    uint8_t bp_addr_space;   /**< UM_ADDR_SPACE - cast na en_BP_ADDR_SPACE (feature D) */
    uint8_t sp_mode;         /**< UM_SP_MODE - cast na en_BP_SP_MODE */
    uint16_t sp_upper;       /**< UM_SP_UPPER */

    /* === IRQ A8 vector / ISR filter (8 bitů) === */
    bool im2_vector_enabled;        /**< UM_IM2_VECTOR_FILTER s im2_vector_addr */
    uint16_t im2_vector_addr;       /**< UM_IM2_VECTOR_FILTER */
    uint8_t im2_vector_match_mode;  /**< UM_IM2_VECTOR_MATCH_MODE - cast na en_BP_MATCH_MODE */
    uint16_t im2_vector_addr_end;   /**< UM_IM2_VECTOR_ADDR_END */
    uint16_t im2_vector_mask;       /**< UM_IM2_VECTOR_MASK */
    bool im2_isr_enabled;           /**< UM_IM2_ISR_FILTER s im2_isr_addr */
    uint16_t im2_isr_addr;          /**< UM_IM2_ISR_FILTER */
    uint8_t im2_isr_match_mode;     /**< UM_IM2_ISR_MATCH_MODE - cast na en_BP_MATCH_MODE */
    uint16_t im2_isr_addr_end;      /**< UM_IM2_ISR_ADDR_END */
    uint16_t im2_isr_mask;          /**< UM_IM2_ISR_MASK */

    /* === IRQ A8.5 IM discriminator + RST filter (4 bity) === */
    bool im0_enabled;        /**< UM_IM0_ENABLED */
    bool im1_enabled;        /**< UM_IM1_ENABLED */
    bool im2_enabled;        /**< UM_IM2_ENABLED */
    uint8_t im0_rst_mask;    /**< UM_IM0_RST_MASK */

    /* === IRQ_SIG (1 bit) === */
    uint8_t irq_sig_source_mask; /**< UM_IRQ_SIG_SOURCE_MASK */

    /* === 0019 vrstva 2 - per-BP rate-limit override (2 bity) ===
     * Override implicitní ochrany proti saturaci diskem těžkými forward
     * akcemi (snapshot / trace_save). Aplikuje se jen na FWD_SNAPSHOT a
     * FWD_TRACE_SAVE; ostatní pole BP se nedotýkají. */
    uint32_t fwd_min_interval_ms; /**< UM_FWD_MIN_INTERVAL_MS (0 = global/built-in default) */
    uint32_t fwd_max_fires;       /**< UM_FWD_MAX_FIRES (0 = neomezeno) */

    /* === Výstup CMD_BP_CREATE_WITH_INIT (UPDATE je nepíše) === */
    bool out_enabled;        /**< Skutečný stav nového BP po aplikaci všech polí */
    int out_conflict_id;     /**< ID breakpointu, který adresu v mapě PC drží (breakpoints_pc_conflict_id()), 0 = žádný */
} st_DBGAPI_BP_UPDATE_PARAM;

/* ============================================================================
 * Bity update_mask pro CMD_BP_UPDATE / CMD_BP_CREATE_WITH_INIT.
 *
 * Caller OR-uje vybrané bity do update_mask. Handler iteruje bity v
 * pořadí a volá odpovídající breakpoints_set_*() setter. Nezávisle aplikované
 * pole (= 1 bit, 1 setter) má 1:1 mapping. Compound bits (COLORS,
 * IM2_VECTOR_FILTER, IM2_ISR_FILTER) volají setter beroucí 2 argumenty.
 *
 * Bitová pozice je stabilní součást ABI - nové fieldy přidávat na konec
 * (= bit 43+). NEpřemapovávat existující bity.
 * ============================================================================ */

/* Identifikace */
#define DBGAPI_BP_UM_ENABLED            (UINT64_C(1) << 0)
#define DBGAPI_BP_UM_AUTO_NAME          (UINT64_C(1) << 1)
/** Jméno BP; bez DBGAPI_BP_UM_AUTO_NAME v téže masce vypne automatické jméno (auto_name = false). */
#define DBGAPI_BP_UM_NAME               (UINT64_C(1) << 2)
#define DBGAPI_BP_UM_COLORS             (UINT64_C(1) << 3)  /**< bg_rgb + fg_rgb */
#define DBGAPI_BP_UM_PARENT             (UINT64_C(1) << 4)

/* Smart core */
#define DBGAPI_BP_UM_TYPE               (UINT64_C(1) << 5)
#define DBGAPI_BP_UM_ADDR               (UINT64_C(1) << 6)
#define DBGAPI_BP_UM_ADDR_END           (UINT64_C(1) << 7)
#define DBGAPI_BP_UM_ZONE               (UINT64_C(1) << 8)
#define DBGAPI_BP_UM_BANK_ID            (UINT64_C(1) << 9)
#define DBGAPI_BP_UM_PORT               (UINT64_C(1) << 10)
#define DBGAPI_BP_UM_EVENT_NAME         (UINT64_C(1) << 11)
#define DBGAPI_BP_UM_EVENT_TRIGGER      (UINT64_C(1) << 12)
#define DBGAPI_BP_UM_SP_THRESHOLD       (UINT64_C(1) << 13)
#define DBGAPI_BP_UM_EXPR               (UINT64_C(1) << 14)
#define DBGAPI_BP_UM_ACTION             (UINT64_C(1) << 15)
#define DBGAPI_BP_UM_HIT_COUNT          (UINT64_C(1) << 16)
#define DBGAPI_BP_UM_SKIP_COUNT         (UINT64_C(1) << 17)
#define DBGAPI_BP_UM_EDGE_TRIGGERED     (UINT64_C(1) << 18)

/* Match modes */
#define DBGAPI_BP_UM_ADDR_MATCH_MODE    (UINT64_C(1) << 19)
#define DBGAPI_BP_UM_ADDR_MASK          (UINT64_C(1) << 20)
#define DBGAPI_BP_UM_PORT_MATCH_MODE    (UINT64_C(1) << 21)
#define DBGAPI_BP_UM_PORT_END           (UINT64_C(1) << 22)
#define DBGAPI_BP_UM_PORT_MASK          (UINT64_C(1) << 23)
#define DBGAPI_BP_UM_PORT_MODE          (UINT64_C(1) << 24)
#define DBGAPI_BP_UM_BANK_MATCH_MODE    (UINT64_C(1) << 25)
#define DBGAPI_BP_UM_BANK_ID_END        (UINT64_C(1) << 26)
#define DBGAPI_BP_UM_BANK_ID_MASK       (UINT64_C(1) << 27)
#define DBGAPI_BP_UM_SP_MODE            (UINT64_C(1) << 28)
#define DBGAPI_BP_UM_SP_UPPER           (UINT64_C(1) << 29)

/* IRQ A8 */
#define DBGAPI_BP_UM_IM2_VECTOR_FILTER     (UINT64_C(1) << 30)  /**< im2_vector_enabled + im2_vector_addr */
#define DBGAPI_BP_UM_IM2_VECTOR_MATCH_MODE (UINT64_C(1) << 31)
#define DBGAPI_BP_UM_IM2_VECTOR_ADDR_END   (UINT64_C(1) << 32)
#define DBGAPI_BP_UM_IM2_VECTOR_MASK       (UINT64_C(1) << 33)
#define DBGAPI_BP_UM_IM2_ISR_FILTER        (UINT64_C(1) << 34)  /**< im2_isr_enabled + im2_isr_addr */
#define DBGAPI_BP_UM_IM2_ISR_MATCH_MODE    (UINT64_C(1) << 35)
#define DBGAPI_BP_UM_IM2_ISR_ADDR_END      (UINT64_C(1) << 36)
#define DBGAPI_BP_UM_IM2_ISR_MASK          (UINT64_C(1) << 37)

/* IRQ A8.5 */
#define DBGAPI_BP_UM_IM0_ENABLED        (UINT64_C(1) << 38)
#define DBGAPI_BP_UM_IM1_ENABLED        (UINT64_C(1) << 39)
#define DBGAPI_BP_UM_IM2_ENABLED        (UINT64_C(1) << 40)
#define DBGAPI_BP_UM_IM0_RST_MASK       (UINT64_C(1) << 41)

/* IRQ_SIG */
#define DBGAPI_BP_UM_IRQ_SIG_SOURCE_MASK (UINT64_C(1) << 42)

/* 0019 vrstva 2 - per-BP rate-limit override těžkých FWD akcí (snapshot/trace) */
#define DBGAPI_BP_UM_FWD_MIN_INTERVAL_MS (UINT64_C(1) << 43)  /**< fwd_min_interval_ms (0 = global/built-in default) */
#define DBGAPI_BP_UM_FWD_MAX_FIRES       (UINT64_C(1) << 44)  /**< fwd_max_fires (0 = neomezeno) */
#define DBGAPI_BP_UM_ADDR_SPACE          (UINT64_C(1) << 45)  /**< bp_addr_space (feature D: cpu_view / bank_offset) */

/**
 * @brief Parametr pro CMD_BP_SET_ENABLED - quick toggle enabled flag.
 *
 * Forwarder na `breakpoints_set_enabled(id, enabled)`. Použití: BP list
 * checkbox, disasm right-click toggle. Atomic, žádný side-effect na
 * ostatní fieldy. Pokud BP s id neexistuje -> success = false.
 */
typedef struct st_DBGAPI_BP_SET_ENABLED_PARAM
{
    int id;        /**< ID existujícího BP */
    bool enabled;  /**< Nový stav */
} st_DBGAPI_BP_SET_ENABLED_PARAM;

/**
 * @brief Parametr pro CMD_BP_SET_PARENT - quick reparent (drag-drop).
 *
 * Forwarder na `breakpoints_set_parent(id, parent_id)`. Použití:
 * drag-drop přesun BP mezi skupinami v BP tree, "Clear parent" v context
 * menu. `parent_id = -1` = root (= bez group).
 */
typedef struct st_DBGAPI_BP_SET_PARENT_PARAM
{
    int id;         /**< ID existujícího BP */
    int parent_id;  /**< -1 = root, jinak ID existující skupiny */
} st_DBGAPI_BP_SET_PARENT_PARAM;

/**
 * @brief Parametr pro CMD_BPGRP_ADD - přidání nové skupiny.
 *
 * Forwarder na `breakpoints_group_add(name, parent)`. Po úspěchu handler
 * naplní `id` přiděleným ID nové skupiny. Pokud add selže (= name NULL,
 * cycle, parent neexistuje), vrátí success = false a `id` zůstane -1.
 *
 * String lifetime: `name` const char* musí být platný do návratu sync cmd.
 * Handler interně provede g_strdup ve `breakpoints_group_add`.
 */
typedef struct st_DBGAPI_BPGRP_ADD_PARAM
{
    const char *name;  /**< Jméno skupiny */
    int parent;        /**< -1 = root, jinak ID existující rodičovské skupiny */
    int id;            /**< Výstup: přidělené ID (vstup ignored) */
} st_DBGAPI_BPGRP_ADD_PARAM;

/**
 * @brief Parametr pro CMD_BPGRP_REMOVE - odebrání skupiny podle ID.
 *
 * Forwarder na `breakpoints_group_remove(id)`. Existující děti (BPs +
 * sub-skupiny) jsou hendlovány backendovou logikou
 * (cascading delete / reparent to root - viz breakpoints.c).
 */
typedef struct st_DBGAPI_BPGRP_REMOVE_PARAM
{
    int id;  /**< ID existující skupiny */
} st_DBGAPI_BPGRP_REMOVE_PARAM;

/**
 * @brief Plochý snapshot st_BPTGROUP pro CMD_BPGRP_UPDATE.
 *
 * Selektivní zápis: caller naplní jen fieldy které chce přepsat a v
 * `update_mask` nastaví odpovídající bity DBGAPI_BPGRP_UM_*. Handler v
 * dbgapi.c volá existující `breakpoints_group_set_*()` settery.
 *
 * Pokud `breakpoints_group_find_by_id(id) == NULL`, handler vrátí
 * success = false a žádnou změnu neaplikuje.
 *
 * String `name` má lifetime trvání sync cmd (= UI strana drží alokaci do
 * návratu). NULL je legitimní pro UM_NAME = clear (= setter uloží
 * prázdný string).
 *
 * Color fieldy bg_rgb / fg_rgb se aplikují společně přes
 * `breakpoints_group_set_colors(bg, fg)` - 1 bit UM_COLORS pokrývá oba.
 */
typedef struct st_DBGAPI_BPGRP_UPDATE_PARAM
{
    int id;                /**< ID existující skupiny */
    uint64_t update_mask;  /**< Bity DBGAPI_BPGRP_UM_* */

    bool enabled;          /**< UM_ENABLED */
    const char *name;      /**< UM_NAME (NULL = clear) */
    uint32_t bg_rgb;       /**< UM_COLORS - aplikuje s fg_rgb společně */
    uint32_t fg_rgb;       /**< UM_COLORS */
    int parent;            /**< UM_PARENT (-1 = root, jinak group ID) */
} st_DBGAPI_BPGRP_UPDATE_PARAM;

/* ============================================================================
 * Bity update_mask pro CMD_BPGRP_UPDATE.
 *
 * Stabilní součást ABI - nové fieldy přidávat na konec (bit 4+),
 * NEpřemapovávat existující.
 * ============================================================================ */

#define DBGAPI_BPGRP_UM_ENABLED         (UINT64_C(1) << 0)
#define DBGAPI_BPGRP_UM_NAME            (UINT64_C(1) << 1)
#define DBGAPI_BPGRP_UM_COLORS          (UINT64_C(1) << 2)  /**< bg_rgb + fg_rgb */
#define DBGAPI_BPGRP_UM_PARENT          (UINT64_C(1) << 3)


/* ============================================================================
 * Event Viewer (mutant event-viewer, Vlna 1) - dbgapi parametry
 *
 * Paralelní k existujícím trace-suite a stack history kanálům. Capacity
 * a mask jsou uložené ve struct kvůli budoucímu rozšíření (= snadné
 * přidávat fieldy bez breakování ABI).
 *
 * Layout @c st_EVENTLOG_EVENT je veřejný součást API (24 B, viz
 * eventlog.h). Caller alokuje buffer ve své paměti, handler ho jen
 * vyplní.
 * ============================================================================ */

/**
 * @brief Parametr pro CMD_EVENTLOG_SET_CAPACITY.
 *
 * Caller předává požadovanou velikost ringu. Handler hodnotu interně
 * clampuje do @c [EVENTLOG_MIN_CAPACITY..EVENTLOG_MAX_CAPACITY] a
 * vrátí výslednou (post-clamp) hodnotu v @c capacity_after.
 *
 * @field capacity        (IN)  Požadovaná velikost ringu.
 * @field capacity_after  (OUT) Skutečně nastavená velikost.
 */
typedef struct st_DBGAPI_EVENTLOG_CAPACITY_PARAM
{
    uint32_t capacity;
    uint32_t capacity_after;
} st_DBGAPI_EVENTLOG_CAPACITY_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_IO_HISTORY_SET_CAPACITY.
 *
 * Caller předává požadovanou velikost ringu historie I/O. Handler ji
 * clampuje do @c [IO_HISTORY_MIN_CAPACITY..IO_HISTORY_MAX_CAPACITY]
 * (io_history.h), ring realokuje (předchozí události zahodí) a skutečnou
 * velikost vrátí v @c capacity_after. Pokud se ring nepodařilo alokovat,
 * je @c capacity_after = 0 a příkaz vrátí neúspěch.
 *
 * Struktura žije na zásobníku odesílatele; synchronní submit zaručuje,
 * že ji emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field capacity        (IN)  Požadovaná velikost ringu (počet událostí).
 * @field capacity_after  (OUT) Skutečně nastavená velikost (0 = alokace selhala).
 */
typedef struct st_DBGAPI_IO_HISTORY_CAPACITY_PARAM
{
    uint32_t capacity;
    uint32_t capacity_after;
} st_DBGAPI_IO_HISTORY_CAPACITY_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_BP_LOAD_FILE.
 *
 * Handler nahradí aktuální breakpointy, skupiny a $vars obsahem souboru
 * (breakpoints_load_from_filepath). Stávající data se smažou vždy, i když
 * soubor neexistuje nebo nejde přečíst (pak zůstane prázdný stav) -
 * stejná sémantika jako dřívější přímé volání z UI. Příkaz proto vrací
 * úspěch, kdykoli ho emu vlákno provedlo; výsledek načtení nehlásí.
 *
 * Struktura i řetězec žijí na zásobníku / v paměti odesílatele;
 * synchronní submit zaručuje, že je emu vlákno po dokončení příkazu už
 * nepoužije.
 *
 * @field filepath (IN) Cesta k souboru s breakpointy. NULL nebo prázdný
 *                      řetězec = výchozí soubor (g_breakpoints.default_file
 *                      vyhodnocený proti konfiguračnímu adresáři,
 *                      breakpoints_load_from_file). Ownership: volajícího.
 */
typedef struct st_DBGAPI_BP_LOAD_FILE_PARAM
{
    const char *filepath;
} st_DBGAPI_BP_LOAD_FILE_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_MHMAP_RESET_REGION.
 *
 * @field region_index (IN) Index regionu v tabulce mhmap_get_export_regions
 *                          (pořadí tabů okna Memory Heatmap). Index mimo
 *                          rozsah = příkaz selže (success=false), nic se
 *                          nemění.
 */
typedef struct st_DBGAPI_MHMAP_RESET_REGION_PARAM
{
    uint32_t region_index;
} st_DBGAPI_MHMAP_RESET_REGION_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_MHMAP_MERGE.
 *
 * Zdrojová mapa žije v paměti odesílatele (okno Memory Heatmap drží
 * importovaná data); synchronní submit zaručuje, že ji emu vlákno po
 * dokončení příkazu už nečte.
 *
 * @field src      (IN) Ukazatel na st_MHMAP se stejným layoutem jako
 *                      g_mhmap. Jen ke čtení, ownership: volajícího.
 * @field src_size (IN) Velikost @c src v bajtech; handler ji porovná se
 *                      sizeof(st_MHMAP) a při neshodě selže (ochrana proti
 *                      mapě z jiné architektury / verze).
 * @field op       (IN) Hodnota en_MHMAP_MERGE_OP (0 = ADD se saturací,
 *                      1 = SUB s ořezem na 0). Jiná hodnota = selhání.
 */
typedef struct st_DBGAPI_MHMAP_MERGE_PARAM
{
    const void *src;
    size_t      src_size;
    uint32_t    op;
} st_DBGAPI_MHMAP_MERGE_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_MEMMAP_SET.
 *
 * Handler na emu vlákně provede v tomto pořadí:
 *  1. g_memory.map = (g_memory.map & ~map_clear_mask) | map_set_mask,
 *  2. při dmd_write (jen MZ-800) gdg_debug_set_regDMD(dmd_value) - stejné
 *     vedlejší efekty GDG jako OUT (CEh): maska na bity 0-3, při změně
 *     aktualizace framebufferu, ctc82530_on_regDMD_changed() (GATE0 CTC0)
 *     a přepočet RAM fast-path; navíc proti OUT bez záznamu hwlog a bez
 *     HW event breakpointu "mode change" (zásah debuggeru není OUT
 *     programu),
 *  3. memory_reconnect_ram() - přepojení memram_read/write (memext)
 *     a na MZ-800 s MZ800EMU_CFG_RAM_FASTPATH přepočet fast-path
 *     tabulky CPU (mz800_ram_fastpath_rebuild),
 *  4. debugger_screen_refresh_if_enabled() - vynucený refresh obrazu,
 *     pokud je zapnuté "Auto refresh on edit".
 *
 * Operace (masky) místo celé nové hodnoty: bity, kterých se uživatel
 * nedotkl, zůstanou tak, jak je mezitím nastavilo emu vlákno (OUT / IN
 * E0-E6 mezi vykreslením okna a provedením příkazu).
 *
 * @field map_clear_mask (IN)  Bity g_memory.map k vynulování (0 = žádné;
 *                             0xFF = celá hodnota se nahradí map_set_mask).
 * @field map_set_mask   (IN)  Bity g_memory.map k nastavení (aplikuje se
 *                             po clear masce).
 * @field dmd_write      (IN)  true = nastavit DMD přes gdg_debug_set_regDMD().
 *                             Na jiné platformě než MZ-800 příkaz s
 *                             dmd_write=true selže a nic nezmění.
 * @field dmd_value      (IN)  Nová hodnota DMD (platí jen s dmd_write;
 *                             použijí se bity 0-3 jako u OUT CEh).
 * @field map_after      (OUT) g_memory.map po provedení.
 * @field dmd_after      (OUT) g_gdg.regDMD po provedení (MZ-800, dolních
 *                             8 bitů), jinde 0.
 */
typedef struct st_DBGAPI_MEMMAP_SET_PARAM
{
    uint8_t map_clear_mask;
    uint8_t map_set_mask;
    bool    dmd_write;
    uint8_t dmd_value;
    uint8_t map_after;
    uint8_t dmd_after;
} st_DBGAPI_MEMMAP_SET_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_IO_ACTIVITY_RESET_PORT.
 *
 * Volí, které sloty tabulky g_io_activity handler vynuluje. Okno I/O Ports
 * rozlišuje 8-bit porty katalogu (adresa <= 0FFh, aktivita se sčítá přes
 * všech 256 high-byte slotů) a 16-bit / MMIO porty (jeden slot podle bus
 * adresy).
 *
 * Struktura žije na zásobníku odesílatele; synchronní submit zaručuje,
 * že ji emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field port     (IN) Je-li @c is_8bit nenulové, low byte portu (horní
 *                 bajt se ignoruje) -> io_activity_reset_port_8bit().
 *                 Jinak plná 16-bit klíčová adresa slotu (bus adresa IORQ
 *                 nebo MMIO adresa 0E000h..0E008h) -> io_activity_reset_port().
 * @field is_8bit  (IN) 1 = 8-bit varianta (256 slotů), 0 = jeden slot.
 */
typedef struct st_DBGAPI_IO_ACTIVITY_RESET_PORT_PARAM
{
    uint16_t port;
    uint8_t  is_8bit;
} st_DBGAPI_IO_ACTIVITY_RESET_PORT_PARAM;

/**
 * @brief Parametr pro CMD_EVENTLOG_SET_MASK.
 *
 * @field mask  (IN) Nová bitmask povolených kategorií (bit i = kategorie i).
 */
typedef struct st_DBGAPI_EVENTLOG_MASK_PARAM
{
    uint64_t mask;
} st_DBGAPI_EVENTLOG_MASK_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_EVENTLOG_SET_MODE.
 *
 * Handler zapíše g_eventlog_config.mode a zavolá
 * eventlog_recompute_active(), který podle režimu a stavu okna Events
 * spustí / zastaví záznam (g_eventlog_active). Hodnota mimo
 * en_EVENTLOG_MODE se odmítne (příkaz selže, nic se nezmění).
 *
 * Struktura žije na zásobníku odesílatele; synchronní submit zaručuje,
 * že ji emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field mode          (IN)  Nový režim (en_EVENTLOG_MODE: 0 = OFF,
 *                            1 = WHEN_WINDOW_OPEN, 2 = ALWAYS).
 * @field active_after  (OUT) g_eventlog_active po přepočtu (0 / 1).
 */
typedef struct st_DBGAPI_EVENTLOG_MODE_PARAM
{
    uint32_t mode;
    uint32_t active_after;
} st_DBGAPI_EVENTLOG_MODE_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_EVENTLOG_IMPORT_FILE.
 *
 * Handler zavolá eventlog_import_from_file(path) na emu vlákně: validace
 * hlavičky, případné zvětšení ringu (eventlog_set_capacity), jinak
 * vyprázdnění, a fread záznamů přímo do ringu. Příkaz uspěje jen při
 * návratové hodnotě 0. Při chybě čtení záznamů loader ponechá v ringu
 * částečně načtená data (rc = -1, @c count_after > 0); při chybě hlavičky
 * zůstane ring beze změny.
 *
 * Struktura i řetězec žijí v paměti odesílatele; synchronní submit
 * zaručuje, že je emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field path            (IN)  Cesta k souboru (.evlog). NULL / prázdná
 *                              = příkaz selže. Ownership: volajícího.
 * @field rc              (OUT) Návratová hodnota eventlog_import_from_file
 *                              (0 OK, -1 chyba).
 * @field count_after     (OUT) Počet událostí v ringu po importu.
 * @field capacity_after  (OUT) Kapacita ringu po importu (import ji může
 *                              zvětšit).
 */
typedef struct st_DBGAPI_EVENTLOG_IMPORT_PARAM
{
    const char *path;
    int32_t rc;
    uint32_t count_after;
    uint32_t capacity_after;
} st_DBGAPI_EVENTLOG_IMPORT_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_EVENTLOG_TRIGGER_SET.
 *
 * Handler zavolá eventlog_trigger_set(kind, filter, name, &old_filter)
 * na emu vlákně. Při úspěchu (rq->success == true) převzal modul
 * eventlog_trigger @c filter a volající dostal v @c old_filter předchozí
 * filtr, který musí uvolnit eventlog_filter_free(). Při neúspěchu
 * (odmítnutí handlerem, timeout, plná fronta, ukončování) zůstává
 * @c filter volajícímu a @c old_filter se nemění - volající ho
 * inicializuje na NULL.
 *
 * Struktura i řetězec @c name žijí v paměti odesílatele; synchronní submit
 * zaručuje, že je emu vlákno po dokončení příkazu už nepoužije (jméno si
 * modul kopíruje).
 *
 * @field kind        (IN)  en_EVENTLOG_TRIGGER_KIND (0 = PAUSE, 1 = AUTOMARK).
 * @field filter      (IN)  Nový filtr z eventlog_filter_parse() splňující
 *                          eventlog_trigger_filter_is_armable(), nebo NULL
 *                          = vypnout trigger. Typ je opaque
 *                          st_EVENTLOG_FILTER* (void* kvůli závislostem
 *                          hlavičky).
 * @field name        (IN)  AUTOMARK: neprázdné jméno markeru (při filter
 *                          != NULL povinné). PAUSE: ignoruje se.
 * @field old_filter  (OUT) Předchozí filtr (st_EVENTLOG_FILTER*) nebo NULL;
 *                          vlastnictví přechází na volajícího.
 */
typedef struct st_DBGAPI_EVENTLOG_TRIGGER_PARAM
{
    uint32_t kind;
    void *filter;
    const char *name;
    void *old_filter;
} st_DBGAPI_EVENTLOG_TRIGGER_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_FREEZE_ADD a DBGAPI_CMD_FREEZE_REMOVE.
 *
 * Klíč (region_kind, sub_id, offset) odpovídá st_FREEZE_ENTRY
 * (freeze/freeze.h). ADD volá freeze_add() (existující záznam jen
 * aktualizuje hodnotu), REMOVE volá freeze_remove(). Příkaz uspěje
 * (rq->success) právě tehdy, když operace uspěla; výsledek je navíc
 * v @c result.
 *
 * Struktura žije na zásobníku odesílatele; synchronní submit zaručuje,
 * že ji emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field region_kind (IN)  en_REGION_KIND (dbgapi_regions.h).
 * @field sub_id      (IN)  Disambiguator banku / plane (0 u jednoduchých regionů).
 * @field offset      (IN)  Offset v rámci regionu.
 * @field value       (IN)  Zafrozená hodnota (jen ADD).
 * @field result      (OUT) Návratová hodnota freeze_add (false = tabulka
 *                          plná) / freeze_remove (false = záznam neexistoval).
 */
typedef struct st_DBGAPI_FREEZE_PARAM
{
    int32_t  region_kind;
    int32_t  sub_id;
    uint32_t offset;
    uint8_t  value;
    bool     result;
} st_DBGAPI_FREEZE_PARAM;

/**
 * @brief Jeden záznam výpisu DBGAPI_CMD_FREEZE_LIST.
 *
 * Kopie klíče a hodnoty st_FREEZE_ENTRY (freeze/freeze.h) bez závislosti
 * na hlavičce freeze.
 */
typedef struct st_DBGAPI_FREEZE_LIST_ITEM
{
    int32_t  region_kind;   /**< en_REGION_KIND. */
    int32_t  sub_id;        /**< Disambiguator banku / plane. */
    uint32_t offset;        /**< Offset v regionu. */
    uint8_t  value;         /**< Zafrozená hodnota. */
} st_DBGAPI_FREEZE_LIST_ITEM;

/**
 * @brief Parametr pro DBGAPI_CMD_FREEZE_LIST.
 *
 * Emu vlákno zkopíruje obsazené sloty tabulky v pořadí slotů. Struktura
 * žije u odesílatele (synchronní submit).
 *
 * @field items     (OUT) Záznamy, platných je @c out_count.
 * @field out_count (OUT) Počet záznamů (0..256).
 */
typedef struct st_DBGAPI_FREEZE_LIST_PARAM
{
    st_DBGAPI_FREEZE_LIST_ITEM items[256];
    uint32_t                   out_count;
} st_DBGAPI_FREEZE_LIST_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_MEMSEARCH_SAMPLE.
 *
 * Emu vlákno naplní @c sample přes memsearch_sample_fill(): každý span
 * dohledá podle (kind, sub_id) a zkopíruje bez vedlejšího efektu, číslo
 * snímku zapíše do sample->frame. Spany i vzorek alokuje odesílatel;
 * vzorek musí mít velikost rovnou součtu délek a @c span_count položek
 * příznaků.
 *
 * @field spans      (IN)  Pole st_MEMSEARCH_SPAN (memsearch/memsearch.h).
 * @field span_count (IN)  Počet spanů.
 * @field sample     (IN/OUT) st_MEMSEARCH_SAMPLE z memsearch_sample_new().
 *
 * Příkaz uspěje (rq->success), když parametry sedí; odpojený span je
 * úspěch s span_connected 0.
 */
typedef struct st_DBGAPI_MEMSEARCH_SAMPLE_PARAM
{
    const void *spans;
    uint32_t    span_count;
    void       *sample;
} st_DBGAPI_MEMSEARCH_SAMPLE_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_CALLSTACK_SET_ACTIVE.
 *
 * Handler zavolá callstack_set_active(active != 0) na emu vlákně (zapnutí
 * zaregistruje Z80 CALL/RET hooky a vyprázdní shadow stack, vypnutí hooky
 * odregistruje a shadow ponechá). Volání je idempotentní.
 *
 * Struktura žije na zásobníku odesílatele; synchronní submit zaručuje,
 * že ji emu vlákno po dokončení příkazu už nepoužije.
 *
 * @field active       (IN)  0 = vypnout, jinak zapnout.
 * @field active_after (OUT) g_callstack_active po provedení (0 / 1).
 */
typedef struct st_DBGAPI_CALLSTACK_SET_ACTIVE_PARAM
{
    uint8_t active;
    uint8_t active_after;
} st_DBGAPI_CALLSTACK_SET_ACTIVE_PARAM;

/**
 * @brief Parametr pro CMD_EVENTLOG_GET_EVENT.
 *
 * Caller předává logický index (0 = oldest) a alokovaný buffer pro
 * 24 B event záznam. Handler vyplní @c found = 1 a obsah @c event,
 * nebo @c found = 0 pokud @c idx >= count.
 *
 * @field idx     (IN)  Logický index v ringu.
 * @field found   (OUT) 1 = event nalezen, 0 = idx mimo rozsah.
 * @field event   (OUT) Vyplněný record (validní pokud found == 1).
 */
typedef struct st_DBGAPI_EVENTLOG_GET_EVENT_PARAM
{
    uint32_t idx;
    uint8_t  found;
    uint8_t  _pad[ 3 ];
    /* 24 B raw record - layout shodný s st_EVENTLOG_EVENT
     * (eventlog.h). Caller si může pole castnout, případně přečíst
     * jednotlivé bajty (offsety jsou stabilní součást API). */
    uint64_t pxclk_total;
    uint32_t screens_total;
    uint32_t pxclk_in_screen;
    uint8_t  category;
    uint8_t  subtype;
    uint16_t pc;
    uint32_t payload;
} st_DBGAPI_EVENTLOG_GET_EVENT_PARAM;

/**
 * @brief Parametr pro CMD_GET_CALLSTACK - snapshot shadow stacku + statistiky.
 *
 * Snapshot pattern: handler (= emu vlákno) alokuje pole entries přes
 * @c callstack_snapshot_get() (= g_malloc) a předá pointer + count zpět
 * caller-ovi. UI po vykreslení MUSÍ uvolnit pole přes
 * @c callstack_snapshot_free() (= g_free). Statistiky jsou kopírovány
 * inline do struct (= žádná dodatečná alokace).
 *
 * Ownership pravidla:
 *  - Při návratu z dbgapi_ui_submit_cmd_sync s success == true vlastní
 *    UI pointer @c entries (i pokud count == 0 -> entries == NULL).
 *  - UI MUSÍ entries uvolnit přes callstack_snapshot_free, ne přes
 *    g_free / free přímo. (Implementace dnes interně volá g_free; helper
 *    chrání před změnou alokátoru v budoucnu.)
 *  - Při success == false handler garantuje entries == NULL a count == 0.
 *
 * @field entries  (OUT) Pole zkopírovaných entries (callee-allocated).
 *                       NULL pokud count == 0 nebo při chybě.
 * @field count    (OUT) Počet entries (0..CALLSTACK_MAX_DEPTH).
 * @field stats    (OUT) Statistiky (current_depth, max_depth_reached,
 *                       divergence_count, sp_swap_count, overflow_count).
 *                       Layout shodný s st_CALLSTACK_STATS - typu-pun přes
 *                       int/uint32_t pole.
 * @field active     (OUT) g_callstack_active snapshot (= UI sync s checkboxem).
 * @field cycles_now (OUT) cpu->total_cycles v okamžiku snapshotu. UI pak
 *                         spočítá Cyc-in = cycles_now - entry.cycles_at_entry
 *                         (= reálné cycles uvnitř každého frame). 0 pokud
 *                         g_mzarch_main.cpu == NULL.
 */
typedef struct st_DBGAPI_CALLSTACK_GET_PARAM
{
    /* OUT: pointer na pole struktur st_CALLSTACK_ENTRY (callstack.h).
     * Typován jako void* aby dbgapi_cmdrq.h nemusel includovat
     * callstack.h (= cyklická závislost prevence). Caller cast na
     * st_CALLSTACK_ENTRY*. */
    void   *entries;
    int     count;
    /* Inline statistiky (= layout st_CALLSTACK_STATS): */
    int     current_depth;
    int     max_depth_reached;
    uint32_t divergence_count;    /* total = trampoline + longjmp + mismatch */
    uint32_t diverg_trampoline;
    uint32_t diverg_longjmp;
    uint32_t diverg_mismatch;
    uint32_t sp_swap_count;
    uint32_t overflow_count;
    uint32_t stack_discard_count;
    uint8_t active;
    uint8_t _pad[ 3 ];
    uint64_t cycles_now;
} st_DBGAPI_CALLSTACK_GET_PARAM;


/**
 * @brief Payload pro DBGAPI_CMD_GET_PROFILER.
 *
 * Sync handler v EMU vlákně alokuje pole entries přes
 * profiler_snapshot_get (callee-allocated, g_malloc). Caller (UI)
 * vlastní vrácený pointer a po dokončení renderování ho MUSÍ
 * uvolnit zpětnou cestou (= zrekonstruovat st_PROF_SNAPSHOT z
 * entries + entry_count a zavolat profiler_snapshot_free).
 *
 * Statistiky kopírujeme inline (= žádná dodatečná alokace nad
 * rámec entries pole). Layout zbývajících polí kopíruje
 * st_PROF_STATS (profiler.h) bez entry_count (= ten je už
 * vyjádřený dedikovaným fieldem entry_count nahoře).
 *
 * @field entries     (OUT) Pole st_PROF_ENTRY (callee-allocated).
 *                          NULL pokud entry_count == 0 nebo při chybě.
 *                          Typován void* aby dbgapi_cmdrq.h nemusel
 *                          includovat profiler.h (prevence cyklické
 *                          závislosti). Caller cast na st_PROF_ENTRY*.
 * @field entry_count (OUT) Počet entries (0..N).
 * @field active             (OUT) g_profiler_active snapshot (= UI sync s
 *                          checkboxem).
 * @field total_cycles_64    (OUT) 64-bit extended cycles counter od resetu.
 * @field total_calls        (OUT) Celkový počet on_enter eventů.
 * @field irq_entries        (OUT) Z toho IRQ accept events.
 * @field unmatched_returns  (OUT) DIVERGENT exit nebo pop nad prázdným.
 * @field max_depth_reached  (OUT) Nejvyšší g_prof_depth od resetu.
 * @field overflow_count     (OUT) Push pokus nad PROFILER_MAX_DEPTH.
 */
typedef struct st_DBGAPI_PROFILER_GET_PARAM
{
    /* OUT: pointer na pole st_PROF_ENTRY (profiler.h). Typován void*
     * aby dbgapi_cmdrq.h nemusel includovat profiler.h
     * (prevence cyklické závislosti). Caller cast na st_PROF_ENTRY*. */
    void   *entries;
    int     entry_count;
    /* Inline statistiky (= layout st_PROF_STATS bez entry_count): */
    uint8_t  active;
    uint8_t  _pad[ 7 ];
    uint64_t total_cycles_64;
    uint64_t total_calls;
    uint32_t irq_entries;
    uint32_t unmatched_returns;
    uint32_t max_depth_reached;
    uint32_t overflow_count;
} st_DBGAPI_PROFILER_GET_PARAM;


/**
 * @brief Payload pro DBGAPI_CMD_PROFILER_SET_ACTIVE.
 *
 * Sync handler v EMU vlákně volá profiler_set_active(p->active != 0).
 * V handleru je volání bezpečné (= safe-point, listener slot
 * manipulace mimo hot path).
 *
 * @field active (IN) 0 = vypnout profiler, !=0 = zapnout.
 */
typedef struct st_DBGAPI_PROFILER_SET_ACTIVE_PARAM
{
    uint8_t  active;        /**< IN: 0/1 = vypnout/zapnout profiler. */
    uint8_t  _pad[ 7 ];     /**< Padding (zarovnání na 8 bajtů). */
} st_DBGAPI_PROFILER_SET_ACTIVE_PARAM;


/**
 * @brief Payload pro DBGAPI_CMD_PROFILER_EXPORT (mutant mcp-server V1.A.7).
 *
 * Sync handler v EMU vlákně volá profiler_export_to_file. Export je
 * čistě read-only nad agregátorem (= snapshot + format-specific writer),
 * takže nezávisí na paused state a může běžet i během run.
 *
 * Formáty (= @c format hodnoty):
 *   - 0 = CSV (UTF-8, '\n' line ending, locale-safe číselné formátování,
 *         header row + jedna entry per řádek)
 *   - 1 = JSON (objekt s `stats` agregovanými countery + `entries` polem)
 *
 * @field filepath  (IN) Cílová cesta. NULL nebo prázdný řetězec = chyba.
 *                       Caller vlastní řetězec - handler ho jen čte.
 * @field format    (IN) 0 = CSV, 1 = JSON. Jiná hodnota → handler vrátí
 *                       chybu (= rq->success = false, result = -2).
 * @field result    (OUT) 0 = success; -1 = open/write chyba (errno čitelný
 *                       hned po návratu); -2 = neplatný format / parametry;
 *                       -3 = alokační chyba snapshot.
 * @field entry_count (OUT) Počet zapsaných entries (0..N).
 */
typedef struct st_DBGAPI_PROFILER_EXPORT_PARAM
{
    const char *filepath;   /**< IN: cílová cesta. */
    int         format;     /**< IN: 0=CSV, 1=JSON. */
    int         result;     /**< OUT: výsledek (viz výše). */
    int         entry_count;/**< OUT: počet zapsaných entries. */
    int         _pad;       /**< Padding (zarovnání). */
} st_DBGAPI_PROFILER_EXPORT_PARAM;


/**
 * @brief Payload pro DBGAPI_CMD_SNAPSHOT_SAVE_FILE / SAVE_BUFFER /
 *        LOAD_FILE / LOAD_BUFFER (mutant mcp-server V1.A.1).
 *
 * Sdílená struktura pro všechny 4 snapshot příkazy. Rozlišení file vs
 * buffer dělá handler v dbgapi.c podle CMD, nikoliv přes pole struktury.
 *
 * @field filepath    (IN) Cesta k .mzs souboru. Význam:
 *                          - SAVE_FILE/LOAD_FILE: povinný non-NULL.
 *                          - SAVE_BUFFER/LOAD_BUFFER: ignorován (může být NULL).
 *                          Ownership: ukazatel patří volajícímu, handler
 *                          ho nesmí uvolnit.
 * @field description (IN) Popis snapshotu vložený do metadat. Pouze pro
 *                          SAVE_*. Smí být NULL (= prázdný popis).
 *                          Ownership: volajícího.
 * @field buffer      (IN/OUT) Buffer s .mzs daty.
 *                          - SAVE_BUFFER (OUT): handler alokuje přes
 *                            g_malloc / g_free-compatible alokátor a uloží
 *                            sem ukazatel. Volající uvolní přes g_free.
 *                            Pokud handler selže, *buffer = NULL.
 *                          - LOAD_BUFFER (IN): non-NULL, ukazatel na .mzs
 *                            data v paměti, vlastnictví volajícího.
 *                          - SAVE_FILE/LOAD_FILE: nepoužívá se (NULL).
 * @field buffer_size (IN/OUT) Velikost dat v buffer.
 *                          - SAVE_BUFFER (OUT): handler vyplní; 0 při chybě.
 *                          - LOAD_BUFFER (IN): povinná velikost dat.
 *                          - SAVE_FILE/LOAD_FILE: nepoužívá se (0).
 * @field result      (OUT) Návratový kód z snapshot.h API (cast int z
 *                          en_SNAPSHOT_RESULT). 0 = SNAPSHOT_OK.
 *                          Caller ho může zobrazit klientovi jako detail.
 *
 * @note Všechny snapshot operace vyžadují pauzu emulátoru (= vrátí
 *       SNAPSHOT_ERR_NOT_PAUSED jinak). MCP dispatch volá tento příkaz
 *       skrz dbgapi_ui_submit_cmd_sync, tedy z UI vlákna - emu vlákno
 *       handler zpracuje v safe-pointu.
 */
typedef struct st_DBGAPI_SNAPSHOT_PARAM
{
    const char *filepath;     /**< IN: cesta k .mzs souboru (file varianty). */
    const char *description;  /**< IN: popis (jen save), může být NULL. */
    uint8_t    *buffer;       /**< IN/OUT: buffer s .mzs daty (buffer varianty). */
    size_t      buffer_size;  /**< IN/OUT: velikost buffer v bajtech. */
    int         result;       /**< OUT: en_SNAPSHOT_RESULT (0 = OK). */
} st_DBGAPI_SNAPSHOT_PARAM;


/**
 * @brief Jedna položka v out array pro DBGAPI_CMD_SYMBOL_LOOKUP a
 *        DBGAPI_CMD_SYMBOL_LIST (mutant mcp-server V1.A.2).
 *
 * Caller alokuje pole st_DBGAPI_SYMBOL_ENTRY[out_max] a předá ho přes
 * st_DBGAPI_SYMBOL_PARAM::out_entries. Handler vyplní out_count položek.
 *
 * @field addr     CPU 16-bit adresa (sym_db ji ukládá jako uint32_t,
 *                  ale wire-level API limituje na 0..65535).
 * @field name     Heap kopie jména symbolu (g_strdup). Caller uvolňuje
 *                  přes g_free po zpracování.
 * @field comment  Heap kopie komentáře (g_strdup), nebo NULL pokud
 *                  symbol komentář nemá. Caller uvolňuje přes g_free.
 * @field source   Hodnota en_SYM_SOURCE (0=SJASMPLUS, 1=NOI, 2=MAP,
 *                  3=LBL). Pro user-added symbols vždy 3 (LBL).
 */
typedef struct st_DBGAPI_SYMBOL_ENTRY
{
    uint16_t  addr;
    char     *name;
    char     *comment;
    uint8_t   source;
    uint8_t   _pad[ 7 ];
} st_DBGAPI_SYMBOL_ENTRY;


/**
 * @brief Payload pro DBGAPI_CMD_SYMBOL_ADD / REMOVE / LOOKUP / LIST
 *        (mutant mcp-server V1.A.2).
 *
 * Sdílená struktura pro všechny 4 symbol příkazy. Rozlišení akce dělá
 * handler v dbgapi.c podle CMD, ne přes pole struktury. Reálné sym_db
 * API (sym_db_add_user_label / sym_db_remove_user_label / lookup_by_name
 * / lookup_by_addr / iter_init+next) pracuje vždy s SYM_SOURCE_LBL při
 * user-driven modifikacích - parametr `kind` z MCP wire je echo-only,
 * neovlivňuje storage.
 *
 * @field addr        (IN) CPU 16-bit adresa.
 *                       - ADD: cílová adresa pro nový symbol.
 *                       - REMOVE: použito pokud name == NULL (= by addr).
 *                       - LOOKUP: použito pokud name == NULL (= by addr).
 *                       - LIST: ignoruje se.
 * @field name        (IN) Jméno symbolu (heap, ownership volajícího).
 *                       - ADD: povinné, non-NULL.
 *                       - REMOVE: pokud non-NULL, remove by name; jinak
 *                         remove by addr.
 *                       - LOOKUP: pokud non-NULL, lookup by name; jinak
 *                         lookup by addr.
 *                       - LIST: ignoruje se.
 * @field comment     (IN) Komentář (může být NULL). Jen pro ADD.
 * @field prefix      (IN) Prefix filter pro LIST (NULL nebo "" = vše).
 * @field out_entries (OUT) Pole, do kterého handler zapíše výsledky pro
 *                       LOOKUP (max 1 záznam) a LIST (až out_max záznamů).
 *                       Caller alokuje, handler vyplní out_count položek.
 *                       Položky vlastní heap stringy (name, comment) -
 *                       caller je uvolní přes g_free.
 * @field out_max     (IN) Velikost pole out_entries (počet slotů).
 * @field out_count   (OUT) Počet skutečně vyplněných záznamů (0..out_max).
 *                       Pro LOOKUP s nenalezeným symbolem = 0.
 * @field source      (OUT) Echo en_SYM_SOURCE pro úspěšný ADD (= vždy
 *                       SYM_SOURCE_LBL = 3); pro ostatní akce nepoužívá.
 *
 * @note Threading: handler běží v emu vlákně, sym_db API je single-thread
 *       (UI vlákno), ale v MCP cestě je emu vlákno bouncováno na safe-point
 *       takže sym_db volání je bezpečné (= žádné souběžné UI volání během
 *       safe-pointu).
 */
typedef struct st_DBGAPI_SYMBOL_PARAM
{
    uint16_t                addr;
    const char             *name;
    const char             *comment;
    const char             *prefix;
    st_DBGAPI_SYMBOL_ENTRY *out_entries;
    size_t                  out_max;
    size_t                  out_count;
    uint8_t                 source;
    uint8_t                 _pad[ 7 ];
} st_DBGAPI_SYMBOL_PARAM;


/**
 * @brief Parametr pro CMD_STEP_OUT (V1.A.3 mcp-server mutant).
 *
 * Handler v emu vláknu vyhledá top frame v shadow callstacku, získá
 * z něj return_addr (= adresa, kam se RET vrátí), nastaví temporary
 * breakpoint a spustí run-to. Asynchronní: po úspěchu emu běží a
 * klient pollí get_state.
 *
 * Status kódy:
 *  - 0 = OK (success=true, temp BP nastaven, emu poběží)
 *  - 1 = callstack tracking neaktivní (g_callstack_active == 0)
 *  - 2 = callstack prázdný (current_depth == 0, "jsme v main")
 *  - 3 = emu už běží (caller musí dřív pause)
 *  - 4 = vnitřní chyba snapshot alokace
 *
 * @field max_cycles    (IN)  Informativní timeout v T-states (V1.A.3
 *                            ne-enforced; pro budoucí rozšíření).
 * @field return_addr   (OUT) Adresa cílového RET (validní jen pokud
 *                            status == 0).
 * @field status        (OUT) Diagnostický kód (viz výše).
 * @field run_seq       (OUT) Číslo spuštěného běhu (validní jen pokud
 *                            status == 0, run_control/run_log.h).
 */
typedef struct st_DBGAPI_STEP_OUT_PARAM
{
    uint32_t max_cycles;
    uint16_t return_addr;
    uint8_t  status;
    uint8_t  _pad[ 1 ];
    uint64_t run_seq;
} st_DBGAPI_STEP_OUT_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_IO_READ a DBGAPI_CMD_IO_WRITE.
 *
 * Mutant mcp-server V1.A.5: chip-level fault injection.
 *
 * @field port  16bit Z80 I/O adresa (= bus low byte typicky kóduje port).
 * @field value (IN pro WRITE, OUT pro READ) - 8bit hodnota.
 *
 * @invariant Side effecty na chipech (PSG, FDC, GDG, PIO, CTC) probíhají
 *            přesně jak by je vyvolala instrukce Z80 IN/OUT v EMU vlákně.
 */
typedef struct st_DBGAPI_IO_PARAM
{
    uint16_t port;
    uint8_t  value;
    uint8_t  _pad[ 1 ];
} st_DBGAPI_IO_PARAM;


/** @brief Nejvíc kódů v jednom DBGAPI_CMD_UNICARD_RKEY (víc, než pojme fronta kteréhokoli firmwaru). */
#define DBGAPI_UNICARD_RKEY_MAX 256

/**
 * @brief Parametr pro DBGAPI_CMD_UNICARD_RKEY: fronta vzdálených kláves karty Unicard.
 *
 * Emu vlákno zavolá unicard_rkey_shell(): s `clear` frontu nejdřív
 * vyprázdní, pak vloží `count` kódů z `codes`, dokud je ve frontě místo
 * (jako příkazy `KEY CLR` a `KEY hh ...` shellu karty). Stejný parametr
 * má DBGAPI_CMD_UNICARD_RKEY_STATUS (čtení): ten `clear` a `count` před
 * voláním vynuluje a jen vrátí stav fronty, takže není zásahem do stroje
 * (záznam vstupů ho neukládá, revize stavu se nezvedne). `rq->success` je
 * false, když karta není připojená nebo její firmware frontu nemá (`status`).
 *
 * @invariant `count` <= DBGAPI_UNICARD_RKEY_MAX.
 */
typedef struct st_DBGAPI_UNICARD_RKEY_PARAM
{
    uint8_t  clear;                            /**< IN: 1 = nejdřív vyprázdnit frontu. */
    uint16_t count;                            /**< IN: počet kódů v `codes`. */
    uint8_t  codes[ DBGAPI_UNICARD_RKEY_MAX ]; /**< IN: kódy kláves v pořadí vložení. */
    int      status;                           /**< OUT: en_UNICARD_RKEY (0 = provedeno). */
    uint16_t added;                            /**< OUT: kolik kódů fronta přijala. */
    uint16_t queued;                           /**< OUT: kolik kódů ve frontě čeká po operaci. */
    uint16_t capacity;                         /**< OUT: délka fronty firmwaru. */
} st_DBGAPI_UNICARD_RKEY_PARAM;


/**
 * @brief Jeden soubor ve výpisu DBGAPI_CMD_QD_DIR (podle st_QD_DIR_ENTRY).
 */
typedef struct st_DBGAPI_QD_DIR_FILE
{
    uint32_t          index;                           /**< pořadí souboru od 0 */
    st_QD_FILE_HEADER hdr;                             /**< hlavička souboru (vynulovaná s QD_DIR_F_HEADER_KIND) */
    char              name[MZF_FNAME_UTF8_BUF_SIZE];   /**< jméno do 0Dh, Sharp MZ ASCII (EU) převedené do UTF-8 */
    uint32_t          body_size;                       /**< délka dat těla (0 bez těla) */
    uint8_t           body_flag;                       /**< příznak bloku těla */
    uint16_t          flags;                           /**< QD_DIR_F_* */
} st_DBGAPI_QD_DIR_FILE;


/**
 * @brief Parametr pro DBGAPI_CMD_QD_DIR: výpis souborů na disku v hlavní mechanice Quick Disku.
 *
 * Emu vlákno vezme obraz mechaniky v režimu MZ-1F11 (typ IMAGE) včetně
 * neuložených změn (qdisk_card_medium_copy(): proud MZQ, nebo soubor QDF
 * vložený jako stopa, st_QDISK::track) a rozebere ho
 * knihovnou qd (qd_dir_open(), qd_dir_space()). Bez obrazu nebo při chybě
 * rozboru je `err` neprázdný a výpis prázdný.
 *
 * Vlastnictví: `files` alokuje emu vlákno (g_malloc), uvolní volající g_free().
 * @invariant `files` != NULL právě když `n_files` > 0.
 */
typedef struct st_DBGAPI_QD_DIR_PARAM
{
    char      err[160];          /**< OUT: anglický popis, proč výpis není ("" = výpis platí). */
    int       from_qdf;          /**< OUT: 1 = médium je soubor QDF vložený jako stopa. */
    uint32_t  size;              /**< OUT: délka obrazu v mechanice (u QDF celý soubor s hlavičkou). */
    char      filename[1024];    /**< OUT: cesta k vloženému obrazu. */
    uint8_t   count_invalid;     /**< OUT: počet je lichý nebo větší než QD_COUNT_MAX. */
    uint32_t  n_protected;       /**< OUT: chráněné bloky za rozsahem počtu. */
    st_QD_CHECK check;           /**< OUT: kontrola stopy (qd_layout_check()). */
    int       has_space;         /**< OUT: 1 = `space` platí (qd_dir_space() uspěl). */
    st_QD_DIR_SPACE space;       /**< OUT: volné místo. */
    uint32_t  n_files;           /**< OUT: počet souborů. */
    st_DBGAPI_QD_DIR_FILE *files;/**< OUT: soubory v pořadí na disku (g_malloc). */
} st_DBGAPI_QD_DIR_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_QD_SAVE_AS: kopie obrazu do nového souboru.
 *
 * Emu vlákno zavolá qdisk_save_image_as(); výsledek a zprávu o převodu
 * vrátí v OUT polích (význam jako st_QDISK_SAVE_AS_RESULT).
 * `rq->success` je true jen při `rc` == 0.
 */
typedef struct st_DBGAPI_QD_SAVE_AS_PARAM
{
    char     path[1024];        /**< IN: cesta k novému souboru v UTF-8. */
    int      format;            /**< IN: en_QD_FORMAT (QD_FORMAT_MZQ, QD_FORMAT_QDF). */
    int      rc;                /**< OUT: en_QDISK_SAVE_AS; 1 = Quick Disk v sestavě není. */
    char     err[256];          /**< OUT: anglický popis chyby ("" při úspěchu). */
    uint32_t size;              /**< OUT: bajtů zapsaných do souboru. */
    int      from_qdf;          /**< OUT: 1 = médium je soubor QDF vložený jako stopa. */
    int      has_report;        /**< OUT: 1 = `report` platí. */
    int      lossy;             /**< OUT: 1 = qd_conv_report_lossy(). */
    st_QD_CONV_REPORT report;   /**< OUT: zpráva o převodu (jen při formátu cíle jiném než formát média). */
} st_DBGAPI_QD_SAVE_AS_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_QD_NEW_IMAGE: nový soubor obrazu Quick Disku.
 *
 * Emu vlákno zavolá qdisk_create_image_kind_ex() (bez dialogu); mechanika
 * ani vložený obraz se nemění, nový obraz se nevkládá.
 * `rq->success` je true jen při `rc` == 0.
 */
typedef struct st_DBGAPI_QD_NEW_IMAGE_PARAM
{
    char     path[1024];        /**< IN: cesta k novému souboru v UTF-8. */
    int      qdf;               /**< IN: 1 = QDF, 0 = MZQ. */
    int      formatted;         /**< IN: 1 = naformátovaný (jako QF monitoru), 0 = prázdná stopa. */
    int      rc;                /**< OUT: 0 = vytvořen; -1 = chyba; -2 = soubor používá médium; 1 = Quick Disk v sestavě není. */
    char     err[256];          /**< OUT: anglický popis chyby ("" při úspěchu). */
} st_DBGAPI_QD_NEW_IMAGE_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_IRQ_INJECT.
 *
 * Mutant mcp-server V1.A.5: fault injection. Force maskable IRQ jako by
 * ho vyvolal hw zdroj. Pokud `vector_valid != 0`, použije se `vector` pro
 * IM0/IM2 (= z80_irq(cpu, vector)); jinak default IRQ s callbackem
 * intread_cb (= z80_int(cpu)).
 *
 * @field source       Textový label zdroje (jen audit logy, ne enforce).
 *                     Vlastní caller; handler ho nevolá ani neuvolňuje.
 * @field vector       8bit IM2 vektor (jen pokud vector_valid != 0).
 * @field vector_valid 0 = bez vektoru (default intread_cb), 1 = použij `vector`.
 */
typedef struct st_DBGAPI_IRQ_INJECT_PARAM
{
    const char *source;
    uint8_t     vector;
    uint8_t     vector_valid;
    uint8_t     _pad[ 2 ];
} st_DBGAPI_IRQ_INJECT_PARAM;


/* ============================================================================
 * Mutant mcp-server V1.A.6 - Watch + CDL Tools payload struktury
 * ============================================================================ */


/**
 * @brief Mód watch řádku pro DBGAPI_CMD_WATCH_ADD.
 *
 * Mapování 1:1 na watch.h en_WATCH_MODE (= explicit hodnoty stabilní,
 * dbgapi_cmdrq.h neincluduje watch.h aby šel zkompilovat i v testu bez
 * debuggeru).
 */
typedef enum en_DBGAPI_WATCH_MODE
{
    DBGAPI_WATCH_MODE_ADDRESS = 0,     /**< Literal addr + type (legacy L0/L1) */
    DBGAPI_WATCH_MODE_EXPR_SCALAR = 1, /**< Výraz -> int32 scalar */
    DBGAPI_WATCH_MODE_EXPR_DEREF  = 2, /**< Výraz -> uint16 addr, read podle type */
} en_DBGAPI_WATCH_MODE;


/**
 * @brief Typ hodnoty watch (mapování na watch.h en_WATCH_TYPE).
 *
 * Stabilní enum hodnoty (stejné jako watch.h). Defaultem je U8 (= 0).
 */
typedef enum en_DBGAPI_WATCH_TYPE
{
    DBGAPI_WATCH_TYPE_U8 = 0,
    DBGAPI_WATCH_TYPE_I8 = 1,
    DBGAPI_WATCH_TYPE_U16LE = 2,
    DBGAPI_WATCH_TYPE_U16BE = 3,
    DBGAPI_WATCH_TYPE_I16LE = 4,
    DBGAPI_WATCH_TYPE_I16BE = 5,
    DBGAPI_WATCH_TYPE_U32LE = 6,
    DBGAPI_WATCH_TYPE_U32BE = 7,
    DBGAPI_WATCH_TYPE_I32LE = 8,
    DBGAPI_WATCH_TYPE_I32BE = 9,
    DBGAPI_WATCH_TYPE_BIT = 10,
    DBGAPI_WATCH_TYPE_ASCII = 11,
    DBGAPI_WATCH_TYPE_MZASCII = 12,
    DBGAPI_WATCH_TYPE_BYTES = 13,
} en_DBGAPI_WATCH_TYPE;


/**
 * @brief Parametr pro DBGAPI_CMD_WATCH_ADD.
 *
 * Vstup:
 *   - mode: ADDRESS/EXPR_SCALAR/EXPR_DEREF
 *   - name: volitelné jméno (NULL nebo prázdné = anonymní)
 *   - addr: jen pro mode=ADDRESS (jinak ignorováno)
 *   - expr_text: jen pro mode=EXPR_* (jinak NULL)
 *   - type: typ hodnoty (default U8)
 *
 * Výstup:
 *   - out_index: index nově přidaného řádku (0..count-1) nebo -1 při chybě
 *
 * Vlastnictví: caller vlastní `name` a `expr_text` (handler si dělá vlastní
 * g_strdup kopii uvnitř watch storage).
 */
typedef struct st_DBGAPI_WATCH_ADD_PARAM
{
    en_DBGAPI_WATCH_MODE mode;
    const char          *name;
    uint16_t             addr;
    uint8_t              _pad1[ 2 ];
    const char          *expr_text;
    en_DBGAPI_WATCH_TYPE type;
    int                  out_index;
} st_DBGAPI_WATCH_ADD_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_WATCH_REMOVE.
 *
 * Lze odebrat buď přes `name` (= match první watch řádek s tímto jménem),
 * nebo přes `index` přímo. Pokud `name != NULL`, handler ho vyhledá a
 * naplní `index`. Pokud `name == NULL`, použije se `index` přímo.
 *
 * @field name        Jméno watche (NULL = použij index).
 * @field index       Index řádku (0..count-1), -1 = nenalezeno.
 * @field out_removed 1 = OK, 0 = nenalezeno / out-of-range.
 */
typedef struct st_DBGAPI_WATCH_REMOVE_PARAM
{
    const char *name;
    int         index;
    int         out_removed;
} st_DBGAPI_WATCH_REMOVE_PARAM;


/**
 * @brief Jeden záznam výstupu pro DBGAPI_CMD_WATCH_LIST.
 *
 * Stringy `name`, `expr_text` a `value_str` jsou heap-allocated (g_strdup),
 * caller (= dispatch handler) je MUSÍ uvolnit přes g_free před návratem.
 */
typedef struct st_DBGAPI_WATCH_LIST_ENTRY
{
    int                  index;
    char                *name;        /**< Heap kopie (g_strdup) nebo NULL. */
    en_DBGAPI_WATCH_MODE mode;
    en_DBGAPI_WATCH_TYPE type;
    uint16_t             addr;
    uint8_t              _pad[ 2 ];
    char                *expr_text;   /**< Heap kopie nebo NULL. */
    char                *value_str;   /**< Formátovaná hodnota (vždy non-NULL). */
} st_DBGAPI_WATCH_LIST_ENTRY;


/**
 * @brief Parametr pro DBGAPI_CMD_WATCH_LIST.
 *
 * Caller alokuje pole `out_entries` o velikosti `out_max`; handler vyplní
 * první `out_count` polí. Pokud `out_count == out_max`, mohly být další
 * řádky odříznuty (= caller by měl velikost zvětšit).
 *
 * Stringy uvnitř `out_entries[i]` jsou g_strdup kopie - caller je MUSÍ
 * uvolnit přes g_free.
 */
typedef struct st_DBGAPI_WATCH_LIST_PARAM
{
    st_DBGAPI_WATCH_LIST_ENTRY *out_entries;
    int                         out_max;
    int                         out_count;
} st_DBGAPI_WATCH_LIST_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_WATCH_EVAL.
 *
 * Dva režimy:
 *   1. Eval existujícího watche přes `name` nebo `index` (expr_text == NULL):
 *      přečte aktuální hodnotu a vyplní `out_value_str`.
 *   2. Ad-hoc eval výrazu: `expr_text != NULL`, parsuje + vyhodnotí výraz
 *      bez perzistentního přidání. `name` a `index` se ignorují.
 *
 * Výstup `out_value_str` je heap-alokovaný (g_strdup), caller MUSÍ uvolnit.
 * `out_value_int` je raw int32 výsledek (pro EXPR_SCALAR / EXPR_DEREF deref
 * read).
 */
typedef struct st_DBGAPI_WATCH_EVAL_PARAM
{
    const char *name;
    int         index;
    const char *expr_text;
    int32_t     out_value_int;
    char       *out_value_str;
    char       *out_error;          /**< Heap chybová hláška (NULL pokud OK). */
} st_DBGAPI_WATCH_EVAL_PARAM;


/** @brief Velikost bufferu chybové hlášky Test Eval (včetně nuly). */
#define DBGAPI_BP_TEST_EVAL_ERR_MAX 128

/**
 * @brief Parametr pro DBGAPI_CMD_BP_TEST_EVAL (Test Eval editačního panelu BP).
 *
 * Emu vlákno výraz rozparsuje a vyhodnotí s kontextem
 * breakpoints_fill_global_ctx() (registry, InsnPC, Cycle, Frame, FrameCycle,
 * Scanline, BankPC), `self_id = -1` a `no_side_effects = true`: `[addr]!`
 * čte jako `[addr]` (bez MEM_R BP), `port[N]!` jako `port[N]` (sonda bez
 * vedlejšího efektu). Kontext zásahu (`Address`, `Value`, `Is*`) zůstává
 * nulový.
 *
 * Vlastnictví: `expr_text` patří volajícímu a musí žít do dokončení
 * příkazu (synchronní submit). Výstupy jsou přímo ve struktuře, nic se
 * nealokuje.
 *
 * @invariant Po dokončení příkazu: `out_ok == true` => `out_error` je
 *            prázdný řetězec; `out_ok == false` => `out_error` nese hlášku
 *            parseru (anglicky) a `out_value` je 0.
 */
typedef struct st_DBGAPI_BP_TEST_EVAL_PARAM
{
    const char *expr_text;                          /**< Vstup: výraz (NULL nebo "" = chyba parseru). */
    bool        out_ok;                             /**< Výstup: výraz rozparsován a vyhodnocen. */
    int32_t     out_value;                          /**< Výstup: výsledek (0 při chybě). */
    char        out_error[DBGAPI_BP_TEST_EVAL_ERR_MAX]; /**< Výstup: hláška parseru, při úspěchu "". */
} st_DBGAPI_BP_TEST_EVAL_PARAM;


/**
 * @brief Stav historie instrukcí k řádkům z DBGAPI_CMD_HISTORY_GET.
 */
typedef struct st_DBGAPI_HISTORY_INFO
{
    unsigned position;  /**< Výstup: g_debugger_history.position (nejnovější řádek po maskování). */
    bool     recording; /**< Výstup: historie se právě nahrává (TEST_DEBUGGER_CPUHIST_ACTIVE). */
} st_DBGAPI_HISTORY_INFO;


/**
 * @brief Parametr pro DBGAPI_CMD_CDL_EXPORT.
 *
 * @field meta_path  Cílová cesta k meta JSON souboru. Region soubory
 *                   `*_bus.cdl`, `*_ram.cdl` atd. budou vytvořeny v
 *                   parent adresáři s prefixem odvozeným z basename.
 *                   Pokud parent adresář neexistuje, vytvoří se přes
 *                   g_mkdir_with_parents.
 * @field out_result 0 = OK, -1 = I/O chyba.
 * @field out_region_count Počet exportovaných region souborů (informativní).
 * @field out_error  Důvod chyby (anglicky) nebo NULL; vlastní volající
 *                   (g_free()). Volající ho před odesláním nastaví na NULL,
 *                   neprovedený příkaz ho nemění.
 */
typedef struct st_DBGAPI_CDL_EXPORT_PARAM
{
    const char *meta_path;
    int         out_result;
    int         out_region_count;
    char       *out_error;
} st_DBGAPI_CDL_EXPORT_PARAM;


/**
 * @brief Výběr trace-suite kanálu pro DBGAPI_CMD_TRACE_*.
 *
 * Identifikuje, na který trace subsystém se lifecycle příkaz aplikuje.
 * Mapování string -> enum dělá dispatch vrstva (mcp/dispatch.c).
 */
typedef enum en_DBGAPI_TRACE_CHANNEL
{
    DBGAPI_TRACE_CHANNEL_CPUTRACK = 0,  /**< CPU instrukční tracking (cputrack). */
    DBGAPI_TRACE_CHANNEL_IORQLOG,       /**< I/O port log (iorqlog). */
    DBGAPI_TRACE_CHANNEL_INTLOG,        /**< Interrupt/PIO log (intlog). */
    DBGAPI_TRACE_CHANNEL_HWLOG,         /**< HW signál log (hwlog). */
    DBGAPI_TRACE_CHANNEL_MARKLOG,       /**< Značky z akce `mark` v BP (marklog). */
    /** Ring Event Vieweru - jen čtení (DBGAPI_CMD_TRACE_SNAPSHOT); lifecycle
     *  příkazy TRACE_START/STOP/RESET/SAVE ho odmítnou (Event Viewer má
     *  vlastní eventlog_start/stop/clear). */
    DBGAPI_TRACE_CHANNEL_EVENTLOG,
    /** Ring záznamu zápisů do paměti (ramlog) - jen čtení (DBGAPI_CMD_TRACE_SNAPSHOT);
     *  ovládá ho DBGAPI_CMD_RAMLOG. */
    DBGAPI_TRACE_CHANNEL_RAMLOG,
    /** Ring výstupu akcí BP (bplog) - jen čtení (DBGAPI_CMD_TRACE_SNAPSHOT);
     *  vyčištění DBGAPI_CMD_BPLOG. */
    DBGAPI_TRACE_CHANNEL_BPLOG,
} en_DBGAPI_TRACE_CHANNEL;


/**
 * @brief Parametr pro DBGAPI_CMD_TRACE_{START,STOP,RESET,SAVE}.
 *
 * @field channel  Cílový trace kanál (cputrack/iorqlog/intlog/hwlog/marklog).
 * @field path     Cílová cesta segmentu pro TRACE_SAVE (NULL = jen flush+
 *                 restart na stávající dir/name). Ignorováno u START/STOP/RESET.
 * @field regs     Jen TRACE_START kanálu cputrack: -1 = beze změny (volba
 *                 z konfigurace), 0/1 = formát v2 / v3 s registry pro nový
 *                 segment. Běží-li už záznam v jiném formátu, příkaz selže
 *                 s @c out_result @ref DBGAPI_TRACE_ERR_REGS_RUNNING (data
 *                 běžícího segmentu se nepřepíšou). Odesílatel pole musí
 *                 nastavit (agregát s .regs = -1).
 * @field out_result  Výstup: 0 = OK, -1 = chyba (např. restart writeru selhal),
 *                 DBGAPI_TRACE_ERR_REGS_RUNNING = viz @c regs.
 *
 * @invariant @c channel musí být platná en_DBGAPI_TRACE_CHANNEL hodnota;
 *            dispatch vrstva odmítne neznámý channel string jako INVALID_PARAMS.
 */
typedef struct st_DBGAPI_TRACE_PARAM
{
    en_DBGAPI_TRACE_CHANNEL channel;
    const char             *path;
    int                     regs;
    int                     out_result;
} st_DBGAPI_TRACE_PARAM;

/** @brief out_result TRACE_START: cputrack už nahrává v jiném formátu (regs). */
#define DBGAPI_TRACE_ERR_REGS_RUNNING ( -2 )


/**
 * @brief Parametr pro DBGAPI_CMD_TRACE_SNAPSHOT (mcp-trace-read).
 *
 * Handler v emu vlákně pořídí snímek segmentu kanálu
 * (tlog_writer_read_snapshot()) s kopií záznamů z RAM bufferu pro rozsah
 * `[from_seq, from_seq + count)`, nejvýš `max_copy_bytes`. `count = 0`
 * vrátí jen metadata (stav kanálu).
 *
 * @field channel          Kanál Trace Suite.
 * @field from_seq         První požadovaný záznam.
 * @field count            Počet požadovaných záznamů (0 = jen metadata).
 * @field max_copy_bytes   Strop kopie z RAM bufferu.
 * @field want_time        cputrack: spočítat `out_ram_prefix_t`.
 * @field out              Snímek (vlastní volající, uvolní
 *                         tlog_read_snapshot_clear()).
 * @field out_pc_range_full cputrack: nahrávací filtr PC pokrývá celý
 *                         prostor 0000h-FFFFh (jen pak sedí součet časů).
 * @field out_ram_prefix_t cputrack s `want_time`: součet `t_std + wait_clk`
 *                         záznamů RAM bufferu před `out.ram_copy_seq` (od
 *                         začátku RAM chunku), v T-stavech.
 * @field out_cpu_divider  Takty GDG na T-stav CPU (převod času cputrack).
 * @field out_has_initial_regs cputrack: od startu emulátoru vznikl segment
 *                         a @c out_initial_regs platí.
 * @field out_initial_regs cputrack: počáteční stav CPU posledního segmentu
 *                         (= `initial_regs` manifestu).
 * @field out_initial_q    cputrack: registr Q v okamžiku startu segmentu.
 * @field out_ok           false = neznámý kanál nebo selhání alokace.
 */
typedef struct st_DBGAPI_TRACE_SNAPSHOT_PARAM
{
    en_DBGAPI_TRACE_CHANNEL channel;
    uint64_t                from_seq;
    uint64_t                count;
    size_t                  max_copy_bytes;
    bool                    want_time;
    st_TLOG_READ_SNAPSHOT   out;
    bool                    out_pc_range_full;
    uint64_t                out_ram_prefix_t;
    unsigned                out_cpu_divider;
    bool                    out_has_initial_regs;
    st_CPUTRACK_REGS        out_initial_regs;
    uint8_t                 out_initial_q;
    bool                    out_ok;
} st_DBGAPI_TRACE_SNAPSHOT_PARAM;

/** @brief Maximální délka jména symbolu v st_DBGAPI_SYMBOL_HIT (vč. NUL). */
#define DBGAPI_SYMBOL_HIT_NAME_MAX 48

/**
 * @brief Nejbližší symbol na adrese <= addr (výsledek TRACE_RESOLVE).
 *
 * @field name    Jméno symbolu, "" = žádný symbol na adrese <= addr.
 * @field offset  addr - adresa symbolu (0 = symbol přímo na addr).
 */
typedef struct st_DBGAPI_SYMBOL_HIT
{
    char     name[ DBGAPI_SYMBOL_HIT_NAME_MAX ];
    uint32_t offset;
} st_DBGAPI_SYMBOL_HIT;

/** @brief Maximální délka jména značky v DBGAPI_CMD_TRACE_RESOLVE (vč. NUL, = MARKLOG_NAME_MAX). */
#define DBGAPI_MARKER_NAME_MAX 64

/** @brief Velikost textu detailu události Event Vieweru v DBGAPI_CMD_TRACE_RESOLVE (vč. NUL). */
#define DBGAPI_EVENT_TEXT_MAX 128

/**
 * @brief Parametr pro DBGAPI_CMD_TRACE_RESOLVE (mcp-trace-read).
 *
 * Všechna pole vlastní volající. Kterákoli z obou částí může být prázdná
 * (n_addrs nebo n_markers 0).
 *
 * @field addrs        Pole adres (CPU pohled, banka 0).
 * @field n_addrs      Počet adres.
 * @field out_syms     Výstup n_addrs položek: nejbližší symbol na adrese <= addrs[i].
 * @field marker_ids   Pole id značek marklog.
 * @field n_markers    Počet id.
 * @field out_markers  Výstup n_markers jmen ("" = neznámé id).
 * @field events       Pole n_events 32B událostí Event Vieweru (st_EVENTLOG_EVENT).
 * @field n_events     Počet událostí.
 * @field out_event_texts Výstup n_events textů detailu (eventlog_decode_detail).
 */
typedef struct st_DBGAPI_TRACE_RESOLVE_PARAM
{
    const uint16_t       *addrs;
    size_t                n_addrs;
    st_DBGAPI_SYMBOL_HIT *out_syms;
    const uint16_t       *marker_ids;
    size_t                n_markers;
    char                (*out_markers)[ DBGAPI_MARKER_NAME_MAX ];
    const uint8_t        *events;
    size_t                n_events;
    char                (*out_event_texts)[ DBGAPI_EVENT_TEXT_MAX ];
} st_DBGAPI_TRACE_RESOLVE_PARAM;


/** @brief Operace příkazu DBGAPI_CMD_RAMLOG. */
typedef enum en_DBGAPI_RAMLOG_OP
{
    DBGAPI_RAMLOG_OP_START = 0,  /**< ramlog_hook_start(cfg): nový záznam (předchozí data uvolní). */
    DBGAPI_RAMLOG_OP_STOP,       /**< ramlog_hook_stop(): konec záznamu, data zůstanou. */
    DBGAPI_RAMLOG_OP_CLEAR,      /**< ramlog_clear(): vyprázdnit, nový segment. */
    DBGAPI_RAMLOG_OP_STATUS,     /**< Jen stav. */
    DBGAPI_RAMLOG_OP_WHO_WROTE,  /**< Poslední zapisovatel a historie buněk (CPU adresa nebo buňka). */
    DBGAPI_RAMLOG_OP_WRITERS,    /**< Souhrn zapisovatelů rozsahu (CPU adresy záznamů nebo buňky prostoru). */
    DBGAPI_RAMLOG_OP_RECENT,     /**< Nejnovější záznamy (okno RAM Write Log). */
} en_DBGAPI_RAMLOG_OP;

/** @brief Jedna buňka odpovědi DBGAPI_RAMLOG_OP_WHO_WROTE. */
typedef struct st_DBGAPI_RAMLOG_CELL
{
    uint8_t space;            /**< en_RAMLOG_SPACE. */
    uint32_t offset;          /**< Offset v prostoru. */
    bool has_plane;           /**< Plán grafické VRAM MZ-800. */
    uint8_t plane;            /**< Plán 0-3. */
    bool has_last;            /**< Mapa zná posledního zapisovatele. */
    st_RAMLOG_MAPENT last;    /**< Poslední zapisovatel z mapy. */
    size_t n_recs;            /**< Počet záznamů historie (v out_recs od indexu cell * limit). */
} st_DBGAPI_RAMLOG_CELL;

/**
 * @brief Parametr pro DBGAPI_CMD_RAMLOG.
 *
 * Výstupní pole out_recs / out_seqs (RAMLOG_TARGETS_MAX * limit položek)
 * a out_writers (limit položek) alokuje volající, jen pro operaci, která je
 * plní. Handler vždy vyplní out_status a out_error.
 *
 * @invariant rq->success == false <=> out_error != "".
 */
typedef struct st_DBGAPI_RAMLOG_PARAM
{
    en_DBGAPI_RAMLOG_OP op;       /**< IN: operace. */
    st_RAMLOG_CONFIG cfg;         /**< IN (START): parametry záznamu. */
    bool by_cpu;                  /**< IN (WHO_WROTE / WRITERS): true = CPU adresa, false = buňka prostoru. */
    bool by_region;               /**< IN (WHO_WROTE, jen když !by_cpu): buňka podle regionu Memory Browseru. */
    int region_kind;              /**< IN (by_region): en_REGION_KIND (dbgapi_regions.h). */
    int region_sub;               /**< IN (by_region): sub_id regionu. */
    uint32_t region_off;          /**< IN (by_region): offset v regionu. */
    uint16_t cpu_from;            /**< IN: CPU adresa (WHO_WROTE) / začátek rozsahu (WRITERS). */
    uint16_t cpu_to;              /**< IN (WRITERS): konec CPU rozsahu. */
    uint8_t space;                /**< IN: prostor (by_cpu == false). */
    uint32_t off_from;            /**< IN: offset buňky / začátek rozsahu. */
    uint32_t off_to;              /**< IN (WRITERS): konec rozsahu. */
    size_t limit;                 /**< IN: nejvýš záznamů na buňku / zapisovatelů. */
    bool include_unchanged;       /**< IN: i záznamy nezměněné / potlačené. */
    st_RAMLOG_REC *out_recs;      /**< OUT (WHO_WROTE): historie buněk, od nejnovějšího; (RECENT): nejnovější záznamy. */
    uint64_t *out_seqs;           /**< OUT (WHO_WROTE / RECENT): seq záznamů out_recs. */
    size_t out_n_recs;            /**< OUT (RECENT): zapsaných záznamů. */
    st_RAMLOG_WRITER *out_writers; /**< OUT (WRITERS): zapisovatelé. */
    unsigned out_n_cells;         /**< OUT (WHO_WROTE): počet buněk. */
    st_DBGAPI_RAMLOG_CELL out_cells[ 4 ]; /**< OUT (WHO_WROTE): buňky (= RAMLOG_TARGETS_MAX). */
    bool out_mmio;                /**< OUT (WHO_WROTE): CPU adresa je mapovaný port. */
    size_t out_n_writers;         /**< OUT (WRITERS): zapsaných. */
    size_t out_total_writers;     /**< OUT (WRITERS): všech odlišných. */
    st_RAMLOG_STATUS out_status;  /**< OUT: stav po operaci. */
    char out_error[ 128 ];        /**< OUT: anglický text chyby, "" = OK. */
} st_DBGAPI_RAMLOG_PARAM;


/** @brief Operace příkazu DBGAPI_CMD_BPLOG. */
typedef enum en_DBGAPI_BPLOG_OP
{
    DBGAPI_BPLOG_OP_CLEAR = 0,   /**< bplog_clear(): vyprázdnit ring, nový segment. */
    DBGAPI_BPLOG_OP_STATUS,      /**< Jen stav. */
} en_DBGAPI_BPLOG_OP;

/**
 * @brief Parametr pro DBGAPI_CMD_BPLOG.
 *
 * Handler vždy vyplní out_status (stav po provedení operace).
 */
typedef struct st_DBGAPI_BPLOG_PARAM
{
    en_DBGAPI_BPLOG_OP op;        /**< IN: operace. */
    st_BPLOG_STATUS out_status;   /**< OUT: stav ringu. */
} st_DBGAPI_BPLOG_PARAM;


/** @brief Operace příkazu DBGAPI_CMD_COVERAGE. */
typedef enum en_DBGAPI_COVERAGE_OP
{
    DBGAPI_COVERAGE_OP_START = 0, /**< coverage_hook_start(cfg, reset): spustit sběr (callbacky, maska háčků). */
    DBGAPI_COVERAGE_OP_STOP,      /**< coverage_hook_stop(): zastavit sběr, data zůstanou. */
    DBGAPI_COVERAGE_OP_RESET,     /**< coverage_reset(): smazat data, sběr běží dál, pokud běžel. */
    DBGAPI_COVERAGE_OP_MARK,      /**< coverage_mark(): nová epocha (out_epoch). */
    DBGAPI_COVERAGE_OP_STATUS,    /**< Jen stav. */
    DBGAPI_COVERAGE_OP_SNAPSHOT,  /**< Kopie bitmap, epoch a jednotek do snap (čtení dat). */
} en_DBGAPI_COVERAGE_OP;

/**
 * @brief Parametr pro DBGAPI_CMD_COVERAGE.
 *
 * Handler vždy vyplní out_status (stav po operaci) a out_error.
 *
 * @invariant rq->success == false <=> out_error != "".
 */
typedef struct st_DBGAPI_COVERAGE_PARAM
{
    en_DBGAPI_COVERAGE_OP op;          /**< IN: operace. */
    st_COVERAGE_CONFIG cfg;            /**< IN (START): nastavení sběru. */
    bool reset;                        /**< IN (START): začít s prázdnými daty. */
    st_COVERAGE_SNAPSHOT *snap;        /**< IN (SNAPSHOT): cíl kopie (coverage_snapshot_take()), strukturu alokuje volající, pole units uvolní coverage_snapshot_clear(). */
    bool snap_without_units;           /**< IN (SNAPSHOT): true = bez jednotek úrovně detail (jen stav, bitmapy, epochy; okna GUI). */
    uint32_t out_epoch;                /**< OUT (MARK): nová epocha. */
    st_COVERAGE_STATUS out_status;     /**< OUT: stav po operaci. */
    char out_error[ 128 ];             /**< OUT: chyba v angličtině ("" = OK). */
} st_DBGAPI_COVERAGE_PARAM;


/**
 * @brief Operace příkazu DBGAPI_CMD_VIDEOREC (MCP `videorec_*`).
 */
typedef enum en_DBGAPI_VIDEOREC_OP
{
    DBGAPI_VIDEOREC_OP_START = 0, /**< videorec_request_start(): cesta + volitelný auto-stop po N snímcích. */
    DBGAPI_VIDEOREC_OP_STOP,      /**< videorec_request_stop() (čekající start zruší). */
    DBGAPI_VIDEOREC_OP_PAUSE,     /**< Record-pause: toggle nebo explicitní stav (videorec_request_pause_set()). */
    DBGAPI_VIDEOREC_OP_MARKER,    /**< videorec_request_marker() s popiskem. */
    DBGAPI_VIDEOREC_OP_STATUS,    /**< Jen souhrnný stav (bez požadavku). */
    DBGAPI_VIDEOREC_OP_TIMEBASE,  /**< videorec_request_timebase(): časová základna emulated / realtime (Task 18). */
} en_DBGAPI_VIDEOREC_OP;

/** @brief Výsledek DBGAPI_CMD_VIDEOREC: operace provedena (požadavek přijat). */
#define DBGAPI_VIDEOREC_RESULT_OK          0
/** @brief Výsledek DBGAPI_CMD_VIDEOREC: chyba (text v out_error, např. platforma bez celého počtu vzorků na snímek, soubor nelze vytvořit). */
#define DBGAPI_VIDEOREC_RESULT_FAILED      ( -1 )
/** @brief Výsledek DBGAPI_CMD_VIDEOREC: operace vyžaduje běžící nahrávání (stop/pauza/marker bez nahrávání). */
#define DBGAPI_VIDEOREC_RESULT_NOT_RUNNING ( -2 )

/** @brief Velikost bufferů cest v st_DBGAPI_VIDEOREC_PARAM (vč. NUL; shodná s videorec.h). */
#define DBGAPI_VIDEOREC_PATH_MAX 1024
/** @brief Velikost textových bufferů v st_DBGAPI_VIDEOREC_PARAM (vč. NUL; shodná s st_VIDEOREC_EVENT::text). */
#define DBGAPI_VIDEOREC_TEXT_MAX 256

/**
 * @brief Parametr pro DBGAPI_CMD_VIDEOREC.
 *
 * Vstupní pole vyplní volající (MCP dispatch) podle `op`; ostatní vstupy se
 * ignorují. Výstupní pole (`out_*`) vyplní handler na emu vlákně vždy - i při
 * chybě operace - aktuálním souhrnným stavem (videorec_get_status(),
 * poslední událost videorec_get_event(), videorec_get_last_error()).
 * Struktura je záměrně bez závislosti na videorec.h (dispatch test build ji
 * nevidí); enum hodnoty jsou kopie čísel en_VIDEOREC_STATE / en_VIDEOREC_EVENT.
 *
 * Ownership: řetězce `path` a `label` vlastní volající a musí platit po dobu
 * synchronního submitu; handler si je zkopíruje. Výstupní buffery jsou
 * součástí struktury.
 *
 * @invariant Výstupní řetězce jsou po návratu handleru ukončené nulou.
 * @invariant `out_result != DBGAPI_VIDEOREC_RESULT_OK` <=> `rq->success == false`.
 */
typedef struct st_DBGAPI_VIDEOREC_PARAM
{
    /* --- vstup --- */
    en_DBGAPI_VIDEOREC_OP op; /**< IN: operace. */
    const char *path;         /**< IN (START): cílový .avi; NULL nebo "" = vygenerované jméno ve výchozím adresáři. */
    uint64_t    frames;       /**< IN (START): auto-stop po tolika zapsaných snímcích (0 = bez limitu). */
    int         paused;       /**< IN (PAUSE): -1 = toggle, 0 = nahrávat, 1 = record-pause. */
    const char *label;        /**< IN (MARKER): popisek; NULL nebo "" = "Marker at frame N". */
    int         timebase;     /**< IN (TIMEBASE): 0 = emulated, 1 = realtime (en_VIDEOREC_TIMEBASE). */

    /* --- výstup: výsledek operace --- */
    int     out_result;                              /**< OUT: DBGAPI_VIDEOREC_RESULT_*. */
    char    out_error[ DBGAPI_VIDEOREC_TEXT_MAX ];   /**< OUT: anglický text chyby operace ("" při úspěchu). */
    uint8_t out_start_cancelled;                     /**< OUT (STOP): 1 = stop zrušil čekající (nezpracovaný) start. */
    char    out_label[ DBGAPI_VIDEOREC_TEXT_MAX ];   /**< OUT (MARKER): skutečně použitý popisek. */

    /* --- výstup: souhrnný stav po operaci --- */
    uint8_t  out_supported;                          /**< OUT: 1 = platforma podporuje záznam (všechny platformy). */
    int      out_state;                              /**< OUT: en_VIDEOREC_STATE (0 = IDLE, 1 = RECORDING, 2 = PAUSED). */
    uint8_t  out_start_pending;                      /**< OUT: 1 = start přijat, čeká na nejbližší konec snímku. */
    uint64_t out_frames;                             /**< OUT: počet snímků nahrávky (0 bez nahrávání). */
    unsigned out_fps;                                /**< OUT: snímková frekvence nahrávky (snímků za sekundu). */
    unsigned out_segment;                            /**< OUT: pořadové číslo aktuálního segmentu od 1 (0 bez nahrávání). */
    uint8_t  out_segment_open;                       /**< OUT: 1 = segment otevřený (0 během record-pause). */
    uint64_t out_bytes;                              /**< OUT: bajty AVI partů běžící nebo poslední session. */
    unsigned out_parts;                              /**< OUT: počet AVI partů běžící nebo poslední session. */
    int      out_retake_mode;                        /**< OUT: en_VIDEOREC_RETAKE (0 = OFF, 1 = DISCARD, 2 = SEAM) - běžící session, bez nahrávání nastavení pro příští start. */
    char     out_path[ DBGAPI_VIDEOREC_PATH_MAX ];   /**< OUT: cesta prvního AVI partu (běžící, čekající nebo poslední session; "" = žádná). */
    char     out_last_error[ DBGAPI_VIDEOREC_TEXT_MAX ]; /**< OUT: poslední chyba modulu (videorec_get_last_error(); "" = žádná). */
    int      out_timebase;                           /**< OUT: požadovaná časová základna (en_VIDEOREC_TIMEBASE: 0 = emulated, 1 = realtime) - běžící session, bez nahrávání nastavení pro příští start. */
    int      out_timebase_effective;                 /**< OUT: skutečná časová základna (0 / 1; bez nahrávání 0). */
    int      out_rt_activity;                        /**< OUT: en_VIDEOREC_RT_ACTIVITY (0 = off, 1 = live, 2 = frozen, 3 = skipping). */

    /* --- výstup: poslední událost (videorec_get_event()) --- */
    uint32_t out_event_seq;                          /**< OUT: pořadové číslo poslední události (0 = žádná). */
    int      out_event_kind;                         /**< OUT: en_VIDEOREC_EVENT (1 = STARTED, 2 = SAVED, 3 = FAILED, 4 = RETAKE, 5 = SEAM). */
    uint64_t out_event_frame;                        /**< OUT: index / počet snímků události (význam podle druhu). */
    char     out_event_path[ DBGAPI_VIDEOREC_PATH_MAX ]; /**< OUT: cesta nahrávky u STARTED/SAVED/FAILED, jinak "". */
    char     out_event_text[ DBGAPI_VIDEOREC_TEXT_MAX ]; /**< OUT: anglický text události. */
} st_DBGAPI_VIDEOREC_PARAM;


/**
 * @brief Operace příkazu DBGAPI_CMD_SCREENSHOT_SERIES (MCP `screenshot_series_*`).
 */
typedef enum en_DBGAPI_SCREENSHOT_SERIES_OP
{
    DBGAPI_SCREENSHOT_SERIES_OP_START = 0, /**< screenshot_series_start() s `params`. */
    DBGAPI_SCREENSHOT_SERIES_OP_STOP,      /**< screenshot_series_stop(). */
    DBGAPI_SCREENSHOT_SERIES_OP_STATUS,    /**< Jen stav. */
} en_DBGAPI_SCREENSHOT_SERIES_OP;

/** @brief Výsledek DBGAPI_CMD_SCREENSHOT_SERIES: operace provedena. */
#define DBGAPI_SCREENSHOT_SERIES_RESULT_OK          0
/** @brief Výsledek DBGAPI_CMD_SCREENSHOT_SERIES: start selhal (text v out_error). */
#define DBGAPI_SCREENSHOT_SERIES_RESULT_FAILED      ( -1 )
/** @brief Výsledek DBGAPI_CMD_SCREENSHOT_SERIES: stop bez běžící série. */
#define DBGAPI_SCREENSHOT_SERIES_RESULT_NOT_RUNNING ( -2 )

/**
 * @brief Parametr pro DBGAPI_CMD_SCREENSHOT_SERIES.
 *
 * `params` vyplní volající jen pro START. Handler vždy vyplní `out_result`,
 * `out_error` a `out_status` (stav po operaci).
 *
 * @invariant `out_result != DBGAPI_SCREENSHOT_SERIES_RESULT_OK` <=> `rq->success == false`.
 */
typedef struct st_DBGAPI_SCREENSHOT_SERIES_PARAM
{
    en_DBGAPI_SCREENSHOT_SERIES_OP op;          /**< IN: operace. */
    st_SCREENSHOT_SERIES_PARAMS params;         /**< IN (START): parametry série. */
    int  out_result;                            /**< OUT: DBGAPI_SCREENSHOT_SERIES_RESULT_*. */
    char out_error[ SCREENSHOT_SERIES_TEXT_MAX ]; /**< OUT: anglický text chyby ("" při úspěchu). */
    st_SCREENSHOT_SERIES_STATUS out_status;     /**< OUT: stav série po operaci. */
} st_DBGAPI_SCREENSHOT_SERIES_PARAM;


/**
 * @brief Operace příkazu DBGAPI_CMD_PROFILER_PC (MCP `profiler_pc_*`, GUI záložka Per PC).
 */
typedef enum en_DBGAPI_PROFILER_PC_OP
{
    DBGAPI_PROFILER_PC_OP_START = 0, /**< profiler_pc_set_active(true); s `reset` nejdřív vynuluje. */
    DBGAPI_PROFILER_PC_OP_STOP,      /**< profiler_pc_set_active(false), data zůstanou. */
    DBGAPI_PROFILER_PC_OP_RESET,     /**< profiler_pc_reset(). */
    DBGAPI_PROFILER_PC_OP_GET,       /**< Souhrn + nejvýše `rows_max` řádků do `rows`. */
    DBGAPI_PROFILER_PC_OP_EXPORT,    /**< profiler_pc_export_csv() do `path`. */
    DBGAPI_PROFILER_PC_OP_BITMAP,    /**< profiler_pc_get_bitmap() do `bitmap`. */
} en_DBGAPI_PROFILER_PC_OP;

/** @brief Nejvíc řádků, které vrací jeden GET přes MCP. */
#define DBGAPI_PROFILER_PC_ROWS_MAX 1000
/** @brief Velikost bufferu na název symbolu v řádku (delší název se zkrátí). */
#define DBGAPI_PROFILER_PC_SYM_MAX  48

/**
 * @brief Řádek výsledku GET: data adresy a nejbližší symbol.
 *
 * Symbol se vyplní jen při `with_symbols` (MCP); GUI si symboly dohledává
 * samo v UI vlákně.
 */
typedef struct st_DBGAPI_PROFILER_PC_ROW
{
    st_PROFILER_PC_ROW r;                         /**< Data adresy. */
    char     symbol[ DBGAPI_PROFILER_PC_SYM_MAX ]; /**< Nejbližší symbol na adrese <= pc (CPU pohled), "" = žádný. */
    uint32_t sym_offset;                          /**< pc - adresa symbolu (0 = symbol přímo na pc). */
} st_DBGAPI_PROFILER_PC_ROW;

/**
 * @brief Parametr pro DBGAPI_CMD_PROFILER_PC.
 *
 * Handler vždy vyplní `out_summary` (stav po operaci) a `out_error`.
 *
 * @par Vlastnictví
 * `rows`, `path` a `bitmap` vlastní volající; handler do `rows` a `bitmap`
 * jen zapisuje.
 *
 * @invariant rq->success == false <=> out_error != "" nebo chybí parametr.
 */
typedef struct st_DBGAPI_PROFILER_PC_PARAM
{
    en_DBGAPI_PROFILER_PC_OP op;   /**< IN: operace. */
    bool     reset;                /**< IN (START): vynulovat data před startem. */
    en_PROFILER_PC_SORT sort;      /**< IN (GET, EXPORT): řazení. */
    uint16_t lo;                   /**< IN (GET): nejnižší adresa. */
    uint16_t hi;                   /**< IN (GET): nejvyšší adresa (včetně). */
    bool     with_symbols;         /**< IN (GET): vyplnit symbol v řádcích. */
    st_DBGAPI_PROFILER_PC_ROW *rows; /**< IN (GET): pole na řádky, nebo NULL. */
    size_t   rows_max;             /**< IN (GET): kapacita `rows`. */
    const char *path;              /**< IN (EXPORT): cílový CSV soubor. */
    uint8_t *bitmap;               /**< IN (BITMAP): buffer PROFILER_PC_BITMAP_BYTES bajtů; NULL = chyba. */
    size_t   out_total;            /**< OUT (GET): adres s vykonáním v rozsahu. */
    size_t   out_written;          /**< OUT (GET): zapsaných řádků; (EXPORT): řádků v CSV. */
    st_PROFILER_PC_SUMMARY out_summary; /**< OUT: souhrn po operaci. */
    char     out_error[ 256 ];     /**< OUT: anglický text chyby, "" = OK. */
} st_DBGAPI_PROFILER_PC_PARAM;


/**
 * @brief Operace příkazu DBGAPI_CMD_AUDIO_CAPTURE (MCP `audio_capture_*`).
 */
typedef enum en_DBGAPI_AUDIO_CAPTURE_OP
{
    DBGAPI_AUDIO_CAPTURE_OP_START = 0, /**< audio_capture_start() s `params`. */
    DBGAPI_AUDIO_CAPTURE_OP_STOP,      /**< audio_capture_stop(). */
    DBGAPI_AUDIO_CAPTURE_OP_STATUS,    /**< Jen stav. */
} en_DBGAPI_AUDIO_CAPTURE_OP;

/**
 * @brief Parametr pro DBGAPI_CMD_AUDIO_CAPTURE.
 *
 * `params` vyplní volající jen pro START. Handler vždy vyplní `out_error`
 * a `out_status` (stav po operaci).
 *
 * @invariant rq->success == false <=> out_error != "".
 */
typedef struct st_DBGAPI_AUDIO_CAPTURE_PARAM
{
    en_DBGAPI_AUDIO_CAPTURE_OP op;            /**< IN: operace. */
    st_AUDIO_CAPTURE_PARAMS params;           /**< IN (START): parametry zachycení. */
    char out_error[ AUDIO_CAPTURE_TEXT_MAX ]; /**< OUT: anglický text chyby ("" při úspěchu). */
    st_AUDIO_CAPTURE_STATUS out_status;       /**< OUT: stav po operaci. */
} st_DBGAPI_AUDIO_CAPTURE_PARAM;


/**
 * @brief Lifecycle operace nad trace kanálem.
 *
 * Sdílené jádro pro DBGAPI_CMD_TRACE_* handlery i pro forwarding z BP-action
 * DSL (trace_start/stop/save). Hodnoty 1:1 odpovídají příslušným
 * DBGAPI_CMD_TRACE_* příkazům - viz @ref dbgapi_trace_lifecycle.
 */
typedef enum en_DBGAPI_TRACE_OP
{
    DBGAPI_TRACE_OP_START = 0,  /**< Mode kanálu na ALWAYS + recompute (analogie cdl_start). */
    DBGAPI_TRACE_OP_STOP,       /**< Mode kanálu na OFF + recompute. */
    DBGAPI_TRACE_OP_RESET,      /**< fn_reset + flush/restart segmentu na stávající dir/name. */
    DBGAPI_TRACE_OP_SAVE,       /**< Uložit/přesměrovat segment na @p path (NULL = jen flush+restart). */
} en_DBGAPI_TRACE_OP;


/**
 * @brief Provede lifecycle operaci nad jedním trace-suite kanálem.
 *
 * Sdílené jádro extrahované z DBGAPI_CMD_TRACE_* handlerů (0017 FÁZE 1),
 * aby tutéž logiku mohl beze změny chování volat i BP-action DSL forwarding
 * (trace_start/stop/save). Mapuje kanál na deskriptor (mode pole + reset/save
 * funkce) a podle @p op:
 *   - START/STOP: nastaví mode kanálu (ALWAYS/OFF) a triggerne
 *     @c mzarch_platform_fn_debugger_state_changed (recompute všech kanálů +
 *     swap CPU callbacků), analogicky @c mhmap_set_mode.
 *   - RESET: zavolá fn_reset (pokud existuje) + fn_save(NULL) (flush+restart).
 *   - SAVE: zavolá fn_save(@p path).
 *
 * @param channel  Cílový trace kanál (musí být platná en_DBGAPI_TRACE_CHANNEL).
 * @param op       Lifecycle operace.
 * @param path     Cesta pro SAVE (NULL = jen flush+restart); ignorováno
 *                 u START/STOP/RESET.
 * @return 0 při úspěchu; -1 při neznámém kanálu nebo selhání save/restart
 *         writeru.
 *
 * Side effects: mění mode kanálu, swapuje CPU debug callbacky, zapisuje
 * trace segment soubory na disk. Threading: musí běžet na EMU vlákně
 * (mutuje emu stav). Volá se z dbgapi dispatch i z bp_action_execute.
 */
extern int dbgapi_trace_lifecycle ( en_DBGAPI_TRACE_CHANNEL channel,
                                    en_DBGAPI_TRACE_OP op,
                                    const char *path );

/**
 * @brief Nahrává trace kanál (mode jiný než OFF)?
 *
 * @param channel Kanál trace-suite (cputrack, iorqlog, intlog, hwlog, marklog).
 * @return true = mode kanálu není TLOG_MODE_OFF; false u vypnutého kanálu
 *         a u kanálu bez lifecycle (eventlog, ramlog, zvukové kanály).
 * Threading: emu vlákno (čte mode kanálu bez zámku).
 */
extern bool dbgapi_trace_channel_recording ( en_DBGAPI_TRACE_CHANNEL channel );


/**
 * @brief Identifikátor slotu pro Media Tools (mutant mcp-server V1.B.1).
 *
 * Whitelistované hodnoty - dispatch v dbgapi.c mapuje na konkrétní hw API.
 * Hodnoty MUSÍ odpovídat stringům v MCP JSON payloadu (= validace probíhá
 * v MCP dispatch.c před vložením do fronty).
 */
typedef enum en_DBGAPI_MEDIA_SLOT
{
    DBGAPI_MEDIA_SLOT_NONE = 0,   /**< Neuvedeno (pro LOAD_MZF / LOAD_BINARY / STATE). */
    DBGAPI_MEDIA_SLOT_CMT,        /**< CMT pásek. */
    DBGAPI_MEDIA_SLOT_FDC0_FD0,   /**< Primární FDC (FDC0, porty 0xD8-0xDF), mechanika 0. */
    DBGAPI_MEDIA_SLOT_FDC0_FD1,   /**< FDC0, mechanika 1. */
    DBGAPI_MEDIA_SLOT_FDC0_FD2,   /**< FDC0, mechanika 2. */
    DBGAPI_MEDIA_SLOT_FDC0_FD3,   /**< FDC0, mechanika 3. */
    DBGAPI_MEDIA_SLOT_FDC1_FD0,   /**< Sekundární FDC (FDC1, porty 0x58-0x5F), mechanika 0. */
    DBGAPI_MEDIA_SLOT_FDC1_FD1,   /**< FDC1, mechanika 1. */
    DBGAPI_MEDIA_SLOT_FDC1_FD2,   /**< FDC1, mechanika 2. */
    DBGAPI_MEDIA_SLOT_FDC1_FD3,   /**< FDC1, mechanika 3. */
    DBGAPI_MEDIA_SLOT_QD,         /**< Quick Disk. */
    DBGAPI_MEDIA_SLOT_IDE8,       /**< IDE8 master (drive 0). */
    DBGAPI_MEDIA_SLOT_GIDE0,      /**< Karta GIDE, disk 0 (master). */
    DBGAPI_MEDIA_SLOT_GIDE1,      /**< Karta GIDE, disk 1 (slave). */
    DBGAPI_MEDIA_SLOT_RRD11,      /**< RRD 1.1 complete RAW image. */
} en_DBGAPI_MEDIA_SLOT;


/** @brief out_result INSERT do slotu GIDE: dočasný obraz (`filepath_is_temp`) potřebuje připojenou kartu. */
#define DBGAPI_MEDIA_ERR_NOT_CONNECTED (-5)
/** @brief out_result INSERT a EJECT u slotů GIDE: běží záznam nebo přehrávání vstupů, beze změny. */
#define DBGAPI_MEDIA_ERR_REPLAY (-6)


/**
 * @brief Společný parametr pro Media Tools CMD (V1.B.1).
 *
 * Sdílen mezi DBGAPI_CMD_MEDIA_LOAD_MZF / RUN_MZF / LOAD_BINARY / INSERT /
 * EJECT. RUN_MZF používá stejná pole a kódy out_result jako LOAD_MZF.
 * Jednotlivé CMD používají jen relevantní pole - viz docstring per CMD.
 *
 * Vlastnictví: caller (MCP dispatch.c) alokuje stringy přes g_strdup
 * a po návratu z submit je uvolňuje. Handler v dbgapi.c stringy POUZE čte.
 * Vlastnictví dočasného souboru `filepath` na disku (ne řetězce) může
 * handler INSERT převzít, viz filepath_is_temp a out_temp_taken.
 *
 * @field slot        IN: cílový slot. Pro LOAD_MZF / LOAD_BINARY = NONE.
 * @field filepath     IN: cesta k souboru. Při insert/eject prázdná =
 *                     ekvivalent eject. Pro buffer variantu MCP vrstva
 *                     předá tmp file path.
 * @field load_addr    IN: Z80 adresa pro LOAD_BINARY (0-65535). Ignorováno
 *                     pro ostatní CMD.
 * @field read_only    IN: 1 = R/O mount. Jen INSERT u slotů FDC, QD a GIDE
 *                     (ochrana proti zápisu jako přepínač v menu), jinde
 *                     ignorováno. FDC a GIDE jen s `read_only_given`: s cestou se
 *                     volba zapíše do INI (`<prefix>_fddX_readonly`) před
 *                     vložením a při neúspěchu vložení se vrátí předchozí,
 *                     s `keep_cfg` platí jen pro vložený obraz
 *                     (FDC_MOUNT_RO_OVERRIDE, INI beze změny). QD vždy
 *                     (bez ohledu na `read_only_given`). GIDE: s cestou
 *                     volba disku v INI (`hddN_readonly`, při neúspěchu
 *                     se vrátí), s dočasným souborem jen pro něj.
 * @field read_only_given IN: jen INSERT u slotů FDC a GIDE: 1 = klient `read_only`
 *                     zadal (MCP `ro`), 0 = ochrana mechaniky podle INI
 *                     beze změny (chování před opravou). Nulová
 *                     inicializace = 0.
 * @field keep_cfg     IN: jen INSERT: 1 = `filepath` je dočasný soubor
 *                     (MCP `bytes_b64`), nastavení mechaniky se nemění:
 *                     disketa nezapíše cestu do INI (ani při neúspěchu ji
 *                     nevyčistí), Quick Disk nezapíše cestu ani ochranu
 *                     proti zápisu (`read_only` platí jen pro vložený
 *                     obraz) a cestu nesmaže ani přepnutím ze zavaděče
 *                     Unicard (qdisk_mount_image_keep_cfg()), IDE8
 *                     nezmění `hdd0_filepath`, GIDE svou sekci INI. 0 = vložení
 *                     s cestou, nastavení jako výběr v GUI. Nulová
 *                     inicializace = 0.
 * @field filepath_is_temp IN: jen INSERT: 1 = `filepath` je dočasný soubor,
 *                     který vytvořil volající (MCP `bytes_b64`,
 *                     `mcp-media-XXXXXX`) a smí ho převzít slot, který
 *                     obraz drží otevřený (IDE8, ide8_drive_open_temp_image(),
 *                     GIDE, gide_drive_open_temp(): soubor smaže při vysunutí, vložení jiného obrazu,
 *                     odpojení disku a ukončení). 0 = soubor od uživatele
 *                     nebo z INI, nikdy se nepřebírá ani nemaže. Nulová
 *                     inicializace = 0.
 * @field out_temp_taken OUT: jen INSERT: 1 = slot dočasný soubor převzal
 *                     (filepath_is_temp a úspěšné vložení do IDE8 nebo GIDE);
 *                     volající ho pak NESMÍ smazat. 0 = soubor zůstal
 *                     volajícímu (smaže ho sám). Caller nuluje.
 * @field out_size     OUT: velikost nahraných dat v bajtech. Pro LOAD_MZF
 *                     = fsize z MZF hlavičky (= délka body bloku), pro
 *                     LOAD_BINARY = počet zapsaných bajtů. 0 pokud neznámé.
 * @field out_load_addr OUT: pro LOAD_MZF = fstrt z MZF hlavičky (= adresa
 *                     kam se body uložilo). Nedefinováno pro ostatní CMD.
 * @field out_exec_addr OUT: pro LOAD_MZF = fexec z MZF hlavičky (= adresa
 *                     spuštění, informativní pro caller / composite run).
 *                     Nedefinováno pro ostatní CMD.
 * @field out_qd_switched OUT: INSERT se slotem QD: 1 = mechanika nebyla
 *                     připojená jako MZ-1F11 a insert ji přepnul
 *                     (qdisk_apply_connection(), odpojí zavaděč Unicard
 *                     v QD), jinak 0. Caller nuluje.
 * @field out_result   OUT: 0 = OK, jinak hw-subsystem specifický kód.
 *                     Caller ho použije pro error detail v response.
 *                     Pro LOAD_MZF: -1 = neplatný parametr, -2 = fáze 1
 *                     (hlavička) selhala (soubor/header), -3 = fáze 2
 *                     (tělo) selhala (= CARRY z cmthack_result).
 *                     Pro RUN_MZF navíc -4 = soubor je kratší než
 *                     128 + fsize (zjištěno před resetem, stroj se
 *                     nezresetoval); -2 také znamená, že reset neproběhl.
 *                     Pro INSERT: -10 = slot v této sestavě není;
 *                     u QD -12 = soubor neexistuje nebo není běžný soubor (beze změny stavu),
 *                     -3 = obraz se nepodařilo otevřít (mechanika už
 *                     může být přepnutá, viz out_qd_switched).
 *                     U slotu CMT -1 = soubor pásky nejde otevřít
 *                     (vložená páska beze změny).
 *                     INSERT a EJECT u slotů FDC a QD: -13 = vložený obraz
 *                     má změny, které nejde uložit, a `discard_unsaved` je 0:
 *                     nic se nezměnilo, popis (médium, soubor, důvod)
 *                     v out_warning; -14 = jen INSERT: mechanika drží
 *                     obraz a nový soubor nejde otevřít, nic se nezměnilo.
 *                     Sloty GIDE: -3 = obraz nejde použít, důvod
 *                     v out_warning, dosavadní disk zůstal;
 *                     DBGAPI_MEDIA_ERR_NOT_CONNECTED (-5),
 *                     DBGAPI_MEDIA_ERR_REPLAY (-6).
 * @field discard_unsaved IN: jen INSERT a EJECT u slotů FDC a QD: 1 =
 *                     změny vloženého obrazu slotu, které nejde uložit,
 *                     zahodit (příkaz běží v režimu media_unsaved_discard_begin()
 *                     jen pro médium slotu); 0 = takový příkaz odmítnout
 *                     (-13). Nulová inicializace = 0.
 * @field out_discarded OUT: počet médií, jejichž změny příkaz zahodil (jen
 *                     s `discard_unsaved` a provedeným příkazem), jinak 0.
 * @field out_discarded_names OUT: jména zahozených médií ("FDD 0", "Quick
 *                     Disk"), oddělená '\n'; "" = žádné.
 * @field out_warning  OUT: u INSERT do slotu FDC text "The image is already
 *                     inserted in FDD n. It was inserted write-protected
 *                     here to keep the image file safe.", když tentýž
 *                     soubor už drží jiná mechanika (n = 0-7 přes oba
 *                     řadiče; fdc.h). Slot IDE8: proč je obraz vložený jen
 *                     pro čtení (jiný zapisovatel, soubor nejde otevřít
 *                     k zápisu). Slot CMT (INSERT i EJECT):
 *                     "Unsaved tape changes were discarded"
 *                     (CMT_WARNING_DISCARDED), když operace zahodila
 *                     neuložené změny pásky nebo nahrávání, u INSERT za ním
 *                     "; " a varování otevření pásky; stejná cesta jako
 *                     DBGAPI_CMD_CMT_OPEN / CMT_TRANSPORT eject. Při
 *                     -13 popis neuložitelných změn (anglicky, i návod
 *                     `discard_unsaved`). U -3 slotu GIDE důvod
 *                     (gide_image_result_text()). Vždy ukončené nulou.
 * @field has_device   IN: jen RUN_MZF: 1 = kód zařízení v BC z pole device
 *                     jen pro toto spuštění, 0 = z nastavení
 *                     `[CMT] run_mzf_device` (bootstrap_device.h). Nulová
 *                     inicializace = nastavení.
 * @field device       IN: jen RUN_MZF při has_device: volba rozebraná
 *                     bootdev_parse() (ověřila ji MCP vrstva).
 * @field out_bc       OUT: jen RUN_MZF: BC, se kterým program startuje.
 * @field out_device   OUT: jen RUN_MZF bez has_device: text nastavení
 *                     `[CMT] run_mzf_device`, který emu vlákno při
 *                     spuštění použilo (ukončený nulou); jinak "".
 */
typedef struct st_DBGAPI_MEDIA_PARAM
{
    en_DBGAPI_MEDIA_SLOT slot;
    const char          *filepath;
    uint16_t             load_addr;
    uint8_t              read_only;
    uint8_t              read_only_given;   /**< IN: FDC: `read_only` zadané klientem (popis u struktury). */
    uint8_t              keep_cfg;
    uint8_t              filepath_is_temp;
    uint8_t              out_temp_taken;
    uint8_t              has_device;
    st_BOOTDEV_CHOICE    device;
    uint16_t             out_bc;
    char                 out_device[ BOOTDEV_TEXT_MAX ];
    uint32_t             out_size;
    uint16_t             out_load_addr;
    uint16_t             out_exec_addr;
    uint8_t              out_qd_switched;
    uint8_t              discard_unsaved;   /**< IN: 1 = zahodit neuložitelné změny (popis u struktury). */
    uint8_t              out_discarded;     /**< OUT: počet zahozených médií (popis u struktury). */
    char                 out_discarded_names[ 64 ]; /**< OUT: jména zahozených médií oddělená '\n' (popis u struktury). */
    int                  out_result;
    char                 out_warning[ 1024 + 512 ];
} st_DBGAPI_MEDIA_PARAM;


/**
 * @brief Jedna položka v state snapshotu (DBGAPI_CMD_MEDIA_STATE).
 */
typedef struct st_DBGAPI_MEDIA_SLOT_INFO
{
    en_DBGAPI_MEDIA_SLOT slot;        /**< Identifikace slotu. */
    uint8_t              inserted;    /**< 1 = aktuálně něco vloženo. */
    uint8_t              read_only;   /**< 1 = vložené médium je chráněné proti zápisu (efektivní stav, bez média 0). */
    uint8_t              read_only_until_reset; /**< 1 = médium chrání přehrání záznamu vstupů, dokud uživatel neresetuje stroj (replay_media_set_protect()); jen s read_only. */
    uint8_t              read_only_requested; /**< Jen sloty GIDE: 1 = uživatel chce disk jen pro čtení (INI `hddN_readonly`, i bez vloženého obrazu; u obrazu z dočasného souboru ochrana žádaná při vložení). Ostatní sloty 0. */
    char                 filepath[1024]; /**< Aktuálně mountnutá cesta (prázdné = nic). U slotů GIDE bez otevřeného obrazu cesta z INI (karta odpojená, disk vynechaný po načtení snapshotu nebo po přehrávání). */
} st_DBGAPI_MEDIA_SLOT_INFO;


/**
 * @brief Parametr pro DBGAPI_CMD_MEDIA_STATE.
 *
 * Pole `slots[]` má pevnou velikost 13 (= počet podporovaných slotů:
 * CMT, FDC0 mechaniky 0-3, FDC1 mechaniky 0-3, QD, IDE8, GIDE disky 0-1).
 * Handler vyplní `count` a obsah `slots[]` v pořadí CMT, fdc0_fd0..3,
 * fdc1_fd0..3, QD, IDE8, GIDE0, GIDE1.
 */
typedef struct st_DBGAPI_MEDIA_STATE_PARAM
{
    int                       count;     /**< Počet validních záznamů v slots[]. */
    st_DBGAPI_MEDIA_SLOT_INFO slots[13];
    struct {
        int  state;          /**< en_RAMDISK_FILE_STATE (ramdisk_writer_file_state()). */
        char filepath[1024]; /**< Soubor na hostiteli, "" = médium bez souboru. */
    } ramdisk[4];            /**< Zápis médií RAM disku do souborů (E25c K2), index en_RAMDISK_WRITER (MZ-1R18 uživatele, RAM disk karty Unicard, Pezik 68h, Pezik E8h); bez RAM disku v sestavě (`ramdisk_count` = 0) se nevyplní. */
    int  ramdisk_count;                  /**< Počet vyplněných položek ramdisk[] (4, bez RAM disku 0). */
    struct {
        bool available, connected, readonly, discard, busy, suspended;
        unsigned base, options, counter, page, dirty, mapping;
        const char *flash_type, *flash_operation;
        unsigned flash_manufacturer, flash_device, flash_bytes, erase_bytes, sram_bytes;
        unsigned flash_ticks, flash_sequence, bank, offset;
        uint8_t decoded_ports[256], effective_ports[256];
        const char *conflict;
        int chip;
        char path[1024];
    } rrd;
    char unicard_ramdisk_refused[1024];  /**< Obraz RAM disku, který karta odmítla připojit (unicard_ramdisk_refused_path()), "" = žádný. */
    struct {
        int      present;        /**< 1 = sestava má ROM Disk (romdisk.h, jen MZ-800), 0 = ostatní pole nevyplněná. */
        int      state;          /**< en_ROMDISK_STATE. */
        unsigned base;           /**< Báze portů (0F8h / 0A8h). */
        unsigned pointer;        /**< Ukazatel čtení. */
        unsigned image_size;     /**< Délka obrazu (u MZF převedený obraz 9 + FSIZE). */
        char     filepath[1024]; /**< Soubor obrazu, "" = žádný. */
        st_ROMDISK_DIAG diag;    /**< Zavede IPL obraz po resetu, a proč ne (romdisk_diagnose(), plán R2; řadič FDC plán R3). */
        const char *ipl_reason;  /**< Klíčové slovo `diag.ipl` (romdisk_image_ipl_name(), statický řetězec; NULL jen bez ROM disku). */
        const char *image_reason; /**< Klíčové slovo `diag.image_ipl` (rozbor jen podle obrazu, plán R3; statický řetězec, NULL jen bez ROM disku). */
        const char *fdc;         /**< Klíčové slovo `diag.fdc` (romdisk_image_fdc_name(), plán R3; statický řetězec, NULL jen bez ROM disku). */
        st_ROMDISK_MZF_INFO mzf; /**< Údaje o převedeném MZF (`valid` = 0 u obrazu bez převodu). */
    } romdisk;                   /**< ROM Disk (plán R1, R2). */
} st_DBGAPI_MEDIA_STATE_PARAM;


/* ============================================================================
 * Platform + Config Tools (V1.B.2 - mutant mcp-server)
 * ============================================================================ */

/**
 * @brief Typový kód INI elementu (vrácený v st_DBGAPI_SETTINGS_PARAM).
 *
 * Hodnoty odpovídají interním CFGENTYPE_* z libs/cfgfile, ale jsou
 * zde duplikovány, aby dbgapi nemusel includovat cfgfile hlavičky.
 * Konzistence se ověřuje runtime v dbgapi handleru přes switch nad
 * skutečným typem elementu.
 */
typedef enum en_DBGAPI_SETTINGS_TYPE
{
    DBGAPI_SETTINGS_TYPE_UNKNOWN  = 0, /**< Klíč neexistuje nebo nepodporovaný typ. */
    DBGAPI_SETTINGS_TYPE_UNSIGNED = 1, /**< CFGENTYPE_UNSIGNED. */
    DBGAPI_SETTINGS_TYPE_BOOL     = 2, /**< CFGENTYPE_BOOL. */
    DBGAPI_SETTINGS_TYPE_TEXT     = 3, /**< CFGENTYPE_TEXT. */
    DBGAPI_SETTINGS_TYPE_KEYWORD  = 4, /**< CFGENTYPE_KEYWORD. */
    DBGAPI_SETTINGS_TYPE_FLOAT    = 5, /**< CFGENTYPE_FLOAT. */
} en_DBGAPI_SETTINGS_TYPE;


/** @brief out_result SETTINGS_SET: `CMTHACK/direct_save` při záznamu nebo přehrávání vstupů, `UNICARD/net_cable`
 *         a pravidla sítě `UNICARD/net_profile`, `net_allow`, `net_deny` při přehrávání vstupů, klíče `GIDE/`
 *         při obojím. */
#define DBGAPI_SETTINGS_ERR_REPLAY (-6)
/** @brief out_result SETTINGS_SET: `CMTHACK/direct_save` s deckem kazety mimo STOP. */
#define DBGAPI_SETTINGS_ERR_NOT_STOPPED (-7)
/**
 * @brief out_result SETTINGS_GET: prvek patří UI (CFGOWNER_UI), vlákno emulátoru ho nečte.
 *
 * Handler vyplní out_ui_elm; hodnotu přečte volající na vlákně UI funkcí
 * dbgapi_settings_get_ui_owned() (MCP dispatch přes cfgmain_ui_call()).
 */
#define DBGAPI_SETTINGS_UI_OWNED (-8)
/** @brief out_result SETTINGS_SET: `ROMDISK/state` = CONNECTED bez souboru, který jde použít (plán R2; stav beze změny). */
#define DBGAPI_SETTINGS_ERR_NO_FILE (-9)

/**
 * @brief Společný parametr pro DBGAPI_CMD_SETTINGS_GET / SETTINGS_SET.
 *
 * SETTINGS_GET vstupy: module + element. Výstup naplní handler v
 * out_value (hodnota elementu = konfigurace načtená při startu nebo
 * zapsaná přes SETTINGS_SET; heap-alokovaný g_strdup, uvolňuje caller
 * přes g_free) + out_type + out_result. U elementu přímo navázaného na
 * číselnou proměnnou (cfgelement_set_handlers(), typy KEYWORD, BOOL,
 * UNSIGNED, FLOAT) naplní i out_live = hodnota proměnné (živý stav,
 * např. typ mechaniky QD po přepnutí v menu); jinak NULL.
 *
 * SETTINGS_SET vstupy: module + element + new_value (string,
 * type-coerce dle out_type). Před zápisem naplní handler předchozí
 * hodnotu do out_value (audit / rollback support). Po zápisu hodnotu
 * propaguje do navázané proměnné (cfgelement_propagate(), jako při
 * startu), u TEXT ne.
 *
 * Hodnoty out_result:
 *   0   = OK
 *   -1  = neplatné parametry (NULL field)
 *   -2  = modul neexistuje
 *   -3  = element neexistuje v modulu
 *   -4  = type-coerce hodnoty selhal (= např. "abc" do UNSIGNED)
 *   -5  = klíč není live-settable: SETTINGS_SET prvku vlastníka UI
 *         (CFGOWNER_UI; jeho hodnotu a navázanou proměnnou smí měnit jen
 *         vlákno UI). Ostatní klíče hlídá whitelist MCP vrstvy, který
 *         žádný prvek UI neobsahuje.
 *   -8  = DBGAPI_SETTINGS_UI_OWNED: jen SETTINGS_GET, prvek vlastníka UI;
 *         out_ui_elm je vyplněný, out_value a out_live ne (čte se na
 *         vlákně UI, dbgapi_settings_get_ui_owned())
 *   -6  = DBGAPI_SETTINGS_ERR_REPLAY: jen `CMTHACK/direct_save` (běží
 *         záznam nebo přehrávání vstupů), `UNICARD/net_cable` a pravidla
 *         sítě `UNICARD/net_profile`, `net_allow`, `net_deny` (běží
 *         přehrávání vstupů), `UNICARD/boot_srom`, `UNICARD/fdc_hide_empty`
 *         a `ROMDISK/state`, `base`, `filepath` (běží záznam nebo
 *         přehrávání vstupů), všechny klíče `GIDE/` (totéž); pravidlo
 *         zásahu menu
 *   -7  = DBGAPI_SETTINGS_ERR_NOT_STOPPED: jen `CMTHACK/direct_save`,
 *         deck kazety není ve STOP
 *   -9  = DBGAPI_SETTINGS_ERR_NO_FILE: jen `ROMDISK/state` = CONNECTED,
 *         `ROMDISK/filepath` není zvolený nebo soubor nejde použít (stav se
 *         nemění; nejdřív nastavit `ROMDISK/filepath`). `GIDE/hddN_readonly`:
 *         volba platí, ale obraz už nejde otevřít a disk je zavřený
 *
 * Sekce `GIDE` jde přes funkce karty (gide.h), účinek je okamžitý: -4 je
 * i nepovolená základna a obraz, který nejde použít (dosavadní disk zůstane).
 * Základna se zadává hexadecimálně ("80", "0x80", "80h") a out_value,
 * out_live ji vracejí jako "0x80".
 *
 * Volba zařízení devbus (sekce INI zařízení, devbus_option_key()): SET
 * hodnotu ověří a nastaví přes devbus_option_set() (LIVE volba připojeného
 * zařízení se projeví hned, CONNECT při příštím připojení), zapíše ji i do
 * elementu a vyplní out_applies. KEYWORD se zadává klíčovým slovem.
 *
 * Vlastnictví: caller (MCP dispatch.c) alokuje vstupní stringy přes
 * g_strdup a po návratu z submit je uvolňuje. Handler stringy POUZE
 * čte. out_value a out_live handler alokuje přes g_strdup, caller
 * uvolňuje.
 */
typedef struct st_DBGAPI_SETTINGS_PARAM
{
    const char              *module;       /**< IN: CFGMODULE jméno (= např. "AUDIO"). */
    const char              *element;      /**< IN: element jméno (= např. "volume_8253"). */
    const char              *new_value;    /**< IN (pro SET): string s novou hodnotou, type-coerce dle out_type. */
    char                    *out_value;    /**< OUT: stringifikovaná hodnota elementu (před zápisem u SET, aktuální u GET). */
    char                    *out_live;     /**< OUT (jen GET): hodnota navázané číselné proměnné, NULL = element ji nemá. */
    en_DBGAPI_SETTINGS_TYPE  out_type;     /**< OUT: typový kód elementu. */
    int                      out_result;   /**< OUT: 0 = OK, jinak chybový kód (viz výše). */
    const char              *out_applies;  /**< OUT (jen SET volby zařízení devbus): "now" (DEVBUS_APPLY_LIVE) / "on_connect" (DEVBUS_APPLY_CONNECT), jinak NULL; statický řetězec. */
    const char              *out_detail;   /**< OUT (jen SET klíčů GIDE při chybě obrazu): důvod anglicky (gide_image_result_text()), jinak NULL; statický řetězec. */
    void                    *out_ui_elm;   /**< OUT (jen GET s out_result DBGAPI_SETTINGS_UI_OWNED): nalezený prvek (st_CFGELEMENT *) pro dbgapi_settings_get_ui_owned(); platí do zrušení konfigurace. */
} st_DBGAPI_SETTINGS_PARAM;

/**
 * @brief Dokončí SETTINGS_GET prvku vlastníka UI na vlákně UI.
 *
 * Přečte hodnotu prvku p->out_ui_elm a navázanou číselnou proměnnou
 * stejně jako handler SETTINGS_GET u prvku jádra: vyplní out_value,
 * out_live, out_type a out_result (0, nebo -3 u nepodporovaného typu).
 *
 * @param p Parametr, který handler SETTINGS_GET vrátil s out_result
 *          DBGAPI_SETTINGS_UI_OWNED (module, element a out_ui_elm platné).
 * @return true = přečteno (out_result 0).
 * @pre Vlákno UI (hlavní vlákno): hodnoty prvků UI a jejich proměnné mění
 *      jen ono. Konfigurace existuje (před cfgmain_exit_finish();
 *      cfgmain_ui_call() to zaručuje).
 * @post out_value a out_live alokované přes g_strdup, uvolňuje volající.
 */
bool dbgapi_settings_get_ui_owned ( st_DBGAPI_SETTINGS_PARAM *p );


/**
 * @brief Parametr pro DBGAPI_CMD_PLATFORM_SET.
 *
 * V1.B.2 záměrně NEPODPORUJE runtime platform switch - hodnota
 * out_result je vždy -10 (= "requires restart with different
 * binary"). Handler pouze ověří, že parametr odpovídá build platformě
 * (= no-op pro stejnou) nebo signalizuje incompatibility (= jiná).
 *
 * Vstup target_kind:
 *   1 = "mz700"
 *   2 = "mz800"
 *   3 = "mz1500"
 *
 * Výstup out_active_kind = aktuální compile-time platform (= odvozeno
 * z g_mzarch_platform_numeric).
 */
typedef struct st_DBGAPI_PLATFORM_PARAM
{
    int  target_kind;        /**< IN: cílová platforma (1=mz700, 2=mz800, 3=mz1500). */
    int  out_active_kind;    /**< OUT: aktuální platforma (compile-time). */
    int  out_result;         /**< OUT: 0 = OK (jen pro target_kind==active), -10 = nepodporováno. */
} st_DBGAPI_PLATFORM_PARAM;


/**
 * @brief Typový kód periferie (PERIPH_ATTACH / DETACH).
 *
 * Handler v dbgapi.c připojí nebo odpojí periferii za běhu stejnými
 * funkcemi jako volba v menu Devices.
 */
typedef enum en_DBGAPI_PERIPH_KIND
{
    DBGAPI_PERIPH_KIND_UNKNOWN = 0,
    DBGAPI_PERIPH_KIND_MEMEXT  = 1, /**< Rozšíření paměti; varianta "pehu" / "luftner". */
    DBGAPI_PERIPH_KIND_FDC     = 2, /**< Řadič WD279x; jednotka "fdc0" (porty 0D8h-0DFh) / "fdc1" (58h-5Fh). */
    DBGAPI_PERIPH_KIND_QD      = 3, /**< Mechanika Quick Disk; typ "mz1f11" / "virtual" / "unicard". */
    DBGAPI_PERIPH_KIND_IDE8    = 4, /**< 8bitové IDE; disk "master" / "slave". */
    DBGAPI_PERIPH_KIND_GAL5    = 5, /**< Rezervováno; v emulátoru není, vždy -10 (zpětná kompatibilita). */
    DBGAPI_PERIPH_KIND_DEVBUS  = 6, /**< Volitelné zařízení devbus; id v st_DBGAPI_PERIPH_PARAM::devbus_id (MCP kind = id zařízení). */
    DBGAPI_PERIPH_KIND_UNICARD = 7, /**< Karta Unicard (unicard_set_connected()); varianta se ignoruje, out_type = id firmwaru. */
    DBGAPI_PERIPH_KIND_GIDE    = 8, /**< Karta GIDE (gide_set_connected()); varianta se ignoruje, out_type = "gide". */
} en_DBGAPI_PERIPH_KIND;


/** @brief out_result PERIPH_ATTACH a DETACH karty GIDE: běží záznam nebo přehrávání vstupů, beze změny. */
#define DBGAPI_PERIPH_ERR_REPLAY (-6)


/**
 * @brief Parametr pro DBGAPI_CMD_PERIPH_ATTACH / DETACH.
 *
 * Připojení a odpojení za běhu stejnými funkcemi jako volba v menu
 * (memext_connect(), g_fdc[].connected, qdisk_apply_connection(),
 * ide8_drive_set_connected(), gide_set_connected()). Prvky INI jsou navázané na živé proměnné,
 * stav se uloží při ukončení emulátoru jako volba v menu. Požadovaný stav,
 * který už platí, se znovu neaplikuje (out_changed = 0).
 *
 * option_value vybírá variantu (memext, qd: jen attach) nebo jednotku
 * (fdc, ide8: attach i detach); NULL nebo "" = výchozí (memext: současný
 * typ, fdc: "fdc0", qd: "mz1f11", ide8: "master"). Velikost písmen se
 * nerozlišuje.
 *
 * Hodnoty out_result:
 *   0   = OK (stav platí)
 *   -1  = neplatné parametry
 *   -4  = neplatná varianta nebo jednotka pro daný druh
 *   -5  = zařízení požadovaný stav nepřijalo (obraz disku IDE8 nejde
 *         otevřít ani vytvořit, Quick Disk "unicard" bez Unicardu)
 *   -6  = DBGAPI_PERIPH_ERR_REPLAY (jen gide)
 *   -10 = periferie v této sestavě není (GAL5 vždy)
 *   -13 = jen qd: změna by zavřela obraz se změnami, které nejde uložit,
 *         a discard_unsaved je 0; nic se nezměnilo, popis v out_warning
 *
 * DBGAPI_PERIPH_KIND_DEVBUS (option_value se ignoruje, out_type = id):
 *   -1  = neznámé id zařízení
 *   -4  = kolize s jiným připojeným zařízením (porty, MMIO, video háček)
 *   -5  = connect() zařízení selhal
 *   -10 = devbus na této platformě není (MZ-800, MZ-1500)
 *
 * Vlastnictví: caller alokuje option_value přes g_strdup, handler
 * pouze čte. out_type ukazuje na statický řetězec (neuvolňovat).
 */
typedef struct st_DBGAPI_PERIPH_PARAM
{
    en_DBGAPI_PERIPH_KIND  kind;                 /**< IN: typ periferie. */
    const char            *option_value;         /**< IN (optional): varianta nebo jednotka, viz výše. */
    int                    out_requires_restart; /**< OUT: vždy 0 (aplikováno za běhu); pole zůstává kvůli zpětné kompatibilitě. */
    int                    out_changed;          /**< OUT: 1 = příkaz stav změnil, 0 = stav už platil. */
    const char            *out_type;             /**< OUT: použitá varianta nebo jednotka (statický řetězec), NULL při chybě. */
    int                    out_result;           /**< OUT: 0 = OK, jinak chybový kód. */
    const char            *devbus_id;            /**< IN (jen DBGAPI_PERIPH_KIND_DEVBUS): id zařízení devbus; jinak NULL. */
    char                   out_warning[ 1024 + 512 ]; /**< OUT: anglické varování k úspěšnému zásahu, "" = žádné; u připojení karty Unicard, když karta obraz RAM disku kvůli druhému zapisovateli odmítla nebo jeho RAM disk ustoupil (E25c K2). Při -13 popis neuložitelných změn. */
    uint8_t                discard_unsaved;      /**< IN: jen qd a unicard: 1 = změny obrazu, které nejde uložit, zahodit (media_unsaved_discard_begin(); u unicard Quick Disk uživatele a obrazy karty v FDD, unicard_release_allow()); 0 = odmítnout (-13). */
    uint8_t                out_discarded;        /**< OUT: počet médií, jejichž změny zásah zahodil (jen s discard_unsaved a provedeným zásahem). */
    char                   out_discarded_names[ 64 ]; /**< OUT: jména zahozených médií oddělená '\n' ("Quick Disk", u unicard i "FDD n"), "" = žádné. */
} st_DBGAPI_PERIPH_PARAM;


/**
 * @brief Výsledek CMD_BP_LIST - seznam breakpointů s plnými atributy.
 *
 * Caller alokuje strukturu s flexibilním polem bp[max_count] a nastaví
 * max_count. Handler v dbgapi.c naplní count a bp[] až do max_count
 * (= overflow ořízne, ale úspěch).
 *
 * Vlastnictví: handler g_strdup() naplní bp[i].condition (heap, smí být
 * NULL pokud BP nemá condition expr). Caller je POVINEN po použití
 * každý bp[i].condition uvolnit g_free() (i < count). V dispatch.c k
 * tomu slouží sdílený helper _free_bp_list_result(), který uvolní celé
 * pole condition + samotnou strukturu - každý nový caller jej musí
 * použít místo holého g_free(result). Ostatní pole jsou by-value.
 */
typedef struct st_DBGAPI_BP_LIST_RESULT
{
    int count;     /* Počet breakpointů */
    int max_count; /* Velikost pole bp[] (musí nastavit klient) */
    struct
    {
        uint16_t addr;      /* Primární adresa (PC / MEM / IRQ vector) */
        uint16_t addr_end;  /* Horní mez rozsahu (platí jen při addr_match_mode RANGE) */
        uint8_t addr_match_mode; /* en_BP_MATCH_MODE pro addr (SINGLE/RANGE/MASK) */
        uint16_t addr_mask; /* AND maska pro addr (platí jen při MASK) */
        int id;             /* ID */
        bool enabled;       /* Aktivní? */
        uint8_t type;       /* en_BPT_TYPE jako int (PC_EXEC/MEM_R/...) */
        uint8_t zone;       /* en_BP_ZONE jako int (CPU_VIEW/RAM/...) */
        uint8_t bank_id;    /* Bank index pro BP_ZONE_MMEXT_BANK */
        uint8_t bank_id_end;     /* Horní mez banky (platí jen při bank_match_mode RANGE) */
        uint8_t bank_match_mode; /* en_BP_MATCH_MODE pro bank_id (SINGLE/RANGE/MASK) */
        uint8_t bank_id_mask;    /* AND maska pro bank_id (platí jen při MASK) */
        uint64_t hits;      /* Počítadlo aktivací (display only) */
        char *condition;    /* Heap g_strdup() expr (NULL = unconditional) */
    } bp[];                 /* Flexibilní pole */
} st_DBGAPI_BP_LIST_RESULT;


/* ============================================================================
 * V1.C.1 - HID Tools parameter structs
 * ============================================================================ */

/**
 * @brief Parametr pro DBGAPI_CMD_INPUT_PRESS_KEY / RELEASE_KEY.
 *
 * Caller resolvuje key name nebo ASCII znak na (col, bit, needs_shift)
 * přes hid_keymap_resolve / hid_keymap_resolve_ascii. Handler v dbgapi.c
 * pouze provede VKBD bit operaci.
 *
 * Pole col=-1 značí "neresolvovaná klávesa" - handler vrátí success=false.
 * Pole needs_shift=true způsobí, že handler dodatečně press/release i
 * SHIFT (col 8 bit 0). Pro release_key s needs_shift=true SHIFT uvolní
 * jen pokud nejsou další klávesy aktivní (= implementace v handleru
 * volí jednoduchou strategii: SHIFT vždy uvolnit pokud caller žádá).
 */
typedef struct st_DBGAPI_HID_KEY_PARAM
{
    int  col;          /* IN: 0..9 sloupec matrix, -1 = invalid (handler nic neudělá). */
    int  bit;          /* IN: 0..7 bit v sloupci. */
    bool needs_shift;  /* IN: true = handler navíc operuje na SHIFT (col 8 bit 0). */
} st_DBGAPI_HID_KEY_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_INPUT_JOY_SET / JOY_CLEAR.
 *
 * Port 0..1 (= JOY_DEVID_0 / 1). Pro CMD_INPUT_JOY_SET určuje
 * `mcp_mask` active-HIGH bitmasku (bit 0 = UP, 1 = DOWN, 2 = LEFT,
 * 3 = RIGHT, 4 = FIRE1, 5 = FIRE2). Pro CMD_INPUT_JOY_CLEAR se
 * `mcp_mask` ignoruje (= ekvivalent SET s mask=0).
 *
 * Pokud emulátor sestaven s NO_JOY=1 (= HAVE_JOY nedefinováno),
 * handler vrátí success=false.
 */
typedef struct st_DBGAPI_HID_JOY_PARAM
{
    int     port;     /* IN: 0..1. */
    uint8_t mcp_mask; /* IN: aktivní-HIGH 8-bit maska (jen bity 0..5). */
} st_DBGAPI_HID_JOY_PARAM;


/**
 * @brief Výsledek rozběhu (st_DBGAPI_RUN_START_RESULT::status): běh nebo krok
 *        spuštěn (emulace byla v pauze). U DBGAPI_CMD_RUN_TO běh k cílové adrese.
 */
#define DBGAPI_RUN_TO_STARTED 0

/**
 * @brief Výsledek rozběhu: emulace běžela, příkaz ji jen pauzl (UX "Run to
 *        cursor" a "Step over" v GUI: první klik zastaví) a běh ani krok
 *        NESPUSTIL. rq->success je i tak true.
 */
#define DBGAPI_RUN_TO_PAUSED_ONLY 1

/**
 * @brief Výsledek rozběhu: emulace běží a příkaz nic neudělal (STEP_INTO za
 *        běhu; RUN, když emulace už běží - běh pokračuje se svým číslem).
 */
#define DBGAPI_RUN_START_NOT_PAUSED 2


/**
 * @brief Výsledek příkazů, které spouštějí běh nebo krok (volitelný result_ptr).
 *
 * Používají ho DBGAPI_CMD_RUN, DBGAPI_CMD_RUN_TO, DBGAPI_CMD_STEP_INTO
 * a DBGAPI_CMD_STEP_OVER. NULL result_ptr = výsledek se nevrací (GUI).
 *
 * Invariant: `run_seq` je číslo běhu, kterého se výsledek týká: spuštěného
 * běhu nebo kroku (STARTED), běžícího běhu (NOT_PAUSED), nebo právě
 * zastaveného běhu (PAUSED_ONLY). Viz run_control/run_log.h.
 */
typedef struct st_DBGAPI_RUN_START_RESULT
{
    int status;        /* OUT: DBGAPI_RUN_TO_STARTED / DBGAPI_RUN_TO_PAUSED_ONLY / DBGAPI_RUN_START_NOT_PAUSED. */
    bool step;         /* OUT: true = vyžádaný krok jedné instrukce (provede se před dalším
                        *      příkazem fronty); false = běh (rozběh, dočasný BP). */
    uint64_t run_seq;  /* OUT: číslo běhu (viz invariant). */
} st_DBGAPI_RUN_START_RESULT;


/**
 * @brief Výsledek DBGAPI_CMD_RUN_FRAMES (volitelný result_ptr).
 *
 * Invariant: `run_seq` je číslo běhu, který frame-bounded run provede:
 * z pauzy číslo běhu, který začne opuštěním pauzy, za běhu číslo běžícího
 * běhu (run_control_seq_for_start()). Běh skončí zastavením na cílové
 * hranici snímku nebo dřívější pauzou (breakpoint, pauza zvenku); konec
 * ohlásí run_log_wait() na toto číslo. Výjimka: zruší-li pauzu ze stejného
 * drainu fronty příkaz PAUSE dřív, než emu vlákno pauzu opustí, běh
 * s tímto číslem nezačne (emulace zůstane v pauze). Viz run_control/run_log.h.
 */
typedef struct st_DBGAPI_RUN_FRAMES_RESULT
{
    uint32_t start_screens; /* OUT: hodnota g_gdg.total_elapsed.screens, od které se počítá cíl. */
    uint64_t run_seq;       /* OUT: číslo běhu (viz invariant). */
} st_DBGAPI_RUN_FRAMES_RESULT;


/**
 * @brief Parametr pro DBGAPI_CMD_PAUSE (volitelný data_ptr).
 *
 * Bez parametru (NULL) pauza platí vždy. S `has_if_run_seq` zastaví jen
 * běžící běh s číslem `if_run_seq`: agent tak nezastaví běh, který mezitím
 * spustil člověk v GUI. Výstupy vyplní handler vždy.
 */
typedef struct st_DBGAPI_PAUSE_PARAM
{
    bool has_if_run_seq;   /* IN: true = pauza jen pro běh if_run_seq. */
    uint64_t if_run_seq;   /* IN: číslo běhu, který se smí zastavit. */
    bool was_running;      /* OUT: emulace před příkazem běžela. */
    bool paused_now;       /* OUT: příkaz emulaci zastavil. */
    uint64_t run_seq;      /* OUT: číslo běhu běžícího před příkazem (nebo posledního skončeného). */
} st_DBGAPI_PAUSE_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_RUN_DEADLINE.
 *
 * `arm` true nastaví deadline relativně k okamžiku zpracování příkazu
 * (run_control_deadline_arm()), false ho zruší. Deadline platí do
 * nejbližší pauzy; volající ho nastavuje v pauze těsně před příkazem,
 * který spustí běh, a při selhání toho příkazu ho zruší.
 */
typedef struct st_DBGAPI_RUN_DEADLINE_PARAM
{
    bool arm;              /* IN: true = nastavit, false = zrušit. */
    int kind;              /* IN: en_RUN_DEADLINE_KIND (frames / emulated_ms / ticks). */
    uint64_t value;        /* IN: hodnota podle kind. */
    uint64_t ticks;        /* OUT: délka deadlinu v taktech GDG od okamžiku příkazu. */
    bool valid;            /* OUT: false = neplatná hodnota, deadline beze změny. */
} st_DBGAPI_RUN_DEADLINE_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_RUN_UNTIL_TICKS.
 *
 * Emulace v pauze se rozběhne a zastaví na začátku první instrukce, jejíž
 * čas GDG je >= `target_ticks` (důvod pauzy run_until_ticks). Když už je
 * čas v pauze >= cíl, běh se nespustí a `reached_now` je true (stav
 * v pauze je bod na začátku instrukce). Běžící emulaci příkaz jen pozastaví
 * (result_ptr status DBGAPI_RUN_TO_PAUSED_ONLY), stejně jako DBGAPI_CMD_RUN_TO.
 * Zastavení platí do nejbližší pauzy (breakpoint nebo uživatel ho zruší).
 */
typedef struct st_DBGAPI_RUN_UNTIL_TICKS_PARAM
{
    uint64_t target_ticks; /* IN: cílový čas v taktech GDG (gdg_get_total_ticks()). */
    uint64_t now_ticks;    /* OUT: čas GDG v okamžiku příkazu. */
    bool reached_now;      /* OUT: true = cíl už dosažen, běh se nespustil. */
} st_DBGAPI_RUN_UNTIL_TICKS_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_STEP_BACK (timetravel.h).
 *
 * V pauze spustí operaci podle `mode` (timetravel_start()): krok zpět
 * o `count` kroků (INTO), zpětný Step Over, Step Out nebo Run to Cursor na
 * `addr`, běh zpět k zásahu breakpointu (REVERSE) nebo dotaz na poslední
 * zápis do `addr` .. `addr_end` (LAST_WRITE), s mezí hledání `max_frames`
 * a `timeout_ms`. `start` říká, zda se
 * operace rozběhla (výsledek pak přijde po přistání s důvodem step_back,
 * timetravel_last_result()), nebo je výsledek hned v `result`. Za běhu
 * emulace příkaz jen pozastaví (result_ptr status DBGAPI_RUN_TO_PAUSED_ONLY).
 */
typedef struct st_DBGAPI_STEP_BACK_PARAM
{
    uint32_t count;                 /* IN: počet kroků (1 .. TIMETRAVEL_MAX_COUNT), jen mode INTO. */
    int mode;                       /* IN: en_TIMETRAVEL_MODE (0 = INTO; nulová inicializace = krok zpět). */
    uint16_t addr;                  /* IN: adresa pro mode TO_ADDR. */
    uint32_t max_frames;            /* IN: mez hledání ve snímcích osy (0 = výchozí TIMETRAVEL_DEFAULT_MAX_FRAMES). */
    uint32_t timeout_ms;            /* IN: mez hledání v ms hostitele (0 = bez meze). */
    uint16_t addr_end;              /* IN: LAST_WRITE: poslední adresa rozsahu (< addr = jen addr). */
    bool only_changes;              /* IN: LAST_WRITE: zápis téže hodnoty se nepočítá. */
    bool seek;                      /* IN: LAST_WRITE: po nálezu přistát před zapisující instrukcí. */
    bool force_scan;                /* IN: LAST_WRITE: vždy průchod, ne ramlog. */
    uint64_t before_step;           /* IN: LAST_WRITE: jen zápisy před tímto krokem (0 = výchozí bod). */
    uint64_t step;                  /* IN: GOTO: cílový krok. */
    int start;                      /* OUT: en_TIMETRAVEL_START. */
    st_TIMETRAVEL_RESULT result;    /* OUT: výsledek (hotový u START_DONE a START_ERROR, jinak rozpracovaný). */
} st_DBGAPI_STEP_BACK_PARAM;


/** @brief Operace DBGAPI_CMD_HISTORY_BOOKMARK. */
typedef enum en_DBGAPI_HISTORY_BOOKMARK_OP
{
    DBGAPI_HISTORY_BOOKMARK_SET = 0, /**< Pojmenovat aktuální polohu (timetravel_bookmark_set()). */
    DBGAPI_HISTORY_BOOKMARK_DELETE,  /**< Smazat záložku `name`. */
    DBGAPI_HISTORY_BOOKMARK_LIST,    /**< Výpis do `items`, počet `count`; k tomu `back_depth`. */
    DBGAPI_HISTORY_BOOKMARK_GET      /**< Záložka `name` do `items[0]`. */
} en_DBGAPI_HISTORY_BOOKMARK_OP;


/**
 * @brief Parametr pro DBGAPI_CMD_HISTORY_BOOKMARK: záložky poloh na ose (timetravel.h).
 *
 * Skok na záložku je DBGAPI_CMD_STEP_BACK s mode GOTO a `step` záložky.
 */
typedef struct st_DBGAPI_HISTORY_BOOKMARK_PARAM
{
    int op;                                          /* IN: en_DBGAPI_HISTORY_BOOKMARK_OP. */
    char name[TIMETRAVEL_BOOKMARK_NAME];             /* IN: jméno (SET, DELETE, GET). */
    int status;                                      /* OUT: en_TIMETRAVEL_BM_STATUS. */
    unsigned count;                                  /* OUT: počet platných položek `items`. */
    unsigned back_depth;                             /* OUT (LIST): platné předchozí polohy (timetravel_back_depth()). */
    st_TIMETRAVEL_BOOKMARK items[TIMETRAVEL_BOOKMARK_MAX]; /* OUT: záložky (LIST), záložka (SET, GET: items[0]). */
} st_DBGAPI_HISTORY_BOOKMARK_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_HISTORY_INFO: stav osy pro krok zpět.
 *
 * Invariant: `available` = krok zpět je možný; jinak `reason` jmenuje důvod.
 */
typedef struct st_DBGAPI_HISTORY_INFO_PARAM
{
    bool available;           /* OUT: krok zpět je možný. */
    const char *source;       /* OUT: zdroj osy: "mzr_play", "history" nebo "none" (statický řetězec). */
    const char *reason;       /* OUT: proč krok zpět nejde ("no_history", "deviated", "disabled", "freeze",
                               *      "mzr", "waiting", "start"), jinak "". */
    uint64_t begin_step;      /* OUT: číslo kroku na začátku osy. */
    uint64_t begin_ticks;     /* OUT: čas GDG na začátku osy. */
    uint64_t step;            /* OUT: aktuální číslo kroku. */
    uint64_t ticks;           /* OUT: aktuální čas GDG. */
    uint32_t frame;           /* OUT: aktuální snímek osy. */
    uint32_t end_frame;       /* OUT: délka osy ve snímcích. */
    uint32_t checkpoints;     /* OUT: počet checkpointů v paměti. */
    bool busy;                /* OUT: právě běží operace kroku zpět. */
    uint16_t pc;              /* OUT: PC (další instrukce). */
    uint64_t screens;         /* OUT: g_gdg.total_elapsed.screens (snímek od startu emulátoru). */
    uint32_t frame_ticks;     /* OUT: takty GDG od začátku snímku. */
    st_REPLAY_HIST_STATUS hist; /* OUT: stav osy historie (replay_hist_get_status()). */
} st_DBGAPI_HISTORY_INFO_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_HISTORY_CONFIG (replay_hist_config()).
 *
 * Záporná nebo nulová hodnota = beze změny. Chyba nechá vše beze změny.
 */
typedef struct st_DBGAPI_HISTORY_CONFIG_PARAM
{
    int enabled;              /* IN: 1 = osu zapnout i bez debuggeru, 0 = zrušit zapnutí z MCP, < 0 = beze změny. */
    int budget_mb;            /* IN: strop paměti osy v MB, <= 0 = beze změny. */
    int interval;             /* IN: interval checkpointů osy ve snímcích, <= 0 = beze změny. */
    bool truncate_here;       /* IN: převzít řízení v minulosti (zkrácení osy v bodě now, dál živě). */
    bool set_setting;         /* IN: změnit nastavení `setting` (false = beze změny; nulová inicializace nic nemění). */
    int setting;              /* IN: při set_setting nové nastavení INI `[REPLAY] history` (en_REPLAY_HIST_SETTING). */
    char error[128];          /* OUT: text chyby (anglicky), jinak "". */
} st_DBGAPI_HISTORY_CONFIG_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_FRAME_HASH.
 *
 * `image_sha256` je SHA-256 obrazu ze stejného zdroje jako screenshot
 * (SDL snímek nebo živý framebuffer GDG): W x H bajtů indexů palety
 * (INDEX8 & 0Fh, po řádcích), za nimi 16 položek palety po 3 bajtech R, G, B.
 * `vram_sha256` je state_hash části VRAM (state_hash.h). Pozice paprsku
 * a čítač snímků jsou z okamžiku příkazu.
 */
typedef struct st_DBGAPI_FRAME_HASH_PARAM
{
    bool available;            /* OUT: false = obraz ještě nevznikl (image_sha256 prázdný). */
    char image_sha256[65];     /* OUT: hex SHA-256 obrazu, malá písmena. */
    char vram_sha256[65];      /* OUT: hex SHA-256 VRAM, malá písmena. */
    uint8_t source;            /* OUT: SCREENSHOT_SRC_SDL_SNAPSHOT / SCREENSHOT_SRC_GDG_LIVE. */
    uint32_t source_screen_id; /* OUT: fbsnapshot_screen_id zdroje obrazu. */
    uint32_t width;            /* OUT: šířka obrazu. */
    uint32_t height;           /* OUT: výška obrazu. */
    uint32_t frame;            /* OUT: dokončené snímky od resetu (paprsek). */
    uint16_t scanline;         /* OUT: řádek paprsku. */
    uint16_t column;           /* OUT: sloupec paprsku (takt GDG v řádku). */
    bool paused;               /* OUT: emulace v pauze (obraz i VRAM se mezi čteními nemění). */
} st_DBGAPI_FRAME_HASH_PARAM;


/**
 * @brief Druh události sekvence vstupu (st_DBGAPI_HID_SCRIPT_EVENT).
 */
typedef enum en_DBGAPI_HID_EVENT_TYPE
{
    DBGAPI_HID_EVENT_KEY = 0, /**< Klávesa: stisk `key`, držení, uvolnění `key`. */
    DBGAPI_HID_EVENT_JOY,     /**< Joystick: nastavení `joy` (maska), držení, uvolnění celého portu. */
} en_DBGAPI_HID_EVENT_TYPE;


/**
 * @brief Jedna událost sekvence vstupu: stisk, držení, uvolnění, mezera.
 *
 * Časování je v celých snímcích emulace (g_gdg.total_elapsed.screens),
 * nezávisle na rychlosti emulace a na tom, zda se snímek vykreslil.
 * Stisk i uvolnění proběhnou na hranici snímku (per-frame bod emu vlákna).
 *
 * @invariant hold_frames >= 0, gap_frames >= 0. Hodnota 0 = uvolnění
 *            (resp. další stisk) ve stejném bodě jako předchozí krok.
 */
typedef struct st_DBGAPI_HID_SCRIPT_EVENT
{
    en_DBGAPI_HID_EVENT_TYPE type; /**< IN: druh události. */
    st_DBGAPI_HID_KEY_PARAM  key;  /**< IN: klávesa (jen DBGAPI_HID_EVENT_KEY), col 0..9, bit 0..7. */
    st_DBGAPI_HID_JOY_PARAM  joy;  /**< IN: port a maska při držení (jen DBGAPI_HID_EVENT_JOY). */
    int  hold_frames;              /**< IN: počet snímků mezi stiskem a uvolněním. */
    int  gap_frames;               /**< IN: počet snímků mezi uvolněním a další událostí (u poslední události se také odčeká). */
    bool probe;                    /**< IN: true = sledovat dosednutí klávesy (sonda PIO 8255, jen KEY). */
    bool landed;                   /**< OUT: true = guest během držení naskenoval sloupec klávesy (platné jen s probe). */
} st_DBGAPI_HID_SCRIPT_EVENT;


/**
 * @brief Sekvence vstupu pro DBGAPI_CMD_HID_SCRIPT_START / _CANCEL.
 *
 * Volající (MCP dispatch) strukturu i pole `events` alokuje a vyplní IN
 * pole. Emu vlákno při START provede první stisk a pak sekvenci krokuje
 * na hranicích snímků (hid_script_on_frame); po dokončení nebo zrušení
 * zapíše OUT pole a nakonec atomicky nastaví `done` = 1.
 *
 * Vlastnictví a životnost: struktura musí žít, dokud emu vlákno na sekvenci
 * drží ukazatel, tj. od úspěšného START do `done` == 1 (čteno přes
 * g_atomic_int_get), nebo do návratu úspěšného DBGAPI_CMD_HID_SCRIPT_CANCEL
 * s touto strukturou. Pokud se ani jedno nepodaří (emu vlákno končí),
 * volající strukturu NESMÍ uvolnit (raději únik paměti než zápis do
 * uvolněné paměti).
 *
 * Synchronizace: OUT pole zapisuje jen emu vlákno, a to PŘED nastavením
 * `done` (g_atomic_int_set = plná bariéra); volající je čte až po
 * g_atomic_int_get(&done) == 1.
 *
 * @invariant 1 <= count. Najednou může běžet nejvýš jedna sekvence
 *            (START při běžící sekvenci vrátí success=false).
 */
typedef struct st_DBGAPI_HID_SCRIPT
{
    st_DBGAPI_HID_SCRIPT_EVENT *events; /**< IN: pole událostí (vlastník = volající). */
    int      count;               /**< IN: počet událostí (>= 1). */
    int      done;                /**< OUT (atomicky): 1 = sekvence skončila (dokončena nebo zrušena), emu vlákno už strukturu nepoužívá. */
    int      events_done;         /**< OUT: počet provedených událostí: vstup stisknut, držen a uvolněn (při řádném doběhu i s mezerou; při zrušení v mezeře se událost počítá, i když mezera nedoběhla). */
    bool     cancelled;           /**< OUT: true = sekvence zrušena (DBGAPI_CMD_HID_SCRIPT_CANCEL, reset emulátoru). */
    bool     pause_at_end;        /**< OUT: true = při START byla emulace v pauze; START ji rozběhl a po dokončení se emu sám pauzne na hranici snímku. */
    uint32_t start_screens;       /**< OUT: g_gdg.total_elapsed.screens v okamžiku prvního stisku. */
    uint32_t end_screens;         /**< OUT: g_gdg.total_elapsed.screens v okamžiku dokončení/zrušení. */
} st_DBGAPI_HID_SCRIPT;


/* ============================================================================
 * V1.D.1 - Last user action tracker API
 * ============================================================================ */

/**
 * @brief Vrátí poslední CMDRQ s origin == USER (= GUI akce), který není
 *        čtením.
 *
 * Slouží AI klientovi přes emulator://state Resource ke zjištění, co
 * naposledy human user v GUI udělal. Čtení (dbgapi_cmd_is_read(): druh
 * DBGAPI_CMD_KIND_READ a čtecí operace příkazů s operací, např. snímek
 * pokrytí; periodická čtení oken debuggeru) se nezaznamenávají. Thread-safe
 * (interně mutex); volání je levné (= jeden lock/unlock).
 *
 * @param[out] out_cmd          Poslední USER CMD (validní jen pokud return true).
 * @param[out] out_timestamp_us Monotonic timestamp v mikrosekundách.
 * @return true pokud byla aspoň jedna USER akce zaznamenána, false pokud
 *         emu byl právě restartován / startup.
 */
bool dbgapi_get_last_user_action ( en_DBGAPI_CMD *out_cmd,
                                    uint64_t *out_timestamp_us );


/** @brief Velikost jména poslední akce uživatele včetně nuly (dbgapi_get_last_user_action_kind()). */
#define DBGAPI_USER_ACTION_KIND_MAX 48


/**
 * @brief Zaznamená akci uživatele v GUI, která nejde přes frontu dbgapi.
 *
 * Reset z GUI (mzarch_user_reset_request()), načtení snímku z GUI
 * (snapshot_request_submit()) a zásahy menu a oken zařízení
 * (device_request_submit()) mění stav mimo frontu dbgapi; bez tohoto
 * volání by je last_user_action neviděla. Přepíše poslední akci
 * (cmd = DBGAPI_CMD_NONE, jméno = @p kind, čas teď).
 *
 * @param kind Jméno akce (anglicky, snake_case, např. "reset",
 *             "snapshot_quickload", jméno zásahu zařízení); zkopíruje se,
 *             delší se zkrátí na DBGAPI_USER_ACTION_KIND_MAX - 1 znaků.
 *             NULL nebo "" = nic.
 *
 * @note Thread-safe (interní mutex), volá se z UI vlákna. Před
 *       dbgapi_init() nic neudělá.
 */
void dbgapi_note_user_action ( const char *kind );


/**
 * @brief Vrátí jméno a čas poslední akce uživatele.
 *
 * Jméno je dbgapi_cmd_to_str() příkazu fronty s původem USER, který není
 * čtením, nebo jméno z dbgapi_note_user_action() (akce GUI mimo frontu).
 *
 * @param[out] out_kind         Buffer na jméno (smí být NULL); bez akce "".
 * @param      out_size         Velikost bufferu (doporučeno
 *                              DBGAPI_USER_ACTION_KIND_MAX).
 * @param[out] out_timestamp_us Monotonic čas akce v mikrosekundách (smí být
 *                              NULL); bez akce 0.
 * @return true, pokud nějaká akce byla zaznamenána.
 *
 * @note Thread-safe (interní mutex).
 */
bool dbgapi_get_last_user_action_kind ( char *out_kind, size_t out_size,
                                         uint64_t *out_timestamp_us );


/**
 * @brief Vrátí lidsky čitelný název DBGAPI_CMD (statický řetězec).
 *
 * Použití: dispatch / log / GUI activity log / Resource last_user_action.
 * Pro neznámý CMD vrátí "unknown". Vrací statický řetězec - volající
 * NESMÍ uvolnit.
 *
 * @param cmd Příkaz bez BLOCKING flag (= caller masknul DBGAPI_CMD_MASK).
 * @return Statický řetězec, nikdy NULL.
 */
const char *dbgapi_cmd_to_str ( en_DBGAPI_CMD cmd );


/* ============================================================================
 * V1.D.1 - Core + CPU extras Resources parameter structs
 * ============================================================================ */

/**
 * @brief Parametr pro DBGAPI_CMD_GET_CPU_IM2_VECTOR (read-only).
 *
 * Vrátí snapshot stavu Z80 pro Interrupt Mode 2 - hodnota IM registru,
 * I registru (high byte vektoru) a poslední acknowledgovaný vector byte
 * pokud byl IM2 IRQ právě servisován. Pro `isr_addr` vypočítává
 * (I << 8) | vec; `isr_target` načítá 16-bit little-endian hodnotu z
 * paměti na isr_addr (= cíl vektoru). Pro IM != 2 vyplní isr_addr=0
 * a vec=0 + nastaví available=0.
 *
 * Žádný side effect na emu state.
 */
typedef struct st_DBGAPI_CPU_IM2_VECTOR_PARAM
{
    uint8_t  im;             /**< OUT: Z80 IM register hodnota (0/1/2). */
    uint8_t  i_reg;          /**< OUT: Z80 I register (high byte vektoru). */
    uint8_t  last_vec;       /**< OUT: poslední ACK vector byte (= 0 pokud neznámý). */
    uint8_t  available;      /**< OUT: 1 = im2_vector platné, 0 = IM != 2 nebo nedostupné. */
    uint16_t isr_addr;       /**< OUT: (i_reg << 8) | last_vec. */
    uint16_t isr_target;     /**< OUT: 16-bit hodnota z paměti na isr_addr (LE). */
} st_DBGAPI_CPU_IM2_VECTOR_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_CPU_INTERRUPT_BUS (read-only).
 *
 * Plný snapshot IRQ subsystému: Z80 core flags (IFF1/IFF2, IM, halted,
 * int_line, nmi_line, I register) + per-platform notes. Detailní per-chip
 * IRQ state (daisy chain pro PIO, non-chain GDG/CTC/FDC, NMI sources)
 * jsou v V1.D.1 placeholder - každá sub-sekce má `*_available` flag.
 * Pokud chip API není přístupné nebo chip není v sestavě, sekce zůstane
 * available=0 + důvod v `*_reason` textu.
 *
 * V1.D.2 / pozdější fáze rozšíří o `recent_acks` ring buffer a per-chip
 * detail.
 */
typedef struct st_DBGAPI_CPU_IRQ_BUS_PARAM
{
    /* Z80 core state (vždy dostupné) */
    uint8_t  iff1;            /**< OUT: Z80 IFF1 flip-flop. */
    uint8_t  iff2;            /**< OUT: Z80 IFF2 flip-flop. */
    uint8_t  im;              /**< OUT: Interrupt mode (0/1/2). */
    uint8_t  halted;          /**< OUT: 1 = CPU v HALT, 0 = běží. */
    uint8_t  int_line;        /**< OUT: aktuální stav INT linky (1 = asserted). */
    uint8_t  nmi_line;        /**< OUT: aktuální stav NMI linky (1 = asserted). */
    uint8_t  i_reg;           /**< OUT: Z80 I register. */
    uint8_t  ei_pending;      /**< OUT: 1 = odklad INT o 1 instrukci (po EI a po RETN / RETI s IFF1 0 -> 1). */

    /* Per-platform popis (= statický text per build) */
    char     platform_note[128];  /**< OUT: stručný popis IRQ topologie platformy. */

    /* Daisy chain (Z80 PIO) - V1.D.1 placeholder */
    uint8_t  daisy_chain_available;
    char     daisy_chain_reason[128];

    /* Non-chain IRQ sources (GDG raster, CTC, FDC ...) - V1.D.1 placeholder */
    uint8_t  non_chain_available;
    char     non_chain_reason[128];

    /* NMI sources (memext PEHU atd.) - V1.D.1 placeholder */
    uint8_t  nmi_sources_available;
    char     nmi_sources_reason[128];
} st_DBGAPI_CPU_IRQ_BUS_PARAM;


/**
 * @brief Jeden slot 4 KiB v DBGAPI_CMD_GET_MEMORY_MAP (read-only).
 *
 * Snímek 16 slotů × 4 KB adresního prostoru Z80 podle aktuálního
 * mapování. Druh slotu (`kind`) určí memmap_query(), stejně jako kontrola
 * regionu u zápisů; zdroj se od něj odvodí (dbgapi_memory_map_fill()).
 *
 * Source kódy:
 *   0 = unknown (mapované porty, Prohibited, nepřipojeno; detail v kind)
 *   1 = ROM (monitor, dolní i horní)
 *   2 = CGROM (character ROM)
 *   3 = RAM (hlavní DRAM bez MemExtu)
 *   4 = VRAM (grafická VRAM MZ-800, znaková VRAM a CG-RAM MZ-700, PCG MZ-1500)
 *   5 = MEMEXT_RAM
 *   6 = MEMEXT_FLASH (Luftner only)
 *
 * `slot_offset` = offset v source bance: u RAM adresa začátku slotu,
 * u MEMEXT absolutní offset v g_memext.RAM nebo .FLASH, jinde 0.
 *
 * ro_rw: 0 = read-only (ROM, CG-ROM, FLASH, unknown), 1 = read-write
 * (RAM, VRAM, MEMEXT_RAM).
 *
 * @invariant kind == MEMMAP_KIND_RAM <=> source je 3, 5 nebo 6.
 */
typedef struct st_DBGAPI_MEMORY_MAP_SLOT
{
    uint16_t addr_start;    /**< Z80 adresa začátku slotu (0x0000, 0x1000, ...). */
    uint16_t addr_end;      /**< Z80 adresa konce slotu (inclusive, 0x0FFF, 0x1FFF, ...). */
    uint8_t  kind;          /**< en_MEMMAP_REGION_KIND z memmap_query(). */
    uint8_t  source;        /**< 0..6 source kód viz výše. */
    uint8_t  ro_rw;         /**< 0 = read-only, 1 = read-write. */
    uint32_t slot_offset;   /**< Offset v source bance (informativní). */
} st_DBGAPI_MEMORY_MAP_SLOT;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_MEMORY_MAP (read-only), plní
 *        dbgapi_memory_map_fill().
 *
 * @invariant slot_count == 16, slots[i] pokrývá 0x1000*i .. 0x1000*i+0x0FFF.
 */
typedef struct st_DBGAPI_MEMORY_MAP_PARAM
{
    char    platform[32];                     /**< OUT: "mz800" / "mz700" / "mz1500". */
    char    mode_note[64];                    /**< OUT: stručný popis aktivního módu. */
    int     slot_count;                       /**< OUT: počet validních záznamů. */
    st_DBGAPI_MEMORY_MAP_SLOT slots[16];      /**< OUT: 16 × 4 KB slotů. */
} st_DBGAPI_MEMORY_MAP_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_MEMEXT_INFO (read-only).
 *
 * Memory expansion adapter info (Luftner / PEHU / none). Pokud memext
 * není v build sestavě nebo není připojen, vrátí connected=0 + type
 * naplněn jako "none".
 *
 * `current_map[]` zrcadlí g_memext.map[16] (= raw bank index aktuálně
 * mapovaný do 16 slotů × 4 KB). Pro PEHU má relevantní jen sudé indexy
 * (každá PEHU bank = 8 KB = 2 ze 4 KB slotů).
 *
 * Pole pro non-Luftner typ jako flash_banks/flash_bank_size jsou nastavena
 * na 0 (= "neaplikovatelné").
 */
typedef struct st_DBGAPI_MEMEXT_INFO_PARAM
{
    char     type[16];          /**< OUT: "luftner" / "pehu" / "none". */
    uint8_t  connected;         /**< OUT: 1 = memext připojen, 0 = ne. */
    uint32_t ram_banks;         /**< OUT: počet RAM bank. */
    uint32_t ram_bank_size;     /**< OUT: velikost jedné RAM banky v bajtech. */
    uint32_t flash_banks;       /**< OUT: počet FLASH bank (0 pokud N/A). */
    uint32_t flash_bank_size;   /**< OUT: velikost FLASH banky (0 pokud N/A). */
    uint32_t current_map[16];   /**< OUT: aktuální mapování 16 slotů × 4 KB (raw bank idx). */
    uint8_t  map_available;     /**< OUT: 1 = current_map naplněno, 0 = memext odpojen. */
} st_DBGAPI_MEMEXT_INFO_PARAM;


/* ============================================================================
 * V1.D.2.B: Medium debug Resources backing payloady
 * ============================================================================
 */

/**
 * @brief Maximální délka name+comment polí v snapshotu bp_var entry.
 *
 * Fixed-size buffer s '\0' terminátorem - storage drží heap-alokované
 * stringy, snapshot je překopíruje do fixní velikosti aby nemusel řešit
 * ownership přes hranici threadů. Pokud původní jméno přesahuje, ořežou
 * se trailing znaky (snapshot je read-only view, název v storage zůstává
 * původní).
 *
 * BP_VAR_NAME_MAX = 31 (= bp_vars.h limit) + terminátor = 32.
 * Comment limit (256) je velký - kopírujeme jen prvních 128 znaků
 * (= postačující pro snapshot list, plnou hodnotu klient získá přes
 * dedicated Tool až bude existovat).
 */
#define DBGAPI_BP_VAR_NAME_MAX     32
#define DBGAPI_BP_VAR_COMMENT_MAX  128


/**
 * @brief Jeden záznam výstupu pro DBGAPI_CMD_BP_VARS_LIST.
 *
 * Fixed-size buffer kopie z bp_var_t. Stringy jsou '\0'-terminated.
 * Storage bp_var_t.value je signed 32-bit (int32_t).
 */
typedef struct st_DBGAPI_BP_VAR_ENTRY
{
    char    name[DBGAPI_BP_VAR_NAME_MAX];        /**< Identifier bez '$' prefixu. */
    int32_t value;                                /**< Aktuální hodnota. */
    char    comment[DBGAPI_BP_VAR_COMMENT_MAX];   /**< Komentář (může být ""). */
    uint8_t has_comment;                          /**< 1 pokud byl uložen non-NULL/non-empty comment. */
    uint8_t persist_value;                        /**< 1 = value persistuje do .vars souboru. */
} st_DBGAPI_BP_VAR_ENTRY;


/**
 * @brief Parametr pro DBGAPI_CMD_BP_VARS_LIST.
 *
 * Caller alokuje pole `entries` o velikosti `capacity`; handler vyplní
 * první `out_count` polí. Pokud bylo v storage víc než capacity záznamů,
 * nastaví `truncated = 1`. Žádné heap-allokované stringy uvnitř entries
 * (= fixed buffers), proto caller jen uvolní samotné pole.
 */
typedef struct st_DBGAPI_BP_VARS_LIST_PARAM
{
    st_DBGAPI_BP_VAR_ENTRY *entries;   /**< (IN) Caller-allocated pole. */
    size_t                  capacity;  /**< (IN) Velikost pole. */
    size_t                  out_count; /**< (OUT) Počet zapsaných záznamů. */
    uint8_t                 truncated; /**< (OUT) 1 = storage > capacity. */
} st_DBGAPI_BP_VARS_LIST_PARAM;


/**
 * @brief Maximální délka snapshot polí pro bookmark entry.
 *
 * BOOKMARK_INPUT_MAX = 63 v bookmarks.h, snapshot kopíruje 64 znaků (+ '\0').
 * Comment limit má bookmarks.h 256, snapshot kopíruje 128 znaků (viz
 * DBGAPI_BP_VAR_COMMENT_MAX rationale).
 */
#define DBGAPI_BOOKMARK_INPUT_MAX    64
#define DBGAPI_BOOKMARK_COMMENT_MAX  128


/**
 * @brief Jeden záznam výstupu pro DBGAPI_CMD_BOOKMARKS_LIST.
 *
 * Fixed-size kopie z bookmark_t. Adresa není v storage - bookmark v
 * původní formě drží user_input string (= hex literál nebo symbol jméno),
 * adresa se odvozuje runtime přes bookmarks_resolve_addr. Snapshot zde
 * resolve dělá za nás a do pole `addr` zapíše resolved hodnotu; pokud
 * resolve selhal, `addr_resolved` = 0 a `addr` = 0.
 */
typedef struct st_DBGAPI_BOOKMARK_ENTRY
{
    uint32_t             id;                                       /**< Monotonic ID >= 1. */
    char                 user_input[DBGAPI_BOOKMARK_INPUT_MAX];    /**< Hex literál nebo symbol jméno. */
    char                 comment[DBGAPI_BOOKMARK_COMMENT_MAX];     /**< Komentář (může být ""). */
    uint8_t              has_comment;                              /**< 1 pokud non-NULL/non-empty comment. */
    uint16_t             addr;                                     /**< Resolved 16-bit adresa (0 pokud nelze). */
    uint8_t              addr_resolved;                            /**< 1 = resolve OK, 0 = unresolved. */
    en_DBGAPI_CMD_ORIGIN cmd_origin;                               /**< Kdo záložku vytvořil (V1.C.3). */
} st_DBGAPI_BOOKMARK_ENTRY;


/**
 * @brief Parametr pro DBGAPI_CMD_BOOKMARKS_LIST.
 *
 * Caller alokuje pole. Handler interně volá bookmarks_snapshot() který
 * pod GMutexem zkopíruje aktuální obsah storage; tím je read bezpečný
 * z libovolného threadu (= MCP I/O thread, EMU thread, UI thread).
 */
typedef struct st_DBGAPI_BOOKMARKS_LIST_PARAM
{
    st_DBGAPI_BOOKMARK_ENTRY *entries;   /**< (IN) Caller-allocated pole. */
    size_t                    capacity;  /**< (IN) Velikost pole. */
    size_t                    out_count; /**< (OUT) Počet zapsaných záznamů. */
    uint8_t                   truncated; /**< (OUT) 1 = storage > capacity. */
} st_DBGAPI_BOOKMARKS_LIST_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_BOOKMARK_ADD a DBGAPI_CMD_BOOKMARK_REMOVE.
 *
 * Sdílená struktura pro obě write operace:
 *   - ADD používá `user_input` (povinné) + `comment` (volitelné, NULL =
 *     žádný komentář). Po úspěchu handler vyplní `out_id` (= nové ID >= 1)
 *     a `out_addr` / `out_addr_resolved` (= výsledek resolve user_input).
 *   - REMOVE používá `remove_id` (= ID existující záložky). `out_id` se
 *     nastaví na `remove_id` (echo); ostatní out pole nejsou relevantní.
 *
 * Stringy `user_input` a `comment` vlastní caller (= dispatch.c je
 * g_strdup z JSON a uvolní po návratu). Handler si v storage dělá vlastní
 * kopii přes bookmarks_add (g_strdup), takže nevzniká aliasing.
 */
typedef struct st_DBGAPI_BOOKMARK_WRITE_PARAM
{
    const char *user_input;       /**< (IN ADD) Hex literál nebo symbol jméno. */
    const char *comment;          /**< (IN ADD) Komentář nebo NULL. */
    uint32_t    remove_id;        /**< (IN REMOVE) ID záložky k odebrání. */
    uint32_t    out_id;           /**< (OUT) Nové ID (ADD) nebo echo remove_id. */
    uint16_t    out_addr;         /**< (OUT ADD) Resolved 16-bit adresa. */
    uint8_t     out_addr_resolved;/**< (OUT ADD) 1 = resolve OK, 0 = unresolved. */
} st_DBGAPI_BOOKMARK_WRITE_PARAM;


/* ============================================================================
 * V1.D.3.A: IRQ chip Resources backing payloady
 * ============================================================================
 */


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_I8255.
 *
 * Read-only snapshot stavu Intel 8255 PPI. Handler kopíruje z globálu
 * `g_pio8255` (= keyboard matrix scan + PC řízení CMT/PSG). 8255 hardware
 * není fully introspectable - Control Word je sequencer registr, který
 * 8255 sám neumí přečíst. Emu si proto drží mirror v g_pio8255.last_cw_byte
 * (poslední CPU write na DEF_PIO8255_MASTER); fields mode_group_a /
 * mode_group_b / pa_dir / pb_dir / pc_upper_dir / pc_lower_dir handler
 * dekóduje z mirror bytu podle 8255 datasheet (= sekce CW Mode Set).
 *
 * Pokud bit 7 mirror byte = 0 (= Bit Set/Reset operace), Mode skupiny
 * a directions zůstávají odvozené z posledního Mode Set; emu zatím
 * neudržuje samostatný shadow Mode Set bytu, takže handler vrátí
 * cw_decoded = 0 a klient nesmí mode_group_a, mode_group_b ani
 * pa_dir / pb_dir / pc_upper_dir / pc_lower_dir považovat za platné.
 * Klidový stav po HW init (last_cw_byte = 0x8A) je validní Mode Set
 * CW: cw_decoded = 1.
 */
typedef struct st_DBGAPI_PERIPH_I8255_PARAM
{
    uint8_t  port_a;            /**< OUT: PA výstupní hodnota (g_pio8255.signal_PA). */
    uint8_t  port_b;            /**< OUT: PB - 8255 nemá pro MZ samostatný PB read, vrací 0. */
    uint8_t  port_c;            /**< OUT: PC celý byte (g_pio8255.signal_PC). */
    uint8_t  control_word;      /**< OUT: poslední Control Word zapsaný na PPI (mirror). */
    uint8_t  cw_decoded;        /**< OUT: 1 = control_word je Mode Set (= mode/dir fields valid), 0 = Bit Set/Reset. */
    uint8_t  mode_group_a;      /**< OUT: Mode Group A (0..2) z CW bits 6-5. */
    uint8_t  mode_group_b;      /**< OUT: Mode Group B (0..1) z CW bit 2. */
    uint8_t  pa_dir;            /**< OUT: 0 = output, 1 = input (CW bit 4). */
    uint8_t  pb_dir;            /**< OUT: 0 = output, 1 = input (CW bit 1). */
    uint8_t  pc_upper_dir;      /**< OUT: 0 = output, 1 = input (CW bit 3). */
    uint8_t  pc_lower_dir;      /**< OUT: 0 = output, 1 = input (CW bit 0). */
    uint8_t  signal_pc00;       /**< OUT: PC0 - CTC0 audio gate (1 = audio enabled), MZ-700 vždy 1. */
    uint8_t  signal_pc01;       /**< OUT: PC1 - CMT data out. */
    uint8_t  signal_pc02;       /**< OUT: PC2 - CTC2 IRQ enable (0 = IRQ zakázán). */
    uint8_t  signal_pc03;       /**< OUT: PC3 - CMT motor control. */
    uint8_t  signal_pc04;       /**< OUT: PC4 - CMT motor status read. */
    uint8_t  pa_keyboard_column;/**< OUT: aktivní sloupec klávesnice (PA bits 0-3). */
    uint8_t  pa_joy1_enabled;   /**< OUT: PA4 - JOY1 enable (jen MZ-800/1500). */
    uint8_t  pa_joy2_enabled;   /**< OUT: PA5 - JOY2 enable (jen MZ-800/1500). */
} st_DBGAPI_PERIPH_I8255_PARAM;


/**
 * @brief Per-kanál snapshot 8253 CTC.
 *
 * Mirror fields odpovídají běžně použitým hodnotám st_CTC8253 v ctc8253.h.
 * Stav state je en_CTC_STATE (např. INIT, COUNTDOWN, LOAD_DONE); klient
 * dostane raw integer, mapování na stringy řeší dispatch.c.
 */
typedef struct st_DBGAPI_PERIPH_I8253_CHANNEL
{
    uint16_t value;                  /**< Aktuální counter (16-bit, live countdown). */
    uint16_t preset_value;           /**< Aktivní preset (divisor). */
    uint16_t preset_latch;           /**< Queued preset (čeká na LOAD_DONE). */
    uint16_t read_latch;             /**< Read latch snapshot (pokud latch_op=1). */
    uint8_t  out;                    /**< Aktuální output bit (0/1). */
    uint8_t  gate;                   /**< Poslední známá úroveň GATE (0/1). */
    uint8_t  mode;                   /**< en_CTC_MODE (0..5). */
    uint8_t  bcd;                    /**< 0 = binary, 1 = BCD. */
    uint8_t  rlf;                    /**< en_CTC_RLF (1..3). */
    uint8_t  state;                  /**< en_CTC_STATE - interní stav sequenceru. */
    uint8_t  load_done;              /**< 1 = LOAD sequence dokončena. */
    uint8_t  latch_op;               /**< 1 = read_latch drží snapshot. */
    uint8_t  rl_byte;                /**< Počet bajtů už zapsaných/přečtených v aktuálním R/L. */
    uint8_t  _pad;                   /**< Padding pro zarovnání. */
} st_DBGAPI_PERIPH_I8253_CHANNEL;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_I8253.
 *
 * Snapshot všech tří kanálů 8253. Pole `last_cw_byte` zrcadlí poslední
 * Control Word zapsaný CPU na CWREG (= debug mirror; 8253 hardware CW
 * neumí přečíst).
 */
typedef struct st_DBGAPI_PERIPH_I8253_PARAM
{
    st_DBGAPI_PERIPH_I8253_CHANNEL ch[3];  /**< OUT: CTC0, CTC1, CTC2 snapshoty. */
    uint8_t                        last_cw_byte; /**< OUT: poslední CW byte (mirror). */
    uint8_t                        _pad[3];      /**< Zarovnání. */
} st_DBGAPI_PERIPH_I8253_PARAM;


/**
 * @brief Per-port snapshot Z80 PIO.
 *
 * Fields odpovídají st_PIOZ80_PORT v pioz80.h. ICW / IDW / IOMCW shadow
 * v této verzi exponujeme pouze přes odvozené fields (mode, io_mask,
 * int_vec, icmask, icena, icfnc, iclvl). Bit-by-bit interpretace
 * `last_ctrl_byte` mirror je sequencer-závislá (Mode Set, IO_MASK byte,
 * ICW, IDW) a v této fázi nejde do snapshotu - poskytuje ji budoucí
 * dedicated decoder Resource (V2).
 */
typedef struct st_DBGAPI_PERIPH_Z80_PIO_PORT
{
    uint8_t data_output;        /**< Data Output Register. */
    uint8_t masked_input;       /**< Masked input snapshot. */
    uint8_t io_mask;            /**< I/O Select (Mode 3 directional mask; 0=out, 1=in per bit). */
    uint8_t mode;               /**< en_PIOZ80_PORT_MODE (0..3). */
    uint8_t int_vec;            /**< Interrupt vector (7 bit + LSB 0). */
    uint8_t icmask;             /**< Interrupt Control mask. */
    uint8_t icena;              /**< Interrupt Enable (0=disabled, 1=enabled). */
    uint8_t icfnc;              /**< Interrupt logic (0=OR, 1=AND). */
    uint8_t iclvl;              /**< Interrupt active level (0=LOW, 1=HIGH). */
    uint8_t port_int;           /**< en_PIOZ80_PORT_INT (NONE/PENDING/RECEIVED/REPENDING). */
    uint8_t last_ctrl_byte;     /**< Mirror posledního CPU write na control port. */
    uint8_t _pad;               /**< Zarovnání. */
} st_DBGAPI_PERIPH_Z80_PIO_PORT;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_Z80_PIO.
 *
 * Snapshot dvou portů Z80 PIO + agregátní pole IRQ stavu. Na MZ-700,
 * kde HAVE_PIOZ80 = 0, handler vyplní available = 0 a ostatní pole
 * nulami; rq->success je v takovém případě true (= validní "není k
 * dispozici" odpověď, klient nemá failed request).
 */
typedef struct st_DBGAPI_PERIPH_Z80_PIO_PARAM
{
    uint8_t                       available;          /**< OUT: 1 = chip přítomen (MZ-800/1500), 0 = MZ-700. */
    uint8_t                       interrupt;          /**< OUT: en_PIOZ80_INTERRUPT (NONE/PENDING/NEXTPRIO/RECEIVED). */
    uint8_t                       interrupt_port_id;  /**< OUT: 0/1 který port drží pending int; 0xFF = none. */
    uint8_t                       _pad;               /**< Zarovnání. */
    st_DBGAPI_PERIPH_Z80_PIO_PORT port_a;             /**< OUT: snapshot Port A. */
    st_DBGAPI_PERIPH_Z80_PIO_PORT port_b;             /**< OUT: snapshot Port B. */
} st_DBGAPI_PERIPH_Z80_PIO_PARAM;


/**
 * @brief Per-kanál snapshot SN76489 PSG.
 *
 * Fields odpovídají hodnotám z `psg_mirror_channel_*` getterů. Kanály
 * 0..2 jsou TONE (square wave, tone_divider relevantní), kanál 3 je
 * NOISE (noise_div_type + noise_type relevantní; tone_divider field
 * obsahuje raw `.tone.divider` ale nemá audio význam).
 *
 * Klient by měl interpretovat `tone_divider` jen pro type=TONE a
 * `noise_div_type` / `noise_type` jen pro type=NOISE.
 */
typedef struct st_DBGAPI_PERIPH_SN76489_CHANNEL
{
    uint8_t  type;             /**< en_PSG_CHTYPE: 0=TONE, 1=NOISE. */
    uint8_t  attenuation;      /**< 0..15 (0 = max volume, 15 = silent / OFF). */
    uint16_t tone_divider;     /**< 10-bit tone divider (TONE kanály); pro NOISE raw .tone.divider. */
    uint8_t  noise_div_type;   /**< en_NOISE_DIV_TYPE 0..3 (jen NOISE kanál relevantní). */
    uint8_t  noise_type;       /**< en_NOISE_TYPE: 0=periodic, 1=white (jen NOISE kanál). */
    uint8_t  _pad[2];          /**< Zarovnání. */
} st_DBGAPI_PERIPH_SN76489_CHANNEL;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_SN76489.
 *
 * Snapshot PSG modulu (`g_psg_module`). Modul drží 1 nebo 2 PSG instance:
 *   - MZ-700: HAVE_PSG=0 → chip není přítomen, handler vrátí
 *     available=0, psg_count=0, žádné kanály nejsou validní.
 *   - MZ-800: HAVE_PSG=2; runtime `g_psg_module.stereo` rozhoduje, zda
 *     `psg_count=1` (mono, jen psg[0]) nebo `psg_count=2` (stereo, oba).
 *   - MZ-1500: HAVE_PSG=2 + stereo trvale true → `psg_count=2`.
 *
 * Per-PSG snímáme `latch_cs` (= aktuální channel select bit 6-5
 * posledního LATCH bytu) a `latch_attn` (= bit 4 - "další DATA byte je
 * attn"). Per-kanál (4 kanály) snímáme type, attenuation, tone_divider,
 * noise_div_type, noise_type. Handler používá `psg_mirror_*()` API
 * (= side-effect free, snapshot z EMU vlákna).
 *
 * Pole `psg1_*` je validní jen pokud `psg_count >= 2`. Při psg_count=1
 * je psg1_latch_cs / psg1_latch_attn = 0 a `psg1_ch[]` je nuly (klient
 * nesmí pole interpretovat).
 */
typedef struct st_DBGAPI_PERIPH_SN76489_PARAM
{
    uint8_t  available;                            /**< OUT: 1 = aspoň 1 PSG přítomen, 0 = MZ-700 (HAVE_PSG=0). */
    uint8_t  psg_count;                            /**< OUT: počet aktivních PSG instancí (0/1/2). */
    uint8_t  stereo;                               /**< OUT: 1 = `g_psg_module.stereo` flag. */
    uint8_t  _pad;                                 /**< Zarovnání. */
    uint8_t  psg0_latch_cs;                        /**< OUT: aktuální latched channel select (0..3) PSG0. */
    uint8_t  psg0_latch_attn;                      /**< OUT: 1 = další DATA byte updatuje attenuation (PSG0). */
    uint8_t  psg1_latch_cs;                        /**< OUT: latched CS PSG1 (jen pokud psg_count >= 2). */
    uint8_t  psg1_latch_attn;                      /**< OUT: latched attn flag PSG1 (jen pokud psg_count >= 2). */
    st_DBGAPI_PERIPH_SN76489_CHANNEL psg0_ch[4];   /**< OUT: 4 kanály PSG0 (ch0..ch2 TONE, ch3 NOISE). */
    st_DBGAPI_PERIPH_SN76489_CHANNEL psg1_ch[4];   /**< OUT: 4 kanály PSG1 (jen pokud psg_count >= 2). */
} st_DBGAPI_PERIPH_SN76489_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_AY3_8910.
 *
 * Placeholder Resource. AY-3-8910 NENÍ v současné verzi emulátoru
 * implementován (grep ay/AY8910/AY3_8910 v `src/emulator/hw-generic/` =
 * žádné výsledky). Handler vrátí available=0 napříč platformami a
 * žádná pole nemají validní obsah. Struktura existuje pro forward
 * compatibility - pokud někdo v budoucnu chip přidá, layout rozšíříme
 * v zachované struktuře (jen přidáme readback registrů, neovlivní
 * stávající wire protokol).
 */
typedef struct st_DBGAPI_PERIPH_AY3_8910_PARAM
{
    uint8_t  available;        /**< OUT: vždy 0 v aktuálním buildu (chip neimplementován). */
    uint8_t  _pad[3];          /**< Zarovnání. */
} st_DBGAPI_PERIPH_AY3_8910_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_BEEPER.
 *
 * Beeper na Sharp MZ NENÍ samostatný 1-bit chip jako u ZX Spectra. Audio
 * cesta z CTC0 OUT (channel 0 timeru 8253) prochází přes dvě AND hradla
 * GATE0 a PC0 (= bit 0 portu C 8255). Slyšitelný signál:
 *
 *   audible = ctc0_out AND gate0 AND pc0
 *
 * GATE0 řízení:
 *   - MZ-800 v 800 módu (DMD3=0): GATE0 trvale 1, nelze měnit (= HW).
 *   - MZ-800/MZ-700/MZ-1500 v 700 módu: GATE0 = `g_gdg.regct53g7` bit 0
 *     (zápis na port 0xE008 bit 0).
 *
 * Handler kopíruje raw signály pro debugging. Audio modulace
 * (= square wave z CTC0 OUT) generuje slyšitelný tón, nikoliv pulsně
 * řízený 1-bit reproduktor - "beeper" je tedy pracovní termín, ne HW
 * pojem ze Sharp dokumentace.
 *
 * Reference: mz800-knowledge/public/reference/agent/hw/06-ctc-8253.md
 * (sekce CTC0 OUT, GATE0), hw/05-pio-8255.md (sekce PC0 audio gate).
 */
typedef struct st_DBGAPI_PERIPH_BEEPER_PARAM
{
    uint8_t  available;        /**< OUT: vždy 1 (= signální cesta existuje u všech platforem). */
    uint8_t  level;            /**< OUT: výsledná audible úroveň 0/1 (= ctc0_out AND gate0 AND pc0). */
    uint8_t  ctc0_out;         /**< OUT: raw výstup CTC0 (`g_ctc8253[0].out`). */
    uint8_t  gate0;            /**< OUT: GATE0 signál (= `g_gdg.regct53g7` bit 0; MZ-800 v 800 módu trvale 1). */
    uint8_t  pc0;              /**< OUT: PC0 z 8255 (`g_pio8255.signal_pc00`; audio gate). */
    uint8_t  source[3];        /**< OUT: ASCII identifikátor "PC0" (klient může logovat). */
} st_DBGAPI_PERIPH_BEEPER_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_GDG.
 *
 * Snapshot GDG custom video LSI. Sharp MZ-800, MZ-700 i MZ-1500 mají
 * každý vlastní `st_GDG` strukturu - sdílejí společná pole (beam_row,
 * total_elapsed, regDMD, sts_vsync/hsync, vbln/hbln, regct53g7, tempo)
 * ale liší se v palette systému:
 *
 *   - MZ-800: 16-color palette, ovládaná přes `regPALGRP` + 4 byte
 *     `regPAL0..3` (= 16 logických -> fyzických hodnot). Plus `regBOR`
 *     (border color), `vram_wrff_release` pro model WAIT u VRAM. Nemá
 *     `mode700_color[]` ani `mode1500_color[]`.
 *   - MZ-700: 8-entry palette (`mode700_color[8]`), žádný `regBOR`
 *     (hardware border port chybí, vždy 0), žádné `regPAL*` ani
 *     `regPALGRP`.
 *   - MZ-1500: 8-entry palette (`mode1500_color[8]`), žádný `regBOR`,
 *     žádné `regPAL*` ani `regPALGRP`.
 *
 * Handler vyplní pole `platform` ASCII identifikátorem ("mz800",
 * "mz700", "mz1500"), `palette_count` = 16 (MZ-800) nebo 8 (MZ-700,
 * MZ-1500). `palette[]` obsahuje per-entry GDG hodnotu - pro MZ-800
 * jsou platné entries 0..15 (= regPAL0..3 expandované do 16 položek),
 * pro MZ-700/MZ-1500 entries 0..7 (= mode700_color / mode1500_color
 * přetypované do uint8_t).
 *
 * Reference: mz800-knowledge/public/reference/agent/hw/09-video-mz800-modes.md
 * (GDG modes), 10-vram-organization.md (VRAM layout).
 */
typedef struct st_DBGAPI_PERIPH_GDG_PARAM
{
    uint8_t  available;          /**< OUT: vždy 1 (GDG je u všech tří platforem). */
    uint8_t  palette_count;      /**< OUT: 16 (MZ-800) nebo 8 (MZ-700, MZ-1500). */
    uint8_t  has_border_reg;     /**< OUT: 1 = `regBOR` existuje (MZ-800), 0 = ne. */
    uint8_t  has_pal_group;      /**< OUT: 1 = `regPALGRP` + regPAL0..3 (MZ-800), 0 = ne. */
    char     platform[12];       /**< OUT: ASCII "mz800" / "mz700" / "mz1500" + NUL. */
    uint8_t  regDMD;             /**< OUT: Display Mode register (společné napříč). */
    uint8_t  regBOR;             /**< OUT: Border register (MZ-800); 0 u ostatních. */
    uint8_t  regPALGRP;          /**< OUT: Palette Group register (MZ-800); 0 u ostatních. */
    uint8_t  regct53g7;          /**< OUT: GATE0 bit pro CTC0 v 700 módu (společné). */
    uint8_t  palette[16];        /**< OUT: paleta; platné indexy 0..palette_count-1. */
    uint32_t beam_row;           /**< OUT: aktuální raster line (= g_gdg.beam_row). */
    uint32_t total_screens;      /**< OUT: g_gdg.total_elapsed.screens (počet snímků). */
    uint32_t total_ticks;        /**< OUT: g_gdg.total_elapsed.ticks (pixely v aktuálním snímku). */
    uint8_t  sts_vsync;          /**< OUT: STS Vsync bit (status registr mirror). */
    uint8_t  sts_hsync;          /**< OUT: STS Hsync bit (status registr mirror). */
    uint8_t  hbln;               /**< OUT: HBLN: 0 = paprsek mimo screen horizontálně. */
    uint8_t  vbln;               /**< OUT: VBLN: 0 = paprsek mimo screen vertikálně. */
    uint8_t  cksw;               /**< OUT: CKSW (Superimpose) bit; vždy 0 u MZ-700/MZ-1500. */
    uint8_t  has_cksw;           /**< OUT: 1 = MZ-800 (cksw field existuje), 0 = jinde. */
    uint16_t line_ticks;         /**< OUT: délka aktuálního řádku v pxCLK (VIDEO_SCREEN_WIDTH; na MZ-800 o 16 méně, když řádek zkrátil bit CKSW - platí od načtení bitu ve sloupci 790 do konce řádku). */
    uint32_t tempo;              /**< OUT: tempo počítadlo (společné). */
    uint32_t tempo_divider;      /**< OUT: tempo_divider (společné). */
    /* --- MZ-800: řadič VRAM (WF/RF, porty CCh/CDh) - platné při has_vramctrl --- */
    uint8_t  has_vramctrl;       /**< OUT: 1 = MZ-800 (pole wf_* / rf_* / wfrf_vbank platná), 0 = jinde. */
    uint8_t  wf_mode;            /**< OUT: režim zápisu WF 0-7 (enum WFR_MODE: 0 SINGLE, 1 EXOR, 2 OR, 3 RESET, 4 REPLACE, 6 PSET). */
    uint8_t  wf_plane;           /**< OUT: maska plane pro zápis (bit 0 = I .. bit 3 = IV). */
    uint8_t  rf_plane;           /**< OUT: maska plane pro čtení (bit 0 = I .. bit 3 = IV). */
    uint8_t  rf_search;          /**< OUT: RF bit 7: 1 = vyhledávací (search) čtení, 0 = jednoduché. */
    uint8_t  wfrf_vbank;         /**< OUT: VBANK pro přístup CPU do VRAM (0 = A, 1 = B). */
    /* --- MZ-800: HW scroll (porty 01CFh-05CFh) - platné při has_hwscroll --- */
    uint8_t  has_hwscroll;       /**< OUT: 1 = MZ-800 (pole hs_* platná), 0 = jinde. */
    uint8_t  hs_enabled;         /**< OUT: 1 = podmínky scrollu splněné, scroll se uplatňuje. */
    uint16_t hs_sof;             /**< OUT: SOF v jednotkách portů 01CFh/02CFh (0..3FFh). */
    uint8_t  hs_ssa;             /**< OUT: SSA v jednotkách portu 04CFh (0..7Fh). */
    uint8_t  hs_sea;             /**< OUT: SEA v jednotkách portu 05CFh (0..7Fh). */
    uint8_t  hs_sw;              /**< OUT: SW v jednotkách portu 03CFh (0..7Fh). */
} st_DBGAPI_PERIPH_GDG_PARAM;


/**
 * @brief Drive entry v `st_DBGAPI_PERIPH_WD1793_PARAM.drives[]`.
 *
 * Mount metadata jedné FDC mechaniky (0..3). `present` = 1 znamená
 * mountnutý DSK obraz. `image_basename` je jen filename (bez adresářové
 * cesty), 63 znaků + NUL (security per V1.D.1 precedent).
 */
typedef struct st_DBGAPI_PERIPH_FDC_DRIVE
{
    uint8_t  present;            /**< OUT: 1 = drive má namountovaný DSK. */
    uint8_t  readonly;           /**< OUT: efektivní R/O (user || fs || sdílení || replay_protect). */
    uint8_t  replay_protect;     /**< OUT: ochrana po přehrání záznamu vstupů, do resetu od uživatele. */
    uint8_t  user_readonly;      /**< OUT: persistent user R/O preference. */
    uint8_t  fs_readonly;        /**< OUT: runtime auto-detect FS write-protect. */
    uint8_t  storage_mode;       /**< OUT: 0=CACHED, 1=DIRECT, 2=DISCARD. */
    uint8_t  geometry_valid;     /**< OUT: 1 = geometry fields jsou platné. */
    uint16_t tracks;             /**< OUT: počet stop (z DSK geometry). */
    uint16_t sides;              /**< OUT: počet stran (1 nebo 2). */
    uint32_t total_data_bytes;   /**< OUT: velikost data sekce v bajtech. */
    char     image_basename[64]; /**< OUT: jen filename (basename), NUL-terminated. */
} st_DBGAPI_PERIPH_FDC_DRIVE;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_WD1793.
 *
 * Snapshot WD279x FDC chipu plus mount metadat 4 mechanik. Když je
 * FDC subsystém runtime detached (= `g_fdc.connected != CONNECTED`),
 * handler vrátí `available=0` a ostatní pole nejsou platná. Při buildu
 * bez CFG_HWEXT_HAVE_FDC handler vždy vrátí `available=0` (chip není
 * zkompilován).
 *
 * `drives[]` obsahuje per-drive metadata. Image_basename je pouze
 * filename (basename), bez absolutní cesty (security per V1.D.1).
 *
 * Reference: mz800-knowledge/public/reference/agent/hw/16-floppy.md
 * (Sharp WD1793 specifika).
 */
typedef struct st_DBGAPI_PERIPH_WD1793_PARAM
{
    uint8_t  available;          /**< OUT: 1 = FDC compiled + connected, 0 = ne. */
    uint8_t  bus_xlate_invert;   /**< OUT: 1 = BUS xlate INVERT (Sharp default), 0 = PASSTHROUGH. */
    uint8_t  hd_patch;           /**< OUT: 1 = HD Patch obvod aktivní (port 0xDFh EINT). */
    uint8_t  wd1773;
    int8_t   selected_drive;
    uint8_t  timed_stage;
    uint8_t  motor_running;
    uint8_t  drq;
    bool     index_pulse;
    uint8_t  head_track[4];
    uint32_t time_us;
    uint32_t deadline_us;
    /* Chip registry (true-bus hodnoty po inverzi). */
    uint8_t  reg_status;         /**< OUT: regSTATUS. */
    uint8_t  reg_command;        /**< OUT: regCOMMAND. */
    uint8_t  reg_track;          /**< OUT: regTRACK. */
    uint8_t  reg_sector;         /**< OUT: regSECTOR. */
    uint8_t  reg_data;           /**< OUT: regDATA. */
    uint8_t  motor;              /**< OUT: MOTOR/DRIVE port (offset 4, 0xDC). */
    uint8_t  side;               /**< OUT: SIDE port (offset 5, 0xDD). */
    uint8_t  density;            /**< OUT: DENSITY port (offset 6, 0xDE). */
    /* Stav state machine. */
    uint8_t  multiblock_rw;      /**< OUT: m flag z posledního Type II R/W. */
    int8_t   direction_latch;    /**< OUT: +1 = posun dovnitř, -1 = ven. */
    uint8_t  intrq_active;       /**< OUT: 1 = sticky INTRQ. */
    uint8_t  positioned_track;   /**< OUT: aktuální track hlavy. */
    uint8_t  positioned_sector;  /**< OUT: aktuální sektor hlavy. */
    uint8_t  positioned_side;    /**< OUT: aktuální strana hlavy. */
    uint8_t  status_mode;        /**< OUT: en_WD279X_STATUS_MODE (sémantika regSTATUS bitů). */
    uint8_t  _pad1;
    uint16_t buffer_pos;         /**< OUT: pozice v interním I/O bufferu. */
    uint16_t data_counter;       /**< OUT: zbývající bajty pro R/W transfer. */
    uint16_t current_sector_size;/**< OUT: velikost aktuálně zpracovávaného sektoru. */
    st_DBGAPI_PERIPH_FDC_DRIVE drives[4]; /**< OUT: 4 mechaniky. */
} st_DBGAPI_PERIPH_WD1793_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_CMT.
 *
 * Snapshot CMT (Cassette Tape) modulu. CMT je vždy přítomen u všech
 * tří platforem (= cassette interface je standard Sharp MZ HW), proto
 * `available=1` napříč buildy.
 *
 * `state` = 0 (STOP) / 1 (PLAY) / 2 (RECORD). `image_basename` je jen
 * filename bez adresářové cesty (security per V1.D.1). `paused` je
 * orthogonální k `state` (= PLAY + paused = PLAY pozastavený).
 *
 * Reference: mz800-knowledge/public/reference/agent/formats/mzf.md (CMT
 * transport format).
 */
typedef struct st_DBGAPI_PERIPH_CMT_PARAM
{
    uint8_t  available;          /**< OUT: vždy 1 (CMT je u všech platforem). */
    uint8_t  state;              /**< OUT: 0=STOP, 1=PLAY, 2=RECORD. */
    uint8_t  paused;             /**< OUT: 1 = v PLAY/RECORD stojí motor (g_cmt.paused), páska stojí. */
    uint8_t  filled;             /**< OUT: 1 = je nahrán MZF (g_cmt.ext != NULL). */
    uint8_t  polarity_inverted;  /**< OUT: 1 = signál zvukových záznamů z WAV se obrací (volba Invert WAV signal). */
    uint8_t  sw4_on;             /**< OUT: 1 = zadní přepínač SW4 v poloze ON (g_cmt.sw4_on). */
    uint8_t  read_inverted;      /**< OUT: 1 = úroveň čtená na PC5 je proti output obrácená (g_cmt.read_invert: externí magnetofon a SW4 v obracející poloze). */
    uint8_t  external_recorder;  /**< OUT: 1 = externí magnetofon (g_cmt.external): počítač motor neovládá, motor_on je klopný obvod PC4. */
    uint8_t  cmtspeed;           /**< OUT: en_CMTSPEED (rychlost CMT). */
    uint8_t  cpu_boost;          /**< OUT: 1 = CPU boost aktivní. */
    uint8_t  mzfsize_check;      /**< OUT: 1 = MZF size check zapnut. */
    uint8_t  output;             /**< OUT: aktuální výstupní bit (na PIO). */
    uint8_t  playsts;            /**< OUT: en_CMTEXT_BLOCK_PLAYSTS. */
    uint8_t  cmthack_enabled;    /**< OUT: 1 = cmthack ROM patch nainstalován (CMTHACK_TEST_IS_INSTALLED). */
    uint8_t  direct_save;        /**< OUT: 1 = patch zápisových rutin ROM (Direct Save) je teď v ROM (CMTHACK_TEST_SAVE_INSTALLED; v RECORD 0). */
    uint8_t  direct_save_enabled; /**< OUT: 1 = nastavení `[CMTHACK] direct_save` je zapnuté (g_cmthack.direct_save). */
    uint8_t  motor_known;        /**< OUT: 1 = stav motoru je znám (cmt_motor_get_state()). */
    uint8_t  motor_on;           /**< OUT: 1 = motor běží (platí jen s motor_known). */
    uint64_t start_time;         /**< OUT: gdg_total_ticks při zahájení PLAY/RECORD. */
    uint64_t paused_time;        /**< OUT: gdg_total_ticks při pauznutí. */
    char     image_basename[64]; /**< OUT: jen filename (basename) MZF, NUL-terminated. */
    double   default_pulses_us[4]; /**< OUT: délky pulzů výchozí rychlosti v µs (LONG high, LONG low,
                                        SHORT high, SHORT low) - pro poměr i CMTSPEED_CUSTOM. */
    double   custom_pulses_us[4];  /**< OUT: uložené výchozí vlastní délky pulzů v µs (g_cmt.mz_custom_pulses),
                                        platí při cmtspeed == CMTSPEED_CUSTOM. */
} st_DBGAPI_PERIPH_CMT_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_PERIPH_QD.
 *
 * Snapshot Quick Disk (MZ-1F11) modulu. CFG_HWEXT_HAVE_QDISK=1 default
 * u všech tří platforem, ale Quick Disk lze runtime detach (= `g_qdisk.
 * connected != CONNECTED`). Build bez CFG_HWEXT_HAVE_QDISK = handler
 * vrátí `available=0`.
 *
 * `type` 0=IMAGE, 1=VIRTUAL, 2=UNICARD. `image_basename` jen pro
 * IMAGE/UNICARD mode (jméno mountnutého .mzq souboru); pro VIRTUAL mode
 * vrátí prázdný string. `vrtsts` je en_QDISK_VRTSTS pro VIRTUAL mode
 * (= state machine pozice v emulaci formátu).
 */
typedef struct st_DBGAPI_PERIPH_QD_PARAM
{
    uint8_t  available;          /**< OUT: 1 = QD compiled + connected, 0 = ne. */
    uint8_t  type;               /**< OUT: 0=IMAGE, 1=VIRTUAL, 2=UNICARD. */
    uint8_t  status;             /**< OUT: g_qdisk.status (QDSTS_* bitfield). */
    uint8_t  readonly;           /**< OUT: efektivní R/O flag. */
    uint8_t  replay_protect;     /**< OUT: ochrana po přehrání záznamu vstupů, do resetu od uživatele. */
    uint8_t  user_readonly;      /**< OUT: persistent user R/O preference. */
    uint8_t  fs_readonly;        /**< OUT: runtime FS write-protect detect. */
    uint8_t  storage_mode;       /**< OUT: en_QDISK_STORAGE_MODE (0/1/2). */
    uint8_t  vrtsts;             /**< OUT: en_QDISK_VRTSTS (jen VIRTUAL mode). */
    uint32_t image_position;     /**< OUT: aktuální pozice hlavy v image. */
    uint32_t virt_files_count;   /**< OUT: virt_files_count (VIRTUAL mode). */
    uint32_t virt_file_num;      /**< OUT: virt_file_num (VIRTUAL mode). */
    uint16_t virt_mzfbody_size;  /**< OUT: aktuální MZF body size (VIRTUAL mode). */
    uint16_t out_crc16;          /**< OUT: out_crc16 z QDSIO. */
    char     image_basename[64]; /**< OUT: jen filename (basename) .mzq, NUL-terminated. */
} st_DBGAPI_PERIPH_QD_PARAM;


/* ============================================================================
 * V1.D.4 - Input + Frame Resources structs
 * ============================================================================ */

/**
 * @brief Jeden záznam stisknuté klávesy pro keyboard state snapshot.
 *
 * Vrácený pressed_keys[] obsahuje co je v `effective` matici (= real
 * AND virtual) v pozici col,bit aktivní (= bit clear, viz logika Sharp
 * matrix). `name` obsahuje UPPERCASE symbolické jméno (RETURN, SPACE,
 * ARROW_UP, ...) z hid_keymap tabulky; pro pozice bez named entry
 * zůstává prázdný string a klient si může jméno odvodit z col,bit.
 */
typedef struct st_DBGAPI_INPUT_KBD_PRESSED_KEY
{
    uint8_t col;                  /**< OUT: 0..9 sloupec matice. */
    uint8_t bit;                  /**< OUT: 0..7 bit ve sloupci. */
    char    name[24];             /**< OUT: jméno klávesy nebo prázdný string. */
} st_DBGAPI_INPUT_KBD_PRESSED_KEY;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_INPUT_KEYBOARD_STATE.
 *
 * Snapshot klávesnice. Tři matice (real, virtual, effective) každá 10
 * sloupců po 8 bitech (= aktivní bit = clear, idle = 1). Effective je
 * pre-počítaný AND obou matric (= co CPU efektivně vidí). Decode
 * pressed_keys obsahuje seznam aktivních pozic s jmenovaným mapováním
 * (max 32 - kdyby uživatel držel cca celou klávesnici); pokud reálně
 * stisk > pole, `pressed_truncated=1`.
 *
 * Klávesová matrix je sjednocená napříč MZ-700/MZ-800/MZ-1500 (= layout
 * v iface_keyboard.c je shodný), proto handler vrací stejnou strukturu
 * bez per-platform větvení.
 */
typedef struct st_DBGAPI_INPUT_KBD_STATE_PARAM
{
    uint8_t real_matrix[10];      /**< OUT: g_pio8255.keyboard_matrix. */
    uint8_t virtual_matrix[10];   /**< OUT: g_pio8255.vkbd_matrix. */
    uint8_t effective[10];        /**< OUT: real & virtual (= co CPU vidí). */
    uint32_t pressed_count;       /**< OUT: počet aktivních pozic v effective. */
    uint8_t  pressed_truncated;   /**< OUT: 1 = aktivních > kapacita pressed_keys. */
    uint8_t  _pad[3];             /**< Zarovnání. */
    st_DBGAPI_INPUT_KBD_PRESSED_KEY pressed_keys[32]; /**< OUT: decode. */
} st_DBGAPI_INPUT_KBD_STATE_PARAM;


/**
 * @brief Jeden záznam v keyboard matrix info tabulce.
 *
 * Pro Resource `emulator://input/keyboard/matrix_info`. Tabulka
 * jména -> (col, bit) je sjednocená napříč platformami. `needs_shift`=1
 * znamená klávesa vyžaduje současný stisk SHIFT (col 8 bit 0).
 */
typedef struct st_DBGAPI_INPUT_KBD_MATRIX_KEY
{
    uint8_t col;                  /**< OUT: 0..9 sloupec matice. */
    uint8_t bit;                  /**< OUT: 0..7 bit. */
    uint8_t needs_shift;          /**< OUT: 1 = klávesa pod SHIFT. */
    uint8_t _pad;
    char    name[24];             /**< OUT: UPPERCASE jméno klávesy. */
} st_DBGAPI_INPUT_KBD_MATRIX_KEY;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_INPUT_KEYBOARD_MATRIX_INFO.
 *
 * Statická popisná tabulka. Caller poskytne pole `keys[80]` (= 10 cols
 * x 8 bits horní limit, ve skutečnosti aktuálně cca 40 entries včetně
 * aliasů). `key_count` udává kolik je validních.
 *
 * `platform` rozliší výstupní target (mz700/mz800/mz1500) i přes to
 * že tabulka aktuálně nemá per-platform varianty. Klient si může na
 * základě tohoto pole zobrazit správný label.
 */
typedef struct st_DBGAPI_INPUT_KBD_MATRIX_INFO_PARAM
{
    char    platform[16];         /**< OUT: "mz700"/"mz800"/"mz1500". */
    uint32_t key_count;           /**< OUT: počet validních entries. */
    st_DBGAPI_INPUT_KBD_MATRIX_KEY keys[80]; /**< OUT: tabulka. */
} st_DBGAPI_INPUT_KBD_MATRIX_INFO_PARAM;


/**
 * @brief Per-port stav joysticku pro snapshot.
 *
 * `connected` odráží runtime config (= JOY_TYPE_NONE -> 0, jinak 1).
 * `state_bits` je active-HIGH bitmask (bit 0=UP, 1=DOWN, 2=LEFT,
 * 3=RIGHT, 4=FIRE1, 5=FIRE2) - mapping z `native_state`, tedy
 * `g_joy.dev[].state` se stiskem z MCP (`mcp_press`); živé SDL neobsahuje.
 * Stisk z MCP se ukáže i u portu typu NONE (`connected` = 0).
 * `device_name` je "none"/"num_keypad"/"joystick" podle en_JOY_TYPE.
 */
typedef struct st_DBGAPI_INPUT_JOY_PORT
{
    uint8_t connected;            /**< OUT: 1 = type != JOY_TYPE_NONE. */
    uint8_t state_bits;           /**< OUT: active-HIGH bitmask (i u portu typu NONE, stisk z MCP). */
    uint8_t native_state;         /**< OUT: g_joy.dev[].state (u typu NONE 0FFh) bez bitů mcp_press (active-LOW). */
    uint8_t _pad;
    char    device_name[16];      /**< OUT: "none"/"num_keypad"/"joystick". */
} st_DBGAPI_INPUT_JOY_PORT;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_INPUT_JOYSTICK_STATE.
 *
 * Per-port state pro porty 0 a 1. Pro MZ-700 je `g_joy` přítomen ale
 * type bývá NONE (= joystick HW není standardní pro MZ-700, jen MZ-800/
 * MZ-1500 mají dedikované porty). `available_per_port` = 1 znamená
 * connected (= dále má smysl číst `state_bits`).
 */
typedef struct st_DBGAPI_INPUT_JOY_STATE_PARAM
{
    st_DBGAPI_INPUT_JOY_PORT port[2]; /**< OUT: porty 0 a 1. */
} st_DBGAPI_INPUT_JOY_STATE_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_FRAME_FRAMEBUFFER_INFO.
 *
 * Shape metadata aktuálního framebufferu. `pixel_format` 0=INDEX8 (= MZ
 * nativně používá INDEX8 s palette), `bytes_per_pixel` odpovídá. Klient
 * který chce RGBA pixely musí použít `frame/screenshot.raw` Resource
 * (dispatch tam dělá INDEX8 -> RGBA expand).
 *
 * `framebuffer_state` odráží `en_FBSTATE` bitmask (1=SCREEN_CHANGED,
 * 2=BORDER_CHANGED). `dirty` je odvozený `state != FB_STATE_NOT_CHANGED`.
 */
typedef struct st_DBGAPI_FRAME_FB_INFO_PARAM
{
    uint32_t width;               /**< OUT: VIDEO_DISPLAY_WIDTH (např. 928). */
    uint32_t height;              /**< OUT: VIDEO_DISPLAY_HEIGHT (např. 288). */
    uint32_t last_screen_id;      /**< OUT: fbsnapshot_screen_id (frame counter). */
    uint32_t bytes_per_pixel;     /**< OUT: 1 pro INDEX8. */
    uint8_t  framebuffer_state;   /**< OUT: en_FBSTATE bitmask. */
    uint8_t  pixel_format;        /**< OUT: 0=INDEX8. */
    uint8_t  dirty;               /**< OUT: 1 = state != NOT_CHANGED. */
    uint8_t  has_palette;         /**< OUT: 1 = INDEX8 vyžaduje palette pro decode. */
    uint32_t palette_size;        /**< OUT: počet platných entries v palette (16 pro Sharp MZ). */
    uint32_t palette[16];         /**< OUT: RGB 0x00RRGGBB per index (DISPLAY_MZCOLORS). */
} st_DBGAPI_FRAME_FB_INFO_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_FRAME_SCREENSHOT_RAW.
 *
 * Caller poskytne `buffer` o velikosti `buffer_capacity` (= max bytes
 * který umí přijmout). Handler vyplní `width`, `height`, `pixel_format`
 * a do bufferu zapíše pixel data v RGBA8888 layoutu (= 4 bajty per pixel
 * v pořadí R, G, B, A=0xff). Pokud aktuální framebuffer nemá data
 * (`available=0`), buffer zůstane nedotčen.
 *
 * `downscale_factor` 1 = native rozlišení, 2 = polovina (= každý 2.
 * pixel v obou osách), 4 = čtvrtina. Caller nastaví požadovaný faktor
 * před voláním; handler ho respektuje, pokud výsledek vejde do buffer
 * capacity. Pokud ne, handler downscale zvýší a vrátí použitou hodnotu.
 *
 * Threading: handler bere `fbsnapshot_pixels_mutex` a kopíruje (= raw
 * data jsou stabilní jen po dobu lockního okna).
 *
 * V1.E.6.C - headless fallback: pokud `g_iface_video->fbsnapshot_pixels`
 * je NULL (= SDL render thread neběží, typicky `--mcp-pipe` headless
 * mode), handler přepne na GDG live buffer `g_framebuffer.pixels` a
 * vrátí `fallback_source = SCREENSHOT_SRC_GDG_LIVE`. V GUI mode s
 * běžícím SDL render threadem zůstává `SCREENSHOT_SRC_SDL_SNAPSHOT`.
 */
enum
{
    SCREENSHOT_SRC_SDL_SNAPSHOT = 0, /**< Source: iface_video->fbsnapshot_pixels (GUI cesta). */
    SCREENSHOT_SRC_GDG_LIVE     = 1, /**< Source: g_framebuffer.pixels (headless fallback). */
};

typedef struct st_DBGAPI_FRAME_SCREENSHOT_RAW_PARAM
{
    uint8_t  available;           /**< OUT: 1 = data zapsána, 0 = framebuffer prázdný. */
    uint8_t  pixel_format;        /**< OUT: 0=RGBA8888 (po dispatch expandu). */
    uint8_t  downscale_factor;    /**< IN/OUT: 1/2/4. */
    uint8_t  fallback_source;     /**< OUT: 0=sdl_snapshot, 1=gdg_live (V1.E.6.C). */
    uint32_t width;               /**< OUT: width po downscale. */
    uint32_t height;              /**< OUT: height po downscale. */
    uint32_t bytes_per_pixel;     /**< OUT: 4 pro RGBA8888. */
    uint32_t source_screen_id;    /**< OUT: fbsnapshot_screen_id v okamžiku snapshotu. */
    size_t   buffer_capacity;     /**< IN: max bytů které buffer pojme. */
    size_t   buffer_size;         /**< OUT: kolik bytů handler skutečně zapsal. */
    uint8_t *buffer;              /**< IN: caller alokovaný buffer pro pixels. */
    st_DBGAPI_FRAME_HASH_PARAM hash; /**< OUT: SHA-256 obrazu ze stejného zdroje jako pixely (plná velikost bez downscale), VRAM a pozice paprsku. */
} st_DBGAPI_FRAME_SCREENSHOT_RAW_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_FRAME_SCREENSHOT_PNG.
 *
 * Handler enkóduje aktuální framebuffer (= stejná pixel cesta jako
 * screenshot_raw: INDEX8 buffer) do PNG přes jádro screenshotu
 * (screenshot_encode_png): oblast, měřítko a ořez podle `opts`. Nulová
 * `opts` (memset 0) = celý framebuffer 1:1 bez ořezu, tedy identický
 * obsah jako raw při factor=1.
 *
 * Při úspěchu `available=1`, `buffer` ukazuje na handlerem alokovaný
 * PNG file stream (glib alokace) a `buffer_size` je jeho délka; dispatch
 * ho base64-enkóduje a poté MUSÍ uvolnit přes `g_free`. Při neúspěchu
 * (framebuffer nepřipravený, paleta neinicializovaná, selhání enkódu)
 * `available=0`, `buffer=NULL`, `reason` vyplněno.
 *
 * Pravidla vlastnictví: `buffer` vlastní dispatch po návratu handleru a
 * uvolňuje ho přes `g_free` po base64 enkódování.
 */
typedef struct st_DBGAPI_FRAME_SCREENSHOT_PNG_PARAM
{
    st_SCREENSHOT_OPTS opts;      /**< IN: oblast, měřítko, ořez (memset 0 = celý framebuffer 1:1). */
    uint8_t  hires;               /**< OUT: měřítko native ponechalo šířku 640 bodů. */
    uint8_t  bad_opts;            /**< OUT: při available=0 - neplatné opts (ořez mimo obraz, měřítko), reason popisuje. */
    uint8_t  available;           /**< OUT: 1 = PNG stream zapsán, 0 = nedostupný. */
    uint8_t  _pad[3];
    uint32_t width;               /**< OUT: šířka obrázku v pixelech. */
    uint32_t height;              /**< OUT: výška obrázku v pixelech. */
    uint8_t *buffer;              /**< OUT: handlerem alokovaný PNG stream (g_free), NULL při chybě. */
    size_t   buffer_size;         /**< OUT: délka PNG streamu v bajtech. */
    char     reason[64];          /**< OUT: důvod proč není dostupný (jen při available=0). */
    st_DBGAPI_FRAME_HASH_PARAM hash; /**< OUT: SHA-256 obrazu ze stejného zdroje jako PNG (celý framebuffer, bez ohledu na oblast a měřítko), VRAM a pozice paprsku. */
} st_DBGAPI_FRAME_SCREENSHOT_PNG_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_GET_VIDEO_TEXT_DUMP.
 *
 * Text mode dump pro MZ-700 (D000-D3E7 chars + D800-DBE7 attributes, 40
 * cols x 25 rows), tedy obsah, který CPU vidí na těchto adresách. MZ-1500
 * v MZ-700 compat mode má stejný layout; MZ-800 v 700 mode také, jen
 * fyzicky na VRAM[0x1000..] a VRAM[0x1800..] (viz handler v dbgapi.c). Pro
 * MZ-800 v 800 mode (= GDG grafický mode) `available=0` + důvod.
 *
 * `chars` jsou syrové bajty VRAM, tedy Sharp display code (ne Sharp
 * ASCII; převod dělá klient). `attributes` jsou raw bajty atributu char
 * cellu (význam záleží na MZARCH; klient si interpretaci řeší sám).
 */
typedef struct st_DBGAPI_VIDEO_TEXT_DUMP_PARAM
{
    uint8_t  available;           /**< OUT: 1 = data validní. */
    uint8_t  _pad[3];
    char     platform[16];        /**< OUT: "mz700"/"mz800"/"mz1500". */
    char     reason[64];          /**< OUT: vyplněno pokud available=0. */
    uint32_t cols;                /**< OUT: počet sloupců (40 pro MZ-700). */
    uint32_t rows;                /**< OUT: počet řádků (25 pro MZ-700). */
    uint32_t cell_count;          /**< OUT: cols * rows (max 1000 v MZ-700). */
    uint8_t  chars[1000];         /**< OUT: Sharp ASCII bajty, row-major. */
    uint8_t  attributes[1000];    /**< OUT: per-cell attribute bajty. */
} st_DBGAPI_VIDEO_TEXT_DUMP_PARAM;


/**
 * @brief Maximální délka jména watch řádku v request/response paramu.
 *
 * Drží se v sync s `WATCH_EMU_SNAPSHOT_NAME_MAX` (watch_emu_cache.h).
 * Delší jména se ořežou.
 */
#define DBGAPI_WATCH_SNAPSHOT_NAME_MAX 64


/**
 * @brief Parametr pro DBGAPI_CMD_GET_WATCH_SNAPSHOT.
 *
 * Lookup watch řádku v EMU-side thread-safe zrcadle (`watch_emu_cache`)
 * podle jména. Handler nečte storage z UI vlákna - přečte mirror přes
 * `watch_emu_cache_get_by_name`. Mirror je naplňován UI vláknem jednou
 * per frame (= 1-frame stale akceptovatelné per scope V1.D.2.C).
 *
 * Pokud řádek se zadaným jménem v mirror není (= neexistuje nebo je
 * anonymní), `found=0` a ostatní fields jsou 0.
 *
 * Jméno je case-sensitive (= shoda s UI publikací).
 */
typedef struct st_DBGAPI_WATCH_SNAPSHOT_PARAM
{
    char     name[DBGAPI_WATCH_SNAPSHOT_NAME_MAX]; /**< IN: hledané jméno (NUL-terminated). */
    uint8_t  found;                                /**< OUT: 1 = nalezeno, 0 jinak. */
    uint8_t  snapshot_active;                      /**< OUT: 1 = baseline aktivní (delta_int má smysl). */
    uint8_t  min_max_valid;                        /**< OUT: 1 = min/max smysluplné (int typ). */
    uint8_t  _pad;
    int32_t  row_id;                               /**< OUT: stable id watch řádku. */
    int32_t  type_snap;                            /**< OUT: en_WATCH_TYPE v okamžiku publish. */
    int64_t  snap_int;                             /**< OUT: snapshot baseline (sign-extended). */
    int64_t  cur_int;                              /**< OUT: aktuální hodnota (sign-extended). */
    int64_t  delta_int;                            /**< OUT: cur - snap (jen pokud snapshot_active). */
    int64_t  min_int;                              /**< OUT: min od init/reset (sign-extended). */
    int64_t  max_int;                              /**< OUT: max od init/reset (sign-extended). */
    uint64_t change_count;                         /**< OUT: počet změn od init/reset. */
} st_DBGAPI_WATCH_SNAPSHOT_PARAM;


/* ============================================================================
 * mzdos-support 0007 - Direct memory region read
 *
 * Tenké MCP wrappery existujících `dbgapi_regions_enumerate` /
 * `dbgapi_regions_read` z `dbgapi_regions.h`. Žádný refactor backend - jen
 * dispatch pattern + emu vlákno safe-point bounce.
 * ============================================================================ */

/**
 * @brief Parametr pro CMD_REGIONS_ENUMERATE.
 *
 * Dva režimy:
 *  - `out != NULL`: caller alokuje pole `out` o velikosti `max_count`.
 *    Handler vyplní entries a počet v `out_count` (výčet useknutý na
 *    `max_count`).
 *  - `out == NULL`: handler vrátí kopii **všech** regionů v `out_dup`
 *    (dbgapi_regions_enumerate_dup, bez stropu) a počet v `out_count`;
 *    `max_count` se ignoruje. Kopii vlastní caller (g_free).
 *
 * Per documentation v dbgapi_regions.h - IDs jsou stable v rámci jedné
 * enumerate volání; mezi voláními se po HW reconfigure (= memext/ramdisk
 * attach/detach) může změnit. Změnu hlásí generace rozložení
 * (`out_layout_gen`), kterou read/write přijmou v `layout_gen`.
 *
 * @field out            (IN/OUT) Pole alokované callerem (min `max_count` položek), nebo NULL.
 * @field max_count      (IN) Velikost pole `out`.
 * @field out_count      (OUT) Skutečný počet zapsaných / vrácených položek.
 * @field out_dup        (OUT) Jen při `out == NULL`: kopie všech regionů
 *                       (st_REGION_DESC*), NULL při prázdném výčtu.
 * @field out_layout_gen (OUT) Jen při `out == NULL`: generace rozložení
 *                       vráceného výčtu (dbgapi_regions_enumerate_dup_gen()).
 */
typedef struct st_DBGAPI_REGIONS_ENUM_PARAM
{
    void *out;       /* st_REGION_DESC* (= dbgapi_regions.h) */
    int max_count;
    int out_count;
    void *out_dup;   /* st_REGION_DESC*, g_free callerem (režim out == NULL) */
    uint32_t out_layout_gen;
} st_DBGAPI_REGIONS_ENUM_PARAM;

/**
 * @brief Parametr pro CMD_REGIONS_READ.
 *
 * Caller předává region_id (= z poslední enumerate volání), offset
 * v rámci regionu, výstupní buffer + požadovanou délku. Handler vyplní
 * out_count s skutečně přečtenou délkou (= clamp pokud offset+len > size).
 *
 * @field region_id   (IN) ID z poslední enumerate.
 * @field offset      (IN) Offset v rámci regionu (0..size-1).
 * @field buf         (IN/OUT) Buffer alokovaný callerem (min `len` bajtů).
 * @field len         (IN) Požadovaná délka.
 * @field out_count   (OUT) Skutečně přečtená délka. -1 při chybě,
 *                    DBGAPI_REGIONS_ERR_STALE (-2) při ID ze starší
 *                    generace rozložení.
 * @field layout_gen  (IN) Generace výčtu, ze kterého `region_id` pochází
 *                    (`out_layout_gen` z CMD_REGIONS_ENUMERATE); 0 = bez
 *                    kontroly (Memory Browser, interní volající).
 */
typedef struct st_DBGAPI_REGIONS_READ_PARAM
{
    int region_id;
    uint32_t offset;
    uint8_t *buf;
    uint32_t len;
    int out_count;
    uint32_t layout_gen;
} st_DBGAPI_REGIONS_READ_PARAM;

/**
 * @brief Parametr pro CMD_REGIONS_WRITE.
 *
 * Caller předává region_id, offset, vstupní data + délku. Handler
 * vyplní out_count s skutečně zapsanou délkou. -1 při chybě (= region
 * disconnected / read-only / unknown id).
 *
 * Pro REGION_KIND_MEMEXT_FLASH a REGION_KIND_PROHIBITED_SHADOW vrátí
 * backend -1 (= read-only z pohledu Memory Browseru, resp. virtual
 * region).
 *
 * `layout_gen` má stejný význam jako u st_DBGAPI_REGIONS_READ_PARAM
 * (0 = bez kontroly); při ID ze starší generace je `out_count`
 * DBGAPI_REGIONS_ERR_STALE (-2) a nic se nezapíše.
 *
 * `cond` (NULL = bez podmínky) je podmíněný zápis podle
 * st_DBGAPI_WRITE_COND: hash přes bajty, které zápis po ořezu na konec
 * regionu přepíše. Neplatné ID, jiná generace nebo region jen pro čtení
 * skončí chybou zápisu, podmínka se pak nevyhodnotí.
 */
typedef struct st_DBGAPI_REGIONS_WRITE_PARAM
{
    int region_id;
    uint32_t offset;
    const uint8_t *data;
    uint32_t len;
    int out_count;
    uint32_t layout_gen;
    st_DBGAPI_WRITE_COND *cond;
} st_DBGAPI_REGIONS_WRITE_PARAM;


/** @brief Největší počet položek jedné dávky DBGAPI_CMD_REGIONS_WRITE_MULTI. */
#define DBGAPI_REGIONS_WRITE_MULTI_MAX_ITEMS 4096u
/** @brief Největší součet délek položek jedné dávky DBGAPI_CMD_REGIONS_WRITE_MULTI (64 KiB). */
#define DBGAPI_REGIONS_WRITE_MULTI_MAX_BYTES 0x10000u

/**
 * @brief Jedna položka dávky DBGAPI_CMD_REGIONS_WRITE_MULTI.
 *
 * Vlastnictví: `data` patří odesílateli a musí platit do návratu ze synchronního
 * odeslání (dbgapi_ui_submit_cmd_sync_ex()).
 */
typedef struct st_DBGAPI_REGIONS_WRITE_ITEM
{
    int region_id;          /**< ID regionu z výčtu s generací `layout_gen` dávky */
    uint32_t offset;        /**< offset v regionu */
    const uint8_t *data;    /**< bajty k zápisu; nesmí být NULL */
    uint32_t len;           /**< délka, > 0; `offset + len` nesmí přesáhnout velikost regionu */
} st_DBGAPI_REGIONS_WRITE_ITEM;

/**
 * @brief Parametr pro DBGAPI_CMD_REGIONS_WRITE_MULTI: dávka zápisů do regionů.
 *
 * Obsluha (vlákno emulace, mezi instrukcemi) nejdřív ověří celou dávku: `count` 1 až
 * @ref DBGAPI_REGIONS_WRITE_MULTI_MAX_ITEMS, součet délek nejvýš
 * @ref DBGAPI_REGIONS_WRITE_MULTI_MAX_BYTES, u každé položky `data != NULL`, `len > 0`,
 * region existuje, je zapisovatelný a připojený a `offset + len` nepřesáhne jeho velikost;
 * při `layout_gen != 0` obsluha nejdřív obnoví výčet regionů (dbgapi_regions_refresh()) a generace
 * rozložení musí odpovídat dbgapi_regions_layout_gen(); změna sestavy HW, kterou zatím nikdo
 * nevyčetl, se tak pozná hned a volající dostane DBGAPI_REGIONS_ERR_STALE.
 * Při jakékoli chybě se **nezapíše nic** (vše nebo nic). Pak zapíše všechny položky
 * v pořadí dávky stejnou cestou jako DBGAPI_CMD_REGIONS_WRITE (dbgapi_regions_write_gen(),
 * včetně RAM Write Logu, bez breakpointů zápisu), takže program nevidí rozpracovanou dávku.
 *
 * Při `refresh_screen` obsluha po zápisu zavolá mzarch_forced_full_screen_refresh()
 * (totéž co DBGAPI_CMD_SCREEN_REFRESH): zápis regionu sám obraz nepřekreslí.
 *
 * Výsledek: `rq->success` = všechny položky zapsané celé; `out_count` = součet zapsaných
 * bajtů, -1 při neplatné dávce, DBGAPI_REGIONS_ERR_STALE při jiné generaci;
 * `out_failed_item` = index první neplatné položky, -1 = žádná (i při chybě celé dávky,
 * např. počtu položek nebo generace).
 */
typedef struct st_DBGAPI_REGIONS_WRITE_MULTI_PARAM
{
    const st_DBGAPI_REGIONS_WRITE_ITEM *items; /**< položky; nesmí být NULL */
    unsigned count;          /**< 1 až DBGAPI_REGIONS_WRITE_MULTI_MAX_ITEMS */
    uint32_t layout_gen;     /**< 0 = bez kontroly, jinak jako u DBGAPI_CMD_REGIONS_WRITE */
    uint8_t refresh_screen;  /**< 1 = po zápisu mzarch_forced_full_screen_refresh() */
    int out_count;           /**< OUT: součet zapsaných bajtů; -1 neplatná dávka, DBGAPI_REGIONS_ERR_STALE */
    int out_failed_item;     /**< OUT: index první neplatné položky, -1 = žádná */
} st_DBGAPI_REGIONS_WRITE_MULTI_PARAM;


/**
 * @brief Výstupní parametr pro DBGAPI_CMD_GET_SPEED.
 *
 * Read-only snapshot stavu emulační rychlosti. Handler v dbgapi.c
 * vyplní všechna pole z g_customspeed / g_emulator a vrátí success=true
 * (= pure read bez side efektu).
 *
 * @field current_percent Aktuálně nastavená rychlost v procentech
 *                        (= customspeed_get_current_speed(), 1..4000).
 *                        Význam i při zapnutém max_speed (= poslední
 *                        custom % před warpem), ale při warpu se reálné
 *                        tempo neřídí touto hodnotou.
 * @field max_speed       1 = warp (unthrottled) aktivní, 0 = throttled.
 * @field mode            Textový režim: "max" pokud max_speed,
 *                        jinak "custom" pokud current_percent != 100,
 *                        jinak "normal". NUL-terminated.
 * @field status          Informativní status string z
 *                        emulator_get_speed_status_as_text() (= UI text,
 *                        může být lokalizovaný). NUL-terminated.
 */
typedef struct st_DBGAPI_GET_SPEED_PARAM
{
    uint32_t current_percent;
    uint8_t  max_speed;
    char     mode[16];
    char     status[32];
} st_DBGAPI_GET_SPEED_PARAM;

/**
 * @brief Hodnoty pole `mode` pro st_DBGAPI_SET_SPEED_PARAM.
 *
 * Caller (= MCP dispatch) přeloží string mode z JSON na tento enum.
 * Handler v dbgapi.c podle něj zvolí core funkci.
 */
typedef enum en_DBGAPI_SPEED_MODE
{
    DBGAPI_SPEED_MODE_NORMAL = 0, /**< 100 % (= emulator_switch_to_normal_speed) */
    DBGAPI_SPEED_MODE_CUSTOM = 1, /**< Konkrétní % z pole percent (= customspeed_set_request + warp off) */
    DBGAPI_SPEED_MODE_MAX    = 2, /**< Warp (= emulator_max_speed(true)) */
    DBGAPI_SPEED_MODE_STEP   = 3, /**< Relativní delta z pole step (= customspeed_step_*) */
} en_DBGAPI_SPEED_MODE;

/**
 * @brief Vstupní parametr pro DBGAPI_CMD_SET_SPEED.
 *
 * Handler v dbgapi.c podle `mode` vykoná příslušnou speed operaci na emu
 * vlákně. Po úspěchu vyplní out_* pole aktuálním stavem (= echo pro
 * klienta, ekvivalent GET_SPEED bez druhého round-tripu).
 *
 * Sémantika max speed: zapíná se mode=MAX, vypíná přechodem na
 * NORMAL/CUSTOM (= žádný separátní max_off mode). STEP nemění warp flag,
 * pouze custom %.
 *
 * @field mode      en_DBGAPI_SPEED_MODE - která akce.
 * @field percent   Pro mode=CUSTOM cílové % (1..4000, clamp v core).
 *                  Ignorováno pro ostatní mody.
 * @field step      Pro mode=STEP relativní delta (kladná up, záporná
 *                  down, 0 = no-op). Ignorováno pro ostatní mody.
 * @field out_current_percent Aktuální % po operaci (= echo).
 * @field out_max_speed       Warp flag po operaci (= echo).
 * @field out_mode            Textový režim po operaci ("max"/"custom"/
 *                            "normal"). NUL-terminated.
 */
typedef struct st_DBGAPI_SET_SPEED_PARAM
{
    en_DBGAPI_SPEED_MODE mode;
    int      percent;
    int      step;
    uint32_t out_current_percent;
    uint8_t  out_max_speed;
    char     out_mode[16];
} st_DBGAPI_SET_SPEED_PARAM;


/* ============================================================================
 * CMT-A: transport + recording + cmthack toggle
 * ============================================================================ */

/**
 * @brief Akce transportu pásky pro DBGAPI_CMD_CMT_TRANSPORT.
 *
 * Sjednocuje pět transport operací do jednoho cmd. PAUSE používá navíc
 * pole `pause_value` (= 0 odpauzovat, nenula pauznout); ostatní akce
 * `pause_value` ignorují.
 */
typedef enum en_DBGAPI_CMT_TRANSPORT_ACTION
{
    DBGAPI_CMT_TRANSPORT_PLAY = 0,    /**< cmt_play() */
    DBGAPI_CMT_TRANSPORT_PLAY_PAUSED, /**< cmt_play_paused() */
    DBGAPI_CMT_TRANSPORT_STOP,        /**< cmt_stop() */
    DBGAPI_CMT_TRANSPORT_PAUSE,       /**< cmt_pause(pause_value) */
    DBGAPI_CMT_TRANSPORT_EJECT,       /**< cmt_eject() */
} en_DBGAPI_CMT_TRANSPORT_ACTION;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TRANSPORT.
 *
 * Klient zvolí akci a (pro PAUSE) hodnotu pause_value. Handler v dbgapi.c
 * zavolá odpovídající cmt_* funkci na emu vlákně. Transport funkce
 * samy validují stav (= no-op pokud nelze provést), proto out_result
 * je 0 a success true i pro no-op (operace proběhla = byla vykonána
 * příslušná cmt_* funkce, která se sama rozhodla nic nedělat).
 *
 * @invariant action je platná hodnota en_DBGAPI_CMT_TRANSPORT_ACTION,
 *            jinak handler vrátí success=false a out_result=-1.
 */
typedef struct st_DBGAPI_CMT_TRANSPORT_PARAM
{
    en_DBGAPI_CMT_TRANSPORT_ACTION action; /**< IN: zvolená transport akce. */
    uint8_t pause_value;                   /**< IN: hodnota pro PAUSE (0/1). */
    int     out_result;                    /**< OUT: 0 = OK, -1 = neznámá akce. */
    uint8_t out_recorded;                  /**< OUT: 1 = STOP ukončil nahrávání (platí out_rec_*). */
    uint32_t out_rec_mzf;                  /**< OUT: bloky 0x46 připojené záznamem (jen out_recorded). */
    uint32_t out_rec_raw;                  /**< OUT: bloky 0x18 připojené záznamem (jen out_recorded). */
    char    out_rec_message[ 512 ];        /**< OUT: zpráva záznamu (cmttmz_get_record_message()), jen out_recorded; ukončená nulou. */
    char    out_warning[ 128 ];            /**< OUT: EJECT pásky Modified nebo při RECORD: "Unsaved tape changes were discarded", jinak prázdné. */
    uint8_t out_cmthack;                   /**< OUT: 1 = CMT hack byl v okamžiku příkazu nainstalovaný a PLAY, PLAY_PAUSED nebo PAUSE 1 spustil ze STOP přehrávání (MCP pak přidá varování DBGAPI_CMT_WARNING_DIRECT); volání, které nic neudělalo, 0. */
} st_DBGAPI_CMT_TRANSPORT_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_RECORD.
 *
 * Bez `filepath` (NULL nebo "") zahájí nahrávání do vložené pásky
 * (cmt_record(); bez pásky do nové prázdné). S cestou cmt_record_to_file():
 * navíc po STOP zapíše WAV (.wav) nebo uloží pásku (.tmz, .tzx, .mzt,
 * .mzf, .m12). Nahrávání startuje v pauze. Mimo STOP, s nezapisovatelnou
 * cestou nebo nepodporovanou příponou out_result != 0 a success=false.
 * S cestou během přehrávání záznamu vstupů odmítnuto (out_result -3):
 * zapsal by soubor uživatele (zkouška, WAV, uložení pásky přehrávání).
 */
typedef struct st_DBGAPI_CMT_RECORD_PARAM
{
    const char *filepath;   /**< IN: cílový soubor, nebo NULL / "" = jen do pásky. */
    int         out_result; /**< OUT: 0 = OK, -1 = neplatný param, -2 = cmt_record_to_file selhal, -3 = s cestou při přehrávání záznamu vstupů. */
} st_DBGAPI_CMT_RECORD_PARAM;

/**
 * @brief Varování MCP u spuštění přehrávání se zapnutým CMT hackem (režim načítání Direct).
 *
 * Se zapnutým hackem mimo nahrávání náběžná hrana PC3 přepíná jen
 * náhradní čidlo motoru PC4 (pio8255.c, CMTHACK_TEST_FAKES_MOTOR)
 * a cmt_motor_toggle() se nevolá: příkaz motoru emulovaného programu
 * pásku nerozjede ani nezastaví, takže PLAY čekající na motor nikdy
 * nezačne. cmt_pause(0) (MCP emu_cmt_pause(paused=false)) motor rozběhne
 * bez ohledu na program a páska pak běží. Okno Virtual CMT v Direct
 * tlačítko Play zakáže ("Not used in Direct mode"); MCP příkaz provede
 * a připojí toto varování. Nahrávání ho nedostane: při RECORD hrana PC3
 * řídí deck i s hackem. Emulace se nemění.
 */
#define DBGAPI_CMT_WARNING_DIRECT "Direct loading (CMT hack) is on: a ROM load reads the tape block directly and the emulated program's motor commands do not start or stop the tape. To let the program drive the motor, stop the tape and call emu_cmt_hack_set(enabled=false); to run the tape regardless of the motor, call emu_cmt_pause(paused=false)"

/** @brief Text chyby MCP: vybraná ROM CMT hack nepodporuje (emu_cmt_hack_set(true), emu_cmt_load_directly; cmthack_rom_supported()). */
#define DBGAPI_CMT_NO_HACK_ROM "The selected ROM does not support the CMT hack"

/** @brief Text chyby změny režimu načítání (CMT hack, Load directly) při přehrávání záznamu vstupů (jako okno Virtual CMT). */
#define DBGAPI_CMT_LOADING_MODE_REPLAY "The loading mode cannot be changed while an input replay is recorded or played"

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_HACK_SET.
 *
 * Zapne/vypne cmthack ROM patch (= instant load) stejnou funkcí jádra jako
 * přepínač Loading okna Virtual CMT a položka hlavního menu Use CMT Hack
 * (cmt_loading_mode_apply(-1, enabled, -1); CPU Boost zůstane): změna jen
 * ve STOP, vypnutí smaže stav hacku nad páskou, požadavek beze změny
 * uspěje v každém stavu. Při záznamu vstupů odmítne brána replaye, při
 * přehrávání vstupů příkaz sám. Po operaci (i neúspěšné) handler vyplní
 * out_installed z CMTHACK_TEST_IS_INSTALLED (= echo skutečného stavu).
 */
typedef struct st_DBGAPI_CMT_HACK_SET_PARAM
{
    uint8_t enabled;       /**< IN: 1 = zapnout patch, 0 = vypnout. */
    uint8_t out_installed; /**< OUT: stav patche po operaci (CMTHACK_TEST_IS_INSTALLED). */
    int     out_result;    /**< OUT: 0 = OK, -1 = mimo STOP (DBGAPI_CMT_EDIT_NOT_STOPPED), -3 = přehrávání vstupů, -4 = zapnutí s ROM bez podpory hacku (DBGAPI_CMT_NO_HACK_ROM). */
} st_DBGAPI_CMT_HACK_SET_PARAM;


/* ============================================================================
 * mutant mcp-server CMT-B - vlastnosti CMT + práce s páskou
 * ============================================================================ */

/**
 * @brief Vlastnost CMT pro DBGAPI_CMD_CMT_SET_PROPERTY.
 *
 * Sjednocuje čtyři nastavitelné vlastnosti do jednoho cmd s property
 * selektorem. Význam pole `value` závisí na zvolené property (viz
 * st_DBGAPI_CMT_SET_PROPERTY_PARAM).
 */
typedef enum en_DBGAPI_CMT_PROPERTY
{
    DBGAPI_CMT_PROP_SPEED = 0,    /**< value = en_CMTSPEED (1..9 poměr, 10 = CMTSPEED_CUSTOM s uloženými
                                       vlastními pulzy), cmt_change_speed. */
    DBGAPI_CMT_PROP_POLARITY,     /**< value = 0/1, cmt_wav_polarity_set. */
    DBGAPI_CMT_PROP_CPU_BOOST,    /**< value = 0/1, cmt_cpu_boost_set. */
    DBGAPI_CMT_PROP_MZFSIZE_CHECK,/**< value = 0/1, cmt_mzfsize_check_set. */
    DBGAPI_CMT_PROP_CUSTOM_PULSES,/**< pulses_us = vlastní délky pulzů v µs, cmt_change_custom_pulses
                                       (výchozí rychlost se přepne na CMTSPEED_CUSTOM); value se nepoužívá. */
    DBGAPI_CMT_PROP_EXTERNAL,     /**< value = 0/1, cmt_external_recorder_set (externí magnetofon). */
    DBGAPI_CMT_PROP_SW4,          /**< value = 0 (OFF) / 1 (ON), cmt_sw4_set (zadní přepínač SW4). */
} en_DBGAPI_CMT_PROPERTY;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_SET_PROPERTY.
 *
 * Klient zvolí vlastnost a její hodnotu. Pro SPEED je `value` hodnota
 * en_CMTSPEED v rozsahu 1..9 (= CMTSPEED_1_1 .. CMTSPEED_25_14) nebo 10
 * (CMTSPEED_CUSTOM = uložené vlastní délky pulzů); jinou hodnotu handler
 * odmítne s out_result = -1, success = false. Pro POLARITY/CPU_BOOST/
 * MZFSIZE_CHECK/EXTERNAL/SW4 je `value` boolean (0/1). Pro CUSTOM_PULSES nese délky
 * `pulses_us` (každá v rozsahu (0, MZTAPE_PULSE_US_MAX]), jinak -1.
 *
 * @invariant property je platná hodnota en_DBGAPI_CMT_PROPERTY, jinak
 *            handler vrátí success = false a out_result = -1.
 */
typedef struct st_DBGAPI_CMT_SET_PROPERTY_PARAM
{
    en_DBGAPI_CMT_PROPERTY property; /**< IN: zvolená vlastnost. */
    int                    value;    /**< IN: hodnota (význam dle property). */
    double                 pulses_us[4]; /**< IN: jen CUSTOM_PULSES - LONG high, LONG low, SHORT high, SHORT low (µs). */
    int                    out_result; /**< OUT: 0 = OK, -1 = neplatná property/hodnota. */
} st_DBGAPI_CMT_SET_PROPERTY_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_OPEN.
 *
 * Otevře CMT soubor přes cmt_open_file_by_extension (non-UI). Při
 * `play_immediately` handler navíc po úspěšném openu zavolá cmt_play()
 * (= jako Open & Play z UI). Nerozpoznaná přípona nebo selhání
 * cb_open -> out_result != 0, success = false.
 *
 * Po operaci (i při selhání openu) handler vyplní skutečný stav
 * transportu out_state / out_paused - klient z nich pozná, zda páska
 * opravdu hraje (cmt_play může být no-op, např. nepřehratelná páska),
 * a varování otevření pásky out_warning (cmttmz_get_open_warning(): import,
 * bloky, které player neumí, žádný otevřený blok).
 */
typedef struct st_DBGAPI_CMT_OPEN_PARAM
{
    /* out_warning začíná "Unsaved tape changes were discarded", když dosavadní páska byla
     * Modified nebo běželo nahrávání (otevření ji vysune a záznam zahodí). */
    const char *filepath;         /**< IN: cesta k CMT souboru (.tmz/.tzx/.mzf/.mzt/.tap/.wav/...). */
    uint8_t     play_immediately; /**< IN: 1 = po openu spustit přehrávání. */
    int         out_result;       /**< OUT: 0 = OK, -1 = neplatný param, -2 = open selhal. */
    uint8_t     out_state;        /**< OUT: en_CMT_STATE po operaci (0 STOP, 1 PLAY, 2 RECORD). */
    uint8_t     out_paused;       /**< OUT: 1 = transport v pauze (g_cmt.paused) po operaci. */
    char        out_warning[ 512 ]; /**< OUT: varování otevření pásky anglicky (cmttmz_get_open_warning(), víc oddělených "; "), prázdné = bez varování; vždy ukončené nulou. */
    uint8_t     out_cmthack;      /**< OUT: 1 = CMT hack byl v okamžiku příkazu nainstalovaný a play_immediately pásku spustil (MCP pak přidá varování DBGAPI_CMT_WARNING_DIRECT). */
} st_DBGAPI_CMT_OPEN_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_SEEK.
 *
 * Seek na blok `block_id` přes container->cb_open_block. Vyžaduje
 * naloženou pásku (g_cmt.ext != NULL) s containerem, který seek
 * podporuje (SIMPLE_TAPE - každá přehrávaná páska, i samostatné .mzf
 * a .wav). SINGLE container (dnes ho nic nevytváří) nemá cb_open_block
 * -> out_result = -1 i pro blok 0. Mimo rozsah, řídicí blok bez signálu
 * nebo bez pásky -> out_result != 0, success = false.
 *
 * S has_position se po otevření bloku nastaví pozice v něm
 * (cmt_tape_set_position(), ruční převíjení). Jde to jen se stojící
 * páskou (STOP, nebo PLAY se stojícím motorem); při běžící pásce se
 * příkaz odmítne celý (out_result = -3, blok se nemění). Pozice za
 * koncem bloku se ořízne na konec.
 *
 * @invariant has_position == 0 => position_ms se nečte.
 */
typedef struct st_DBGAPI_CMT_TAPE_SEEK_PARAM
{
    int block_id;         /**< IN: cílový blok (0-based). */
    uint8_t has_position; /**< IN: 1 = nastavit i pozici v bloku position_ms; 0 = blok od začátku (struktura vynulovaná memset). */
    uint32_t position_ms; /**< IN: pozice v bloku v ms od jeho začátku (jen s has_position; nejvýš INT32_MAX). */
    int out_result;       /**< OUT: 0 = OK, -1 = bez pásky / container bez seeku, -2 = seek selhal, -3 = pozice při běžící pásce, -4 = pozici nešlo nastavit (blok je otevřený od začátku). */
} st_DBGAPI_CMT_TAPE_SEEK_PARAM;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_BLOCK_SPEED.
 *
 * Nastaví per-blok cmt rychlost: poměr (cmt_tape_set_block_cmt_speed) nebo
 * vlastní délky pulzů (use_pulses = 1, cmt_tape_set_block_pulses; blok pak
 * má cmtspeed CMTSPEED_CUSTOM). Per Michal lze per-blok nastavit JEN cmt
 * speed (= žádné další parametry). Bez pásky, blok mimo rozsah / ne MZF
 * u vlastních pulzů nebo neplatná rychlost -> out_result != 0,
 * success = false.
 */
typedef struct st_DBGAPI_CMT_TAPE_BLOCK_SPEED_PARAM
{
    int     block_id;     /**< IN: cílový blok (0-based). */
    int     cmtspeed;     /**< IN: en_CMTSPEED poměr (1..9); ignoruje se při use_pulses. */
    uint8_t use_pulses;   /**< IN: 1 = nastavit vlastní délky pulzů z pulses_us. */
    double  pulses_us[4]; /**< IN: LONG high, LONG low, SHORT high, SHORT low (µs). */
    int     out_result;   /**< OUT: 0 = OK, -1 = bez pásky / blok, -2 = neplatná rychlost nebo délky. */
} st_DBGAPI_CMT_TAPE_BLOCK_SPEED_PARAM;

/** @brief Maximální délka názvu bloku v st_DBGAPI_CMT_TAPE_BLOCK_ENTRY (vč. NUL). */
#define DBGAPI_CMT_TAPE_NAME_MAX 64

/**
 * @brief Záznam jednoho bloku pásky pro DBGAPI_CMD_CMT_TAPE_LIST.
 *
 * Fixní buffer pro `name` (= žádné heap stringy, caller jen uvolní
 * samotné pole entries). `cmtspeed` je en_CMTSPEED hodnota bloku
 * (platí pro block_speed = SET; 10 = vlastní délky pulzů).
 * `block_speed` je en_CMTEXT_BLOCK_SPEED (0=NONE, 1=DEFAULT, 2=SET).
 * `pulses_us` jsou efektivní délky pulzů MZ bloku (has_pulses = 1):
 * u výchozí rychlosti délky výchozí rychlosti Virtual CMT.
 * `type` je en_CMTEXT_BLOCK_TYPE (0=WAV, 1=MZF, 2=TAPHEADER, 3=TAPDATA,
 * 4=TZX jiný blok se signálem, 5=CONTROL blok bez signálu).
 * `playable` je příznak bloku: páska je přehratelná a blok má stav
 * CMT_BLOCK_STATUS_OK nebo CMT_BLOCK_STATUS_NOT_DECODED
 * (cmt_tape_block_status(), totéž, co přeskakují Next / Previous decku).
 * `recordable` je příznak rozšíření (= stejný pro všechny bloky téže
 * pásky), kopíruje se do každého záznamu pro pohodlí.
 * Údaje souboru (`has_file`, `file_*`) jsou z indexu pásky, délka
 * (`has_length`, `length_s`) z vedlejších polí rozšíření
 * (cmttmz_get_block_ui()): nic se při výpisu nedekóduje ani nepočítá.
 *
 * @invariant has_file == 0 => file_size == file_load == file_exec == file_type == 0.
 * @invariant has_length == 0 => length_s == 0.
 */
typedef struct st_DBGAPI_CMT_TAPE_BLOCK_ENTRY
{
    int     block_id;                        /**< Index bloku (0-based). */
    char    name[ DBGAPI_CMT_TAPE_NAME_MAX ];/**< Název bloku (clamp na buffer). */
    int     cmtspeed;                        /**< en_CMTSPEED rychlost bloku. */
    uint8_t type;                            /**< en_CMTEXT_BLOCK_TYPE. */
    uint8_t is_current;                      /**< 1 = právě přehrávaný blok. */
    uint8_t playable;                        /**< 1 = blok jde přehrát (páska přehratelná, stav OK nebo NOT_DECODED). */
    uint8_t recordable;                      /**< 1 = páska je recordable. */
    uint8_t block_speed;                     /**< en_CMTEXT_BLOCK_SPEED bloku. */
    uint8_t has_pulses;                      /**< 1 = pulses_us platí (MZ blok). */
    double  pulses_us[4];                    /**< Efektivní délky pulzů v µs (LONG high/low, SHORT high/low). */
    uint8_t unsaved;                         /**< 1 = blok není v souboru pásky (nahraný, importovaný; cmttmz_block_is_unsaved()). */
    uint8_t convertible;                     /**< 1 = blok 0x46 jde převést na jiný profil (cmttmz_block_profile_convertible()). */
    char    profile[ 64 ];                   /**< ID profilu bloku 0x46 (cmttmz_block_profile()), "" u jiného bloku. */
    uint8_t status;                          /**< en_CMT_BLOCK_STATUS bloku (cmt_tape_block_status()): 0 = ok, 1 = not_decoded, 2 = cannot_play, 3 = control. */
    uint8_t has_file;                        /**< 1 = blok nese soubor MZF (typ MZF); file_* platí. */
    uint8_t file_type;                       /**< Typ souboru MZF z hlavičky (ftype). */
    uint16_t file_size;                      /**< Velikost těla souboru MZF z hlavičky (fsize). */
    uint16_t file_load;                      /**< Adresa načtení souboru MZF z hlavičky (fstrt). */
    uint16_t file_exec;                      /**< Adresa spuštění souboru MZF z hlavičky (fexec). */
    uint8_t has_length;                      /**< 1 = length_s platí: délka známá (CMTTMZ_LENGTH_KNOWN), nebo řídicí blok bez signálu (0 s); jako sloupec Length okna. */
    double  length_s;                        /**< Délka signálu bloku v s (jen has_length, jinak 0). */
} st_DBGAPI_CMT_TAPE_BLOCK_ENTRY;

/** @brief Nejvýš profilů zapisovače ve výpisu pásky (st_DBGAPI_CMT_TAPE_LIST_PARAM; registr tmz 1.14.0 jich nabízí 11). */
#define DBGAPI_CMT_PROFILES_MAX 32

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_LIST (read-only).
 *
 * Caller alokuje pole `entries` o velikosti `capacity`; handler vyplní
 * první `out_count` polí. Pokud má páska víc bloků než capacity, zbytek
 * se odřízne (= out_count == capacity, klient by měl velikost zvětšit).
 *
 * `available` = 0 pokud není naložena páska / chybí container; v tom
 * případě je out_count = 0 a klient čte důvod z available. `container_type`
 * je en_CMTEXT_CONTAINER_TYPE (0=SINGLE, 1=SIMPLE_TAPE). `current_block`
 * je index právě přehrávaného bloku (-1 pokud žádný).
 *
 * Pozice (`has_position`, `position_s`, `has_block_position`,
 * `block_position_s`) počítá handler jako počítadlo Elapsed okna Virtual
 * CMT ze všech bloků pásky, i těch za stropem `capacity`: pozice v bloku
 * z cmt_tape_get_ui_position(), pozice od začátku pásky = součet délek
 * bloků před otevřeným (řídicí a nepřehratelné bloky s neznámou délkou
 * se počítají 0) + pozice v bloku; neznámá, je-li neznámá délka některého
 * přehratelného bloku před ním. Prázdná páska (bez otevřeného bloku) má
 * pozici od začátku 0. Při nahrávání a bez pásky jsou obě neznámé.
 */
typedef struct st_DBGAPI_CMT_TAPE_LIST_PARAM
{
    st_DBGAPI_CMT_TAPE_BLOCK_ENTRY *entries;       /**< (IN) Caller-allocated pole. */
    size_t                          capacity;      /**< (IN) Velikost pole. */
    size_t                          out_count;     /**< (OUT) Počet zapsaných záznamů. */
    uint8_t                         available;     /**< (OUT) 1 = páska + container k dispozici. */
    uint8_t                         container_type;/**< (OUT) en_CMTEXT_CONTAINER_TYPE. */
    int                             current_block; /**< (OUT) index aktuálního bloku, -1 = žádný. */
    uint8_t                         modified;      /**< (OUT) 1 = páska změněná proti souboru (cmttmz_is_modified()). */
    char                            path[ 1024 ];  /**< (OUT) cesta pásky (kontejner), "" = páska bez cesty; ukončená nulou (delší se ořízne). */
    uint8_t                         has_last_rec;  /**< (OUT) 1 = od startu emulátoru skončilo nahrávání (cmttmz_get_last_recording()), i bez pásky. */
    uint32_t                        last_rec_serial;    /**< (OUT) čítač výsledků nahrávání (jen has_last_rec). */
    uint32_t                        last_rec_mzf;       /**< (OUT) připojené bloky 0x46 (jen has_last_rec). */
    uint32_t                        last_rec_raw;       /**< (OUT) připojené bloky 0x18 (jen has_last_rec). */
    uint8_t                         last_rec_discarded; /**< (OUT) 1 = nahrávání zahozené (jen has_last_rec). */
    char                            last_rec_message[ 512 ]; /**< (OUT) zpráva nahrávání (cmttmz_get_record_message(), jen has_last_rec; 512 = CMTTMZ_RECORD_MESSAGE_SIZE). */
    uint32_t                        profile_count; /**< (OUT) počet profilů zapisovače v nabídce převodu (cmttmz_profile_count(), nejvýš DBGAPI_CMT_PROFILES_MAX), i bez pásky. */
    const char                     *profile_id[ DBGAPI_CMT_PROFILES_MAX ];          /**< (OUT) ID profilu (statický řetězec knihovny). */
    const char                     *profile_description[ DBGAPI_CMT_PROFILES_MAX ]; /**< (OUT) popis profilu anglicky (statický řetězec knihovny). */
    uint8_t                         profile_accepts_speed[ DBGAPI_CMT_PROFILES_MAX ]; /**< (OUT) 1 = převod na profil přijme rychlost. */
    uint8_t                         has_position;       /**< (OUT) 1 = position_s platí. */
    double                          position_s;         /**< (OUT) pozice od začátku pásky v s (jen has_position). */
    uint8_t                         has_block_position; /**< (OUT) 1 = block_position_s platí. */
    double                          block_position_s;   /**< (OUT) pozice v otevřeném bloku v s (jen has_block_position). */
} st_DBGAPI_CMT_TAPE_LIST_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_SAVE (cmttmz_save()).
 *
 * Bez `filepath` (NULL nebo "") uloží na dosavadní cestu pásky. Výsledek
 * a varování (MZT: rychlost bloku, .tzx s bloky MZ) jsou anglicky.
 */
typedef struct st_DBGAPI_CMT_SAVE_PARAM
{
    const char *filepath;            /**< IN: cíl, nebo NULL / "" = dosavadní cesta. */
    int         out_result;          /**< OUT: 0 = uloženo, -1 = chyba (text v out_message). */
    char        out_path[ 1024 ];    /**< OUT: cesta pásky po operaci ("" = bez cesty). */
    char        out_message[ 512 ];  /**< OUT: zpráva (cmttmz_get_save_message()). */
    char        out_warning[ 512 ];  /**< OUT: varování úspěšného uložení (cmttmz_get_save_warning()), jinak "". */
} st_DBGAPI_CMT_SAVE_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_EXPORT_BLOCK (cmttmz_export_block()).
 */
typedef struct st_DBGAPI_CMT_EXPORT_BLOCK_PARAM
{
    int         block_id;            /**< IN: index bloku. */
    const char *filepath;            /**< IN: cíl (.mzf, .m12, .wav), nesmí být NULL ani prázdný. */
    int         out_result;          /**< OUT: 0 = exportováno, -1 = chyba (text v out_message). */
    char        out_message[ 512 ];  /**< OUT: zpráva (cmttmz_get_save_message()). */
} st_DBGAPI_CMT_EXPORT_BLOCK_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_NEW_TAPE (cmt_new_tape()).
 */
typedef struct st_DBGAPI_CMT_NEW_TAPE_PARAM
{
    int  out_result;                 /**< OUT: 0 = nová páska vložena, -1 = chyba alokace. */
    char out_warning[ 128 ];         /**< OUT: "Unsaved tape changes were discarded", když dosavadní páska byla Modified nebo běželo nahrávání. */
} st_DBGAPI_CMT_NEW_TAPE_PARAM;


/** @brief Velikost textu chyby úprav pásky v parametrech dbgapi (= CMTTMZ_WARNING_SIZE, delší text se ořízne). */
#define DBGAPI_CMT_EDIT_MESSAGE_MAX 512

/** @brief Text chyby úpravy pásky mimo STOP (MCP). */
#define DBGAPI_CMT_EDIT_NOT_STOPPED "tape is not stopped"

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_DELETE_BLOCKS (cmt_tape_remove_blocks()).
 *
 * Úprava jen ve STOP (jinak out_message DBGAPI_CMT_EDIT_NOT_STOPPED), mimo
 * nahrávání a přehrávání vstupů (text jádra, cmttmz_get_edit_error());
 * záznam vstupů ji odmítne už brána (REPLAY_DBG_FORBIDDEN). Při chybě je
 * páska beze změny.
 */
typedef struct st_DBGAPI_CMT_TAPE_DELETE_BLOCKS_PARAM
{
    const int  *block_ids;           /**< IN: čísla bloků vzestupně bez opakování (vlastní volající). */
    uint32_t    count;               /**< IN: počet čísel (aspoň 1). */
    int         out_result;          /**< OUT: 0 = smazáno, -1 = chyba (text v out_message). */
    int         out_count;           /**< OUT: počet bloků pásky po operaci. */
    int         out_current_block;   /**< OUT: otevřený blok po operaci (-1 = žádný). */
    char        out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char        out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: varování úpravy po úspěchu (cmttmz_get_edit_warning(), např. změna taktu bloků 0x46 po smazání bloku 0x43), jinak "". */
} st_DBGAPI_CMT_TAPE_DELETE_BLOCKS_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_MOVE_BLOCK (cmt_tape_move_block()).
 *
 * Podmínky a chyby jako st_DBGAPI_CMT_TAPE_DELETE_BLOCKS_PARAM.
 */
typedef struct st_DBGAPI_CMT_TAPE_MOVE_BLOCK_PARAM
{
    int   block_id;                  /**< IN: číslo přesouvaného bloku. */
    int   to;                        /**< IN: pozice bloku po přesunu (0 .. počet - 1). */
    int   out_result;                /**< OUT: 0 = přesunuto (i na vlastní místo), -1 = chyba. */
    int   out_count;                 /**< OUT: počet bloků pásky po operaci. */
    int   out_current_block;         /**< OUT: otevřený blok po operaci (-1 = žádný). */
    char  out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char  out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: varování úpravy po úspěchu (cmttmz_get_edit_warning(), např. program přesunutý přes blok 0x43), jinak "". */
} st_DBGAPI_CMT_TAPE_MOVE_BLOCK_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_IMPORT (cmt_tape_import_file()).
 *
 * Bez vložené pásky (ve STOP) se importuje do nové prázdné pásky
 * (out_new_tape 1, `at` se bere jako 0). Podmínky a chyby jako
 * st_DBGAPI_CMT_TAPE_DELETE_BLOCKS_PARAM; nečitelný soubor = "Can't import
 * <cesta>: <důvod>".
 */
typedef struct st_DBGAPI_CMT_TAPE_IMPORT_PARAM
{
    const char *filepath;            /**< IN: soubor (MZF, M12, MZT, TAP, WAV, TMZ, TZX). */
    int         at;                  /**< IN: pozice 0 .. počet bloků, -1 = na konec. */
    int         out_result;          /**< OUT: 0 = importováno, -1 = chyba. */
    int         out_at;              /**< OUT: číslo prvního importovaného bloku. */
    uint32_t    out_imported;        /**< OUT: počet importovaných bloků. */
    int         out_count;           /**< OUT: počet bloků pásky po operaci. */
    int         out_current_block;   /**< OUT: otevřený blok po operaci (-1 = žádný). */
    uint8_t     out_new_tape;        /**< OUT: 1 = páska vznikla importem do prázdného decku. */
    char        out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char        out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: varování importu (cmttmz_get_import_warning()), jinak "". */
} st_DBGAPI_CMT_TAPE_IMPORT_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_EXPORT_TAPE (cmttmz_export_tape_wav()).
 *
 * Export pásku nemění; jde v každém stavu transportu i při záznamu
 * a přehrávání vstupů (REPLAY_DBG_ALLOW, zapisuje jen soubor).
 */
typedef struct st_DBGAPI_CMT_EXPORT_TAPE_PARAM
{
    const char *filepath;            /**< IN: cíl s příponou .wav. */
    int         out_result;          /**< OUT: 0 = exportováno, -1 = chyba (text v out_message). */
    char        out_message[ 512 ];  /**< OUT: zpráva (cmttmz_get_export_message()). */
    char        out_warning[ 512 ];  /**< OUT: varování exportu (cmttmz_get_export_warning()), jinak "". */
} st_DBGAPI_CMT_EXPORT_TAPE_PARAM;


/** @brief Uplatnění analýzy v st_DBGAPI_CMT_TAPE_ANALYZE_PARAM::apply (MCP `apply`). */
typedef enum en_DBGAPI_CMT_ANALYZE_APPLY {
    DBGAPI_CMT_ANALYZE_APPLY_NONE = 0, /**< jen analýza, páska beze změny ("none") */
    DBGAPI_CMT_ANALYZE_APPLY_ADD,      /**< přidat soubory za surový blok ("add") */
    DBGAPI_CMT_ANALYZE_APPLY_REPLACE,  /**< nahradit surový blok ("replace") */
} en_DBGAPI_CMT_ANALYZE_APPLY;

/**
 * @brief Řádek analýzy ve výsledku DBGAPI_CMD_CMT_TAPE_ANALYZE(_APPLY).
 *
 * Vlastnictví: format_name, recovery_text a reason_text jsou statické
 * řetězce (knihovna, cmttmz_analyze_reason_text()), platí trvale.
 */
typedef struct st_DBGAPI_CMT_ANALYZE_ROW {
    st_CMTTMZ_ANALYZE_ROW row;       /**< kopie řádku (cmttmz_analysis_row()) */
    const char           *reason_text; /**< důvod výsledku anglicky (cmttmz_analyze_reason_text(row.reason)), "" u ADDABLE */
} st_DBGAPI_CMT_ANALYZE_ROW;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_ANALYZE a DBGAPI_CMD_CMT_TAPE_ANALYZE_APPLY.
 *
 * Synchronně na emu vlákně: kopie pulzů bloku (cmttmz_analyze_copy_pulses(),
 * pod zámkem stavu zařízení), analýza (cmttmz_analyze_pulses(), bez zámku -
 * okno aplikace kreslí) a pod zámkem řádky a u _APPLY
 * s `apply` ADD / REPLACE uplatnění se všemi řádky, které jdou přidat
 * (cmt_tape_analysis_apply()). DBGAPI_CMD_CMT_TAPE_ANALYZE `apply`
 * ignoruje (pásku nikdy nemění, třída ALLOW). Uplatnění jen ve STOP (jinak
 * out_message DBGAPI_CMT_EDIT_NOT_STOPPED), mimo nahrávání a přehrávání
 * vstupů; záznam vstupů ho odmítne už brána (FORBIDDEN).
 *
 * Vlastnictví: out_rows alokuje handler (g_new), uvolní volající g_free()
 * i při chybě (NULL bez řádků).
 */
typedef struct st_DBGAPI_CMT_TAPE_ANALYZE_PARAM
{
    int         block_id;            /**< IN: číslo surového bloku 0x18. */
    double      tolerance;           /**< IN: tolerance detekce leaderu (jádro ji omezí na 0,02 až 0,35). */
    int         repair_header;       /**< IN: 1 = oprava hlavičky (recover_header). */
    int         repair_body;         /**< IN: 1 = oprava těla (recover_body). */
    int         repair_bsd;          /**< IN: 1 = oprava BSD (recover_bsd). */
    int         apply;               /**< IN: en_DBGAPI_CMT_ANALYZE_APPLY (jen _APPLY). */
    int         out_result;          /**< OUT: 0 = analýza (a uplatnění) proběhla, -1 = chyba (text v out_message). */
    char        out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char        out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: varování uplatnění po úspěchu s přidanými bloky (cmttmz_get_edit_warning(): takt nových bloků za blokem 0x43), jinak "". */
    char        out_analysis_error[ CMTTMZ_ANALYZE_ERROR_SIZE ]; /**< OUT: chyba analýzy (cmttmz_analysis_error(), "" = analýza proběhla), i při out_result 0. */
    uint32_t    out_sample_rate;     /**< OUT: vzorkovací frekvence bloku v Hz. */
    uint32_t    out_pulse_count;     /**< OUT: počet pulzů bloku. */
    uint64_t    out_total_us;        /**< OUT: délka pulzů bloku v µs. */
    st_DBGAPI_CMT_ANALYZE_ROW *out_rows; /**< OUT: řádky (g_new, uvolní volající), NULL bez řádků. */
    uint32_t    out_row_count;       /**< OUT: počet řádků. */
    uint32_t    out_applied;         /**< OUT: počet přidaných bloků souborů (0 bez uplatnění). */
    int         out_first_added;     /**< OUT: číslo prvního přidaného bloku souboru, -1 = žádný. */
    int         out_count;           /**< OUT: počet bloků pásky po operaci. */
    int         out_current_block;   /**< OUT: otevřený blok po operaci (-1 = žádný). */
} st_DBGAPI_CMT_TAPE_ANALYZE_PARAM;


/** @brief Bit set_mask pro stroj (st_DBGAPI_CMT_TAPE_INFO_PARAM); bity 0 .. CMTTMZ_TAPE_INFO_FIELDS - 1 jsou texty v pořadí cmttmz_tape_info_key(). */
#define DBGAPI_CMT_TAPE_INFO_MACHINE_BIT ( 1u << CMTTMZ_TAPE_INFO_FIELDS )

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_INFO_GET a DBGAPI_CMD_CMT_TAPE_INFO_SET.
 *
 * GET jen přečte (cmttmz_tape_info_get()). SET v jednom příkazu na emu
 * vlákně informace přečte, do přečtených sloučí pole z `set` vybraná
 * `set_mask` a zapíše je (cmt_tape_info_set()) - čítač výměn pásky tak
 * vždy souhlasí; pak informace přečte znovu do out_info. SET jen ve STOP
 * (jinak DBGAPI_CMT_EDIT_NOT_STOPPED), mimo nahrávání a přehrávání vstupů.
 */
typedef struct st_DBGAPI_CMT_TAPE_INFO_PARAM
{
    uint32_t            set_mask;    /**< IN (SET): bit i = text i ze `set`, DBGAPI_CMT_TAPE_INFO_MACHINE_BIT = stroj. */
    st_CMTTMZ_TAPE_INFO set;         /**< IN (SET): nové hodnoty (jen pole podle set_mask; machine -1 = bez bloku 0x43). */
    int                 out_result;  /**< OUT: 0 = přečteno / zapsáno, -1 = chyba (text v out_message). */
    uint8_t             out_changed; /**< OUT (SET): 1 = páska se změnila. */
    char                out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char                out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT (SET): varování zápisu (cmttmz_get_edit_warning()), jinak "". */
    st_CMTTMZ_TAPE_INFO out_info;    /**< OUT: informace o pásce (po zápisu přečtené znovu). */
} st_DBGAPI_CMT_TAPE_INFO_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_CHECK (cmttmz_tape_check(), jen čtení).
 *
 * Vlastnictví: out_items alokuje jádro (g_malloc), uvolní volající g_free().
 */
typedef struct st_DBGAPI_CMT_TAPE_CHECK_PARAM
{
    int                  out_result;         /**< OUT: 0 = zkontrolováno, -1 = bez pásky. */
    st_CMTTMZ_CHECK_ITEM *out_items;         /**< OUT: nálezy seřazené podle bloku (NULL bez nálezu). */
    uint32_t             out_count;          /**< OUT: počet nálezů. */
    uint32_t             out_blocks_checked; /**< OUT: počet zkontrolovaných bloků. */
    char                 out_message[ 64 ]; /**< OUT: text chyby ("No tape inserted"), "" po úspěchu. */
} st_DBGAPI_CMT_TAPE_CHECK_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_CONVERT_BLOCK (cmt_tape_convert_block()).
 *
 * Jen ve STOP (jinak DBGAPI_CMT_EDIT_NOT_STOPPED), mimo nahrávání
 * a přehrávání vstupů. Převod na tentýž profil bez rychlosti pásku nezmění
 * (out_changed 0).
 */
typedef struct st_DBGAPI_CMT_TAPE_CONVERT_BLOCK_PARAM
{
    int         block_id;            /**< IN: číslo bloku 0x46. */
    const char *profile_id;          /**< IN: ID profilu (vlastní volající). */
    int         speed;               /**< IN: en_CMTSPEED (CMTSPEED_NONE = výchozí profilu). */
    int         out_result;          /**< OUT: 0 = převedeno nebo beze změny, -1 = chyba. */
    uint8_t     out_changed;         /**< OUT: 1 = páska se změnila (čítač výměn pásky vzrostl). */
    char        out_profile[ 64 ];   /**< OUT: ID profilu bloku po operaci ("" když nejde přečíst). */
    int         out_count;           /**< OUT: počet bloků pásky po operaci. */
    int         out_current_block;   /**< OUT: otevřený blok po operaci (-1 = žádný). */
    char        out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby (anglicky), "" po úspěchu. */
    char        out_warning[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: varování převodu (cmttmz_get_edit_warning()), jinak "". */
} st_DBGAPI_CMT_TAPE_CONVERT_BLOCK_PARAM;


/**
 * @brief Parametr pro DBGAPI_CMD_CMT_LOAD_DIRECTLY (cmt_load_directly_apply(), Load directly okna Virtual CMT).
 *
 * Vše nebo nic: jen ve STOP, blok musí nést MZF; blok se vybere a režim
 * načítání přepne do Direct (CMT hack zapnutý, CPU Boost vypnutý; se
 * zapnutým hackem se nemění nic dalšího). Při záznamu vstupů odmítne
 * brána replaye (FORBIDDEN), při přehrávání vstupů příkaz sám
 * (DBGAPI_CMT_LOADING_MODE_REPLAY), jako zásah okna.
 */
typedef struct st_DBGAPI_CMT_LOAD_DIRECTLY_PARAM
{
    int     block_id;           /**< IN: číslo bloku (od 0). */
    int     out_result;         /**< OUT: 1 = vybráno a přepnuto do Direct, 0 = vybráno (Direct už byl), -1 = odmítnuto (out_message). */
    uint8_t out_installed;      /**< OUT: stav CMT hacku po operaci (CMTHACK_TEST_IS_INSTALLED). */
    int     out_current_block;  /**< OUT: otevřený blok po operaci (-1 = žádný). */
    char    out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby anglicky (jen při out_result -1), jinak "". */
} st_DBGAPI_CMT_LOAD_DIRECTLY_PARAM;

/**
 * @brief Směr kroku po pásce pro DBGAPI_CMD_CMT_TAPE_STEP.
 */
typedef enum en_DBGAPI_CMT_STEP
{
    DBGAPI_CMT_STEP_NEXT = 0, /**< další přehratelný blok (tlačítko Next block, cmt_tape_step_block(1)) */
    DBGAPI_CMT_STEP_PREV,     /**< předchozí přehratelný blok (tlačítko Previous block, cmt_tape_step_block(0)) */
    DBGAPI_CMT_STEP_START,    /**< první přehratelný blok pásky (tlačítko Rewind, cmt_tape_seek_block()) */
} en_DBGAPI_CMT_STEP;

/**
 * @brief Parametr pro DBGAPI_CMD_CMT_TAPE_STEP (tlačítka Rewind / Previous / Next decku).
 *
 * Řídicí bloky a bloky, které player neumí, se přeskočí jako u tlačítek
 * decku. NEXT / PREV zachovají transport (hrající pásku krátce zastaví
 * a znovu spustí, pauza zůstane), START otevře první přehratelný blok
 * bez změny transportu (jako emu_cmt_tape_seek). Chyba (bez pásky,
 * prázdná páska, nahrávání, tím směrem žádný přehratelný blok) nic
 * nemění. Třída záznamu vstupů RECORD: záznam ho zapíše jako událost
 * `cmt` (next, prev, seek na out_block_id).
 */
typedef struct st_DBGAPI_CMT_TAPE_STEP_PARAM
{
    int  direction;           /**< IN: en_DBGAPI_CMT_STEP. */
    int  out_result;          /**< OUT: 0 = OK, -1 = odmítnuto (out_message). */
    int  out_block_id;        /**< OUT: otevřený blok po kroku (u START cíl seeku); -1 při chybě bez otevřeného bloku. */
    char out_message[ DBGAPI_CMT_EDIT_MESSAGE_MAX ]; /**< OUT: text chyby anglicky (jen při out_result -1), jinak "". */
} st_DBGAPI_CMT_TAPE_STEP_PARAM;


/* ============================================================================
 * observe-cas (M10 debug-gaps) - STATE_OBSERVE
 * ============================================================================ */

/** @brief Nejvýš oken jednoho DBGAPI_CMD_STATE_OBSERVE. */
#define DBGAPI_OBSERVE_MAX_WINDOWS 16u

/** @brief Nejvýš součet délek oken jednoho DBGAPI_CMD_STATE_OBSERVE [B]. */
#define DBGAPI_OBSERVE_MAX_TOTAL 65536u

/**
 * @brief Počet položek hash_hex / hash_ok v st_DBGAPI_STATE_OBSERVE_PARAM.
 *
 * Rovná se STATE_HASH_PART_COUNT (state_hash.h); dbgapi.c to hlídá
 * statickou kontrolou. Hlavička state_hash.h se sem nevkládá.
 */
#define DBGAPI_OBSERVE_HASH_PARTS 6u

/**
 * @brief Počet hodnot en_MEMMAP_REGION_KIND (hw-generic/memory/memory.h).
 *
 * Délka tabulky jmen druhů stránek v MCP (`memory_map` v state_observe);
 * dbgapi.c hlídá shodu s enumem statickou kontrolou.
 */
#define DBGAPI_OBSERVE_PAGE_KINDS 14u

/** @brief Výsledek čtení jednoho okna STATE_OBSERVE. */
typedef enum en_DBGAPI_OBSERVE_WINDOW_STATUS
{
    DBGAPI_OBSERVE_WINDOW_OK = 0,       /**< Okno přečteno, `buf` platný. */
    DBGAPI_OBSERVE_WINDOW_UNAVAILABLE,  /**< Region neexistuje nebo je odpojený; `buf` vynulovaný. */
    DBGAPI_OBSERVE_WINDOW_OUT_OF_RANGE  /**< Okno sahá za konec regionu; `buf` vynulovaný. */
} en_DBGAPI_OBSERVE_WINDOW_STATUS;

/**
 * @brief Jedno okno paměti pro DBGAPI_CMD_STATE_OBSERVE.
 *
 * Okno je buď rozsah CPU adres (čtení přes aktuální mapování,
 * debugger_memory_read_byte(), bez vedlejších efektů), nebo rozsah
 * regionu určeného druhem a `sub_id` (dbgapi_regions_find_kind() po
 * obnově výčtu, dbgapi_regions_read()). Okno regionu se tak nikdy
 * neodkazuje na `region_id` ze staršího výčtu.
 *
 * @invariant `len` >= 1; u CPU okna `start` + `len` <= 10000h (kontroluje
 *            odesílatel). Velikost regionu zná jen emu vlákno, přesah přes
 *            konec regionu hlásí `status`.
 * @note `buf` vlastní odesílatel a musí mít aspoň `len` bajtů.
 */
typedef struct st_DBGAPI_OBSERVE_WINDOW
{
    uint8_t  by_region;    /**< (IN) 0 = CPU adresa, 1 = region (region_kind, sub_id). */
    int      region_kind;  /**< (IN) en_REGION_KIND (dbgapi_regions.h), jen by_region. */
    int      sub_id;       /**< (IN) Disambiguator regionu, jen by_region. */
    uint32_t start;        /**< (IN) CPU adresa 0..FFFFh, nebo offset v regionu. */
    uint32_t len;          /**< (IN) Počet bajtů. */
    uint8_t *buf;          /**< (IN/OUT) Buffer odesílatele, po návratu data okna. */
    uint8_t  status;       /**< (OUT) en_DBGAPI_OBSERVE_WINDOW_STATUS. */
    uint32_t region_size;  /**< (OUT) Velikost nalezeného regionu (jen by_region), jinak 0. */
} st_DBGAPI_OBSERVE_WINDOW;

/**
 * @brief Parametr DBGAPI_CMD_STATE_OBSERVE (čtení bez vedlejších efektů).
 *
 * Emu vlákno v jednom průchodu fronty vyplní registry a příznaky (stejná
 * funkce jako DBGAPI_CMD_GET_CPU_PANEL_BATCH), čas, číslo běhu, okna
 * paměti, volitelně hashe částí stavu (state_hash_part()) a mapu paměti.
 * Vše tedy pochází z jednoho okamžiku emulace: za běhu z hranice snímku,
 * v pauze ze stavu pauzy. Drain na hranici akce BP tento příkaz
 * nevyřizuje (není na whitelistu), uprostřed instrukce se tedy nečte.
 *
 * Hash oken počítá odesílatel z kopie dat (emu vlákno jen kopíruje).
 * Příkaz uspěje (rq->success), když jsou parametry platné; nedostupné
 * okno je úspěch se `status` != OK u okna.
 *
 * @invariant `window_count` <= DBGAPI_OBSERVE_MAX_WINDOWS, součet `len`
 *            <= DBGAPI_OBSERVE_MAX_TOTAL (jinak rq->success = false
 *            a nic se nečte).
 * @note Strukturu i pole oken alokuje odesílatel (synchronní submit).
 */
typedef struct st_DBGAPI_STATE_OBSERVE_PARAM
{
    uint32_t which;                       /**< (IN) Bity DBGAPI_CPU_PANEL_WANT_* (volitelné sekce panelu). */
    uint32_t hash_mask;                   /**< (IN) Bity (1u << en_STATE_HASH_PART) požadovaných hashů částí. */
    uint8_t  want_memory_map;             /**< (IN) 1 = vyplnit `memory_map` a `page_kind`. */
    st_DBGAPI_OBSERVE_WINDOW *windows;    /**< (IN/OUT) Pole oken (smí být NULL při window_count 0). */
    uint32_t window_count;                /**< (IN) Počet oken. */

    st_DBGAPI_CPU_PANEL_BATCH panel;      /**< (OUT) Registry, příznaky a vyžádané sekce panelu. */
    uint8_t  running;                     /**< (OUT) 1 = emulace běží (čteno na hranici snímku). */
    uint64_t run_seq;                     /**< (OUT) Číslo běžícího, v pauze posledního běhu (run_log_current()). */
    uint64_t frame;                       /**< (OUT) Číslo snímku (g_gdg.total_elapsed.screens). */
    uint32_t frame_ticks;                 /**< (OUT) Takty GDG od začátku snímku. */
    uint64_t ticks;                       /**< (OUT) Čas v taktech GDG od startu emulátoru (gdg_get_total_ticks(), nepřetéká, reset ho nenuluje). */
    uint32_t total_cycles;                /**< (OUT) T-stavy CPU (cpu->total_cycles, přetéká jako v jádře). */
    uint64_t step;                        /**< (OUT) Číslo kroku (g_mzarch_main.step_count), adresa hranice pro krokování zpět. */
    uint8_t  hash_ok[DBGAPI_OBSERVE_HASH_PARTS];        /**< (OUT) 1 = hash části spočítán. */
    char     hash_hex[DBGAPI_OBSERVE_HASH_PARTS][65];   /**< (OUT) SHA-256 části, 64 hex znaků a nula. */
    st_DBGAPI_MEMORY_MAP_PARAM memory_map;              /**< (OUT) Jako DBGAPI_CMD_GET_MEMORY_MAP (want_memory_map). */
    uint8_t  page_kind[16];               /**< (OUT) en_MEMMAP_REGION_KIND stránek 4 KiB (want_memory_map). */
    void    *gdg_mirror;                  /**< (IN/OUT) Jen MZ-800: struktura st_GDG_MIRROR_MZ800 odesílatele, kterou emu vlákno
                                           *   naplní registry GDG z téhož okamžiku (gdg_mirror_snapshot()); NULL = nechce.
                                           *   Ostatní stroje ji nezmění. */
} st_DBGAPI_STATE_OBSERVE_PARAM;


/**
 * @brief Parametr DBGAPI_CMD_MACHINE_HASH (čtení bez vedlejších efektů).
 *
 * Emu vlákno spočítá machine_hash_compute() v jednom průchodu fronty: za
 * běhu na hranici snímku, v pauze okamžitě.
 *
 * @note Strukturu alokuje odesílatel (synchronní submit).
 */
typedef struct st_DBGAPI_MACHINE_HASH_PARAM
{
    uint32_t mask;            /**< (IN) Vyžádané části (bity 1u << en_MACHINE_HASH_PART). */
    uint32_t flags;           /**< (IN) MACHINE_HASH_FLAG_*. */
    st_MACHINE_HASH result;   /**< (OUT) Otisk částí a celkový otisk. */
    uint64_t elapsed_us;      /**< (OUT) Doba výpočtu v emu vlákně [us] (g_get_monotonic_time()). */
} st_DBGAPI_MACHINE_HASH_PARAM;



/**
 * @brief Dynamický stav jednoho zařízení devbus (DBGAPI_CMD_DEVBUS_LIST).
 *
 * Neměnné údaje (id, název, sekce INI, volby, porty, MMIO rozsahy, regiony,
 * video háčky, výstupy) si volající přečte z deskriptoru (devbus_desc(slot)).
 */
typedef struct st_DBGAPI_DEVBUS_DEV
{
    int      slot;                               /**< Slot zařízení. */
    int      connected;                          /**< 1 = připojené. */
    unsigned opt[DEVBUS_MAX_OPTIONS];     /**< Aktuální hodnoty voleb (index jako v deskriptoru). */
    unsigned mmio_when[DEVBUS_MAX_MMIO_RANGES];  /**< Aktuální maska stavů MMIO rozsahů. */
} st_DBGAPI_DEVBUS_DEV;

/**
 * @brief Parametr DBGAPI_CMD_DEVBUS_LIST (čtení bez vedlejších efektů).
 *
 * @note Strukturu alokuje odesílatel (synchronní submit). Bez
 *       inicializovaného devbus (MZ-800, MZ-1500) initialized = 0, count = 0.
 */
typedef struct st_DBGAPI_DEVBUS_LIST_PARAM
{
    int      initialized;                                  /**< (OUT) 1 = devbus na této platformě běží. */
    unsigned count;                                        /**< (OUT) Počet registrovaných zařízení. */
    st_DBGAPI_DEVBUS_DEV dev[DEVBUS_MAX_DEVICES];   /**< (OUT) Stav zařízení 0 .. count - 1. */
} st_DBGAPI_DEVBUS_LIST_PARAM;

/**
 * @brief Parametr DBGAPI_CMD_DEVBUS_VOUT_READ (čtení bez vedlejších efektů).
 *
 * Vstup `output` vybere sekundární výstup podle id (st_DEVBUS_VOUT_DESC::id);
 * prázdný řetězec = první výstup připojeného zařízení. Handler v emu vlákně
 * zkopíruje poslední předaný snímek (indexy palety, width * height B).
 *
 * @note Strukturu alokuje odesílatel (synchronní submit). `pixels` alokuje
 *       handler přes g_malloc() jen při available = 1, uvolní ho odesílatel
 *       přes g_free(). Popis výstupu (paleta, rozměry) je statický, odesílatel
 *       ho čte přes devbus_vout_desc(out_vout).
 */
typedef struct st_DBGAPI_DEVBUS_VOUT_READ_PARAM
{
    char     output[DEVBUS_ID_MAX + 1]; /**< (IN) Id výstupu, "" = první výstup připojeného zařízení. */
    int      found;                     /**< (OUT) 1 = výstup existuje. */
    int      connected;                 /**< (OUT) 1 = zařízení výstupu je připojené. */
    int      available;                 /**< (OUT) 1 = snímek zkopírován do pixels. */
    int      slot;                      /**< (OUT) Slot zařízení výstupu (found = 1). */
    const st_DEVBUS_VOUT *out_vout;     /**< (OUT) Výstup (found = 1); žije do devbus_exit(). */
    uint32_t seq;                       /**< (OUT) Pořadí snímku (available = 1). */
    uint8_t *pixels;                    /**< (OUT) Indexy palety po řádcích (available = 1), uvolní odesílatel. */
} st_DBGAPI_DEVBUS_VOUT_READ_PARAM;

/**
 * @brief Parametr DBGAPI_CMD_BUS_MAP (čtení bez vedlejších efektů).
 *
 * Snímek alokuje odesílatel (st_BUS_MAP_SNAPSHOT je velký, cca 140 kB:
 * g_new0 nebo statická instance); emu vlákno ho vyplní bus_map_snapshot().
 */
typedef struct st_DBGAPI_BUS_MAP_PARAM
{
    unsigned want;              /**< (IN) Maska BUS_WANT_* (bus_map.h). */
    struct st_BUS_MAP_SNAPSHOT *snap; /**< (IN) Cíl snímku (alokuje odesílatel). */
} st_DBGAPI_BUS_MAP_PARAM;

/** @brief Zdroj hodnoty peeku: nikdo nebudí, hodnota je model nebuzené sběrnice. */
#define DBGAPI_BUS_PEEK_SRC_IDLE    0
/** @brief Zdroj hodnoty peeku: zrcadlo statického čipu (katalog I/O nebo peek paměti). */
#define DBGAPI_BUS_PEEK_SRC_BOARD   1
/** @brief Zdroj hodnoty peeku: zařízení devbus (složené s deskou a idle). */
#define DBGAPI_BUS_PEEK_SRC_DEVBUS  2

/**
 * @brief Parametr DBGAPI_CMD_BUS_PEEK (čtení bez vedlejších efektů).
 *
 * Port: zařízení devbus přes peek handlery s rezolucí sběrnice, jinak
 * zrcadlo katalogu I/O, jinak hodnota nebuzené sběrnice. MMIO (jen okno
 * 0E000h-0E0FFh na MZ-700): peek desky (memory_read_byte_no_se) složený
 * s aktivními rozsahy devbus s čtecí cestou. Nemění stav stroje ani
 * čítače kolizí.
 */
typedef struct st_DBGAPI_BUS_PEEK_PARAM
{
    uint16_t addr;      /**< (IN) Adresa portu (celá, dekód podle dolního bajtu) nebo MMIO adresa. */
    int      mmio;      /**< (IN) 1 = MMIO adresa, 0 = port. */
    uint8_t  value;     /**< (OUT) Hodnota, kterou by CPU přečetl. */
    uint8_t  driven;    /**< (OUT) Maska bitů, které někdo budí (0 = celá hodnota je model nebuzené sběrnice). */
    int      source;    /**< (OUT) DBGAPI_BUS_PEEK_SRC_*. */
    int      supported; /**< (OUT) 0 = MMIO peek na této platformě není (jen MZ-700). */
} st_DBGAPI_BUS_PEEK_PARAM;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* DBGAPI_CMDRQ_H */
