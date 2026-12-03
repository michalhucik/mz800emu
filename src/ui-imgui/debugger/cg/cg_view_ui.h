/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_view_ui.h
 * @brief Tělo okna Character Generator nezávislé na stroji: kreslí znaky znakového generátoru ze snímku stavu.
 *
 * Okno má dvě vrstvy:
 *  - lepidlo (`cg_window.cpp`): jednou za snímek UI naplní @ref st_CG_SNAPSHOT ze stavu stroje
 *    (regiony debuggeru, kopie stavu GDG, stav karty PCG-700 pod zámkem zařízení, tabulka barev
 *    displeje), registruje okno a volby v INI;
 *  - tělo (`cg_view_ui.cpp` a další `cg_view_*.cpp`): ze snímku kreslí okno, lištu, arch znaků,
 *    pravý sloupec karet a stavový řádek a vede editor znaků. Stav stroje samo nečte; úpravy
 *    zapisuje do stroje jen přes lepidlo (cg_window_write()).
 *
 * Tělo nezávisí na `MZARCH` (co stroj má, říká snímek: @ref st_CG_SOURCE_INFO::present).
 * Překládá se do všech binárek s debuggerem a do testů (`MZTEST_HEADLESS`). Body, rozvržení,
 * příznaky a export počítá čistý modul `cg_glyph.c`.
 *
 * @par Vlákna
 * Jen UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */

#ifndef CG_VIEW_UI_H
#define CG_VIEW_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/cg/cg_glyph.h"
#include "emulator/debugger/cg/cg_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zdroj znaků okna.
 *
 * Hodnoty se ukládají do INI (prvek `source`) - neměnit jejich čísla.
 */
typedef enum en_CG_SOURCE {
    CG_SOURCE_CGRAM = 0,        /**< MZ-800: CG-RAM (první 4 KB roviny I VRAM); z ní se na MZ-800 kreslí text */
    CG_SOURCE_CGROM,            /**< všechny stroje: CG-ROM */
    CG_SOURCE_PCG700_RAM,       /**< MZ-700 s kartou PCG-700: 2 KB RAM karty (2 x 128 znaků, kódy 80h až 0FFh) */
    CG_SOURCE_PCG700_EFFECTIVE, /**< MZ-700 s kartou PCG-700: generátor, ze kterého se s kartou kreslí (CG-ROM s kódy 80h až 0FFh z RAM karty) */
    CG_SOURCE_RAW,              /**< všechny stroje: libovolný region paměti debuggeru od zvoleného posunu */
    CG_SOURCE_COUNT             /**< počet zdrojů (není zdroj) */
} en_CG_SOURCE;

/** @brief Stroj, ze kterého je snímek. */
typedef enum en_CG_MACHINE {
    CG_MACHINE_MZ800 = 0, /**< MZ-800 */
    CG_MACHINE_MZ700,     /**< MZ-700 */
    CG_MACHINE_MZ1500     /**< MZ-1500 */
} en_CG_MACHINE;

/** @brief Nejvíc bajtů jednoho zdroje ve snímku (@ref CG_CHARS_MAX znaků po 8 bajtech). */
#define CG_SRC_BYTES_MAX 4096u

/**
 * @brief Jeden zdroj znaků ve snímku.
 *
 * Invarianty: `bytes` je násobek 8 a nejvýš @ref CG_SRC_BYTES_MAX; `sets` je 1 nebo 2; při
 * `available == false` mají `data` a `bytes` jen informativní význam (tělo je nekreslí);
 * `present == false` znamená, že zdroj na stroji vůbec není (nabídka ho neukáže).
 */
typedef struct st_CG_SOURCE_INFO {
    bool present;          /**< zdroj na tomto stroji existuje (nabídka zdroje ho ukáže) */
    bool available;        /**< data platí (region nalezen a přečten, karta připojená) */
    bool writable;         /**< do zdroje jde zapisovat (podle regionu); editace jde jen u zdrojů, které lepidlo umí zapsat (cv_edit_blocked()) */
    unsigned bytes;        /**< platných bajtů v `data` */
    unsigned sets;         /**< počet sad; znaků v sadě = `bytes / 8 / sets` */
    unsigned first_code;   /**< kód prvního znaku sady: 0, u RAM karty PCG-700 80h */
    en_CG_BITORDER order;  /**< pořadí bitů dat */
    bool rom_comparable;   /**< znak (sada s, pořadí i) má protějšek v CG-ROM na offsetu `s * 800h + (first_code + i) * 8` */
    int region_kind;       /**< en_REGION_KIND regionu pro Memory Browser, -1 = zdroj nemá region */
    int region_sub_id;     /**< sub_id regionu */
    uint32_t region_offset; /**< offset prvního bajtu zdroje v regionu (u surového zdroje použitý posun) */
    uint32_t bus_base;     /**< adresa prvního bajtu na sběrnici procesoru (`logical_base` regionu + `region_offset`), 0xFFFFFFFF = není */
    uint8_t data[CG_SRC_BYTES_MAX]; /**< bajty zdroje; znak c, řádek y = `data[c * 8 + y]` */
} st_CG_SOURCE_INFO;

/** @brief Jak stroj právě kreslí text obrazovky (pohled Screen). */
typedef enum en_CG_SCR_MODE {
    CG_SCR_TEXT = 0,       /**< stroj kreslí text 40 x 25 pravidlem buňky (cg_screen.h) */
    CG_SCR_MZ800_GRAPHICS, /**< MZ-800, bit 3 DMD = 0 (režim MZ-800): text na obrazovce není */
    CG_SCR_MZ800_DMD0C     /**< MZ-800, DMD 0Ch až 0Fh: stroj kreslí buňky jiným pravidlem (16 bodů); mapa ukáže jen znaky buněk */
} en_CG_SCR_MODE;

/**
 * @brief Text obrazovky ve snímku (plní lepidlo, čte pohled Screen).
 *
 * Invarianty: při `available == false` nemají `chr` a `attr` význam; `row_off[r]` je vždy
 * offset první buňky řádku textu r (0 až 3FFh; bez čítače adresy řádku `r * 40`);
 * `gen_source` je -1, nebo zdroj snímku s `available` (dvě sady po 256 znacích, 4096 bajtů).
 * V režimu @ref CG_SCR_MZ800_GRAPHICS se `chr` a `attr` plní také (bajty roviny I), tělo je
 * ale nekreslí.
 */
typedef struct st_CG_SCREEN_SNAP {
    bool available;                   /**< znaky i atributy se přečetly (obě čtení vrátila 400h bajtů) */
    en_CG_SCR_MODE mode;              /**< jak stroj kreslí text */
    int gen_source;                   /**< en_CG_SOURCE, ze kterého stroj kreslí text; -1 = zdroj ve snímku není k dispozici */
    bool rows_regular;                /**< offsety řádků jsou r * 40 a čítač adresy řádku se uvnitř řádků textu nemění */
    bool pcg1500_layer;               /**< MZ-1500: vrstva PCG je zapnutá (obraz stroje má navíc PCG) */
    bool palette_on;                  /**< MZ-1500: barvy atributu převádí paleta `palette` (port 0F1h); jinde false */
    uint8_t palette[8];               /**< MZ-1500: paleta 0F1h, barva atributu -> barva na obrazovce 0 až 7; platí při `palette_on` */
    bool device_rows;                 /**< MZ-700: řádky obrazu kreslí připojené zařízení (obraz stroje se od mapy liší) */
    uint32_t chr_bus;                 /**< adresa znaku buňky s offsetem 0 na sběrnici (0D000h) */
    uint32_t attr_bus;                /**< adresa atributu buňky s offsetem 0 na sběrnici (0D800h) */
    int chr_kind;                     /**< druh regionu znaků pro Memory Browser (REGION_KIND_VRAM_700_CHAR) */
    int chr_sub_id;                   /**< sub_id regionu znaků */
    uint16_t row_off[CG_SCREEN_ROWS]; /**< offset první buňky řádku textu (0 až 3FFh) */
    uint8_t chr[CG_SCREEN_VRAM];      /**< kódy znaků (VRAM znaků od offsetu 0) */
    uint8_t attr[CG_SCREEN_VRAM];     /**< atributy (VRAM atributů od offsetu 0) */
} st_CG_SCREEN_SNAP;

/**
 * @brief Snímek stavu stroje pro jeden snímek UI (plní lepidlo, čte tělo).
 *
 * Vlastník: lepidlo (statická proměnná); tělo dostává ukazatel jen po dobu volání
 * cg_view_ui_render(). Invarianty: při `valid == false` tělo nekreslí znaky (ukáže pruh
 * upozornění); položky `src` splňují invarianty @ref st_CG_SOURCE_INFO; `cgrom_modified` je
 * false, kdykoli `cgrom_orig_valid` nebo `src[CG_SOURCE_CGROM].available` je false; `rom_name`
 * je ukončený nulou.
 *
 * Stav CG-ROM (`cgrom_*`, `rom_*`) se počítá z dat: `cgrom_modified` = data zdroje CG-ROM se
 * liší od `cgrom_orig`. Za běhu emulace smí být o okamžik pozadu proti jádru.
 */
typedef struct st_CG_SNAPSHOT {
    en_CG_MACHINE machine;                 /**< stroj */
    st_CG_SOURCE_INFO src[CG_SOURCE_COUNT]; /**< zdroje podle @ref en_CG_SOURCE */
    uint8_t dmd;                           /**< MZ-800: registr DMD (dolní 4 bity); jinde 0 */
    bool mz800_picture_mode;               /**< MZ-800 a bit 3 DMD = 0 (režim MZ-800): CG-RAM nese obraz, ne písmo */
    bool pcg700_connected;                 /**< MZ-700: karta PCG-700 je připojená */
    bool pcg700_display;                   /**< MZ-700: kreslí se z efektivního generátoru karty (pcg700_core_display_enabled()) */
    char raw_name[64];                     /**< jméno regionu surového zdroje (anglicky, klíč pro _()); "" = žádný */
    uint32_t raw_region_size;              /**< velikost regionu surového zdroje v bajtech (0 = region není) */
    uint32_t color_rgb[16];                /**< tabulka barev displeje 0x00RRGGBB */
    bool valid;                            /**< false = snímek se nepodařilo získat (tabulka barev chybí nebo žádný zdroj neplatí) */
    bool cgrom_orig_valid;                 /**< `cgrom_orig` platí */
    uint8_t cgrom_orig[CG_SRC_BYTES_MAX];  /**< původní CG-ROM nainstalované ROM (rom_cgrom_original_copy()), 4096 bajtů v pořadí emulátoru */
    bool cgrom_modified;                   /**< data zdroje CG-ROM se liší od `cgrom_orig` (CG-ROM stroje je upravená) */
    bool cgrom_drawn;                      /**< stroj kreslí text z CG-ROM: MZ-700 a MZ-1500 ano, MZ-800 ne (kreslí z CG-RAM) */
    bool rom_user_defined;                 /**< nainstalovaná ROM je uživatelská (soubory na disku) */
    char rom_name[64];                     /**< popis nainstalované ROM (anglicky, klíč pro _()); "" = neznámý */
    st_CG_SCREEN_SNAP scr;                 /**< text obrazovky (pohled Screen, použití znaků) */
    bool running;                          /**< emulace v okamžiku plnění neběžela v pauze (bajty mohou být z různých okamžiků snímku emulace) */
} st_CG_SNAPSHOT;

/**
 * @brief Region pro nabídku surového zdroje (jeden řádek seznamu z cg_window_raw_regions()).
 *
 * Invarianty: `size >= 8`; `name` je anglické jméno regionu ukončené nulou (klíč pro _()).
 */
typedef struct st_CG_RAW_REGION {
    int kind;      /**< en_REGION_KIND */
    int sub_id;    /**< sub_id regionu */
    uint32_t size; /**< velikost regionu v bajtech */
    char name[64]; /**< jméno regionu */
} st_CG_RAW_REGION;

/** @brief Zoom archu "Fit" (největší celý násobek, při kterém se arch vejde celý). */
#define CG_VIEW_ZOOM_FIT 0
/** @brief Největší pevný zoom archu (body obrazovky na bod znaku). */
#define CG_VIEW_ZOOM_MAX 8
/** @brief Zoom archu "Fit width" (vejde se na šířku, na výšku se roluje); výchozí. */
#define CG_VIEW_ZOOM_FIT_WIDTH 9

/** @brief Výchozí šířka archu (znaků na řádek jedné sady). */
#define CG_VIEW_DEFAULT_WIDTH 32

/** @brief Kolik snímků UI zůstane znak po poslední změně označený jako změněný. */
#define CG_VIEW_CHANGED_HOLD_FRAMES 30

/** @brief Pohled levé části okna: arch všech znaků zdroje (volba `view`). */
#define CG_VIEW_SHEET 0
/** @brief Pohled levé části okna: plátno výběru s velkými body (volba `view`). */
#define CG_VIEW_CANVAS 1
/** @brief Pohled levé části okna: mapa textu obrazovky 40 x 25 (volba `view`). */
#define CG_VIEW_SCREEN 2

/** @brief Největší volba zvětšení plátna (`cnv_zoom`: 0 Fit, 1 až 7 = 4, 8, 12, 16, 24, 32, 48 logických px na bod). */
#define CG_CNV_ZOOM_MAX 7

/** @brief Nástroj plátna (volba `cnv_tool`). Hodnoty se ukládají do INI - neměnit. */
typedef enum en_CG_CNV_TOOL {
    CG_TOOL_PENCIL = 0, /**< tužka: levé tlačítko kreslí bod, pravé pozadí (B) */
    CG_TOOL_ERASER,     /**< guma: oběma tlačítky pozadí (E) */
    CG_TOOL_LINE,       /**< čára tažením, kreslí se při puštění (L) */
    CG_TOOL_RECT,       /**< obdélník tažením, se Shift při puštění plný (U) */
    CG_TOOL_FILL,       /**< výplň oblasti ve 4-sousedství (G) */
    CG_TOOL_COUNT       /**< počet nástrojů (není nástroj) */
} en_CG_CNV_TOOL;

/**
 * @brief Volby okna, které se ukládají do INI (modul CG_EDITOR_UI).
 *
 * Typ `int` u všech polí kvůli prvkům konfigurace (`CFGENTYPE_BOOL` pracuje s `int`,
 * `CFGENTYPE_UNSIGNED` s `unsigned` stejné velikosti; hodnoty jsou nezáporné).
 *
 * Invarianty po opravě při kreslení (hodnoty mimo rozsah se nahradí výchozími): `source` je zdroj
 * s `present` (jinak CG-RAM na MZ-800, jinde CG-ROM); `sheet_width` @ref CG_SHEET_WIDTH_MIN až
 * @ref CG_SHEET_WIDTH_MAX; `sets_place` @ref en_CG_SETS_PLACE; `zoom` 0 až @ref CG_VIEW_ZOOM_MAX
 * nebo @ref CG_VIEW_ZOOM_FIT_WIDTH; BOOL pole 0 nebo 1; `ink` a `paper` 0 až 7 a různé;
 * `raw_kind` 0 až `REGION_KIND_COUNT - 1`; `raw_sub_id` a `raw_offset` nezáporné; `view`
 * @ref CG_VIEW_SHEET, @ref CG_VIEW_CANVAS nebo @ref CG_VIEW_SCREEN; `cnv_zoom` 0 až @ref CG_CNV_ZOOM_MAX;
 * `cnv_tool` hodnota @ref en_CG_CNV_TOOL; `scr_zoom` 0 až @ref CG_VIEW_ZOOM_MAX nebo
 * @ref CG_VIEW_ZOOM_FIT_WIDTH.
 */
typedef struct st_CG_VIEW_OPTS {
    int source;      /**< en_CG_SOURCE; výchozí CG-RAM na MZ-800, jinak CG-ROM */
    int sheet_width; /**< znaků na řádek jedné sady, 4 až 64; výchozí 32 */
    int sets_place;  /**< en_CG_SETS_PLACE; výchozí sady pod sebou */
    int zoom;        /**< 0 Fit, 1 až 8 pevné zvětšení, 9 Fit width (výchozí) */
    int grid;        /**< mřížka mezi znaky (od zvětšení 2x); výchozí 1 */
    int ink;         /**< barva bodu (barva stroje 0 až 7); výchozí 7 (bílá) */
    int paper;       /**< barva pozadí (barva stroje 0 až 7); výchozí 0 (černá) */
    int hl_differs;  /**< zvýraznění Differs from reference (tlumí znaky shodné s předlohou karty COMPARE); výchozí 0 */
    int hl_changed;  /**< zvýraznění Changed (značka změněných znaků); výchozí 1 */
    int ascii_jp;    /**< tabulka ASCII na kartě znaku: 0 EU, 1 JP; výchozí 0 */
    int raw_kind;    /**< en_REGION_KIND surového zdroje; výchozí REGION_KIND_LOGICAL (0) */
    int raw_sub_id;  /**< sub_id regionu surového zdroje; výchozí 0 */
    int raw_offset;  /**< posun surového zdroje v regionu v bajtech; výchozí 0 */
    int raw_bit7;    /**< surový zdroj: 1 = levý bod v bitu 7; výchozí 0 */
    int view;        /**< pohled levé části: 0 arch (Sheet, výchozí), 1 plátno (Canvas), 2 mapa obrazovky (Screen) */
    int cnv_zoom;    /**< zvětšení plátna: 0 Fit (výchozí), 1 až 7 pevné (4 až 48 logických px na bod) */
    int cnv_grid;    /**< mřížka bodů plátna (od 6 px na bod); výchozí 1 */
    int cnv_tool;    /**< nástroj plátna (en_CG_CNV_TOOL); výchozí tužka */
    int file_bit7;   /**< soubory sady znaků (Load, Save, textový export): 1 = levý bod v bitu 7; výchozí 0 */
    int scr_zoom;    /**< zvětšení mapy obrazovky: 0 Fit (výchozí), 1 až 8 pevné, 9 Fit width */
    int scr_grid;    /**< mřížka mezi buňkami mapy (od zvětšení 2x); výchozí 1 */
    int scr_hl_sel;  /**< obrys buněk se znaky výběru archu (Highlight: Selected characters); výchozí 1 */
    int hl_used;     /**< zvýraznění Used on screen (tlumí znaky, které na obrazovce nejsou); výchozí 0 */
} st_CG_VIEW_OPTS;

/**
 * @brief Nakreslí okno Character Generator (rám `###cg_editor`) ze snímku stavu.
 *
 * Mimo zmrazení spočítá příznaky znaků zobrazeného zdroje (Blank, Differs from reference proti
 * předloze karty COMPARE, Changed proti kopii z minulého kreslení) a obnoví dohasínání značky
 * změny. Při zmrazení drží poslední stav; jen při změně zobrazeného zdroje (klíče dat) nebo
 * předlohy spočítá příznaky ze
 * zmrazeného snímku (Blank a Differs, předchozí kopie se zahodí, Changed nic neoznačí). Když se
 * okno aspoň jeden snímek UI nekreslilo, nejdřív uvolní texturu, zahodí předchozí kopii a značky
 * a zruší zmrazení (cg_view_ui_release()).
 *
 * @param snap   Snímek stavu; nesmí být NULL.
 * @param p_open Příznak otevření; nesmí být NULL. Křížek nebo Esc ho nastaví na false.
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Okno je uzavřené (ui_window_end() proběhlo vždy).
 */
void cg_view_ui_render(const st_CG_SNAPSHOT *snap, bool *p_open);

/**
 * @brief Je pohled zmrazený (lepidlo pak snímek neplní)?
 *
 * Když se okno od minulého snímku UI nekreslilo (zavřel ho kdokoli), zavolá nejdřív
 * cg_view_ui_release() (zavření zmrazení zruší), aby lepidlo po znovuotevření naplnilo snímek
 * hned v prvním snímku.
 *
 * @return true = zmrazeno.
 * @pre UI vlákno s platným kontextem ImGui.
 */
bool cg_view_ui_frozen(void);

/**
 * @brief Volby okna (pro registraci v INI a pro lepidlo, které podle nich čte surový zdroj).
 * @return Ukazatel na statickou strukturu těla; platí po celou dobu běhu programu.
 */
st_CG_VIEW_OPTS *cg_view_ui_opts(void);

/**
 * @brief Uvolní texturu archu, zahodí předchozí kopii dat a značky změn a zruší zmrazení.
 *
 * Volá ji lepidlo při zavření okna a tělo samo, když zjistí, že se okno aspoň jeden snímek UI
 * nekreslilo. Po dalším otevření se změny z doby zavření neoznačí jako Changed, textura se
 * zkusí vytvořit znovu a pohled je živý (zavření okna zmrazení ruší).
 *
 * @pre UI vlákno s platným kontextem GL (v testech se textura neruší, jen stav).
 */
void cg_view_ui_release(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Stav těla pro testy okna bez okna systému.
 *
 * Kopie hodnot z posledního volání cg_view_ui_render().
 */
typedef struct st_CG_VIEW_UI_TEST {
    int notice;           /**< zobrazený pruh upozornění: 0 žádný, 1 data nejsou, 2 zdroj není k dispozici, 3 CG-RAM nese obraz, 4 PCG-700 nekreslí,
                               5 MZ-800 z CG-ROM nekreslí, 6 kódy 80h až 0FFh kreslí karta PCG-700 */
    bool cgrom_modified;  /**< stavový řádek ukazuje "CG-ROM modified" (snímek má `cgrom_modified`) */
    int source;           /**< zobrazený zdroj (po opravě volby) */
    bool frozen;          /**< zmrazení */
    unsigned n_blank;     /**< počet prázdných znaků */
    unsigned n_differs;   /**< počet znaků odlišných od CG-ROM */
    unsigned n_changed;   /**< počet znaků se značkou změny */
    unsigned chars;       /**< počet znaků zobrazeného zdroje (0 = zdroj neplatí) */
    char status_msg[320]; /**< zpráva, kterou stavový řádek právě ukazuje (prázdná = žádná) */
    unsigned sel_col0, sel_row0, sel_col1, sel_row1; /**< výběr: obdélník pozic (včetně), normalizovaný */
    int sel_first;        /**< první znak výběru (index ve zdroji), -1 = jen prázdná místa */
    int sel_count;        /**< počet znaků ve výběru (bez prázdných míst) */
    int zoom_px;          /**< skutečné zvětšení archu (po vyhodnocení Fit a Fit width); 0 = arch se nekreslil */
    unsigned sheet_cols;  /**< sloupce archu */
    unsigned sheet_rows;  /**< řádky archu */
    bool dim_active;      /**< tlumení znaků shodných s CG-ROM se v posledním snímku kreslilo */
    int hover;            /**< znak pod myší (index ve zdroji), -1 = žádný */
    char tip_code[64];    /**< první řádek bubliny znaku z posledního snímku, kdy byla vidět ("Set 1   0x41 (65)") */
    char status_mid[64];  /**< střed stavového řádku ("1:41  x 1  y 2"; prázdný = nic) */
    int char_code;        /**< karta CHARACTER: kód znaku v sadě (u jedné sady pořadí), -1 = žádný znak */
    int char_set;         /**< karta CHARACTER: sada 1 nebo 2 (0 = zdroj má jednu sadu nebo žádný znak) */
    int char_offset;      /**< karta CHARACTER: offset prvního bajtu znaku (v regionu zdroje), -1 = žádný znak */
    uint32_t char_bus;    /**< karta CHARACTER: adresa na sběrnici, 0xFFFFFFFF = není */
    int char_ascii;       /**< karta CHARACTER: kód ASCII, -1 = převod neexistuje nebo se neukazuje */
    bool cmp_shown;       /**< karta COMPARE se kreslila se dvěma náhledy */
    int cmp_dots;         /**< karta COMPARE: počet lišících se bodů, -1 = nekreslila se */
    int cmp_ref;          /**< karta COMPARE: platná předloha (0 CG-ROM, 1 Installed ROM, 2 a dál vestavěné varianty) */
    int cmp_ref_count;    /**< karta COMPARE: počet položek nabídky Compare with (0 = karta bez nabídky) */
    float row2_max_x;     /**< pravý okraj nejpravějšího prvku řady 2 lišty (px) */
    float row2_end_x;     /**< pravý okraj obsahu okna v řadě 2 lišty (px) */
    uint32_t raw_offset;  /**< surový zdroj: použitý posun v regionu */
    unsigned raw_bytes;   /**< surový zdroj: počet přečtených bajtů (0 = zdroj neplatí) */
    int dot00;            /**< bod (0, 0) prvního znaku zobrazeného zdroje: 1 svítí, 0 nesvítí, -1 zdroj neplatí */
    bool export_open;     /**< dialog Export je otevřený */
    unsigned undo_count;  /**< kroků k vrácení v zásobníku editoru */
    unsigned redo_count;  /**< kroků k zopakování v zásobníku editoru */
    int edit_blocked;     /**< editace zakázaná: 0 ne, 1 data nejsou, 2 zdroj jen ke čtení, 3 Freeze */
    bool restore_confirm_open; /**< potvrzení Restore from CG-ROM (rozsah sada nebo vše) je otevřené */
    int rom_confirm_open; /**< otevřené potvrzení nabídky CG-ROM: 0 žádné, 1 Revert everything, 2 Copy to CG-RAM > Everything, 3 Use as user-defined ROM */
    bool rom_copy_item;   /**< nabídka CG-ROM při posledním otevření kreslila položku Copy to CG-RAM (stroj s CG-RAM) */
    int rom_use_blocked;  /**< Use as user-defined ROM při posledním otevření nabídky: 0 povolené, 1 zdroj CG-ROM nemá data nebo sestava bez uživatelské ROM, 2 Freeze, 3 nainstalovaná ROM je z CMT hacku */
    int rom_use_cmthack;  /**< potvrzení Use as user-defined ROM při posledním kreslení: 0 bez věty o CMT hacku, 1 Custom -> Default, 2 Custom -> Disabled */
    int status_tone;      /**< tón poslední zprávy stavového řádku (en_UI_STATUS), i když už zhasla */
    char status_text[320]; /**< text poslední zprávy stavového řádku, i když už zhasla ("" = žádná) */
    int view;             /**< pohled levé části (CG_VIEW_SHEET, CG_VIEW_CANVAS, CG_VIEW_SCREEN) */
    int cnv_w;            /**< šířka plátna ve znacích; 0 = plátno se nekreslilo (výběr větší než 8 x 8 nebo bez znaků) */
    int cnv_h;            /**< výška plátna ve znacích; 0 = plátno se nekreslilo */
    int cnv_px;           /**< px obrazovky na bod plátna */
    int cnv_tool;         /**< nástroj plátna (en_CG_CNV_TOOL) */
    int cnv_hover_x;      /**< sloupec bodu plátna pod myší, -1 = mimo */
    int cnv_hover_y;      /**< řádek bodu plátna pod myší, -1 = mimo */
    bool cnv_busy;        /**< probíhá tah nebo tažení tvaru */
    float row1_max_x;     /**< pravý okraj nejpravějšího prvku řady 1 lišty (px) */
    float row1_end_x;     /**< pravý okraj obsahu okna v řadě 1 lišty (px) */
    bool chars_save_open; /**< modál Save Characters je otevřený */
    bool chars_load_open; /**< modál Load Characters je otevřený */
    bool chars_error_open; /**< modál chyby načtení nebo uložení sady znaků je otevřený */
    char chars_error[640]; /**< text modálu chyby načtení nebo uložení */
    int load_err;         /**< en_CG_FILE_ERR voleb v otevřeném modálu Load Characters (-1 = obrázek nejde přečíst) */
    unsigned load_n;      /**< počet znaků, které se načtou (0 = volby nevyhovují) */
    bool load_mzf_ok;     /**< soubor v modálu má platnou hlavičku MZF */
    bool load_mzf;        /**< modál čte tělo MZF (Read as: MZF body) */
    unsigned load_rest;   /**< bajtů za posledním celým znakem, které se nepoužijí (upozornění) */
    unsigned load_preview_chars; /**< počet znaků náhledu */
    int load_preview_dot00; /**< bod (0, 0) prvního znaku náhledu: 1 svítí, 0 ne, -1 náhled není */
    unsigned export_text_calls; /**< kolikrát se složil textový export (cv_export_text()) od cg_view_ui_test_reset() */
    char load_msg[400];   /**< řádek pod náhledem modálu Load Characters: chyba voleb nebo důvod, proč zdroj nejde načíst ("" = volby platí) */
    bool scr_shown;       /**< pohled Screen: mapa se v posledním snímku kreslila */
    int scr_text;         /**< pohled Screen: místo mapy text: 0 žádný (mapa), 1 obrazovka v režimu MZ-800, 2 text obrazovky není k dispozici */
    int scr_notice;       /**< pohled Screen: pruh upozornění: 0 žádný, 1 DMD 0Ch až 0Fh, 2 rozložení se mění během snímku, 3 obraz kreslí zařízení, 4 vrstva PCG */
    int scr_cur_col;      /**< pohled Screen: sloupec kurzoru buňky */
    int scr_cur_row;      /**< pohled Screen: řádek kurzoru buňky */
    int scr_hover_cell;   /**< pohled Screen: buňka pod myší (řádek * 40 + sloupec), -1 = žádná */
    int scr_zoom_px;      /**< pohled Screen: skutečné zvětšení mapy; 0 = mapa se nekreslila */
    int scr_occurrences;  /**< pohled Screen: počet buněk s obrysem výskytu znaku výběru archu */
    int cell_offset;      /**< karta CELL: offset buňky ve VRAM, -1 = karta bez platné mapy */
    uint32_t cell_bus;    /**< karta CELL: adresa znaku buňky na sběrnici, 0xFFFFFFFF = není */
    int cell_code;        /**< karta CELL: kód znaku, -1 = není */
    int cell_set;         /**< karta CELL: sada 0 nebo 1 (bit 7 atributu), -1 = není */
    int cell_attr;        /**< karta CELL: atribut, -1 = není */
    int cell_fg;          /**< karta CELL: barva popředí 0 až 7, -1 = není */
    int cell_bg;          /**< karta CELL: barva pozadí 0 až 7, -1 = není */
    int cell_fg_shown;    /**< karta CELL: barva popředí na obrazovce (po paletě MZ-1500) 0 až 7, -1 = není */
    int cell_bg_shown;    /**< karta CELL: barva pozadí na obrazovce (po paletě MZ-1500) 0 až 7, -1 = není */
    int cell_gen_source;  /**< karta CELL: zdroj, ze kterého stroj kreslí (en_CG_SOURCE), -1 = není */
    unsigned n_used;      /**< počet znaků zobrazeného zdroje, které jsou na obrazovce (příznak CG_F_USED) */
    int char_use;         /**< karta CHARACTER: počet buněk obrazovky s prvním znakem výběru, -1 = použití není k dispozici */
    unsigned n_dimmed;    /**< počet znaků archu, které se v posledním kreslení archu tlumily */
} st_CG_VIEW_UI_TEST;

/** @brief [test] Stav těla z posledního kreslení. */
const st_CG_VIEW_UI_TEST *cg_view_ui_test_state(void);

/**
 * @brief [test] Barvy stroje mapy pohledu Screen z posledního skládání textury (cg_screen_render()).
 * @return Pole @ref CG_SCREEN_H x @ref CG_SCREEN_W bajtů (řádek po řádku); platí do dalšího kreslení.
 */
const uint8_t *cg_view_ui_test_screen_colors(void);

/** @brief [test] Vrátí tělo do výchozího stavu (volby, výběr, zmrazení, předchozí kopie, značky, dialogy, zásobník undo a stav editoru). */
void cg_view_ui_test_reset(void);

/**
 * @brief [test] Export do PNG v paměti bez dialogu (stejná cesta jako Save... v dialogu Export PNG).
 *
 * Zdroj, rozvržení, pořadí bitů, Ink a Paper z voleb okna, výběr z posledního kreslení.
 *
 * @param snap      Snímek; nesmí být NULL.
 * @param selection true = jen obdélník výběru, false = celý arch.
 * @param scale     Zvětšení 1 až 8.
 * @param grid      Mřížka mezi znaky.
 * @param[out] len  Délka PNG; nesmí být NULL.
 * @return PNG (uvolnit g_free()), NULL při chybě.
 */
uint8_t *cg_view_ui_test_export_png(const st_CG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, size_t *len);

/** @brief Volby načtení pro háček cg_view_ui_test_chars_load() (odpovídají prvkům modálu Load Characters). */
typedef struct st_CG_TEST_LOAD {
    bool mzf;        /**< Read as: MZF body */
    bool by_address; /**< MZF: `pos` je adresa, ne offset v těle */
    uint32_t pos;    /**< offset v souboru nebo v těle MZF, nebo adresa */
    unsigned count;  /**< In file order: počet znaků */
    unsigned to;     /**< In file order (a PNG): první cílový znak */
    int map;         /**< en_CG_FILE_MAP */
    bool bit7;       /**< pořadí bitů souboru: levý bod v bitu 7 */
} st_CG_TEST_LOAD;

/**
 * @brief Načte sadu znaků z dat cestou tlačítka Load (bez dialogů) nad snímkem posledního kreslení.
 *
 * PNG se pozná podle signatury (pak platí jen `o->to`). Chyba voleb nebo obsahu otevře modál
 * Load Failed jako v okně.
 *
 * @param data Obsah souboru (test ho vlastní).
 * @param len  Délka.
 * @param o    Volby.
 * @return en_CG_FILE_ERR; -1 = okno se nekreslilo, zdroj nemá znaky nebo obrázek nejde dekódovat;
 *         -2 = zápis do stroje selhal (stroj ani zásobník undo se nezměnily); -3 = editace je
 *         zakázaná (důvod ve stavovém řádku, nic se nenačetlo).
 */
int cg_view_ui_test_chars_load(const uint8_t *data, size_t len, const st_CG_TEST_LOAD *o);

/**
 * @brief Složí obsah souboru Save characters nad snímkem posledního kreslení (bez dialogů).
 * @param format 0 Binary, 1 PNG sheet.
 * @param from   První znak (Binary).
 * @param count  Počet znaků (Binary).
 * @param bit7   Pořadí bitů souboru (Binary).
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj bez znaků nebo rozsah mimo sadu.
 */
uint8_t *cg_view_ui_test_chars_save(int format, unsigned from, unsigned count, bool bit7, size_t *len);

/**
 * @brief Otevře modál Load Characters nad daty, jako by je okno přečetlo ze souboru jménem name.
 * @param data Obsah (zkopíruje se).
 * @param len  Délka.
 * @param name Jméno souboru (přípona rozhoduje o výchozím Read as).
 */
void cg_view_ui_test_load_open(const uint8_t *data, size_t len, const char *name);

/**
 * @brief Přečte soubor z disku jako po potvrzení souborového dialogu Load (mez 4 MB, prázdný soubor, chyba čtení) a otevře modál Load Characters.
 *
 * Chyba otevře modál Load Failed (text v `chars_error`).
 *
 * @param path Cesta (UTF-8).
 */
void cg_view_ui_test_open_path(const char *path);

/**
 * @brief Složí textový export jako dialog Export nad snímkem posledního kreslení (bez dialogů).
 * @param fmt   en_CG_TEXT_FORMAT (0 ASM, 1 hex).
 * @param what  0 výběr, 1 sada prvního znaku výběru, 2 celý zdroj.
 * @param bit7  Pořadí bitů výstupu: levý bod v bitu 7.
 * @param label Návěští ASM; NULL = "cg_chars".
 * @return Text (uvolnit g_free()); NULL = okno se nekreslilo, zdroj bez znaků nebo žádný znak k exportu.
 */
char *cg_view_ui_test_export_text(int fmt, int what, bool bit7, const char *label);

/**
 * @brief Složí obsah souboru Save as ROM nad snímkem posledního kreslení (bez dialogu).
 * @param[out] len Délka (4096).
 * @return Celá CG-ROM stroje, levý bod v bitu 0 (uvolnit g_free()); NULL = zdroj CG-ROM nemá data nebo okno se nekreslilo.
 */
uint8_t *cg_view_ui_test_rom_save(size_t *len);

/**
 * @brief Nastaví předlohu karty COMPARE jako výběr v nabídce Compare with.
 * @param ref 0 CG-ROM, 1 Installed ROM, 2 a dál vestavěné varianty (cg_window_rom_variants()); neplatnou
 *            hodnotu tělo při dalším kreslení vrátí na 0.
 */
void cg_view_ui_test_set_cmp_ref(int ref);

/**
 * @brief Složí obraz 16 KB jako Use as user-defined ROM nad snímkem posledního kreslení (bez dialogů).
 * @param[out] len Délka (4000h).
 * @return Dolní ROM, CG-ROM ze zdroje CG-ROM snímku, horní ROM (uvolnit g_free()); NULL = chyba.
 */
uint8_t *cg_view_ui_test_rom_image(size_t *len);

/**
 * @brief Use as user-defined ROM bez potvrzení a dialogu: zapíše obraz 16 KB do @p path a zařadí zásahy výběru uživatelské ROM.
 * @param path Cesta k souboru (UTF-8).
 * @return true = soubor zapsán (zpráva ve stavovém řádku řekne, zda šly zásahy zařadit); false = soubor nevznikl
 *         (modál Save Failed, nebo akce zakázaná ve Freeze či s ROM z CMT hacku: důvod ve stavovém řádku).
 */
bool cg_view_ui_test_use_as_user_rom(const char *path);
#endif

#ifdef __cplusplus
}
#endif

#endif /* CG_VIEW_UI_H */
