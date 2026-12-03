/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mcp_cg.h
 * @brief Rozhraní mezi dispatch MCP a oknem Character Generator: volání nástrojů znakového
 *        generátoru (`cg_*`), které vykoná tělo okna na vlákně UI.
 *
 * Tok volání: pracovní vlákno MCP (dispatch.c) přečte a zkontroluje parametry, alokuje
 * @ref st_MCP_CG_CALL na haldě a předá ho úlohou cfgmain_ui_call() na vlákno UI. Úloha nastaví
 * `hist_in_past` a zavolá háček registrovaný mcp_dispatch_set_cg_hook() (lepidlo okna). Háček
 * naplní čerstvý snímek stavu stroje a volání předá vrstvě těla (cg_view_mcp_run()), která
 * vyplní výsledek a výstupy. Zpět na vlákně MCP dispatch z výstupů složí JSON, PNG a SHA-256.
 *
 * Čisté C99 bez GLib, ImGui a `MZARCH`: hlavičku vkládá dispatch (C) i tělo okna (C++).
 *
 * @par Vlastnictví
 * Volání vlastní dispatch (alokace i uvolnění). Výjimkou je obraz `rgba`: alokuje ho tělo okna
 * funkcí malloc(), uvolňuje dispatch funkcí free() na všech cestách.
 *
 * @par Vlákna
 * Vstupní pole píše vlákno MCP před odesláním úlohy; výstupní pole píše vlákno UI v úloze.
 * Předání zajišťuje cfgmain_ui_call() (čekání na vyřízení úlohy); jiná synchronizace není.
 */

#ifndef MCP_CG_H
#define MCP_CG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../debugger/cg/cg_glyph.h"
#include "../debugger/cg/cg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Nejdelší cesta souboru včetně nuly (UTF-8). */
#define MCP_CG_PATH_MAX 1024u
/** @brief Nejdelší podrobnost chyby včetně nuly. */
#define MCP_CG_DETAIL_MAX 384u
/** @brief Nejvíc znaků zdroje. */
#define MCP_CG_CHARS_MAX CG_CHARS_MAX
/** @brief Nejvíc bajtů zdroje (@ref MCP_CG_CHARS_MAX znaků po 8 bajtech; shodné s CG_SRC_BYTES_MAX okna). */
#define MCP_CG_SRC_BYTES_MAX (MCP_CG_CHARS_MAX * CG_CHAR_BYTES)
/** @brief Buňka obrazovky bez znaku ve zdroji (`cell_char`). */
#define MCP_CG_NO_CHAR 0xFFFFu
/** @brief Požadovaný zdroj: ten, ze kterého stroj kreslí text (snímek `scr.gen_source`). */
#define MCP_CG_SRC_AUTO (-1)

/**
 * @brief Zdroj "region" (libovolný region paměti debuggeru) - hodnota en_CG_SOURCE okna `CG_SOURCE_RAW`.
 *
 * Jádro MCP hlavičku okna nevidí; shodu hlídá static_assert ve vrstvě okna (cg_view_mcp.cpp).
 */
#define MCP_CG_SRC_REGION 4

/**
 * @brief Stroj ve výstupu (`st_MCP_CG_SRC_INFO::machine`) - hodnoty en_CG_MACHINE okna.
 *
 * Shodu hlídá static_assert ve vrstvě okna (cg_view_mcp.cpp).
 */
typedef enum en_MCP_CG_MACHINE {
    MCP_CG_MACHINE_MZ800 = 0, /**< MZ-800 */
    MCP_CG_MACHINE_MZ700,     /**< MZ-700 */
    MCP_CG_MACHINE_MZ1500     /**< MZ-1500 */
} en_MCP_CG_MACHINE;

/** @brief Operace volání. */
typedef enum en_MCP_CG_OP {
    MCP_CG_OP_SOURCE_INFO = 0, /**< jen údaje o zdroji (`info`) */
    MCP_CG_OP_CHARS_READ,      /**< data celého zdroje, příznaky, použití na obrazovce (`read`) */
    MCP_CG_OP_SHEET,           /**< arch zdroje: pozice a obraz (`sheet`, `sheet_out`, `rgba`) */
    MCP_CG_OP_SCREEN_MAP,      /**< text obrazovky a výřez mapy (`screen`, `screen_out`, `rgba`) */
    MCP_CG_OP_WIN_GET,         /**< stav okna (vyhrazeno nástrojům okna) */
    MCP_CG_OP_WIN_SET,         /**< nastavení okna (vyhrazeno nástrojům okna) */
    MCP_CG_OP_WIN_ACTION       /**< akce okna (vyhrazeno nástrojům okna) */
} en_MCP_CG_OP;

/**
 * @brief Výsledek volání (text a třídu chyby určuje dispatch, `_cg_error_text()`).
 *
 * Hodnoty se nesmí přečíslovat: test dispatch ověřuje text každé hodnoty.
 */
typedef enum en_MCP_CG_RESULT {
    MCP_CG_OK = 0,              /**< hotovo; výstupy platí */
    MCP_CG_NO_GUI,              /**< nástroj okna bez okna emulátoru */
    MCP_CG_NO_DATA,             /**< snímek stavu stroje se nepodařilo získat */
    MCP_CG_SOURCE_ABSENT,       /**< zdroj na stroji není; `detail` = jméno, `detail2` = seznam dostupných */
    MCP_CG_SOURCE_UNAVAILABLE,  /**< zdroj je, ale data neplatí; `detail` = jméno, `detail_code` = důvod (en_MCP_CG_UNAVAIL) */
    MCP_CG_RANGE_OUT,           /**< znaky mimo zdroj (kontrola v dispatch z `info`) */
    MCP_CG_SCR_RECT_OUT,        /**< obdélník buněk mimo 40 x 25 */
    MCP_CG_NOT_WRITABLE,        /**< zdroj jen pro čtení; `detail` = jméno */
    MCP_CG_DIALOG_OPEN,         /**< v okně je otevřený dialog; `detail` = jméno dialogu */
    MCP_CG_CANVAS_BUSY,         /**< na plátně probíhá tah */
    MCP_CG_EDIT_BLOCKED,        /**< editace zakázaná; `detail_code` = důvod okna (1 no_data, 2 read_only, 3 frozen) */
    MCP_CG_SEL_OUT,             /**< výběr mimo arch; `detail_a` x `detail_b` = rozměr archu */
    MCP_CG_SEL_TOO_LARGE,       /**< výběr větší než 8 x 8 znaků */
    MCP_CG_SEL_NO_CHARS,        /**< výběr bez znaků */
    MCP_CG_NOT_SQUARE,          /**< otočení potřebuje čtvercový výběr */
    MCP_CG_NEED_TWO,            /**< výměna potřebuje právě dva znaky */
    MCP_CG_NOTHING_TO_UNDO,     /**< není co vrátit */
    MCP_CG_NOTHING_TO_REDO,     /**< není co zopakovat */
    MCP_CG_UNDO_OTHER_SOURCE,   /**< poslední změna patří jinému zdroji; `detail` = jméno */
    MCP_CG_NO_CGROM,            /**< CG-ROM není nebo zdroj nemá protějšek; `detail_code` @ref MCP_CG_NO_CGROM_ORIGINAL = revert_cgrom bez známé původní CG-ROM */
    MCP_CG_WRITE_FAILED,        /**< zápis do stroje selhal, nic se nezapsalo */
    MCP_CG_HISTORY_PAST,        /**< stroj je v minulosti historie kroku zpět */
    MCP_CG_FILE_EXISTS,         /**< cíl existuje; `detail` = cesta */
    MCP_CG_FILE_READ,           /**< soubor nejde přečíst; `detail` = cesta, `detail2` = důvod */
    MCP_CG_FILE_WRITE,          /**< soubor nejde zapsat; `detail` = cesta, `detail2` = co se zapisovalo, `detail3` = důvod */
    MCP_CG_FILE_TOO_LARGE,      /**< soubor je příliš velký; `detail` = cesta */
    MCP_CG_FILE_INVALID,        /**< znaky nejde načíst; `detail` = důvod */
    MCP_CG_NOTHING_TO_EXPORT,   /**< není co exportovat */
    MCP_CG_ENCODE_FAILED,       /**< obsah nejde vytvořit; `detail_code` 0 = obraz PNG, 1 = obsah souboru */
    MCP_CG_NO_MEMORY,           /**< obraz se nepodařilo alokovat */
    MCP_CG_NOT_READY,           /**< stroj se ještě inicializuje, nebo už začal úklid při konci (emulator_is_initialized() = false); nic se nečetlo */
    MCP_CG_NEEDS_CGROM_SOURCE,  /**< revert_cgrom (každý rozsah) a copy_to_cgram s rozsahem výběru chtějí zdroj okna CG-ROM */
    MCP_CG_SAME_COLORS,         /**< po nastavení by barva bodu a pozadí byly stejné (nic se nenastavilo) */
    MCP_CG_COUNT_OUT,           /**< save_characters: `count` přesahuje zdroj; `detail_a` = největší počet od prvního znaku */
    MCP_CG_PNG_OPTION,          /**< load_characters: soubor je PNG a volání neslo volbu jen pro binární data; `detail` = člen */
    MCP_CG_REPLAY_PAUSE,        /**< záznam vstupů odmítl zápis v pauze mezi hranicemi snímků; nic se nezapsalo */
    MCP_CG_RESULT_COUNT         /**< počet výsledků (není výsledek) */
} en_MCP_CG_RESULT;

/** @brief `detail_code` výsledku @ref MCP_CG_NO_CGROM u revert_cgrom: původní (nainstalovaná) CG-ROM není známá. */
#define MCP_CG_NO_CGROM_ORIGINAL 1

/** @brief Proč zdroj neplatí (`detail_code` u @ref MCP_CG_SOURCE_UNAVAILABLE). */
typedef enum en_MCP_CG_UNAVAIL {
    MCP_CG_UNAVAIL_NO_DATA = 0,   /**< data se nepodařilo přečíst */
    MCP_CG_UNAVAIL_NO_PCG700,     /**< karta PCG-700 není připojená */
    MCP_CG_UNAVAIL_NO_REGION      /**< region není přítomný nebo připojený */
} en_MCP_CG_UNAVAIL;

/**
 * @brief Požadovaný zdroj znaků (vstup nástrojů stavu).
 *
 * Invarianty (zajistí dispatch): `source` je @ref MCP_CG_SRC_AUTO nebo hodnota en_CG_SOURCE okna
 * (0 až 4); členy `region_*` platí jen pro zdroj "region" (4), jinak jsou nulové.
 */
typedef struct st_MCP_CG_SRC_REQ {
    int source;             /**< @ref MCP_CG_SRC_AUTO nebo en_CG_SOURCE okna */
    int region_kind;        /**< jen zdroj "region": en_REGION_KIND */
    int region_sub_id;      /**< jen zdroj "region": sub_id regionu */
    uint32_t region_offset; /**< jen zdroj "region": požadovaný posun (ořízne se jako v okně) */
    bool region_bit7;       /**< jen zdroj "region": levý bod v bitu 7 */
} st_MCP_CG_SRC_REQ;

/**
 * @brief Co o použitém zdroji a stroji řekl snímek (výstup nástrojů stavu při @ref MCP_CG_OK).
 *
 * Invarianty: `bytes` je násobek 8; `sets` 1 nebo 2; `per_set = bytes / 8 / sets`.
 */
typedef struct st_MCP_CG_SRC_INFO {
    int machine;            /**< en_CG_MACHINE okna */
    int source;             /**< skutečně použitý zdroj (en_CG_SOURCE okna) */
    bool writable;          /**< do zdroje jde zapisovat (podle regionu) */
    unsigned bytes;         /**< bajtů dat */
    unsigned sets;          /**< počet sad */
    unsigned per_set;       /**< znaků v sadě */
    unsigned first_code;    /**< kód prvního znaku sady */
    bool bit7_left;         /**< pořadí bitů uložených dat: levý bod v bitu 7 */
    bool rom_comparable;    /**< znaky mají protějšek v CG-ROM */
    int region_kind;        /**< en_REGION_KIND, -1 = zdroj nemá region */
    int region_sub_id;      /**< sub_id regionu */
    uint32_t region_offset; /**< použitý posun v regionu */
    uint32_t bus_base;      /**< adresa prvního bajtu na sběrnici, 0xFFFFFFFF = není */
    char region_name[64];   /**< jméno regionu ze snímku ("" = neznámé) */
    int screen_source;      /**< zdroj, ze kterého stroj kreslí text (en_CG_SOURCE), -1 = není */
    bool running;           /**< emulace běžela v okamžiku čtení */
    uint8_t dmd;            /**< MZ-800: dolní 4 bity DMD */
    bool picture_mode;      /**< MZ-800: režim MZ-800 (bit 3 DMD = 0) */
    bool pcg700_connected;  /**< MZ-700: karta PCG-700 připojená */
    bool pcg700_display;    /**< MZ-700: karta kreslí */
} st_MCP_CG_SRC_INFO;

/**
 * @brief Výstup @ref MCP_CG_OP_CHARS_READ: celý zdroj (výběr znaků dělá dispatch).
 *
 * Invarianty: platí prvních `info.bytes / 8` položek `flags` a `use`; `use` a `cell_char`
 * jen při `use_known`; příznak @ref CG_F_DIFFERS jen při `differs_known`.
 */
typedef struct st_MCP_CG_READ_OUT {
    uint8_t data[MCP_CG_SRC_BYTES_MAX];  /**< bajty zdroje v pořadí uložení (`info.bit7_left`) */
    uint8_t flags[MCP_CG_CHARS_MAX];     /**< @ref CG_F_BLANK, @ref CG_F_DIFFERS, @ref CG_F_USED podle indexu */
    bool differs_known;                  /**< zdroj má protějšky v CG-ROM a CG-ROM je dostupná */
    bool use_known;                      /**< použití na obrazovce je známé (zdroj = generátor textu, režim s textem) */
    uint16_t use[MCP_CG_CHARS_MAX];      /**< počet buněk obrazovky se znakem (podle indexu) */
    uint16_t cell_char[CG_SCREEN_CELLS]; /**< index znaku zdroje v buňce (řádek * 40 + sloupec), @ref MCP_CG_NO_CHAR = není */
    int16_t ascii[256];                  /**< ASCII display kódu podle tabulky volání, -1 = bez ekvivalentu */
} st_MCP_CG_READ_OUT;

/** @brief Vstup @ref MCP_CG_OP_SHEET (meze zajistí dispatch). */
typedef struct st_MCP_CG_SHEET_REQ {
    unsigned set;   /**< 0 = všechny sady zdroje, 1 nebo 2 = jen ta sada */
    unsigned width; /**< znaků na řádek jedné sady, CG_SHEET_WIDTH_MIN až CG_SHEET_WIDTH_MAX */
    int place;      /**< en_CG_SETS_PLACE */
    unsigned scale; /**< zvětšení 1 až CG_EXPORT_SCALE_MAX */
    bool grid;      /**< mřížka mezi znaky */
    unsigned ink;   /**< barva bodu 0 až 7 */
    unsigned paper; /**< barva pozadí 0 až 7 (jiná než `ink`) */
} st_MCP_CG_SHEET_REQ;

/**
 * @brief Výstup @ref MCP_CG_OP_SHEET.
 *
 * Invarianty: `cols * rows <= CG_SHEET_MAX_CELLS`; `pos_char` má `cols * rows` platných položek
 * po řádcích (index znaku zdroje, -1 = prázdné místo).
 */
typedef struct st_MCP_CG_SHEET_OUT {
    unsigned cols;                          /**< sloupců archu */
    unsigned rows;                          /**< řádků archu */
    unsigned chars;                         /**< znaků v archu */
    int16_t pos_char[CG_SHEET_MAX_CELLS];   /**< index znaku zdroje na pozici, -1 = prázdné místo */
} st_MCP_CG_SHEET_OUT;

/** @brief Vstup @ref MCP_CG_OP_SCREEN_MAP (obdélník v 40 x 25 zajistí dispatch). */
typedef struct st_MCP_CG_SCREEN_REQ {
    unsigned col;    /**< levý sloupec */
    unsigned row;    /**< horní řádek */
    unsigned cols;   /**< šířka v buňkách */
    unsigned rows;   /**< výška v buňkách */
    unsigned scale;  /**< zvětšení obrazu 1 až CG_SCREEN_COMPOSE_SCALE_MAX */
    bool want_image; /**< složit obraz výřezu */
} st_MCP_CG_SCREEN_REQ;

/** @brief Režim textu obrazovky ve výstupu (hodnoty en_CG_SCR_MODE okna). */
typedef enum en_MCP_CG_SCR_MODE {
    MCP_CG_SCR_TEXT = 0,       /**< text 40 x 25 */
    MCP_CG_SCR_MZ800_GRAPHICS, /**< MZ-800 v režimu MZ-800: text na obrazovce není */
    MCP_CG_SCR_MZ800_DMD0C     /**< MZ-800, DMD 0Ch až 0Fh: buňky se kreslí jinak */
} en_MCP_CG_SCR_MODE;

/**
 * @brief Výstup @ref MCP_CG_OP_SCREEN_MAP: kopie textu obrazovky ze snímku.
 *
 * Invarianty: při `available == false` nemají `chr`, `attr` a `ascii` význam a obraz se
 * neskládá; `row_off` má vždy 25 platných položek.
 */
typedef struct st_MCP_CG_SCREEN_OUT {
    bool available;                    /**< text obrazovky je k dispozici (data přečtena, režim s textem) */
    bool data_read;                    /**< VRAM textu se podařilo přečíst */
    int mode;                          /**< en_MCP_CG_SCR_MODE */
    int gen_source;                    /**< zdroj generátoru (en_CG_SOURCE), -1 = není */
    bool rows_regular;                 /**< řádky leží na `r * 40` */
    bool pcg1500_layer;                /**< MZ-1500: vrstva PCG zapnutá */
    bool device_rows;                  /**< MZ-700: kreslení řádku nahrazuje zařízení */
    bool palette_on;                   /**< MZ-1500: paleta 0F1h platí */
    uint8_t palette[8];                /**< barva atributu -> barva na obrazovce */
    uint32_t chr_bus;                  /**< adresa VRAM znaků na sběrnici */
    uint32_t attr_bus;                 /**< adresa VRAM atributů na sběrnici */
    uint16_t row_off[CG_SCREEN_ROWS];  /**< offset první buňky řádku ve VRAM */
    uint8_t chr[CG_SCREEN_VRAM];       /**< VRAM znaků */
    uint8_t attr[CG_SCREEN_VRAM];      /**< VRAM atributů */
    int16_t ascii[256];                /**< ASCII display kódu podle tabulky volání, -1 = bez ekvivalentu */
} st_MCP_CG_SCREEN_OUT;

/** @brief Nejdelší popis kroku undo (anglický msgid) včetně nuly. */
#define MCP_CG_LABEL_MAX 64u

/** @brief Bity `st_MCP_CG_WIN_SET::has`: která volba se nastavuje. */
typedef enum en_MCP_CG_WS {
    MCP_CG_WS_OPEN = 0,      /**< `open` */
    MCP_CG_WS_FOCUS,         /**< `focus` (true jen s otevřením) */
    MCP_CG_WS_SOURCE,        /**< `source` */
    MCP_CG_WS_VIEW,          /**< `view` */
    MCP_CG_WS_SELECT,        /**< výběr archu (`sel_mode`) */
    MCP_CG_WS_SCREEN_CELL,   /**< `screen_col`, `screen_row` */
    MCP_CG_WS_SHEET_WIDTH,   /**< `sheet_width` */
    MCP_CG_WS_SETS_PLACE,    /**< `sets_place` */
    MCP_CG_WS_ZOOM,          /**< `zoom` */
    MCP_CG_WS_CANVAS_ZOOM,   /**< `canvas_zoom` */
    MCP_CG_WS_SCREEN_ZOOM,   /**< `screen_zoom` */
    MCP_CG_WS_GRID,          /**< `grid` */
    MCP_CG_WS_CANVAS_GRID,   /**< `canvas_grid` */
    MCP_CG_WS_SCREEN_GRID,   /**< `screen_grid` */
    MCP_CG_WS_INK,           /**< `ink` */
    MCP_CG_WS_PAPER,         /**< `paper` */
    MCP_CG_WS_HL_DIFFERS,    /**< `hl_differs` */
    MCP_CG_WS_HL_CHANGED,    /**< `hl_changed` */
    MCP_CG_WS_HL_USED,       /**< `hl_used` */
    MCP_CG_WS_HL_SCREEN_SEL, /**< `hl_screen_selected` */
    MCP_CG_WS_ASCII,         /**< `ascii` */
    MCP_CG_WS_REGION,        /**< `region` + `region_sub_id` */
    MCP_CG_WS_REGION_OFFSET, /**< `region_offset` */
    MCP_CG_WS_REGION_ORDER,  /**< `region_bit_order` */
    MCP_CG_WS_FREEZE,        /**< `freeze` */
    MCP_CG_WS_TOOL,          /**< `tool` */
    MCP_CG_WS_COUNT          /**< počet bitů (není bit) */
} en_MCP_CG_WS;

/** @brief Způsob výběru archu (`st_MCP_CG_WIN_SET::sel_mode`). */
typedef enum en_MCP_CG_SEL {
    MCP_CG_SEL_CODE = 0, /**< `sel_set` + `sel_code` (znak zdroje, pozice podle archu) */
    MCP_CG_SEL_INDEX,    /**< `sel_index` (pořadí ve zdroji) */
    MCP_CG_SEL_RECT      /**< obdélník pozic `sel_col`, `sel_row`, `sel_cols`, `sel_rows` */
} en_MCP_CG_SEL;

/**
 * @brief Vstup @ref MCP_CG_OP_WIN_SET (a výběr akce).
 *
 * Invarianty (zajistí dispatch): nastavuje se jen volba s bitem `1 << en_MCP_CG_WS` v `has`;
 * hodnoty jsou v mezích tabulek cg_query a voleb okna; `focus` true jen spolu s `open` true.
 * Výběr a buňka mapy se kontrolují proti archu a obrazovce až v těle okna.
 */
typedef struct st_MCP_CG_WIN_SET {
    uint64_t has;            /**< bity en_MCP_CG_WS */
    bool open;               /**< otevřít (true) nebo zavřít (false) okno */
    bool focus;              /**< přenést okno do popředí */
    int source;              /**< en_CG_SOURCE okna */
    int view;                /**< 0 arch, 1 plátno, 2 mapa obrazovky */
    int sel_mode;            /**< en_MCP_CG_SEL */
    unsigned sel_set;        /**< sada 1 nebo 2 (MCP_CG_SEL_CODE) */
    unsigned sel_code;       /**< display kód (MCP_CG_SEL_CODE) */
    unsigned sel_index;      /**< pořadí ve zdroji (MCP_CG_SEL_INDEX) */
    unsigned sel_col;        /**< levý sloupec obdélníku (MCP_CG_SEL_RECT) */
    unsigned sel_row;        /**< horní řádek obdélníku */
    unsigned sel_cols;       /**< šířka obdélníku v pozicích, aspoň 1 */
    unsigned sel_rows;       /**< výška obdélníku v pozicích, aspoň 1 */
    unsigned screen_col;     /**< kurzor buňky mapy: sloupec 0 až 39 */
    unsigned screen_row;     /**< kurzor buňky mapy: řádek 0 až 24 */
    int sheet_width;         /**< znaků na řádek jedné sady, 4 až 64 */
    int sets_place;          /**< en_CG_SETS_PLACE */
    int zoom;                /**< zvětšení archu (hodnota tabulky CG_QT_ZOOM) */
    int canvas_zoom;         /**< zvětšení plátna (hodnota tabulky CG_QT_CANVAS_ZOOM) */
    int screen_zoom;         /**< zvětšení mapy (hodnota tabulky CG_QT_ZOOM) */
    bool grid;               /**< mřížka archu */
    bool canvas_grid;        /**< mřížka plátna */
    bool screen_grid;        /**< mřížka mapy */
    int ink;                 /**< barva bodu 0 až 7 */
    int paper;               /**< barva pozadí 0 až 7 */
    bool hl_differs;         /**< zvýraznění Differs */
    bool hl_changed;         /**< zvýraznění Changed */
    bool hl_used;            /**< zvýraznění Used on screen */
    bool hl_screen_sel;      /**< obrys buněk se znaky výběru na mapě */
    bool ascii_jp;           /**< tabulka ASCII karty znaku: false EU, true JP */
    int region_kind;         /**< en_REGION_KIND surového zdroje */
    int region_sub_id;       /**< sub_id regionu surového zdroje */
    uint32_t region_offset;  /**< posun surového zdroje v regionu */
    bool region_bit7;        /**< surový zdroj: levý bod v bitu 7 */
    bool freeze;             /**< zmrazení pohledu */
    int tool;                /**< nástroj plátna (en_CG_CNV_TOOL okna) */
} st_MCP_CG_WIN_SET;

/** @brief Akce okna (`st_MCP_CG_WIN_ACTION::act`; jména v tabulce CG_QT_ACTION). */
typedef enum en_MCP_CG_WIN_ACT {
    MCP_CG_ACT_FLIP_H = 0,      /**< zrcadlo vodorovně */
    MCP_CG_ACT_FLIP_V,          /**< zrcadlo svisle */
    MCP_CG_ACT_ROTATE,          /**< otočení o 90 stupňů po směru hodin */
    MCP_CG_ACT_SHIFT,           /**< posun bodů (`dir`) */
    MCP_CG_ACT_INVERT,          /**< inverze */
    MCP_CG_ACT_CLEAR,           /**< vymazání */
    MCP_CG_ACT_SWAP,            /**< výměna dvou znaků */
    MCP_CG_ACT_UNDO,            /**< krok zpět */
    MCP_CG_ACT_REDO,            /**< krok vpřed */
    MCP_CG_ACT_RESTORE,         /**< Restore from CG-ROM (`scope`) */
    MCP_CG_ACT_EXPORT,          /**< export PNG (`what`, `scale`, `grid`, `path`, `force`) */
    MCP_CG_ACT_REVERT_CGROM,    /**< CG-ROM > Revert (`scope` selection / everything) */
    MCP_CG_ACT_COPY_TO_CGRAM,   /**< CG-ROM > Copy to CG-RAM (`scope` selection / everything) */
    MCP_CG_ACT_SAVE_AS_ROM,     /**< CG-ROM > Save as ROM (`path`, `force`) */
    MCP_CG_ACT_LOAD_CHARS,      /**< Load characters (`path` a volby načtení) */
    MCP_CG_ACT_SAVE_CHARS,      /**< Save characters (`path`, `force`, formát, rozsah, pořadí bitů) */
    MCP_CG_ACT_COUNT            /**< počet akcí (není akce) */
} en_MCP_CG_WIN_ACT;

/** @brief Posun bodů akce `shift` (`st_MCP_CG_WIN_ACTION::dir`; tabulka CG_QT_DIR). */
typedef enum en_MCP_CG_DIR {
    MCP_CG_DIR_LEFT = 0, /**< vlevo */
    MCP_CG_DIR_RIGHT,    /**< vpravo */
    MCP_CG_DIR_UP,       /**< nahoru */
    MCP_CG_DIR_DOWN      /**< dolů */
} en_MCP_CG_DIR;

/** @brief Rozsah akcí Restore, Revert a Copy (`st_MCP_CG_WIN_ACTION::scope`; tabulka CG_QT_SCOPE). */
typedef enum en_MCP_CG_SCOPE {
    MCP_CG_SCOPE_CHARACTER = 0, /**< první znak výběru */
    MCP_CG_SCOPE_SELECTION,     /**< znaky výběru */
    MCP_CG_SCOPE_SET,           /**< sada prvního znaku výběru */
    MCP_CG_SCOPE_EVERYTHING     /**< celý zdroj */
} en_MCP_CG_SCOPE;

/** @brief Formát souboru Save characters (`st_MCP_CG_WIN_ACTION::file_format`; tabulka CG_QT_FILE_FORMAT). */
typedef enum en_MCP_CG_FILE_FORMAT {
    MCP_CG_FILE_BINARY = 0, /**< holá binární data (rozsah a pořadí bitů podle voleb) */
    MCP_CG_FILE_PNG         /**< arch PNG pevného tvaru (32 znaků na řádek), jde načíst zpět */
} en_MCP_CG_FILE_FORMAT;

/**
 * @brief Vstup @ref MCP_CG_OP_WIN_ACTION.
 *
 * Invarianty (zajistí dispatch): akce dostane jen své parametry; `sel` nese nanejvýš bit
 * @ref MCP_CG_WS_SELECT (výběr před akcí); `path` je u akcí se souborem neprázdná. Volby
 * načtení a uložení znaků platí jen pro `load_characters` a `save_characters`; `count` 0 =
 * největší možný počet; `file_bit7` -1 = pořadí bitů souboru podle volby okna (naposledy
 * použité v okně nebo v MCP).
 */
typedef struct st_MCP_CG_WIN_ACTION {
    int act;                     /**< en_MCP_CG_WIN_ACT */
    st_MCP_CG_WIN_SET sel;       /**< výběr před akcí (bit MCP_CG_WS_SELECT), jinak beze změny */
    int dir;                     /**< posun (en_MCP_CG_DIR) */
    int scope;                   /**< rozsah (en_MCP_CG_SCOPE) */
    bool selection;              /**< export: jen výběr (false = celý arch) */
    unsigned scale;              /**< export: zvětšení 1 až 8 */
    bool grid;                   /**< export: mřížka mezi znaky */
    bool force;                  /**< přepsat existující soubor */
    char path[MCP_CG_PATH_MAX];  /**< cesta souboru (UTF-8) */
    int file_format;             /**< save_characters: en_MCP_CG_FILE_FORMAT */
    int file_bit7;               /**< save / load_characters: pořadí bitů souboru, -1 volba okna, 0 bit 0 vlevo, 1 bit 7 vlevo */
    bool has_first;              /**< save_characters: první znak zadán (`first_set`, `first_code`), jinak první znak zdroje */
    unsigned first_set;          /**< save_characters: sada prvního znaku (1 nebo 2) */
    unsigned first_code;         /**< save_characters: display kód prvního znaku (u jedné sady pořadí) */
    unsigned count;              /**< save / load_characters: počet znaků, 0 = největší možný */
    bool mzf_body;               /**< load_characters: číst tělo MZF (jinak celý soubor) */
    bool by_address;             /**< load_characters: `pos` je adresa Z80 v těle MZF */
    uint32_t pos;                /**< load_characters: offset v souboru nebo v těle MZF, nebo adresa */
    bool by_code;                /**< load_characters: znaky podle display kódu (jinak v pořadí souboru) */
    bool has_to;                 /**< load_characters: cílový znak zadán (`to_set`, `to_code`), jinak první znak zdroje */
    unsigned to_set;             /**< load_characters: sada cílového znaku */
    unsigned to_code;            /**< load_characters: display kód cílového znaku (u jedné sady pořadí) */
    char bin_only[24];           /**< load_characters: první zadaný člen jen pro binární data ("" = žádný); u PNG chyba */
} st_MCP_CG_WIN_ACTION;

/**
 * @brief Stav okna (výstup `WIN_GET`, `WIN_SET` a `WIN_ACTION`).
 *
 * Invarianty: `cols`, `rows` jsou rozměr archu zobrazeného zdroje (0 = zdroj neplatí); výběr
 * leží v archu; `first_index` -1 = výběr nemá znak (pak `first_set`, `first_code` nemají
 * význam); `dialog` je prázdný, "file_dialog" nebo jméno modálu okna.
 */
typedef struct st_MCP_CG_WIN_STATE {
    bool open;                        /**< okno je (po volání) otevřené */
    int machine;                      /**< en_CG_MACHINE */
    int source;                       /**< zdroj okna (en_CG_SOURCE) */
    bool source_available;            /**< data zdroje v snímku okna platí */
    bool source_writable;             /**< zdroj jde editovat */
    unsigned sets;                    /**< sad zdroje (1 = kód je třímístný index) */
    int view;                         /**< 0 arch, 1 plátno, 2 mapa */
    int sheet_width;                  /**< volba šířky archu */
    int sets_place;                   /**< en_CG_SETS_PLACE */
    unsigned cols;                    /**< sloupců archu */
    unsigned rows;                    /**< řádků archu */
    unsigned sel_col, sel_row;        /**< levý horní roh výběru */
    unsigned sel_cols, sel_rows;      /**< rozměr výběru v pozicích */
    unsigned sel_chars;               /**< znaků ve výběru */
    int first_index;                  /**< první znak výběru (pořadí ve zdroji), -1 = žádný */
    unsigned first_set;               /**< sada prvního znaku (1 nebo 2) */
    unsigned first_code;              /**< display kód prvního znaku (u jedné sady pořadí) */
    unsigned screen_col, screen_row;  /**< kurzor buňky mapy */
    int zoom, canvas_zoom, screen_zoom; /**< zvětšení (hodnoty tabulek CG_QT_ZOOM, CG_QT_CANVAS_ZOOM) */
    bool grid, canvas_grid, screen_grid; /**< mřížky */
    int ink, paper;                   /**< barvy 0 až 7 */
    bool hl_differs, hl_changed, hl_used, hl_screen_sel; /**< zvýraznění */
    bool ascii_jp;                    /**< tabulka ASCII karty znaku */
    int region_kind, region_sub_id;   /**< surový zdroj: region (volba okna) */
    uint32_t region_offset;           /**< surový zdroj: posun (skutečný, když snímek zdroj má) */
    bool region_bit7;                 /**< surový zdroj: levý bod v bitu 7 */
    bool frozen;                      /**< zmrazení pohledu */
    int tool;                         /**< nástroj plátna */
    int edit_blocked;                 /**< 0 jde editovat, jinak důvod okna 1 až 3 (tabulka CG_QT_EDIT_BLOCKED) */
    unsigned undo, redo;              /**< kroky v zásobníku */
    char undo_label[MCP_CG_LABEL_MAX]; /**< msgid kroku undo ("" = žádný) */
    char redo_label[MCP_CG_LABEL_MAX]; /**< msgid kroku redo ("" = žádný) */
    bool clipboard;                   /**< schránka okna obsahuje znaky */
    char dialog[32];                  /**< otevřený dialog okna ("" = žádný) */
} st_MCP_CG_WIN_STATE;

/** @brief Výstup akce (platí při @ref MCP_CG_OK). */
typedef struct st_MCP_CG_WIN_ACT_OUT {
    bool opened;                      /**< akce otevřela zavřené okno */
    unsigned changed;                 /**< změněných znaků (akce úprav) */
    unsigned conflicts;               /**< undo / redo: znaků, které mezitím změnil stroj */
    char label[MCP_CG_LABEL_MAX];     /**< undo / redo: msgid kroku */
    unsigned long long bytes;         /**< akce se souborem: zapsaných bajtů */
    unsigned width, height;           /**< export PNG: rozměr obrazu */
    unsigned chars;                   /**< save_characters: uložených znaků; load_characters: znaků vzatých ze souboru */
    int file_format;                  /**< save / load_characters: en_MCP_CG_FILE_FORMAT souboru */
    bool file_bit7;                   /**< save / load_characters (binární data): použité pořadí bitů souboru */
} st_MCP_CG_WIN_ACT_OUT;

/**
 * @brief Jedno volání nástroje znakového generátoru.
 *
 * Velká struktura (desítky KB): jen na haldě. Vstupy plní dispatch, výstupy tělo okna.
 * Invarianty po návratu háčku: `result` je hodnota @ref en_MCP_CG_RESULT; při @ref MCP_CG_OK
 * platí `info` (nástroje stavu) a výstup operace; `rgba` je NULL, nebo obraz `rgba_w * rgba_h`
 * bodů RGBA po řádcích bez mezer (malloc(), uvolní dispatch).
 */
typedef struct st_MCP_CG_CALL {
    en_MCP_CG_OP op;               /**< operace */
    st_MCP_CG_SRC_REQ src;         /**< požadovaný zdroj (nástroje stavu kromě mapy) */
    bool ascii_jp;                 /**< tabulka ASCII: false EU, true JP */
    st_MCP_CG_SHEET_REQ sheet;     /**< vstup @ref MCP_CG_OP_SHEET */
    st_MCP_CG_SCREEN_REQ screen;   /**< vstup @ref MCP_CG_OP_SCREEN_MAP */
    bool hist_in_past;             /**< stroj je v minulosti historie (nastaví úloha na vlákně UI těsně před háčkem) */
    int result;                    /**< en_MCP_CG_RESULT */
    int detail_code;               /**< číselná podrobnost (viz výsledky) */
    unsigned detail_a;             /**< číselná podrobnost A */
    unsigned detail_b;             /**< číselná podrobnost B */
    char detail[MCP_CG_DETAIL_MAX];  /**< textová podrobnost 1 */
    char detail2[MCP_CG_DETAIL_MAX]; /**< textová podrobnost 2 */
    char detail3[MCP_CG_DETAIL_MAX]; /**< textová podrobnost 3 */
    st_MCP_CG_SRC_INFO info;       /**< údaje o zdroji a stroji */
    st_MCP_CG_READ_OUT read;       /**< výstup @ref MCP_CG_OP_CHARS_READ */
    st_MCP_CG_SHEET_OUT sheet_out; /**< výstup @ref MCP_CG_OP_SHEET */
    st_MCP_CG_SCREEN_OUT screen_out; /**< výstup @ref MCP_CG_OP_SCREEN_MAP */
    uint8_t *rgba;                 /**< obraz (SHEET, SCREEN_MAP), NULL = žádný */
    unsigned rgba_w;               /**< šířka obrazu v bodech */
    unsigned rgba_h;               /**< výška obrazu v bodech */
    st_MCP_CG_WIN_SET set;         /**< vstup @ref MCP_CG_OP_WIN_SET */
    st_MCP_CG_WIN_ACTION act;      /**< vstup @ref MCP_CG_OP_WIN_ACTION */
    st_MCP_CG_WIN_STATE state;     /**< stav okna po volání (nástroje okna; při chybě stav beze změny) */
    st_MCP_CG_WIN_ACT_OUT act_out; /**< výstup @ref MCP_CG_OP_WIN_ACTION */
} st_MCP_CG_CALL;

/**
 * @brief Háček okna Character Generator; volá se na vlákně UI mimo snímek ImGui.
 * @param call Volání; vlastní dispatch, platí do návratu. Háček vyplní výstupní pole.
 */
typedef void (*mcp_cg_hook_fn)(st_MCP_CG_CALL *call);

#ifdef __cplusplus
}
#endif

#endif /* MCP_CG_H */
