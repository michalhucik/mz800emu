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
 *  - tělo (tento modul): ze snímku kreslí okno, arch, lištu, pravý sloupec a stavový řádek.
 *    Stav stroje nečte a nic do něj nezapisuje.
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
 * položky `palette` jsou 0 až 7 (vyšší bity tělo stejně odřízne).
 */
typedef struct st_PCG_SNAPSHOT {
    uint8_t  plane[3][MZ1500_PCG_PLANE_SIZE]; /**< roviny 1 až 3 (modrá, červená, zelená), kód * 8 + řádek, bit 7 = levý bod */
    uint8_t  vram_code[1024];                 /**< kód PCG, bity 7 až 0 (region "VRAM char", offset 400h) */
    uint8_t  vram_hi[1024];                   /**< bity 7, 6 = bity 9, 8 kódu; bit 3 = PCG povoleno (region "VRAM attr", offset 400h) */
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
 * `palette_mode` en_PCG_VIEW_PALETTE; `hl_used`, `hl_changed` 0 nebo 1.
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
} st_PCG_VIEW_OPTS;

/** @brief Výchozí šířka archu ve znacích. */
#define PCG_VIEW_DEFAULT_WIDTH 32

/** @brief Kolik snímků UI zůstane znak po poslední změně označený jako změněný. */
#define PCG_VIEW_CHANGED_HOLD_FRAMES 30

/**
 * @brief Nakreslí okno PCG Editor (rám `###pcg_editor`) ze snímku stavu.
 *
 * Mimo zmrazení spočítá ze snímku příznaky znaků (definovaný, použitý, změněný proti
 * snímku z minulého volání) a obnoví dohasínání značky změny. Při zmrazení drží
 * poslední spočítaný stav.
 *
 * @param snap   Snímek; nesmí být NULL (při `valid == false` okno ukáže prázdný stav).
 * @param p_open Příznak otevření; nesmí být NULL. Křížek nebo Esc ho nastaví na false.
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Okno je uzavřené (ui_window_end() proběhlo vždy).
 */
void pcg_view_ui_render(const st_PCG_SNAPSHOT *snap, bool *p_open);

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
 * Upravované rozvržení (úseky okna se šířkou z `layout_width`), když je platné a jde sestavit,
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
 *       se přenese do popředí s fokusem (ImGui::SetNextWindowFocus() před Begin).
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
    char status_right[32];  /**< pravý text stavového řádku ("Live" / "Frozen") */
    unsigned sel_col0, sel_row0, sel_col1, sel_row1; /**< výběr: obdélník pozic (včetně), normalizovaný */
    int sel_first_code;     /**< kód znaku na levém horním rohu výběru, -1 = prázdné místo */
    int sel_count;          /**< počet znaků ve výběru (bez prázdných míst) */
    bool dim_active;        /**< tlumení nepoužitých znaků se v posledním snímku uplatnilo */
    int notice;             /**< zobrazený pruh upozornění: 0 žádný, 1 data nejsou, 2 vrstva vypnutá, 3 paleta jedné barvy */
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

/** @brief [test] Vrátí tělo do výchozího stavu (volby, výběr, zmrazení, historie snímků). */
void pcg_view_ui_test_reset(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PCG_VIEW_UI_H */
