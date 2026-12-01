/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file pcg_view_ui.h
 * @brief Tělo okna PCG Editor nezávislé na stroji: kreslí prohlížeč znaků PCG MZ-1500 ze snímku stavu.
 *
 * Okno má dvě vrstvy:
 *  - lepidlo MZ-1500 (`pcg_window.cpp`): naplní @ref st_PCG_SNAPSHOT ze stavu stroje
 *    (regiony dbgapi, kopie stavu GDG, tabulka barev displeje), registruje okno a volby v INI;
 *  - tělo (tento modul): ze snímku kreslí okno, arch, lištu, pravý sloupec a stavový řádek
 *    a edituje znaky. Stav stroje samo nečte; do stroje zapisuje jen přes lepidlo
 *    (pcg_window_write_chars(), pcg_window_write_palette(): fronta příkazů debuggeru).
 *
 * Tělo se překládá jen do `mz1500emu` a do testů (`MZTEST_HEADLESS`); testy jsou
 * přeložené s `MZARCH=800`, proto tělo nesmí záviset na hlavičkách jádra MZ-1500.
 * Dekódování bodů, barev a rozvržení dělá čistý modul `mz1500_pcg_view.c`.
 *
 * @par Vlákna
 * Jen UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */

#ifndef PCG_VIEW_UI_H
#define PCG_VIEW_UI_H

#include <stdbool.h>
#include <stdint.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_view.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Snímek stavu stroje pro jeden snímek UI (plní lepidlo, čte tělo).
 *
 * Vlastník: lepidlo (statická proměnná); tělo dostává ukazatel jen po dobu volání
 * pcg_view_ui_render().
 *
 * Invarianty: při `valid == false` ostatní pole nemají význam (tělo ukáže prázdný stav);
 * `valid == true` znamená, že se přečetla všechna pole (roviny, všechny čtyři části VRAM
 * i CG-ROM); položky `palette` jsou 0 až 7 (vyšší bity tělo stejně odřízne).
 */
typedef struct st_PCG_SNAPSHOT {
    uint8_t  plane[3][MZ1500_PCG_PLANE_SIZE]; /**< roviny 1 až 3 (modrá, červená, zelená), kód * 8 + řádek, bit 7 = levý bod */
    uint8_t  vram_text[1024];                 /**< kód znaku CG-ROM buňky (0D000h; region "VRAM char", offset 0) */
    uint8_t  vram_attr[1024];                 /**< atribut buňky: bit 7 sada CG-ROM, bity 6-4 popředí, 2-0 pozadí (0D800h; region "VRAM attr", offset 0) */
    uint8_t  vram_code[1024];                 /**< kód PCG, bity 7 až 0 (region "VRAM char", offset 400h) */
    uint8_t  vram_hi[1024];                   /**< bity 7, 6 = bity 9, 8 kódu; bit 3 = PCG povoleno (region "VRAM attr", offset 400h) */
    uint8_t  cgrom[MZ1500_CGROM_SIZE];        /**< CG-ROM: sada 1 od 000h, sada 2 od 800h, znak * 8 + řádek, levý bod = bit 0 (region "CG-ROM", offset 0) */
    uint8_t  palette[8];                      /**< položka 0 až 7 -> barva 0 až 7 (port 0F1h) */
    uint8_t  dmd;                             /**< port 0F0h: bit 0 režim PCG, bit 1 priorita */
    uint32_t color_rgb[16];                   /**< tabulka barev displeje 0x00RRGGBB podle zvoleného schématu */
    bool     valid;                           /**< false = snímek se nepodařilo získat */
} st_PCG_SNAPSHOT;

/** @brief Zoom archu "Fit" (největší celý násobek, při kterém se arch vejde). */
#define PCG_VIEW_ZOOM_FIT 0
/** @brief Největší pevný zoom archu (body obrazovky na bod znaku); mez nabídky Zoom a Ctrl + kolečka. */
#define PCG_VIEW_ZOOM_MAX 8
/**
 * @brief Zoom archu "Fit width": největší celý násobek, při kterém se arch vejde na šířku (na výšku se roluje).
 *
 * Hodnota prvku INI `zoom` leží za pevnými zvětšeními, aby hodnoty 0 (Fit) a 1 až 8 měly dál
 * stejný význam. Výchozí volba okna.
 */
#define PCG_VIEW_ZOOM_FIT_WIDTH 9

/**
 * @brief Volby okna, které se ukládají do INI (modul PCG_EDITOR_UI).
 *
 * Typ `int` u všech polí kvůli prvkům konfigurace (`CFGENTYPE_BOOL` pracuje s `int`,
 * `CFGENTYPE_UNSIGNED` s `unsigned` stejné velikosti; hodnoty jsou nezáporné). Tělo
 * hodnoty mimo rozsah při kreslení opraví na výchozí.
 *
 * Invarianty po opravě: `layout_width` 2 až 128; `layout_group` je @ref PCG_VIEW_GROUP_NONE,
 * @ref PCG_VIEW_GROUP_2X2_ROWS nebo @ref PCG_VIEW_GROUP_2X2_COLS;
 * `zoom` 0 (@ref PCG_VIEW_ZOOM_FIT) až @ref PCG_VIEW_ZOOM_MAX nebo @ref PCG_VIEW_ZOOM_FIT_WIDTH
 * (výchozí); `view` en_PCG_VIEW_PLANES;
 * `palette_mode` en_PCG_VIEW_PALETTE; `hl_used`, `hl_changed` 0 nebo 1; `tab` 0 až 2;
 * `scr_zoom` a `spr_zoom` jako `zoom` (výchozí Fit); `scr_layers` en_PCG_SCREEN_LAYERS; `scr_grid`,
 * `scr_hl_pcg` 0 nebo 1; `chars_view` @ref PCG_VIEW_CHARS_SHEET nebo @ref PCG_VIEW_CHARS_CANVAS;
 * `cnv_zoom` 0 až @ref PCG_CNV_ZOOM_MAX; `cnv_grid` 0 nebo 1; `cnv_tool` en_PCG_CNV_TOOL;
 * `cnv_color_a`, `cnv_color_b` 0 až 7; `inv_mask` 1 až 7. Sprity se do INI neukládají (žijí jen v projektu).
 *
 * Úseky rozvržení drží tělo zvlášť (do INI jako text: pcg_view_ui_layout_save_text(),
 * pcg_view_ui_layout_load_text()).
 * `layout_group` je předvolba prvního úseku (u vlastního pravidla NONE), kterou tělo každý
 * snímek přepíše; slouží jen INI ze starší verze okna bez úseků (použije ji
 * pcg_view_ui_layout_load_text(), když úseky v INI nejsou). Když ji někdo za běhu změní zvenku (test), tělo při příštím kreslení
 * nahradí rozvržení jedním úsekem s touto předvolbou.
 */
typedef struct st_PCG_VIEW_OPTS {
    int layout_width; /**< šířka archu ve znacích (16, 32, 40 nebo vlastní 2 až 128) */
    int layout_group; /**< en_PCG_VIEW_GROUP: předvolba prvního úseku (pro INI) */
    int zoom;         /**< 0 = Fit, 1 až 8 = pevný násobek, 9 = Fit width */
    int view;         /**< en_PCG_VIEW_PLANES */
    int palette_mode; /**< en_PCG_VIEW_PALETTE */
    int hl_used;      /**< zvýraznění Used (tlumí nepoužité znaky) */
    int hl_changed;   /**< zvýraznění Changed (značka změněných znaků) */
    int tab;          /**< aktivní záložka: 0 Characters, 1 Screen, 2 Sprites */
    int scr_zoom;     /**< záložka Screen: zvětšení mapy (hodnoty jako `zoom`: 0 Fit, 1 až 8, 9 Fit width) */
    int scr_layers;   /**< záložka Screen: vrstvy mapy (en_PCG_SCREEN_LAYERS) */
    int scr_grid;     /**< záložka Screen: mřížka mezi buňkami (od zvětšení 2x) */
    int scr_hl_pcg;   /**< záložka Screen: tlumit buňky bez povoleného PCG (PCG cells) */
    int spr_zoom;     /**< záložka Sprites: zvětšení náhledu spritu (hodnoty jako `zoom`: 0 Fit, 1 až 8, 9 Fit width) */
    int chars_view;   /**< záložka Characters: pohled 0 Sheet (arch), 1 Canvas (plátno výběru) */
    int cnv_zoom;     /**< plátno: 0 Fit, 1 až 7 = 4, 8, 12, 16, 24, 32, 48 logických px na bod */
    int cnv_grid;     /**< plátno: mřížka bodů (od 6 px na bod) */
    int cnv_tool;     /**< plátno: nástroj (en_PCG_CNV_TOOL) */
    int cnv_color_a;  /**< plátno: barva A (index 0 až 7, levé tlačítko) */
    int cnv_color_b;  /**< plátno: barva B (index 0 až 7, pravé tlačítko) */
    int inv_mask;     /**< inverze: roviny (bit 0 modrá, 1 červená, 2 zelená), 1 až 7 */
} st_PCG_VIEW_OPTS;

/** @brief Pohled záložky Characters: arch všech znaků (hodnota `st_PCG_VIEW_OPTS::chars_view`). */
#define PCG_VIEW_CHARS_SHEET 0
/** @brief Pohled záložky Characters: plátno výběru (editace bodů). */
#define PCG_VIEW_CHARS_CANVAS 1

/** @brief Největší hodnota volby zvětšení plátna `cnv_zoom` (48 px na bod). */
#define PCG_CNV_ZOOM_MAX 7

/** @brief Nástroj plátna (hodnota `st_PCG_VIEW_OPTS::cnv_tool`, ukládá se do INI). */
typedef enum en_PCG_CNV_TOOL {
    PCG_CNV_TOOL_PENCIL = 0, /**< tužka: body barvou tlačítka, tažením souvislá čára */
    PCG_CNV_TOOL_ERASER,     /**< guma: body indexem 0 */
    PCG_CNV_TOOL_FILL,       /**< výplň souvislé oblasti stejného indexu */
    PCG_CNV_TOOL_RECT,       /**< obdélník tažením (Shift při puštění = plný) */
    PCG_CNV_TOOL_LINE,       /**< čára tažením */
    PCG_CNV_TOOL_PICK        /**< kapátko: index bodu do barvy A (levé) nebo B (pravé) */
} en_PCG_CNV_TOOL;

/** @brief Záložka Characters (hodnota `st_PCG_VIEW_OPTS::tab`). */
#define PCG_VIEW_TAB_CHARACTERS 0
/** @brief Záložka Screen (mapa obrazovky). */
#define PCG_VIEW_TAB_SCREEN 1
/** @brief Záložka Sprites. */
#define PCG_VIEW_TAB_SPRITES 2

/** @brief Režim okna Live: tělo kreslí ze snímku stroje od lepidla (výchozí). */
#define PCG_VIEW_MODE_LIVE 0
/** @brief Režim okna Project: tělo kreslí z dat načteného projektu (roviny, paleta, port 0F0h, VRAM). */
#define PCG_VIEW_MODE_PROJECT 1

/** @brief Výchozí šířka archu ve znacích. */
#define PCG_VIEW_DEFAULT_WIDTH 32

/** @brief Kolik snímků UI zůstane znak po poslední změně označený jako změněný. */
#define PCG_VIEW_CHANGED_HOLD_FRAMES 30

/**
 * @brief Nakreslí okno PCG Editor (rám `###pcg_editor`) ze snímku stavu.
 *
 * Mimo zmrazení spočítá ze snímku příznaky znaků (definovaný, použitý, změněný proti
 * snímku z minulého volání) a obnoví dohasínání značky změny. Při zmrazení drží
 * poslední spočítaný stav. V režimu Project (po Open project...) kreslí z dat projektu
 * a ze snímku stroje bere jen tabulku barev a CG-ROM.
 *
 * @param live   Snímek stroje; nesmí být NULL (při `valid == false` okno v režimu Live ukáže prázdný stav).
 * @param p_open Příznak otevření; nesmí být NULL. Křížek nebo Esc ho nastaví na false.
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Okno je uzavřené (ui_window_end() proběhlo vždy).
 */
void pcg_view_ui_render(const st_PCG_SNAPSHOT *live, bool *p_open);

/**
 * @brief Je pohled zmrazený (lepidlo pak snímek neobnovuje)?
 * @return true = zmrazeno.
 */
bool pcg_view_ui_frozen(void);

/**
 * @brief Volby okna k registraci v INI.
 * @return Ukazatel na statickou strukturu těla; platí po celou dobu běhu programu.
 */
st_PCG_VIEW_OPTS *pcg_view_ui_opts(void);

/**
 * @brief Načte úseky rozvržení z textového zápisu (prvek INI `layout_sections`).
 *
 * Formát mz1500_pcg_view_layout_to_text() (např. `000:1x1;100:2x2c;200:c2,2,16,1`). Rozvržení
 * okna se určí hned, ne až při kreslení (uložení bez otevřeného okna tak uloží totéž):
 * platný zápis nahradí úseky okna a má přednost před `layout_group`; chybný nebo neplatný zápis
 * (i prázdný, když prvek v INI chybí) dá jeden úsek s předvolbou `layout_group` (INI ze starší verze okna).
 * Pak se `layout_group` přepíše předvolbou prvního úseku. Šířka archu se bere z `layout_width`;
 * blok širší než arch ukáže okno jako chybu rozvržení.
 *
 * @param text Zápis; NULL nebo prázdný = chyba.
 * @return true = úseky načteny z textu; false = použita předvolba `layout_group`.
 * @pre UI vlákno (volá ho háček načtení voleb modulu PCG_EDITOR_UI); `layout_width`
 *      a `layout_group` už načtené (v modulu jsou registrované před `layout_sections`
 *      a knihovna cfg je předává v pořadí registrace, cfgmodule_propagate_owner()).
 */
bool pcg_view_ui_layout_load_text(const char *text);

/**
 * @brief Rozvržení k uložení do INI: šířka i úseky vždy ze stejného rozvržení.
 *
 * V režimu Project vrací rozvržení Live zapamatované při otevření projektu (rozvržení
 * projektu se do INI neukládá; Back to Live ho vrátí na arch). Jinak upravované rozvržení (úseky okna se šířkou z `layout_width`), když je platné a jde sestavit,
 * nebo když okno ještě nic nesestavilo (např. se v běhu neotevřelo). Jinak (blok širší než
 * arch, arch přes 512 řádků) poslední platné sestavené rozvržení včetně jeho šířky, tedy to,
 * které arch ukazuje; uloží se pak i jeho šířka místo `layout_width` z lišty. Prvky INI
 * `layout_width`, `layout_group` a `layout_sections` se ukládají všechny odsud.
 *
 * @param[out] out Rozvržení; nesmí být NULL.
 * @pre UI vlákno.
 * @note Zkušební sestavení používá volnou položku dvojice sestavení okna; aktuální sestavení
 *       se nemění.
 */
void pcg_view_ui_layout_for_save(st_PCG_VIEW_LAYOUT *out);

/**
 * @brief Zapíše úseky rozvržení do textu pro INI (prvek `layout_sections`).
 *
 * Zapisuje úseky rozvržení z pcg_view_ui_layout_for_save(). `layout_group` a `layout_width`
 * se ukládají zvlášť z téhož rozvržení.
 *
 * @param[out] buf Výstup ukončený nulou; nesmí být NULL.
 * @param size Velikost výstupu; @ref PCG_VIEW_LAYOUT_TEXT_MAX stačí pro úseky v mezích (okno
 *             jiné úseky nevytvoří a načtení je nepřijme). Při malém bufferu
 *             se zapíše výchozí jeden úsek `000:1x1` (vejde-li se), jinak prázdný řetězec.
 * @pre UI vlákno (volá ho háček uložení voleb modulu PCG_EDITOR_UI).
 */
void pcg_view_ui_layout_save_text(char *buf, size_t size);

/**
 * @brief Vybere znak a zajistí jeho viditelnost v archu při příštím kreslení.
 * @param code Kód znaku; hodnota nad 1023 se ořízne na 1023.
 * @post Výběr je jediný znak @p code; arch se při příštím kreslení k němu odroluje a okno
 *       se přenese do popředí s fokusem (ImGui::SetNextWindowFocus() před Begin). Aktivní
 *       záložka se nemění, jen ze záložky Sprites se přepne na Characters (vybraný znak je
 *       společný záložkám Characters a Screen).
 */
void pcg_view_ui_focus_char(unsigned code);

/**
 * @brief Uvolní prostředky okna (texturu archu) a zahodí historii snímků; volá se při zavření okna.
 *
 * Zahodí předchozí kopii rovin a značky změn (po dalším otevření se změny z doby zavření
 * neoznačí) a vynuluje příznak selhání textury (po otevření se textura zkusí znovu).
 * Tělo ji volá i samo, když zjistí, že se aspoň jeden snímek UI nekreslilo (okno zavřené
 * zvenku, např. nabídkou nebo zkratkou).
 *
 * @pre UI vlákno s platným kontextem GL (v testech se textura neruší, jen stav).
 */
void pcg_view_ui_release(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Stav těla pro testy okna bez okna systému.
 *
 * Kopie hodnot z posledního volání pcg_view_ui_render().
 */
typedef struct st_PCG_VIEW_UI_TEST {
    char status_left[128];  /**< levý text stavového řádku */
    char status_right[32];  /**< pravý text stavového řádku ("Live" / "Frozen" / "Project") */
    char status_msg[160];   /**< zpráva, kterou stavový řádek právě ukazuje místo počtů (prázdná = žádná) */
    unsigned sel_col0, sel_row0, sel_col1, sel_row1; /**< výběr: obdélník pozic (včetně), normalizovaný */
    int sel_first_code;     /**< kód znaku na levém horním rohu výběru, -1 = prázdné místo */
    int sel_count;          /**< počet znaků ve výběru (bez prázdných míst) */
    bool dim_active;        /**< tlumení nepoužitých znaků se v posledním snímku uplatnilo */
    int notice;             /**< zobrazený pruh upozornění: 0 žádný, 1 data nejsou, 2 vrstva vypnutá, 3 paleta jedné barvy, 4 režim Project */
    float scroll_y;         /**< svislé rolování archu */
    float scroll_max_y;     /**< největší svislé rolování archu */
    float scroll_x;         /**< vodorovné rolování archu */
    float cell_px;          /**< velikost znaku v archu v px (8 * zoom) */
    int zoom;               /**< použitý zoom (po vyhodnocení Fit a Fit width) */
    bool export_open;       /**< dialog Export PNG je otevřený */
    char char_field_text[16];   /**< karta CHARACTER: hodnota pole Character ("0x04C", "-" = žádný znak) */
    char char_address_text[16]; /**< karta CHARACTER: text Address ("0xD260", "-" = žádný znak) */
    char char_section_text[96]; /**< karta CHARACTER: text Section ("2 of 3, 2 x 2 columns", "-" = žádný znak) */
    int layout_error;           /**< upravované rozvržení: 0 platí, 1 blok širší než arch, 2 arch přes 512 řádků (arch drží poslední platné) */
    int hover_code;             /**< znak pod myší v archu, -1 = žádný */
    int suggest_result;         /**< poslední návrh pravidla z obrazovky v panelu Layout: 0 žádný (nebo panel zavřen), 1 povedl se, 2 nepovedl */
    int tab;                    /**< záložka kreslená v posledním snímku (0 Characters, 1 Screen, 2 Sprites) */
    unsigned scr_sel_col0, scr_sel_row0, scr_sel_col1, scr_sel_row1; /**< záložka Screen: výběr buněk (včetně), normalizovaný */
    int scr_cur_cell;           /**< záložka Screen: aktivní buňka (kurzor výběru mapy), index 0 až 999 */
    int scr_hover_cell;         /**< záložka Screen: buňka pod myší, -1 = žádná */
    int scr_zoom;               /**< záložka Screen: použité zvětšení mapy (po vyhodnocení Fit a Fit width) */
    int scr_occurrences;        /**< záložka Screen: počet buněk s obrysem výskytu vybraných znaků */
    int scr_dimmed;             /**< záložka Screen: počet buněk tlumených volbou PCG cells */
    char scr_cell_info[48];     /**< záložka Screen: údaj v nadpisu karty CELL ("x 8  y 2") */
    int spr_count;              /**< počet spritů v dokumentu */
    int spr_active;             /**< aktivní sprite, -1 = žádný */
    int spr_cur_x, spr_cur_y;   /**< záložka Sprites: kurzor buňky náhledu */
    bool spr_dirty;             /**< dokument má neuloženou změnu */
    int spr_zoom;               /**< záložka Sprites: použité zvětšení náhledu (po vyhodnocení Fit a Fit width) */
    bool spr_new_open;          /**< dialog New Sprite je otevřený */
    bool txt_export_open;       /**< dialog Export spritu nebo znaků je otevřený */
    int mode;                   /**< režim okna: @ref PCG_VIEW_MODE_LIVE nebo @ref PCG_VIEW_MODE_PROJECT */
    bool proj_confirm_open;     /**< potvrzení nahrazení spritů před otevřením projektu je otevřené */
    bool proj_error_open;       /**< modál chyby projektu je otevřený */
    bool proj_discard_open;     /**< potvrzení Back to Live se zahozením změn znaků projektu je otevřené */
    unsigned undo_count;        /**< kroky undo v zásobníku aktivního režimu */
    unsigned redo_count;        /**< kroky redo v zásobníku aktivního režimu */
    bool planes_dirty;          /**< projekt má neuložené změny znaků (jen v režimu Project) */
    bool edit_blocked;          /**< editace je zakázaná (neplatný snímek, nebo zmrazení v režimu Live) */
    bool write_open;            /**< modál Write to Machine je otevřený */
    int chars_view;             /**< pohled záložky Characters v posledním snímku (0 Sheet, 1 Canvas) */
    int cnv_w, cnv_h;           /**< plátno ve znacích; 0 = žádné (výběr větší než 8 x 8 nebo bez znaků, pohled Sheet) */
    int cnv_px;                 /**< px na bod plátna */
    int cnv_tool;               /**< nástroj plátna (en_PCG_CNV_TOOL) */
    int color_a, color_b;       /**< barvy A a B (indexy) */
    int cnv_hover_x, cnv_hover_y; /**< bod plátna pod myší, -1 = mimo plátno */
    bool chars_save_open;       /**< modál Save Characters je otevřený */
    bool chars_load_open;       /**< modál Load Characters je otevřený */
    bool chars_error_open;      /**< modál Load Failed je otevřený */
    char chars_error[640];      /**< text modálu Load Failed z poslední chyby načtení */
} st_PCG_VIEW_UI_TEST;

/** @brief [test] Stav těla z posledního kreslení. */
const st_PCG_VIEW_UI_TEST *pcg_view_ui_test_state(void);

/**
 * @brief [test] Upravované rozvržení (úseky z panelu Layout).
 * @return Ukazatel na stav těla; platí do dalšího kreslení.
 */
const st_PCG_VIEW_LAYOUT *pcg_view_ui_test_layout(void);

/**
 * @brief [test] Vysvětlení posledního nepřijatého zápisu From v panelu Layout.
 * @return Text; prázdný = žádné.
 */
const char *pcg_view_ui_test_layout_msg(void);

/**
 * @brief [test] Zpráva o posledním návrhu pravidla z obrazovky v panelu Layout.
 * @return Přeložený text ("Suggested ... from N cell pairs." nebo zpráva o neúspěchu); prázdný = žádná
 *         (po zavření panelu se zahodí).
 */
const char *pcg_view_ui_test_suggest_msg(void);

/**
 * @brief [test] Kód znaku na pozici aktuálního sestaveného archu.
 * @param col Sloupec.
 * @param row Řádek.
 * @return Kód, -1 = prázdné místo nebo mimo arch.
 */
int pcg_view_ui_test_code_at(unsigned col, unsigned row);

/**
 * @brief [test] Export do PNG v paměti bez dialogu (stejná cesta jako Export PNG... v okně).
 *
 * Rozvržení, pohled a paleta se berou z voleb okna, výběr z posledního kreslení.
 *
 * @param snap        Platný snímek; nesmí být NULL.
 * @param selection   true = jen výběr, false = celý arch.
 * @param scale       Zvětšení 1 až 8.
 * @param grid        Mřížka mezi znaky.
 * @param transparent Zachovat průhlednost.
 * @param[out] len    Délka PNG; nesmí být NULL.
 * @param[out] w      Šířka obrázku; smí být NULL.
 * @param[out] h      Výška obrázku; smí být NULL.
 * @return PNG (uvolnit g_free()), NULL při chybě.
 */
uint8_t *pcg_view_ui_test_export_png(const st_PCG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, bool transparent, size_t *len,
                                     unsigned *w, unsigned *h);

/**
 * @brief [test] Textový export spritu nebo znaků výběru bez dialogu (stejná cesta jako Copy v dialogu Export).
 *
 * @param snap        Platný snímek stroje (v režimu Project se použijí data projektu); nesmí být NULL.
 * @param selection   true = znaky výběru archu z posledního kreslení, false = aktivní sprite.
 * @param fmt         Tvar textu.
 * @param label       Návěští (upraví se jako v dialogu); NULL = výchozí (jméno spritu, `pcg_selection`).
 * @param include_map Mapa buněk (jen u spritu a ASM).
 * @return Text (uvolnit g_free()); NULL bez aktivního spritu nebo při výběru jen z prázdných míst.
 */
char *pcg_view_ui_test_export_text(const st_PCG_SNAPSHOT *snap, bool selection, en_PCG_TEXT_FORMAT fmt, const char *label, bool include_map);

/**
 * @brief [test] Export aktivního spritu do PNG v paměti bez dialogu (pohled a paleta z voleb okna).
 * @param snap        Platný snímek stroje (v režimu Project se použijí data projektu); nesmí být NULL.
 * @param scale       Zvětšení 1 až 8.
 * @param grid        Mřížka mezi buňkami.
 * @param transparent Zachovat průhlednost.
 * @param[out] len    Délka PNG; nesmí být NULL.
 * @param[out] w      Šířka obrázku; smí být NULL.
 * @param[out] h      Výška obrázku; smí být NULL.
 * @return PNG (uvolnit g_free()), NULL bez aktivního spritu nebo při chybě.
 */
uint8_t *pcg_view_ui_test_export_sprite_png(const st_PCG_SNAPSHOT *snap, unsigned scale, bool grid, bool transparent, size_t *len, unsigned *w,
                                            unsigned *h);

/**
 * @brief [test] Otevření projektu z textu JSON bez souborového dialogu (stejná cesta jako Open project...).
 *
 * Když má dokument neuloženou změnu a aspoň jeden sprite, otevře se nejdřív potvrzení
 * nahrazení spritů a projekt se načte až po potvrzení při některém z dalších kreslení
 * (výsledek pak ukáže stav těla); funkce vrátí -1.
 *
 * @param json Text projektu; nesmí být NULL. Jméno projektu v pruhu je `test.mzpcg`.
 * @return en_PCG_PROJECT_ERR (0 = načteno, režim Project), nebo -1 = čeká se na potvrzení.
 */
int pcg_view_ui_test_project_load(const char *json);

/**
 * @brief [test] Text projektu jako Save project... bez souborového dialogu.
 * @param live Snímek stroje (v režimu Project se uloží data projektu); nesmí být NULL.
 * @return JSON (uvolnit g_free()), NULL při chybě nebo neplatném snímku.
 */
char *pcg_view_ui_test_project_save(const st_PCG_SNAPSHOT *live);

/**
 * @brief [test] Sprite dokumentu okna.
 * @param i Index.
 * @return Ukazatel do dokumentu (platí do další změny seznamu); NULL mimo rozsah.
 */
const st_PCG_SPRITE *pcg_view_ui_test_sprite(unsigned i);

/**
 * @brief [test] Bajty znaku ze snímku, který okno ukazovalo v posledním kreslení.
 *
 * V režimu Live roviny snímku stroje předaného tělu, v režimu Project roviny projektu
 * (i s editacemi).
 *
 * @param code Kód 0 až 3FFh.
 * @param[out] out 24 bajtů (8 B modrá, 8 B červená, 8 B zelená); nesmí být NULL.
 * @return false = okno ještě nekreslilo nebo kód je nad 3FFh (out se nemění).
 */
bool pcg_view_ui_test_char(unsigned code, uint8_t out[24]);

/**
 * @brief [test] Načtení sady znaků z dat bez souborového dialogu (stejná cesta jako tlačítko Load v modálu Load Characters).
 *
 * Výsledek jde do aktivního režimu (Live = stroj přes lepidlo, Project = projekt) jako jeden krok
 * undo; chyba otevře modál Load Failed. Snímek je ten z posledního kreslení okna.
 *
 * @param data     Obsah souboru; smí být NULL jen při `len == 0`.
 * @param len      Délka.
 * @param format   en_PCG_FILE_FORMAT (BIN po rovinách, BIN po znacích, PNG; PNG dekóduje SDL3_image).
 * @param from     První cílový znak (jen BIN).
 * @param pal_mode Paleta pro barvy PNG: 0 stroj, 1 identita.
 * @return en_PCG_FILE_ERR (0 = načteno); -1 = okno ještě nekreslilo, editace je zakázaná, nebo
 *         PNG nejde dekódovat (pak se otevře i modál Load Failed).
 */
int pcg_view_ui_test_chars_load(const uint8_t *data, size_t len, int format, unsigned from, int pal_mode);

/**
 * @brief [test] Data souboru sady znaků bez souborového dialogu (stejná cesta jako Save... v modálu Save Characters).
 * @param format   en_PCG_FILE_FORMAT.
 * @param from     První znak (jen BIN).
 * @param count    Počet znaků (jen BIN).
 * @param pal_mode Paleta obrázku PNG: 0 stroj, 1 identita.
 * @param[out] len Délka dat; nesmí být NULL.
 * @return Data (uvolnit g_free()); NULL, když okno ještě nekreslilo nebo meze nesedí.
 */
uint8_t *pcg_view_ui_test_chars_save(int format, unsigned from, unsigned count, int pal_mode, size_t *len);

/** @brief [test] Vrátí tělo do výchozího stavu (volby, výběr, zmrazení, historie snímků, sprity, zásobníky undo, schránka okna, modály sady znaků). */
void pcg_view_ui_test_reset(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PCG_VIEW_UI_H */
