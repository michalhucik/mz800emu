/**
 * @file   mcp_pcg_window.h
 * @brief  Rozhraní mezi dispatch MCP a oknem PCG Editor (MZ-1500): volání, volby, akce, stav okna.
 *
 * Dispatch (`dispatch.c`, vlákno požadavku MCP) přečte a zkontroluje parametry příkazů
 * `pcg_window_get`, `pcg_window_set` a `pcg_window_action`, vyplní @ref st_MCP_PCG_WIN_CALL
 * a pošle ho na vlákno UI, kde ho registrovaný háček (@ref mcp_pcg_window_hook_fn) vykoná nad
 * stavem okna. Háček vyplní výsledek, podrobnosti chyby, výstup akce a stav okna; JSON odpovědi
 * sestaví dispatch.
 *
 * Čisté C99 bez GLib, ImGui a `MZARCH`: hlavičku vkládá jádro (dispatch) i UI (vrstva těla okna).
 * Číselné hodnoty voleb jsou hodnoty těla okna (st_PCG_VIEW_OPTS, `pcg_view_ui.h`); převod
 * z řetězců JSON dělá dispatch.
 *
 * @par Vlákna a vlastnictví
 * Strukturu volání alokuje a uvolňuje dispatch (na haldě, @ref st_MCP_PCG_WIN_STATE je velká);
 * háček ji jen čte a vyplňuje na vlákně UI, mezi snímky ImGui.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef MCP_PCG_WINDOW_H
#define MCP_PCG_WINDOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../mzarch/mz1500/gdg/mz1500_pcg_screen.h"
#include "../mzarch/mz1500/gdg/mz1500_pcg_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Největší délka cesty souboru včetně nuly (UTF-8); delší cestu dispatch odmítne. */
#define MCP_PCG_WIN_PATH_MAX 1024u
/** @brief Největší délka jména spritu včetně nuly; rovná se PCG_SPRITE_NAME_MAX (statická kontrola ve vrstvě těla). */
#define MCP_PCG_WIN_NAME_MAX 32u
/** @brief Největší délka návěští exportu ASM včetně nuly (jako pole Label dialogu exportu). */
#define MCP_PCG_WIN_LABEL_MAX 64u
/** @brief Největší počet spritů; rovná se PCG_SPRITES_MAX (statická kontrola ve vrstvě těla). */
#define MCP_PCG_WIN_SPRITES_MAX 256u
/** @brief Délka textu podrobnosti chyby včetně nuly (cesta, systémová zpráva). */
#define MCP_PCG_WIN_DETAIL_MAX 384u
/** @brief Počet znaků PCG (kódy 0 až 1023). */
#define MCP_PCG_WIN_CHARS 1024u

/** @brief Druh volání. */
typedef enum en_MCP_PCG_WIN_OP {
    MCP_PCG_WIN_OP_GET = 0, /**< jen stav okna */
    MCP_PCG_WIN_OP_SET,     /**< nastavit volby, výběr, rozvržení, otevřít / zavřít okno */
    MCP_PCG_WIN_OP_ACTION   /**< provést akci okna */
} en_MCP_PCG_WIN_OP;

/** @brief Výsledek volání; texty a třídy chyb určuje dispatch. Kromě MCP_PCG_WIN_OK se stav okna nezměnil (u PALETTE_FAILED viz popis). */
typedef enum en_MCP_PCG_WIN_RESULT {
    MCP_PCG_WIN_OK = 0,              /**< provedeno */
    MCP_PCG_WIN_NO_GUI,              /**< emulátor běží bez okna (`--headless`, `--mcp-pipe`) */
    MCP_PCG_WIN_NO_DATA,             /**< okno nemá platný snímek stroje */
    MCP_PCG_WIN_DIALOG_OPEN,         /**< v okně je otevřený dialog (`state.dialog`) */
    MCP_PCG_WIN_CANVAS_BUSY,         /**< na plátně probíhá tah nebo tažení */
    MCP_PCG_WIN_EDIT_BLOCKED,        /**< editace zakázaná (Freeze v režimu Live) */
    MCP_PCG_WIN_SEL_OUT,             /**< obdélník archu mimo arch (`detail_w` x `detail_h` pozic) */
    MCP_PCG_WIN_SCR_SEL_OUT,         /**< obdélník buněk mimo 40 x 25 */
    MCP_PCG_WIN_LAYOUT_INVALID,      /**< úseky neplatí pro šířku archu */
    MCP_PCG_WIN_LAYOUT_TOO_TALL,     /**< rozvržení by mělo víc než 512 řádků */
    MCP_PCG_WIN_SEL_TOO_LARGE,       /**< výběr větší než 8 x 8 znaků */
    MCP_PCG_WIN_SEL_NO_CHARS,        /**< výběr bez znaků */
    MCP_PCG_WIN_NOT_SQUARE,          /**< otočení nečtvercového výběru */
    MCP_PCG_WIN_NEED_TWO,            /**< prohození bez právě dvou znaků */
    MCP_PCG_WIN_NOTHING_TO_UNDO,     /**< zásobník undo prázdný */
    MCP_PCG_WIN_NOTHING_TO_REDO,     /**< zásobník redo prázdný */
    MCP_PCG_WIN_WRITE_FAILED,        /**< zápis do stroje selhal, nic se nezapsalo */
    MCP_PCG_WIN_PALETTE_FAILED,      /**< znaky zapsané, paleta ne (stav okna se změnil) */
    MCP_PCG_WIN_HISTORY_PAST,        /**< stroj je v minulosti historie a akce by do něj zapsala */
    MCP_PCG_WIN_NOT_PROJECT,         /**< write_to_machine mimo režim Project */
    MCP_PCG_WIN_FREEZE_IN_PROJECT,   /**< Freeze v režimu Project nejde */
    MCP_PCG_WIN_UNSAVED,             /**< neuložené sprity nebo znaky projektu, chybí `force` */
    MCP_PCG_WIN_UNSAVED_PLANES,      /**< neuložené znaky projektu, chybí `force` */
    MCP_PCG_WIN_FILE_EXISTS,         /**< cílový soubor existuje, chybí `force` (`detail` = cesta) */
    MCP_PCG_WIN_FILE_READ,           /**< soubor nejde přečíst (`detail` = zpráva systému) */
    MCP_PCG_WIN_FILE_WRITE,          /**< soubor nejde zapsat (`detail_code` = krok 1 až 3, `detail` = zpráva) */
    MCP_PCG_WIN_FILE_TOO_LARGE,      /**< soubor větší než 4 MB */
    MCP_PCG_WIN_PROJECT_INVALID,     /**< projekt nejde otevřít (`detail_code` = en_PCG_PROJECT_ERR) */
    MCP_PCG_WIN_CHARSET_INVALID,     /**< sada znaků nejde načíst (`detail_code` = en_PCG_FILE_ERR, čísla v `detail_*`) */
    MCP_PCG_WIN_PNG_UNREADABLE,      /**< obrázek nejde dekódovat (`detail` = zpráva SDL) */
    MCP_PCG_WIN_SPRITE_NOT_FOUND,    /**< sprite toho jména není (`detail` = jméno) */
    MCP_PCG_WIN_NO_ACTIVE_SPRITE,    /**< akce potřebuje sprite a žádný není aktivní */
    MCP_PCG_WIN_SPRITE_NAME,         /**< jméno je prázdné, dlouhé, neplatné nebo použité */
    MCP_PCG_WIN_SPRITE_LIST_FULL,    /**< seznam spritů je plný */
    MCP_PCG_WIN_SPRITE_TOO_LARGE,    /**< výběr je větší než 40 x 25 */
    MCP_PCG_WIN_NOTHING_TO_EXPORT,   /**< není co exportovat */
    MCP_PCG_WIN_PNG_FAILED,          /**< obrázek PNG nešel složit */
    MCP_PCG_WIN_SECTION_OUT,         /**< `section` mimo počet úseků (`detail_a` = největší index) */
    MCP_PCG_WIN_NO_SECTION_CHAR,     /**< kurzor archu stojí na prázdném místě a chybí `section` */
    MCP_PCG_WIN_BP_FAILED,           /**< breakpoint nevznikl */
    MCP_PCG_WIN_PROJECT_ENCODE,      /**< projekt nešel složit (project_save), soubor se nezapsal */
    MCP_PCG_WIN_LAYOUT_BROKEN        /**< suggest_section bez `section`: rozvržení okna neplatí (`detail_code` = `layout_error` 1 nebo 2) */
} en_MCP_PCG_WIN_RESULT;

/** @brief Otevřený dialog okna (pole `dialog` stavu); texty v JSON určuje dispatch. */
typedef enum en_MCP_PCG_WIN_DIALOG {
    MCP_PCG_WIN_DIALOG_NONE = 0,         /**< žádný */
    MCP_PCG_WIN_DIALOG_EXPORT_PNG,       /**< modál Export PNG archu */
    MCP_PCG_WIN_DIALOG_EXPORT_FAILED,    /**< modál Export Failed */
    MCP_PCG_WIN_DIALOG_EXPORT,           /**< modál Export spritu a znaků (text) */
    MCP_PCG_WIN_DIALOG_SAVE_CHARACTERS,  /**< modál Save Characters */
    MCP_PCG_WIN_DIALOG_LOAD_CHARACTERS,  /**< modál Load Characters */
    MCP_PCG_WIN_DIALOG_LOAD_FAILED,      /**< modál Load Failed */
    MCP_PCG_WIN_DIALOG_WRITE_TO_MACHINE, /**< modál Write to Machine */
    MCP_PCG_WIN_DIALOG_NEW_SPRITE,       /**< dialog New Sprite */
    MCP_PCG_WIN_DIALOG_DELETE_SPRITE,    /**< potvrzení smazání spritu */
    MCP_PCG_WIN_DIALOG_PROJECT_REPLACE,  /**< potvrzení nahrazení při Open project */
    MCP_PCG_WIN_DIALOG_PROJECT_DISCARD,  /**< potvrzení Back to Live se zahozením změn */
    MCP_PCG_WIN_DIALOG_PROJECT_ERROR,    /**< modál chyby projektu */
    MCP_PCG_WIN_DIALOG_FILE_DIALOG,      /**< souborový dialog okna (Open / Save, sada znaků, export) */
    MCP_PCG_WIN_DIALOG_COUNT             /**< počet hodnot (ne hodnota) */
} en_MCP_PCG_WIN_DIALOG;

/** @brief Index bitu volby v `st_MCP_PCG_WIN_SET.has` (bit = `1ull << index`). */
typedef enum en_MCP_PCG_WIN_SET_BIT {
    MCP_PCG_WIN_SET_OPEN = 0,      /**< `open` */
    MCP_PCG_WIN_SET_FOCUS,         /**< `focus` (true otevře a dá do popředí) */
    MCP_PCG_WIN_SET_TAB,           /**< `tab` */
    MCP_PCG_WIN_SET_CHARS_VIEW,    /**< `chars_view` */
    MCP_PCG_WIN_SET_ZOOM,          /**< `zoom` */
    MCP_PCG_WIN_SET_SCREEN_ZOOM,   /**< `screen_zoom` */
    MCP_PCG_WIN_SET_SPRITES_ZOOM,  /**< `sprites_zoom` */
    MCP_PCG_WIN_SET_CANVAS_ZOOM,   /**< `canvas_zoom` */
    MCP_PCG_WIN_SET_VIEW,          /**< `view` */
    MCP_PCG_WIN_SET_PALETTE_MODE,  /**< `palette_mode` */
    MCP_PCG_WIN_SET_HL_USED,       /**< `hl_used` */
    MCP_PCG_WIN_SET_HL_CHANGED,    /**< `hl_changed` */
    MCP_PCG_WIN_SET_SCREEN_LAYERS, /**< `screen_layers` */
    MCP_PCG_WIN_SET_SCREEN_GRID,   /**< `screen_grid` */
    MCP_PCG_WIN_SET_SCREEN_HL_PCG, /**< `screen_hl_pcg` */
    MCP_PCG_WIN_SET_CANVAS_GRID,   /**< `canvas_grid` */
    MCP_PCG_WIN_SET_FREEZE,        /**< `freeze` */
    MCP_PCG_WIN_SET_TOOL,          /**< `tool` */
    MCP_PCG_WIN_SET_COLOR_A,       /**< `color_a` */
    MCP_PCG_WIN_SET_COLOR_B,       /**< `color_b` */
    MCP_PCG_WIN_SET_INVERT_PLANES, /**< `invert_planes` */
    MCP_PCG_WIN_SET_SHEET_WIDTH,   /**< `sheet_width` */
    MCP_PCG_WIN_SET_SECTIONS,      /**< `sections` */
    MCP_PCG_WIN_SET_SELECT_CODE,   /**< `select_code` */
    MCP_PCG_WIN_SET_SEL_RECT,      /**< `sel_col`, `sel_row`, `sel_cols`, `sel_rows` */
    MCP_PCG_WIN_SET_SCR_CELL,      /**< `scr_cell` */
    MCP_PCG_WIN_SET_SCR_RECT,      /**< `scr_col`, `scr_row`, `scr_cols`, `scr_rows` */
    MCP_PCG_WIN_SET_ACTIVE_SPRITE  /**< `active_sprite` */
} en_MCP_PCG_WIN_SET_BIT;

/** @brief Je v masce `has` nastavený bit volby? */
#define MCP_PCG_WIN_HAS(has, bit) ((((has) >> (bit)) & 1ull) != 0)

/**
 * @brief Volby `pcg_window_set` (a výběr před akcí) převedené na hodnoty těla okna.
 *
 * Invarianty (zajistí dispatch): platí jen pole s bitem v `has`; `SELECT_CODE` a `SEL_RECT` se
 * vylučují, stejně `SCR_CELL` a `SCR_RECT`; hodnoty jsou v mezích (záložka 0 až 2, zoom 0 až 9,
 * plátno 0 až 7, nástroj 0 až 5, barvy 0 až 7, roviny 1 až 7, šířka 2 až 128, kód 0 až 1023,
 * buňka 0 až 999, obdélníky s rozměrem aspoň 1). Obdélník archu proti archu, obdélník mapy
 * proti 40 x 25 a sestavitelnost úseků kontroluje tělo.
 */
typedef struct st_MCP_PCG_WIN_SET {
    uint64_t has;                               /**< bity en_MCP_PCG_WIN_SET_BIT */
    bool open, focus;                           /**< otevřít (true) / zavřít (false); dát do popředí */
    int tab;                                    /**< PCG_VIEW_TAB_* (0 Characters, 1 Screen, 2 Sprites) */
    int chars_view;                             /**< 0 Sheet, 1 Canvas */
    int zoom, screen_zoom, sprites_zoom;        /**< 0 Fit, 1 až 8, 9 Fit width */
    int canvas_zoom;                            /**< 0 Fit, 1 až 7 = 4, 8, 12, 16, 24, 32, 48 px */
    int view;                                   /**< en_PCG_VIEW_PLANES */
    int palette_mode;                           /**< en_PCG_VIEW_PALETTE */
    bool hl_used, hl_changed;                   /**< zvýraznění Used a Changed */
    int screen_layers;                          /**< en_PCG_SCREEN_LAYERS */
    bool screen_grid, screen_hl_pcg, canvas_grid; /**< mřížky, tlumení buněk bez PCG */
    bool freeze;                                /**< Freeze */
    int tool;                                   /**< en_PCG_CNV_TOOL (0 pencil až 5 pick) */
    int color_a, color_b;                       /**< barvy plátna 0 až 7 */
    int invert_planes;                          /**< roviny inverze 1 až 7 */
    unsigned sheet_width;                       /**< šířka archu 2 až 128 */
    char sections[PCG_VIEW_LAYOUT_TEXT_MAX];    /**< úseky v textovém zápisu (bez `SHEET_WIDTH` platí aktuální šířka) */
    unsigned select_code;                       /**< vybrat jeden znak */
    unsigned sel_col, sel_row, sel_cols, sel_rows; /**< obdélník pozic archu */
    unsigned scr_cell;                          /**< jedna buňka mapy 0 až 999 */
    unsigned scr_col, scr_row, scr_cols, scr_rows; /**< obdélník buněk mapy */
    char active_sprite[MCP_PCG_WIN_NAME_MAX];   /**< jméno spritu, který se stane aktivním */
} st_MCP_PCG_WIN_SET;

/** @brief Akce `pcg_window_action` (pořadí jako tabulka akcí v dokumentaci). */
typedef enum en_MCP_PCG_WIN_ACT {
    MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN = 0, /**< sprite z výběru mapy */
    MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION,/**< sprite z výběru archu */
    MCP_PCG_WIN_ACT_SPRITE_RENAME,        /**< přejmenovat sprite */
    MCP_PCG_WIN_ACT_SPRITE_DELETE,        /**< smazat sprite */
    MCP_PCG_WIN_ACT_SPRITE_DUPLICATE,     /**< zkopírovat sprite */
    MCP_PCG_WIN_ACT_EXPORT,               /**< export do souboru */
    MCP_PCG_WIN_ACT_PROJECT_SAVE,         /**< uložit projekt */
    MCP_PCG_WIN_ACT_PROJECT_OPEN,         /**< otevřít projekt */
    MCP_PCG_WIN_ACT_BACK_TO_LIVE,         /**< Back to Live */
    MCP_PCG_WIN_ACT_WRITE_TO_MACHINE,     /**< Write to machine */
    MCP_PCG_WIN_ACT_CHARSET_LOAD,         /**< načíst sadu znaků */
    MCP_PCG_WIN_ACT_CHARSET_SAVE,         /**< uložit sadu znaků */
    MCP_PCG_WIN_ACT_UNDO,                 /**< undo */
    MCP_PCG_WIN_ACT_REDO,                 /**< redo */
    MCP_PCG_WIN_ACT_FLIP_H,               /**< zrcadlo vodorovně */
    MCP_PCG_WIN_ACT_FLIP_V,               /**< zrcadlo svisle */
    MCP_PCG_WIN_ACT_ROTATE,               /**< otočení po směru hodinových ručiček */
    MCP_PCG_WIN_ACT_SHIFT,                /**< posun o bod s rotací */
    MCP_PCG_WIN_ACT_INVERT,               /**< inverze rovin */
    MCP_PCG_WIN_ACT_CLEAR,                /**< vymazání znaků výběru */
    MCP_PCG_WIN_ACT_SWAP,                 /**< prohození dvou znaků */
    MCP_PCG_WIN_ACT_SUGGEST_SECTION,      /**< návrh pravidla úseku z obrazovky */
    MCP_PCG_WIN_ACT_BREAK_ON_WRITE,       /**< breakpoint na zápis do znaku nebo buňky */
    MCP_PCG_WIN_ACT_COUNT                 /**< počet akcí (ne akce) */
} en_MCP_PCG_WIN_ACT;

/** @brief Co exportovat (`what`). */
typedef enum en_MCP_PCG_WIN_WHAT {
    MCP_PCG_WIN_WHAT_SHEET = 0, /**< celý arch (jen PNG) */
    MCP_PCG_WIN_WHAT_SELECTION, /**< výběr archu */
    MCP_PCG_WIN_WHAT_SPRITE     /**< sprite */
} en_MCP_PCG_WIN_WHAT;

/** @brief Formát souboru (`format`) exportu a sady znaků. */
typedef enum en_MCP_PCG_WIN_FMT {
    MCP_PCG_WIN_FMT_PNG = 0,    /**< obrázek PNG */
    MCP_PCG_WIN_FMT_ASM_CHAR,   /**< ASM po znacích */
    MCP_PCG_WIN_FMT_ASM_PLANE,  /**< ASM po rovinách */
    MCP_PCG_WIN_FMT_HEX24,      /**< hex, 24 bajtů na znak */
    MCP_PCG_WIN_FMT_BIN_PLANES, /**< sada znaků BIN po rovinách */
    MCP_PCG_WIN_FMT_BIN_CHARS   /**< sada znaků BIN po znacích */
} en_MCP_PCG_WIN_FMT;

/**
 * @brief Akce a její parametry (výchozí hodnoty doplnil dispatch, kde nezávisí na stavu okna).
 *
 * Invarianty (zajistí dispatch): povinné parametry akce jsou zadané; `sel` nese jen bity
 * výběru (`SELECT_CODE`, `SEL_RECT`, `SCR_CELL`, `SCR_RECT`); u `has_*` false platí výchozí
 * hodnota těla (aktivní sprite, formát sady znaků podle signatury souboru, volba okna).
 */
typedef struct st_MCP_PCG_WIN_ACTION {
    int act;                                   /**< en_MCP_PCG_WIN_ACT */
    st_MCP_PCG_WIN_SET sel;                    /**< výběr před akcí (jen bity výběru) */
    bool has_sprite;                           /**< `sprite` zadaný (jinak aktivní sprite) */
    char sprite[MCP_PCG_WIN_NAME_MAX];         /**< jméno spritu */
    bool has_name;                             /**< `name` zadané */
    char name[MCP_PCG_WIN_NAME_MAX];           /**< nové jméno (rename, grab, sprite z výběru) */
    char path[MCP_PCG_WIN_PATH_MAX];           /**< cesta souboru (UTF-8) */
    bool force;                                /**< přepsat soubor, zahodit neuložené změny */
    int what;                                  /**< en_MCP_PCG_WIN_WHAT (export) */
    bool has_format;                           /**< `format` zadaný */
    int format;                                /**< en_MCP_PCG_WIN_FMT */
    unsigned scale;                            /**< zvětšení PNG 1 až 8 (výchozí 2) */
    bool grid, transparent;                    /**< mřížka, průhlednost PNG */
    bool has_label;                            /**< `label` zadané (jinak výchozí návěští okna) */
    char label[MCP_PCG_WIN_LABEL_MAX];         /**< návěští ASM a hex */
    bool include_map;                          /**< mapa buněk spritu v ASM (výchozí true) */
    unsigned first;                            /**< první znak sady znaků (BIN) */
    unsigned count;                            /**< počet znaků uložení BIN (výchozí 1024 - first) */
    bool has_palette_mode;                     /**< `palette_mode` zadaná (jinak volba okna) */
    int palette_mode;                          /**< paleta PNG sady znaků (en_PCG_VIEW_PALETTE) */
    bool palette;                              /**< Write to machine: zapsat i paletu */
    int direction;                             /**< posun: 0 vlevo, 1 vpravo, 2 nahoru, 3 dolů */
    bool has_planes;                           /**< `planes` zadané (jinak volba okna invert_planes) */
    unsigned planes;                           /**< roviny inverze 1 až 7 */
    bool has_section;                          /**< `section` zadaný (jinak úsek znaku pod kurzorem) */
    unsigned section;                          /**< index úseku */
    int code;                                  /**< breakpoint: kód 0 až 1023, -1 = nezadán */
    int cell;                                  /**< breakpoint: buňka 0 až 999, -1 = nezadána */
} st_MCP_PCG_WIN_ACTION;

/** @brief Sprite v seznamu stavu a výstupu akce. */
typedef struct st_MCP_PCG_WIN_SPRITE {
    char name[MCP_PCG_WIN_NAME_MAX]; /**< jméno */
    uint8_t w, h;                    /**< rozměr v buňkách (1 až 40, 1 až 25) */
} st_MCP_PCG_WIN_SPRITE;

/**
 * @brief Výstup akce (pole odpovědi podle akce; nevyplněná pole nulová).
 *
 * Invariant: `machine_written` je true, jen když akce opravdu zapsala do stroje.
 */
typedef struct st_MCP_PCG_WIN_ACT_OUT {
    bool opened;                         /**< akce otevřela zavřené okno */
    bool has_sprite;                     /**< `sprite` platí */
    int sprite_index;                    /**< index spritu výsledku */
    st_MCP_PCG_WIN_SPRITE sprite;        /**< sprite výsledku (nový, přejmenovaný, kopie) */
    char deleted[MCP_PCG_WIN_NAME_MAX];  /**< jméno smazaného spritu */
    char path[MCP_PCG_WIN_PATH_MAX];     /**< zapsaný soubor */
    size_t bytes;                        /**< délka zapsaného souboru */
    int format;                          /**< en_MCP_PCG_WIN_FMT zapsaného souboru */
    unsigned width, height;              /**< rozměr PNG */
    unsigned sprites;                    /**< project_open: počet spritů */
    bool sheet_ignored;                  /**< project_open: rozvržení projektu neplatí */
    unsigned written;                    /**< write_to_machine: počet zapsaných znaků */
    bool palette_written;                /**< write_to_machine: paleta se zapsala */
    bool machine_written;                /**< akce zapsala do stroje */
    unsigned chars;                      /**< charset_load: počet načtených znaků */
    unsigned conflicts;                  /**< undo / redo: znaky, které mezitím změnil program */
    unsigned changed;                    /**< úpravy: počet změněných znaků */
    bool suggested;                      /**< suggest_section: pravidlo se nastavilo */
    st_PCG_VIEW_SECTION rule;            /**< suggest_section: úsek s navrženým pravidlem */
    unsigned gw, gh, step_x, step_y;     /**< suggest_section: blok a kroky */
    unsigned samples_x, samples_y;       /**< suggest_section: počty dvojic */
    unsigned code_min, code_max;         /**< suggest_section: rozsah kódů struktury */
    unsigned section;                    /**< suggest_section: index úseku s pravidlem */
    bool no_room;                        /**< suggest_section: úsek se nerozdělil */
    int bp_id;                           /**< break_on_write: ID breakpointu (-1 = žádné) */
    bool bp_created;                     /**< break_on_write: vznikl nový breakpoint */
} st_MCP_PCG_WIN_ACT_OUT;

/**
 * @brief Stav okna (výstup všech tří příkazů).
 *
 * Invarianty: `sel_count` <= 1024 a `sel_codes[0..sel_count)` jsou kódy výběru po řádcích pozic;
 * `first_code` a `cursor_code` jsou -1 na prázdném místě; `nsprites` <= MCP_PCG_WIN_SPRITES_MAX;
 * `active_sprite` je -1 bez spritu. Velká struktura (asi 22 KB): jen na haldě.
 */
typedef struct st_MCP_PCG_WIN_STATE {
    bool open;                                   /**< okno je otevřené */
    int tab, chars_view;                         /**< záložka, pohled záložky Characters */
    int mode;                                    /**< PCG_VIEW_MODE_LIVE / _PROJECT */
    char project_name[256];                      /**< jméno projektu (v režimu Project) */
    char project_path[MCP_PCG_WIN_PATH_MAX];     /**< cesta posledního otevřeného nebo uloženého projektu */
    bool project_has_screen;                     /**< projekt nese obrazovku */
    bool frozen, doc_dirty, planes_dirty;        /**< Freeze, neuložené sprity, neuložené znaky projektu */
    bool edit_blocked;                           /**< editace zakázaná */
    int dialog;                                  /**< en_MCP_PCG_WIN_DIALOG */
    bool canvas_busy;                            /**< tah na plátně */
    unsigned sheet_width;                        /**< šířka archu, který okno ukazuje */
    char sections[PCG_VIEW_LAYOUT_TEXT_MAX];     /**< úseky archu, který okno ukazuje */
    unsigned sheet_rows;                         /**< počet řádků archu */
    int layout_error;                            /**< 0 platí, 1 blok širší než arch, 2 přes 512 řádků */
    unsigned sel_col, sel_row, sel_cols, sel_rows; /**< obdélník výběru archu */
    unsigned sel_count;                          /**< počet znaků výběru */
    uint16_t sel_codes[MCP_PCG_WIN_CHARS];       /**< kódy výběru */
    int first_code;                              /**< první znak výběru, -1 = žádný */
    unsigned cursor_col, cursor_row;             /**< kurzor archu */
    int cursor_code;                             /**< znak pod kurzorem, -1 = prázdné místo */
    unsigned scr_col, scr_row, scr_cols, scr_rows; /**< obdélník výběru mapy */
    unsigned cursor_cell;                        /**< aktivní buňka mapy 0 až 999 */
    int zoom, screen_zoom, sprites_zoom, canvas_zoom; /**< zvětšení v kódování voleb těla */
    int view, palette_mode, screen_layers, tool; /**< hodnoty výčtů těla */
    bool hl_used, hl_changed, screen_grid, screen_hl_pcg, canvas_grid; /**< přepínače */
    int color_a, color_b, invert_planes;         /**< barvy plátna, roviny inverze */
    unsigned nsprites;                           /**< počet spritů */
    st_MCP_PCG_WIN_SPRITE sprites[MCP_PCG_WIN_SPRITES_MAX]; /**< sprity v pořadí seznamu */
    int active_sprite;                           /**< index aktivního spritu, -1 = žádný */
    unsigned undo, redo;                         /**< hloubka undo a redo aktivního režimu */
} st_MCP_PCG_WIN_STATE;

/**
 * @brief Jedno volání háčku okna.
 *
 * Vstup vyplní dispatch (`op`, `set` nebo `act` na vlákně MCP, `hist_in_past` až na vlákně UI
 * těsně před voláním háčku), výstup háček. Při
 * `result == MCP_PCG_WIN_OK` platí `out` a `state`; při chybě `state` popisuje stav po volání
 * (beze změny), pokud ho háček vyplnil (`state_valid`).
 */
typedef struct st_MCP_PCG_WIN_CALL {
    int op;                            /**< vstup: en_MCP_PCG_WIN_OP */
    st_MCP_PCG_WIN_SET set;            /**< vstup: volby (OP_SET) */
    st_MCP_PCG_WIN_ACTION act;         /**< vstup: akce (OP_ACTION) */
    bool hist_in_past;                 /**< vstup: stroj je v minulosti historie (replay_hist_in_past() přečtené na vlákně UI) */
    int result;                        /**< výstup: en_MCP_PCG_WIN_RESULT */
    int detail_code;                   /**< výstup: kód podrobnosti (en_PCG_PROJECT_ERR, en_PCG_FILE_ERR, krok zápisu) */
    unsigned detail_x, detail_y;       /**< výstup: bod obrázku (chyby PNG) */
    uint32_t detail_rgba;              /**< výstup: barva bodu 0xRRGGBBAA */
    unsigned detail_a, detail_b;       /**< výstup: indexy barev, největší index úseku, ... */
    unsigned detail_w, detail_h;       /**< výstup: rozměr (arch, obrázek) */
    size_t detail_len;                 /**< výstup: délka souboru (sada znaků BIN) */
    unsigned detail_from;              /**< výstup: první cílový znak (sada znaků BIN) */
    char detail[MCP_PCG_WIN_DETAIL_MAX]; /**< výstup: text podrobnosti (cesta, zpráva systému, jméno) */
    st_MCP_PCG_WIN_ACT_OUT out;        /**< výstup akce */
    bool state_valid;                  /**< výstup: `state` je vyplněný */
    st_MCP_PCG_WIN_STATE state;        /**< výstup: stav okna po volání */
} st_MCP_PCG_WIN_CALL;

/**
 * @brief Háček okna PCG Editor, který vykoná volání (registruje ho lepidlo okna).
 *
 * Volá se na vlákně UI mezi snímky ImGui (úloha cfgmain_ui_call()). Vyplní výstupní pole
 * @p call. Vlastnictví @p call má dispatch; háček si ukazatel po návratu nedrží.
 *
 * @param call Volání; nikdy NULL.
 */
typedef void (*mcp_pcg_window_hook_fn)(st_MCP_PCG_WIN_CALL *call);

#ifdef __cplusplus
}
#endif

#endif /* MCP_PCG_WINDOW_H */
