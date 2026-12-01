/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file pcg_view_internal.h
 * @brief Sdílený stav a pomocníci těla okna PCG Editor pro soubory těla (jen C++).
 *
 * Tělo okna je rozdělené do několika souborů (`pcg_view_ui.cpp` a soubory dalších záložek).
 * Tato hlavička je jen pro ně: stav těla (@ref st_PCG_VIEW_UI, jediná instance v
 * `pcg_view_ui.cpp`, přístup přes pv_ui()), textury, výpočet zvětšení a pomocníci karet,
 * výběru a stavového řádku. Veřejné rozhraní okna je v `pcg_view_ui.h`.
 *
 * Soubory, které hlavičku vkládají, se překládají jen pod
 * `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` (jako `pcg_view_ui.cpp`).
 *
 * @par Vlákna
 * Jen UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */

#ifndef PCG_VIEW_INTERNAL_H
#define PCG_VIEW_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "libs/imgui/imgui.h"

#include "emulator/mcp/mcp_pcg_window.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "ui-imgui/uikit/ui_widgets.h"

/* ================================================================
 * Konstanty společné souborům těla
 * ================================================================ */

/** @brief Šířka pravého sloupce karet v logických px. */
#define PCG_RIGHT_W 360.0f
/** @brief Vnitřní okraj karty archu (a mapy) v logických px. */
#define PCG_SHEET_PAD 8.0f
/** @brief Největší zoom, který volby Fit a Fit width použijí (ochrana proti obřím bodům u malého obsahu). */
#define PCG_FIT_ZOOM_MAX 16
/** @brief Průhlednost černé, kterou se tlumí nepoužité znaky a buňky (55 % = zůstane 45 % jasu). */
#define PCG_DIM_ALPHA 0x8C
/** @brief Barva okraje mřížky mezi znaky a buňkami (jemná linka, hodnota UI_COL_RAISED). */
#define PCG_GRID_COL UI_COL_RAISED
/** @brief Kolik snímků UI zůstane zpráva ve stavovém řádku (pv_status_message()). */
#define PCG_STATUS_FRAMES 240
/** @brief Velikost náhledu výběru (čtverec) v logických px. */
#define PCG_PREVIEW_SIDE 288.0f
/** @brief Největší strana výběru ve znacích, kterou náhled (a plátno) ještě kreslí. */
#define PCG_PREVIEW_MAX_CHARS 8
/** @brief Nejmenší šířka znaku v náhledu a na plátně (px), od které se do rohu znaku píše jeho kód. */
#define PCG_PREVIEW_LABEL_MIN_PX 48.0f
/** @brief Největší strana políčka palety a barev v logických px. */
#define PCG_SWATCH_MAX 32.0f

/* ================================================================
 * Textura a kotva zvětšení
 * ================================================================ */

/**
 * @brief Textura OpenGL jednoho obrazu těla (arch, mapa, sprite).
 *
 * Invarianty: `tex == 0` znamená, že textura není vytvořená; při `tex != 0` platí `w`, `h`
 * (rozměr textury v bodech). `failed == true` znamená, že glGenTextures() selhalo; textura se
 * pak nezkouší znovu, dokud ji pv_tex_release() nevynuluje. Vlastník: stav těla; ruší ji
 * pv_tex_release() (volá pcg_view_ui_release()).
 */
typedef struct st_PV_TEX {
    unsigned tex;  /**< textura OpenGL (GLuint), 0 = není */
    unsigned w, h; /**< rozměr textury v bodech */
    bool failed;   /**< glGenTextures() selhalo, obraz se nekreslí */
} st_PV_TEX;

/**
 * @brief Kotva zvětšení Ctrl + kolečkem: bod obsahu, který má po změně zvětšení zůstat pod kurzorem.
 *
 * Invarianty: při `pending == false` ostatní pole nemají význam.
 */
typedef struct st_PV_ZOOM_ANCHOR {
    bool pending; /**< při příštím kreslení srovnat rolování podle kotvy */
    float u, v;   /**< bod obsahu pod kurzorem v jednotkách obsahu (znak, buňka; i zlomek) */
    float vx, vy; /**< poloha kurzoru vůči levému hornímu rohu okna karty (px) */
} st_PV_ZOOM_ANCHOR;

/* ================================================================
 * Stav těla
 * ================================================================ */

/**
 * @brief Stav těla okna (jediná instance, `pcg_view_ui.cpp`; přístup pv_ui()).
 *
 * Výběr je obdélník **pozic** archu mezi kotvou (`anc_*`) a kurzorem (`cur_*`), včetně
 * obou; kurzor je "aktivní znak" (karty a klávesnice). Při změně rozvržení se kotva
 * i kurzor přesunou na pozici znaku, který byl pod kurzorem.
 *
 * Invarianty: `n_defined`, `n_used`, `n_changed` odpovídají polím `flags` a `changed_hold`
 * z posledního nezmrazeného snímku; `prev_valid == false` znamená, že `prev` ještě nemá
 * kopii; `sheet_valid == false` vynutí nové vykreslení archu do textury.
 */
typedef struct st_PCG_VIEW_UI {
    st_PCG_VIEW_OPTS opts;                              /**< volby ukládané do INI */
    bool frozen;                                        /**< zmrazení pohledu */
    uint8_t flags[MZ1500_PCG_CHARS];                    /**< příznaky PCG_VIEW_F_* z posledního snímku */
    uint16_t use_count[MZ1500_PCG_CHARS];               /**< počet buněk obrazovky se znakem */
    uint8_t changed_hold[MZ1500_PCG_CHARS];             /**< zbývající snímky značky změny (dohasínání) */
    uint8_t prev[3][MZ1500_PCG_PLANE_SIZE];             /**< roviny z minulého snímku (pro CHANGED) */
    bool prev_valid;                                    /**< `prev` obsahuje kopii */
    unsigned n_defined, n_used, n_changed;              /**< počty pro stavový řádek */
    unsigned anc_c, anc_r;                              /**< kotva výběru (pozice) */
    unsigned cur_c, cur_r;                              /**< kurzor výběru (pozice aktivního znaku) */
    st_PCG_VIEW_LAYOUT lay;                             /**< upravované rozvržení (úseky z panelu Layout; šířka z `opts.layout_width`) */
    int group_seen;                                     /**< hodnota `opts.layout_group`, která odpovídá `lay` (jiná = změněná zvenku) */
    char lay_msg[160];                                  /**< vysvětlení posledního nepřijatého zápisu From v panelu (prázdné = nic) */
    char sug_msg[384];                                  /**< zpráva o posledním návrhu pravidla z obrazovky (prázdná = nic; platí do zavření panelu) */
    int sug_result;                                     /**< výsledek posledního návrhu: 0 žádný, 1 povedl se (zelená zpráva), 2 nepovedl */
    int from_edit_idx;                                  /**< řádek tabulky Sections, jehož pole From se upravuje (-1 = žádný) */
    unsigned from_edit_val;                             /**< rozepsaná hodnota pole From; převezme se po dokončení úpravy */
    st_PCG_VIEW_LAYOUT arr_lay;                         /**< rozvržení, ze kterého je sestavené aktuální sestavení (pv_arr()) */
    bool lay_error;                                     /**< poslední požadované rozvržení nešlo sestavit (arch drží poslední platné) */
    st_PCG_VIEW_LAYOUT fail_lay;                        /**< rozvržení, které naposledy nešlo sestavit (platí při `lay_error`) */
    bool scroll_req;                                    /**< při příštím kreslení odrolovat arch ke kurzoru */
    st_PV_ZOOM_ANCHOR sheet_anchor;                     /**< kotva zvětšení archu Ctrl + kolečkem */
    uint32_t sheet_hash;                                /**< otisk obsahu textury archu */
    bool sheet_valid;                                   /**< textura archu odpovídá `sheet_hash` */
    st_PV_TEX tex;                                      /**< textura archu */
    bool sheet_overflow;                                /**< rozvržení by přesáhlo buffer archu; arch se nekreslí (pojistka) */
    bool win_focus_req;                                 /**< pcg_view_ui_focus_char(): při příštím kreslení přenést okno do popředí s fokusem */
    bool drawn_before;                                  /**< tělo se už aspoň jednou kreslilo (`last_frame` platí) */
    int last_frame;                                     /**< ImGui::GetFrameCount() posledního kreslení těla */
    int hover_code;                                     /**< znak pod myší, -1 = žádný */
    unsigned hover_c, hover_r;                          /**< pozice pod myší (platí při hover_code >= 0) */
    unsigned visible_rows;                              /**< kolik řádků archu je vidět (krok PgUp / PgDn), aspoň 1 */
    bool focus_char_field;                              /**< při příštím kreslení dát fokus poli Character (Ctrl+G) */
    bool char_edit;                                     /**< pole Character se právě upravuje */
    unsigned char_field_val;                            /**< hodnota upravovaného pole Character */
    float group_w[3];                                   /**< šířka skupin řady 2 lišty z minulého snímku (0 = neznámá) */
    bool focus_req;                                     /**< pcg_view_ui_focus_char(): při příštím kreslení vybrat `focus_req_code` */
    unsigned focus_req_code;                            /**< znak k výběru z pcg_view_ui_focus_char() */
    bool export_req;                                    /**< otevřít dialog Export PNG při příštím kreslení */
    bool export_open;                                   /**< dialog Export PNG je otevřený */
    int exp_what;                                       /**< co exportovat: 0 celý arch, 1 výběr */
    int exp_scale;                                      /**< zvětšení exportu 1 až 8 */
    bool exp_grid;                                      /**< mřížka mezi znaky */
    bool exp_transparent;                               /**< zachovat průhlednost (alfa 0) */
    bool error_open;                                    /**< modál chyby exportu je otevřený */
    char error_text[640];                               /**< text modálu chyby */
    char status_msg[160];                               /**< zpráva ve stavovém řádku (prázdná = počty) */
    int status_frames;                                  /**< kolik snímků UI ještě ukazovat `status_msg` */
    en_UI_STATUS status_tone;                           /**< barva zprávy `status_msg` (UI_STATUS_OK zelená, UI_STATUS_ERROR červená, ...) */
    int tab_shown;                                      /**< záložka, kterou lišta ukazovala v minulém snímku (-1 = zatím žádná); jiná `opts.tab` = změna zvenku */
    int ctx_code;                                       /**< znak, nad kterým se naposledy otevřela kontextová nabídka archu nebo mini-archu (-1 = prázdné místo) */
} st_PCG_VIEW_UI;

/**
 * @brief Stav těla (jediná instance).
 * @return Ukazatel na statickou strukturu; platí po celou dobu běhu programu.
 */
st_PCG_VIEW_UI *pv_ui(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Zapisovatelný stav pro testy (kopie hodnot z posledního kreslení, pcg_view_ui_test_state()).
 * @return Ukazatel na statickou strukturu.
 */
st_PCG_VIEW_UI_TEST *pv_test(void);
#endif

/* ================================================================
 * Rozvržení a výběr archu
 * ================================================================ */

/**
 * @brief Aktuální sestavené rozvržení archu.
 * @return Sestavení; NULL, dokud se žádné nesestavilo (před prvním kreslením).
 */
const st_PCG_VIEW_ARRANGE *pv_arr(void);

/**
 * @brief Rozvržení, které arch ukazuje: šířka i úseky ze stejného rozvržení.
 *
 * Upravované rozvržení (úseky okna se šířkou z `layout_width`), když je platné a jde sestavit
 * nebo okno ještě nic nesestavilo; jinak poslední platné sestavené rozvržení. V režimu Live
 * je to totéž, co vrací pcg_view_ui_layout_for_save().
 *
 * @param[out] out Rozvržení; nesmí být NULL.
 * @note Zkušební sestavení používá volnou položku dvojice sestavení okna; aktuální sestavení
 *       se nemění.
 */
void pv_layout_current(st_PCG_VIEW_LAYOUT *out);

/**
 * @brief Nastaví archu rozvržení (šířku `layout_width`, úseky a předvolbu `layout_group`).
 * @param l Rozvržení (např. z pv_layout_current()); nesmí být NULL.
 * @post Arch se při příštím kreslení sestaví podle @p l.
 */
void pv_layout_apply(const st_PCG_VIEW_LAYOUT *l);

/**
 * @brief Normalizovaný obdélník výběru archu (včetně krajních pozic).
 * @param[out] c0 Levý sloupec; nesmí být NULL.
 * @param[out] r0 Horní řádek; nesmí být NULL.
 * @param[out] c1 Pravý sloupec; nesmí být NULL.
 * @param[out] r1 Dolní řádek; nesmí být NULL.
 */
void pv_sel_rect(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1);

/**
 * @brief První znak výběru archu (po řádcích pozic, bez prázdných míst).
 * @param l Sestavené rozvržení; NULL = žádný znak.
 * @return Kód, nebo -1, když výběr obsahuje jen prázdná místa.
 */
int pv_sel_first_code(const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Kódy znaků výběru archu po řádcích pozic, bez prázdných míst.
 * @param l   Sestavené rozvržení; NULL = žádný znak.
 * @param[out] out Kódy; nesmí být NULL.
 * @return Počet kódů (0 = výběr jen z prázdných míst).
 */
unsigned pv_sel_codes(const st_PCG_VIEW_ARRANGE *l, uint16_t out[MZ1500_PCG_CHARS]);

/**
 * @brief Vybere v archu jeden znak a požádá o odrolování archu k němu.
 * @param a    Sestavené rozvržení; NULL nebo prázdné = nic se nestane.
 * @param code Kód znaku (nad 1023 se ořízne).
 * @post Při úspěchu je výběr jediná pozice znaku a `scroll_req` je nastavené.
 */
void pv_select_code(const st_PCG_VIEW_ARRANGE *a, unsigned code);

/**
 * @brief Srovná volby a rozvržení archu a vrátí aktuální sestavení (jako začátek kreslení těla).
 *
 * Inicializuje stav při prvním použití, sanituje volby, sestaví upravované rozvržení, když se
 * změnilo (pv_layout() a pv_arrange_update()), a když se ještě nikdy nic nesestavilo a rozvržení
 * nejde sestavit, sestaví jeden úsek 1 x 1 se šířkou z voleb. Výběr archu ořízne do archu.
 * Nevolá ImGui; volá ji kreslení těla i vrstva MCP (vlákno UI).
 *
 * @return Sestavení; nikdy NULL (náhradní jeden úsek jde sestavit vždy).
 */
const st_PCG_VIEW_ARRANGE *pv_arr_sync(void);

/**
 * @brief Proč upravované rozvržení neplatí (jako červený text panelu Layout).
 * @return 0 platí, 1 blok některého úseku je širší než arch, 2 arch by měl víc než 512 řádků.
 * @note Platí po pv_arr_sync(). Nevolá ImGui.
 */
int pv_layout_error_code(void);

/**
 * @brief Výsledek pv_section_suggest() pro volajícího (vrstva MCP).
 *
 * Invariant: při `ok == false` jsou ostatní pole nulová.
 */
typedef struct st_PV_SUGGEST_OUT {
    bool ok;                 /**< pravidlo se nastavilo */
    bool no_room;            /**< úsek se nerozdělil (plno úseků), pravidlo platí pro celý úsek */
    st_PCG_VIEW_SUGGEST sg;  /**< návrh (rozměr bloku, kroky, počty dvojic, rozsah kódů struktury) */
    unsigned section;        /**< index úseku, který dostal pravidlo */
    unsigned new_width;      /**< nová šířka archu, když ji návrh změnil; 0 = beze změny */
} st_PV_SUGGEST_OUT;

/**
 * @brief Navrhne pravidlo úseku z obrazovky snímku a nastaví ho (tlačítko návrhu v tabulce Sections).
 *
 * Podrobnosti viz definice v `pcg_view_ui.cpp`. Zpráva panelu (`sug_msg`, `sug_result`) se
 * nastaví stejně jako po kliknutí. Nevolá ImGui; vlákno UI.
 *
 * @param snap Snímek stavu; nesmí být NULL.
 * @param i    Index úseku (< počet úseků upravovaného rozvržení).
 * @param[out] out Podrobnosti; smí být NULL.
 * @return 1 = pravidlo nastaveno, 0 = na obrazovce není z čeho se učit (nic se nezměnilo).
 */
int pv_section_suggest(const st_PCG_SNAPSHOT *snap, unsigned i, st_PV_SUGGEST_OUT *out);

/** @brief Záporné výsledky funkcí, které zakládají sprite (pv_sel_new_sprite(), pv_screen_grab()). */
typedef enum en_PV_SPRITE_ERR {
    PV_SPRITE_ERR_TOO_LARGE = -1, /**< výběr je větší než 40 x 25 */
    PV_SPRITE_ERR_FULL = -2,      /**< seznam spritů je plný (zpráva ve stavovém řádku) */
    PV_SPRITE_ERR_COMPOSE = -3    /**< sprite nešel složit (neplatný rozměr nebo výběr) */
} en_PV_SPRITE_ERR;

/**
 * @brief New sprite from selection: sprite z obdélníku pozic výběru archu (prázdná místa = prázdné buňky).
 *
 * Sprite dostane první volné jméno `sprite_N`, přidá se na konec seznamu, stane se aktivním
 * a okno přepne na záložku Sprites (pv_sprites_add_and_show()). Nevolá ImGui; vlákno UI.
 *
 * @param l Sestavené rozvržení archu; nesmí být NULL.
 * @return Index nového spritu, nebo záporný kód en_PV_SPRITE_ERR (nic se nezměnilo, kromě
 *         zprávy stavového řádku u plného seznamu).
 */
int pv_sel_new_sprite(const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Normalizovaný obdélník výběru buněk mapy obrazovky (včetně krajních).
 * @param[out] c0 Levý sloupec. @param[out] r0 Horní řádek.
 * @param[out] c1 Pravý sloupec. @param[out] r1 Dolní řádek. Nic z toho nesmí být NULL.
 */
void pv_screen_sel_get(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1);

/**
 * @brief Kurzor výběru buněk mapy (aktivní buňka).
 * @param[out] col Sloupec; nesmí být NULL. @param[out] row Řádek; nesmí být NULL.
 */
void pv_screen_sel_cursor(unsigned *col, unsigned *row);

/**
 * @brief Nastaví výběr buněk mapy jako tažení myší z levého horního do pravého dolního rohu.
 *
 * Kotva = levý horní roh, kurzor = pravý dolní roh. Obdélník mimo 40 x 25 nebo prázdný se
 * nepřijme (nic se nezmění). Nevolá ImGui.
 *
 * @param col Levý sloupec. @param row Horní řádek.
 * @param cols Počet sloupců (aspoň 1). @param rows Počet řádků (aspoň 1).
 */
void pv_screen_sel_set(unsigned col, unsigned row, unsigned cols, unsigned rows);

/**
 * @brief Kotva a kurzor výběru buněk mapy tak, jak jsou uložené (bez normalizace).
 *
 * Slouží k uložení výběru před dočasnou změnou a k jeho přesnému vrácení
 * (pv_screen_sel_save(), pv_screen_sel_restore()). Invariant: sloupce 0 až 39, řádky 0 až 24.
 */
typedef struct st_PV_SCREEN_SEL {
    unsigned anc_col, anc_row; /**< kotva výběru buněk */
    unsigned cur_col, cur_row; /**< kurzor výběru buněk (aktivní buňka) */
} st_PV_SCREEN_SEL;

/**
 * @brief Uloží kotvu a kurzor výběru buněk mapy.
 * @param[out] out Výběr; nesmí být NULL. Nevolá ImGui.
 */
void pv_screen_sel_save(st_PV_SCREEN_SEL *out);

/**
 * @brief Vrátí kotvu a kurzor výběru buněk mapy uložené pv_screen_sel_save().
 * @param in Výběr; nesmí být NULL. Hodnoty mimo 40 x 25 se nepřijmou (nic se nezmění). Nevolá ImGui.
 */
void pv_screen_sel_restore(const st_PV_SCREEN_SEL *in);

/**
 * @brief Grab from screen: sprite z obdélníku výběru buněk mapy nad snímkem, který okno ukazuje.
 *
 * Buňka s povoleným PCG dá svůj kód, buňka bez PCG prázdnou buňku spritu. Sprite dostane
 * první volné jméno `sprite_N`, přidá se na konec seznamu, stane se aktivním a okno přepne
 * na záložku Sprites. Nevolá ImGui; vlákno UI.
 *
 * @param snap Platný snímek; nesmí být NULL.
 * @return Index nového spritu, nebo záporný kód en_PV_SPRITE_ERR.
 */
int pv_screen_grab(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Výsledek operace editace znaků (funkce `pv_edit_*`, které volá tlačítko, klávesa i vrstva MCP).
 *
 * Kromě PV_EDIT_OK a PV_EDIT_PAL_FAILED se nic nezměnilo (ani zásobník undo).
 */
typedef enum en_PV_EDIT_RES {
    PV_EDIT_OK = 0,        /**< provedeno (u prázdné změny: nebylo co měnit) */
    PV_EDIT_BLOCKED,       /**< pv_edit_blocked(): neplatný snímek nebo Freeze v režimu Live */
    PV_EDIT_BUSY,          /**< tah nebo tažení na plátně */
    PV_EDIT_SEL_TOO_LARGE, /**< výběr větší než 8 x 8 znaků */
    PV_EDIT_SEL_NO_CHARS,  /**< výběr bez znaků */
    PV_EDIT_NOT_SQUARE,    /**< otočení nečtvercového výběru */
    PV_EDIT_NEED_TWO,      /**< prohození bez právě dvou znaků */
    PV_EDIT_NO_STEP,       /**< undo / redo: zásobník prázdný */
    PV_EDIT_WRITE_FAILED,  /**< zápis znaků do stroje selhal, nic se nezměnilo */
    PV_EDIT_PAL_FAILED     /**< znaky zapsané, paleta ne (undo kroku s paletou, Write to machine) */
} en_PV_EDIT_RES;

/* ================================================================
 * Textury, zvětšení, otisk
 * ================================================================ */

/**
 * @brief Otisk FNV-1a 32 bitů, pokračování z dané hodnoty.
 * @param h    Předchozí otisk (začátek 2166136261).
 * @param data Data; nesmí být NULL při `len > 0`.
 * @param len  Délka v bajtech.
 * @return Nový otisk.
 */
uint32_t pv_fnv1a(uint32_t h, const void *data, size_t len);

/**
 * @brief Nahraje buffer RGBA do textury (vytvoří ji, nebo znovu vytvoří při změně rozměru).
 *
 * Filtr GL_NEAREST (body ostré při zvětšení i zmenšení), okraj GL_CLAMP_TO_EDGE. V testech
 * (MZTEST_HEADLESS) nedělá nic: testy nemají kontext GL.
 *
 * @param t    Textura; nesmí být NULL.
 * @param rgba Těsné řádky, 4 bajty na bod R, G, B, A; nesmí být NULL.
 * @param w    Šířka v bodech.
 * @param h    Výška v bodech.
 * @post Při úspěchu `t->tex != 0`, `t->w == w`, `t->h == h`; při selhání glGenTextures()
 *       `t->failed == true` a obraz se dál nekreslí (bez opakování pokusu).
 * @pre UI vlákno s platným kontextem GL.
 */
void pv_tex_upload(st_PV_TEX *t, const uint8_t *rgba, unsigned w, unsigned h);

/**
 * @brief Zruší texturu a vynuluje její stav (i příznak selhání: po dalším použití se zkusí znovu).
 * @param t Textura; nesmí být NULL.
 * @pre UI vlákno s platným kontextem GL (v testech se nic neruší, jen stav).
 */
void pv_tex_release(st_PV_TEX *t);

/**
 * @brief Skutečné zvětšení obsahu (body obrazovky na bod obsahu) podle volby.
 *
 * Volba @ref PCG_VIEW_ZOOM_FIT: největší celý násobek, při kterém se obsah vejde na šířku i na
 * výšku; @ref PCG_VIEW_ZOOM_FIT_WIDTH: jen na šířku. Obojí nejméně 1 a nejvýš
 * @ref PCG_FIT_ZOOM_MAX. Pevné zvětšení 1 až @ref PCG_VIEW_ZOOM_MAX se vrací beze změny.
 *
 * @param opt_zoom     Volba zvětšení (0 Fit, 1 až 8, 9 Fit width).
 * @param avail_w      Šířka dostupná pro obsah v px (bez hlaviček, okrajů a posuvníku).
 * @param avail_h      Výška dostupná pro obsah v px.
 * @param content_w_px Šířka obsahu v bodech obsahu (aspoň 1).
 * @param content_h_px Výška obsahu v bodech obsahu (aspoň 1).
 * @return Zvětšení 1 až @ref PCG_FIT_ZOOM_MAX.
 */
int pv_fit_zoom(int opt_zoom, float avail_w, float avail_h, unsigned content_w_px, unsigned content_h_px);

/**
 * @brief Ctrl + kolečko nad obsahem: změní volbu zvětšení o 1 a drží bod pod kurzorem na místě.
 *
 * Nejdřív srovná rolování podle kotvy z minulé změny (snímek po změně, kdy obsah už má nový
 * rozměr; SetScroll se uplatní při dalším Begin). Pak při najetí na obsah s Ctrl: kolečko
 * nahoru zvětší o 1 (při skutečném zvětšení >= @ref PCG_VIEW_ZOOM_MAX beze změny), dolů zmenší
 * na skutečné - 1 oříznuté do 1 až @ref PCG_VIEW_ZOOM_MAX; z Fit a Fit width vychází ze
 * skutečného zvětšení a výsledek je pevná volba. Při Ctrl si obsah přivlastní obě osy kolečka
 * (pojistka: ImGui 1.92.6 s Ctrl neroluje). Kolečko bez Ctrl nechá rolovat ImGui.
 *
 * @param opt_zoom Volba zvětšení; nesmí být NULL. Mění se.
 * @param za       Kotva; nesmí být NULL.
 * @param zoom     Skutečné zvětšení v tomto snímku (pv_fit_zoom()).
 * @param hovered  Kurzor je nad plochou obsahu (InvisibleButton).
 * @param hit_id   ID plochy obsahu (vlastník kolečka).
 * @param origin   Levý horní roh obsahu v souřadnicích obrazovky.
 * @param unit     Velikost jednotky obsahu v px (znak, buňka: 8 * zoom).
 * @pre Uvnitř podřízeného okna karty, které obsah roluje (GetCurrentWindow()).
 */
void pv_wheel_zoom(int *opt_zoom, st_PV_ZOOM_ANCHOR *za, int zoom, bool hovered, ImGuiID hit_id, ImVec2 origin, float unit);

/* ================================================================
 * Arch, karty, stavový řádek
 * ================================================================ */

/**
 * @brief Vykreslí arch do bufferu a textury archu, když se od minula změnil obsah.
 *
 * Otisk tvoří roviny, barvy, rozvržení a pohled. Volá ho záložka Characters a každý, kdo
 * kreslí zmenšený arch (tatáž textura), aby textura odpovídala snímku.
 *
 * @param snap   Platný snímek; nesmí být NULL.
 * @param a      Sestavené rozvržení; nesmí být NULL.
 * @param colors Barvy indexů (mz1500_pcg_view_colors()).
 */
void pv_sheet_update(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a, const uint8_t colors[8][4]);

/**
 * @brief Začne kartu pravého sloupce: plocha UI_COL_CARD s okrajem, nadpis verzálkami vlevo a údaj vpravo.
 *
 * @param id      ID podřízeného okna karty.
 * @param caption Přeložený nadpis (na verzálky se převádí při kreslení).
 * @param info    Údaj vpravo v nadpisu (mono); NULL = bez údaje.
 * @return true = obsah karty se má kreslit.
 * @post Volající MUSÍ zavolat pv_card_end() bez ohledu na návratovou hodnotu.
 */
bool pv_card_begin(const char *id, const char *caption, const char *info);

/** @brief Uzavře kartu z pv_card_begin() a nechá pod ní mezeru. */
void pv_card_end(void);

/**
 * @brief Karta CHARACTER (první znak výběru archu): pole Character, Address, On screen, Section a bajty rovin.
 * @param snap Platný snímek; nesmí být NULL.
 * @param l    Sestavené rozvržení; nesmí být NULL.
 */
void pv_card_character(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Vytvoří breakpoint zápisu podle popisu (pcg_window_break_on_write()) a výsledek ohlásí ve stavovém řádku.
 *
 * Breakpoint se týká stroje i v režimu Project. Okno Breakpoints se samo neotevírá. Když
 * stejný breakpoint už existuje, nový nevznikne a stavový řádek řekne
 * `Write breakpoint %d already exists.` s ID existujícího.
 *
 * @param spec Popis; nesmí být NULL.
 * @param[out] out_id ID nového nebo existujícího breakpointu (-1 při neúspěchu); smí být NULL.
 * @return Výsledek pcg_window_break_on_write().
 * @pre UI vlákno; blokuje do zpracování příkazu vláknem emulace (s časovým limitem).
 * @note Nevolá ImGui.
 */
en_PCG_BP_RESULT pv_bp_create(const st_PCG_BP_SPEC *spec, int *out_id);

/**
 * @brief Položka kontextové nabídky "Break on write to this character" s bublinou, co breakpoint chytí.
 * @param code Kód znaku; záporný (prázdné místo archu) = položka zakázaná.
 * @pre Uvnitř otevřené nabídky (BeginPopup...).
 */
void pv_bp_char_menu_item(int code);

/**
 * @brief Zpráva ve stavovém řádku místo počtů na @ref PCG_STATUS_FRAMES snímků UI.
 * @param text Přeložený text (zkopíruje se, nejvýš 159 bajtů); NULL = prázdná zpráva.
 * @param tone Barva textu (UI_STATUS_OK zelená, UI_STATUS_ERROR červená, ...).
 */
void pv_status_message(const char *text, en_UI_STATUS tone);

/**
 * @brief Připraví text modálu Export Failed (příčina, soubor, systémová chyba) a modál otevře.
 *
 * Modál kreslí tělo každý snímek (sdílí ho export archu i export spritů a znaků).
 *
 * @param cause  Přeložená příčina.
 * @param path   Cílový soubor.
 * @param err_no errno, 0 = bez systémové chyby.
 */
void pv_export_error(const char *cause, const char *path, int err_no);

/**
 * @brief Zapíše data exportu do souboru (g_fopen(): cesta v UTF-8 i na Windows) a ohlásí výsledek.
 *
 * Úspěch ukáže stavový řádek ("Saved to <jméno souboru>"), chybu modál Export Failed
 * s příčinou podle kroku (otevření, zápis, zavření) a errno.
 *
 * @param path Cílový soubor (UTF-8); nesmí být NULL.
 * @param data Data; nesmí být NULL při `len > 0`.
 * @param len  Délka v bajtech.
 * @return true = soubor je zapsaný celý.
 * @post Při selhání zápisu nebo zavření může na disku zůstat neúplný soubor.
 */
bool pv_export_write_file(const char *path, const void *data, size_t len);

/**
 * @brief Pruh upozornění nad obsahem levé části (nejvýš jeden, podle pořadí důležitosti).
 *
 * Pruhy: 4 režim Project (okno ukazuje projekt, ne stroj; tlačítko Back to Live; má přednost
 * před všemi), 1 data nejsou, 2 vrstva PCG vypnutá (port 0F0h bit 0), 3 paleta stroje má
 * jedinou barvu (jen při paletě Machine a @p palette_bar; tlačítko přepne na Identity).
 *
 * @param snap        Snímek, který okno ukazuje; nesmí být NULL.
 * @param palette_bar Smí se ukázat pruh 3 (záložka ho povoluje podle svého pohledu).
 * @return Číslo zobrazeného pruhu: 0 žádný, 1, 2, 3 nebo 4.
 */
int pv_notice(const st_PCG_SNAPSHOT *snap, bool palette_bar);

/**
 * @brief Umístí další skupinu řady 2 lišty: vedle předchozí, nebo na nový řádek, když se celá nevejde.
 *
 * @param measured_w Šířka skupiny změřená v minulém snímku (0 = neznámá, použije se odhad).
 * @param est_w      Odhad šířky skupiny v px.
 * @param x_end      Pravý okraj, za který skupina nesmí přesáhnout (souřadnice obrazovky).
 * @param prev_max_x Pravý okraj předchozí skupiny (0 = první skupina, nic se nedělá).
 */
void pv_group_place(float measured_w, float est_w, float x_end, float prev_max_x);

/** @brief Popisek svisle vystředěný na výšku ovládacího prvku (vedlejší barvou). */
void pv_label_control_h(const char *text);

/**
 * @brief Rozbalovací pole s pevným seznamem voleb a náhledem "Jméno: volba".
 *
 * @param id     ID prvku.
 * @param fmt    Přeložený formát náhledu s jedním %s.
 * @param items  Přeložené volby.
 * @param count  Počet voleb (nejvýš 12, další se nezobrazí).
 * @param value  Index zvolené volby; mění se výběrem. Nesmí být NULL.
 * @return true = volba se změnila.
 */
bool pv_combo_named(const char *id, const char *fmt, const char *const *items, int count, int *value);

/* ================================================================
 * Záložka Screen (pcg_view_screen.cpp)
 * ================================================================ */

/* ================================================================
 * Soubory bez modálů (volá je dialog okna i vrstva MCP)
 * ================================================================ */

/** @brief Největší délka cesty souboru včetně nuly (UTF-8), kterou tělo drží (cesta projektu). */
#define PV_PATH_MAX 1024u

/** @brief Druh chyby souboru v @ref st_PV_IO_ERR. */
typedef enum en_PV_IO_KIND {
    PV_IO_NONE = 0,       /**< žádná chyba */
    PV_IO_READ,           /**< soubor nejde přečíst (`msg` = zpráva GLib) */
    PV_IO_TOO_LARGE,      /**< soubor je větší než 4 MB */
    PV_IO_WRITE,          /**< zápis selhal (`step`, `err_no`, u projektu `msg` = zpráva GLib) */
    PV_IO_CONTENT,        /**< obsah neplatí (`code` = en_PCG_PROJECT_ERR nebo en_PCG_FILE_ERR, podrobnosti v polích) */
    PV_IO_PNG_UNREADABLE, /**< obrázek nejde dekódovat (`msg` = zpráva SDL) */
    PV_IO_ENCODE,         /**< data nešla složit nebo zakódovat (PNG, JSON) */
    PV_IO_NOTHING,        /**< není co exportovat */
    PV_IO_MACHINE,        /**< obsah se přečetl, ale zápis do stroje selhal (nic se nezměnilo) */
    PV_IO_BLOCKED         /**< editace je zakázaná nebo na plátně probíhá tah (pv_edit_op_begin()) */
} en_PV_IO_KIND;

/** @brief Krok zápisu souboru v @ref st_PV_IO_ERR (`step`). */
typedef enum en_PV_IO_STEP {
    PV_IO_STEP_NONE = 0,  /**< bez kroku */
    PV_IO_STEP_OPEN,      /**< otevření souboru */
    PV_IO_STEP_WRITE,     /**< zápis dat */
    PV_IO_STEP_CLOSE      /**< zavření souboru */
} en_PV_IO_STEP;

/**
 * @brief Popis chyby souboru pro volajícího, který chybu neukazuje v modálu (vrstva MCP).
 *
 * Invariant: při `kind == PV_IO_NONE` jsou ostatní pole nulová. Pole `x` až `from` platí jen
 * u `kind == PV_IO_CONTENT` sady znaků (podrobnosti textu chyby jako modál Load Failed).
 */
typedef struct st_PV_IO_ERR {
    int kind;         /**< en_PV_IO_KIND */
    int step;         /**< en_PV_IO_STEP (u zápisu) */
    int code;         /**< en_PCG_PROJECT_ERR nebo en_PCG_FILE_ERR (u PV_IO_CONTENT) */
    int err_no;       /**< errno zápisu (0 = bez systémové chyby) */
    unsigned x, y;    /**< bod obrázku s chybou (PNG) */
    unsigned w, h;    /**< rozměr obrázku (PNG) */
    unsigned idx_a, idx_b; /**< dva indexy stejné barvy (PNG_AMBIGUOUS) */
    uint32_t rgba;    /**< barva bodu 0xRRGGBBAA (PNG) */
    size_t len;       /**< délka souboru (BIN) */
    unsigned from;    /**< první cílový znak (BIN) */
    char msg[400];    /**< zpráva GLib nebo SDL (může být v jazyce systému) */
} st_PV_IO_ERR;

/**
 * @brief Zapíše data do souboru (g_fopen(): cesta v UTF-8 i na Windows) bez modálu a bez zprávy.
 * @param path Cílový soubor; nesmí být NULL.
 * @param data Data; nesmí být NULL při `len > 0`.
 * @param len  Délka v bajtech.
 * @param[out] err Popis chyby (PV_IO_WRITE s krokem a errno); smí být NULL.
 * @return 0 = zapsáno celé; -1 = chyba (při selhání zápisu nebo zavření může zůstat neúplný soubor).
 * @note Nevolá ImGui. Volá ji pv_export_write_file() a vrstva MCP.
 */
int pv_write_file_raw(const char *path, const void *data, size_t len, st_PV_IO_ERR *err);

/**
 * @brief Zpráva stavového řádku `Saved to <jméno souboru>` (jako po uložení exportu).
 * @param path Cesta souboru; nesmí být NULL.
 * @note Nevolá ImGui.
 */
void pv_status_saved(const char *path);

/**
 * @brief Obrázek PNG archu (celý arch, nebo obdélník výběru) s pohledem a paletou z voleb okna.
 * @param snap Platný snímek; nesmí být NULL. @param l Sestavené rozvržení; nesmí být NULL.
 * @param selection true = jen obdélník výběru. @param scale Zvětšení 1 až 8.
 * @param grid Mřížka mezi znaky. @param transparent Zachovat průhlednost.
 * @param[out] out_len Délka PNG; nesmí být NULL. @param[out] out_w Šířka; smí být NULL.
 * @param[out] out_h Výška; smí být NULL.
 * @return PNG (uvolnit g_free()), NULL při chybě. @note Nevolá ImGui.
 */
uint8_t *pv_export_encode(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, bool selection, unsigned scale, bool grid, bool transparent,
                          size_t *out_len, unsigned *out_w, unsigned *out_h);

/** @brief Má se před otevřením projektu potvrdit nahrazení (neuložené sprity nebo změny znaků projektu)? */
bool pv_project_needs_confirm(void);

/**
 * @brief Plná cesta posledního projektu, který se úspěšně otevřel ze souboru nebo uložil.
 * @return Cesta (UTF-8, statický buffer); prázdná, dokud žádný nebyl (i v režimu Live). Okno ji neukazuje.
 */
const char *pv_project_path(void);

/**
 * @brief Načte projekt z textu a přepne okno do režimu Project (bez potvrzení).
 *
 * Úspěch viz pv_project_open_text(). Cesta projektu (pv_project_path()) se vynuluje; doplní ji
 * volající, který četl soubor.
 *
 * @param text Text JSON; nesmí být NULL. @param len Délka textu.
 * @param name Jméno souboru bez cesty; nesmí být NULL.
 * @param report true = chybu ukázat v modálu chyby projektu; false = bez modálu.
 * @param[out] sheet_ignored Rozvržení `sheet` v projektu neplatí a zůstalo stávající; smí být NULL.
 * @return Výsledek čtení; při chybě se nic nezmění. @note Nevolá ImGui.
 */
en_PCG_PROJECT_ERR pv_prj_apply(const char *text, size_t len, const char *name, bool report, bool *sheet_ignored);

/**
 * @brief Přečte soubor projektu (nejvýš @ref PCG_PROJECT_FILE_MAX) a otevře ho (bez potvrzení).
 * @param path Cesta (UTF-8); nesmí být NULL.
 * @param report true = chybu ukázat v modálu chyby projektu (cesta souborového dialogu).
 * @param[out] err Popis chyby (PV_IO_TOO_LARGE, PV_IO_READ, PV_IO_CONTENT s en_PCG_PROJECT_ERR); smí být NULL.
 * @param[out] sheet_ignored Viz pv_prj_apply(); smí být NULL.
 * @return 0 = otevřeno (cesta projektu = @p path); -1 = chyba, nic se nezměnilo.
 * @note Nevolá ImGui; vlákno UI.
 */
int pv_project_open_path(const char *path, bool report, st_PV_IO_ERR *err, bool *sheet_ignored);

/**
 * @brief Uloží projekt do souboru (g_file_set_contents(), cesta UTF-8).
 *
 * Úspěch: dokument i znaky bez neuložené změny, v režimu Project jméno projektu podle souboru,
 * cesta projektu = @p path, stavový řádek `Saved to <jméno souboru>`. Existující soubor přepíše.
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL. @param path Cesta; nesmí být NULL.
 * @param report true = chybu ukázat v modálu chyby projektu.
 * @param[out] err Popis chyby (PV_IO_ENCODE, PV_IO_WRITE se zprávou GLib); smí být NULL.
 * @param[out] bytes Délka zapsaného textu; smí být NULL.
 * @return 0 = uloženo; -1 = chyba. @note Nevolá ImGui; vlákno UI.
 */
int pv_project_save_path(const st_PCG_SNAPSHOT *snap, const char *path, bool report, st_PV_IO_ERR *err, size_t *bytes);

/**
 * @brief Načte sadu znaků do aktivního režimu jako jeden krok undo (cesta tlačítka Load).
 *
 * Neúspěšný zápis do stroje ohlásí stavový řádek (pv_edit_op_commit()). Úspěch ohlásí počet
 * znaků ve stavovém řádku.
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL. @param data Obsah souboru.
 * @param len Délka. @param fmt Formát (en_PCG_FILE_FORMAT). @param from První cílový znak (BIN).
 * @param pal_mode Paleta pro barvy PNG: 0 stroj, 1 identita.
 * @param report true = chybu obsahu ukázat v modálu Load Failed; false = jen do @p err.
 * @param[out] err Popis chyby (PV_IO_BLOCKED, PV_IO_CONTENT, PV_IO_PNG_UNREADABLE, PV_IO_MACHINE); smí být NULL.
 * @param[out] chars Počet načtených znaků (0 při chybě); smí být NULL.
 * @param[out] changed Počet znaků, které se opravdu změnily a zapsaly; smí být NULL.
 * @return en_PCG_FILE_ERR (PCG_FILE_OK i při PV_IO_MACHINE); -1 = editace je zakázaná, nebo PNG
 *         nejde dekódovat. @note Nevolá ImGui; vlákno UI.
 */
int pv_files_load(const st_PCG_SNAPSHOT *snap, const uint8_t *data, size_t len, int fmt, unsigned from, int pal_mode, bool report, st_PV_IO_ERR *err,
                  unsigned *chars, unsigned *changed);

/**
 * @brief Přečte soubor sady znaků (nejvýš 4 MB).
 * @param path Cesta (UTF-8); nesmí být NULL.
 * @param[out] data Obsah (uvolnit g_free()); NULL při chybě. @param[out] len Délka.
 * @param[out] err Popis chyby (PV_IO_TOO_LARGE, PV_IO_READ); smí být NULL.
 * @return 0 = přečteno; -1 = chyba. @note Nevolá ImGui.
 */
int pv_files_read_path(const char *path, uint8_t **data, size_t *len, st_PV_IO_ERR *err);

/**
 * @brief Data souboru sady znaků.
 * @param snap Snímek, který okno ukazuje (platný); nesmí být NULL. @param fmt Formát.
 * @param from První znak (BIN). @param count Počet znaků (BIN).
 * @param pal_mode Paleta obrázku (PNG): 0 stroj, 1 identita. @param[out] len Délka dat.
 * @return Data (uvolnit g_free()); NULL při mezích mimo rozsah nebo chybě složení či kódování PNG.
 * @note Nevolá ImGui.
 */
uint8_t *pv_files_encode(const st_PCG_SNAPSHOT *snap, int fmt, unsigned from, unsigned count, int pal_mode, size_t *len);

/**
 * @brief Výchozí návěští zdroje exportu: jméno spritu upravené na návěští, u výběru `pcg_selection`.
 * @param selection Zdroj je výběr archu. @param sprite Index spritu (u zdroje spritu).
 * @param[out] out Výstup; nesmí být NULL. @param size Velikost výstupu.
 */
void pv_txe_default_label(bool selection, int sprite, char *out, size_t size);

/**
 * @brief Složí textový export (mz1500_pcg_export_text()) nad rovinami snímku.
 * @param snap Platný snímek. @param l Sestavené rozvržení archu.
 * @param selection Zdroj je výběr archu (kódy po řádcích pozic bez prázdných míst).
 * @param sprite Index spritu (u zdroje spritu: jedinečné kódy v pořadí prvního výskytu).
 * @param fmt Tvar textu (en_PCG_TEXT_FORMAT). @param label Návěští.
 * @param include_map Mapa buněk spritu (jen ASM). @param[out] out_len Délka bez nuly; smí být NULL.
 * @return Text (uvolnit g_free()); NULL bez zdroje. @note Nevolá ImGui.
 */
char *pv_txe_compose(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, bool selection, int sprite, int fmt, const char *label,
                     bool include_map, size_t *out_len);

/**
 * @brief Obrázek PNG spritu (pohled a paleta z voleb okna).
 * @param snap Platný snímek. @param s Sprite. @param scale Zvětšení 1 až 8.
 * @param grid Mřížka mezi buňkami. @param transparent Zachovat průhlednost.
 * @param[out] out_len Délka PNG; nesmí být NULL. @param[out] out_w Šířka; smí být NULL.
 * @param[out] out_h Výška; smí být NULL.
 * @return PNG (uvolnit g_free()), NULL při chybě. @note Nevolá ImGui.
 */
uint8_t *pv_txe_png(const st_PCG_SNAPSHOT *snap, const st_PCG_SPRITE *s, unsigned scale, bool grid, bool transparent, size_t *out_len,
                    unsigned *out_w, unsigned *out_h);

/**
 * @brief Přejmenuje sprite; neplatné nebo použité jméno se nepřijme a stavový řádek to řekne.
 * @param i Index spritu. @param name Nové jméno; nesmí být NULL.
 * @return Výsledek pv_doc_rename(). @note Nevolá ImGui.
 */
bool pv_sprites_rename(int i, const char *name);

/**
 * @brief Smaže sprite (tělo potvrzení Delete Sprite, bez dotazu) a ukončí rozpracované úpravy jména.
 * @param i Index spritu (mimo rozsah = nic). @note Nevolá ImGui.
 */
void pv_sprites_delete(int i);

/**
 * @brief Zkopíruje sprite (Duplicate): kopie hned za něj, stane se aktivní.
 * @param i Index spritu.
 * @return Index kopie, -1 = mimo rozsah nebo plný seznam (nic se nezměnilo). @note Nevolá ImGui.
 */
int pv_sprites_duplicate(int i);

/* ================================================================
 * Otevřené dialogy (pro vrstvu MCP; hodnoty en_MCP_PCG_WIN_DIALOG)
 * ================================================================ */

/**
 * @brief Otevřený (nebo k otevření připravený) dialog projektu.
 * @return MCP_PCG_WIN_DIALOG_PROJECT_REPLACE, _PROJECT_DISCARD, _PROJECT_ERROR, _FILE_DIALOG
 *         (požadavek na souborový dialog Open / Save project), nebo _NONE. @note Nevolá ImGui.
 */
int pv_project_dialog(void);

/** @brief Je otevřený (nebo k otevření připravený) modál Write to Machine? @note Nevolá ImGui. */
bool pv_edit_write_dialog_open(void);

/**
 * @brief Otevřený (nebo k otevření připravený) dialog sady znaků.
 * @return MCP_PCG_WIN_DIALOG_SAVE_CHARACTERS, _LOAD_CHARACTERS, _LOAD_FAILED, _FILE_DIALOG
 *         (požadavek na souborový dialog Load characters), nebo _NONE. @note Nevolá ImGui.
 */
int pv_files_dialog(void);

/**
 * @brief Otevřený (nebo k otevření připravený) dialog záložky Sprites.
 * @return MCP_PCG_WIN_DIALOG_EXPORT, _NEW_SPRITE, _DELETE_SPRITE, nebo _NONE. @note Nevolá ImGui.
 */
int pv_sprites_dialog(void);

/** @brief Vrátí stav záložky Screen do výchozího stavu (výběr buněk, kotva, mezipaměti); texturu neruší. */
void pv_screen_reset(void);

/** @brief Zruší texturu mapy a zneplatní její obsah (pcg_view_ui_release()). */
void pv_screen_release(void);

/**
 * @brief Řada 2 lišty záložky Screen: Zoom, Layers, Palette, Show (Grid, PCG cells) a vpravo Grab from screen.
 * @param snap Snímek; nesmí být NULL.
 */
void pv_screen_toolbar_row2(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Levá část záložky Screen: pruh upozornění a mapa obrazovky.
 * @param snap Snímek; nesmí být NULL (při neplatném se kreslí jen pruh).
 * @return Číslo zobrazeného pruhu upozornění (pv_notice()).
 * @pre Uvnitř podřízeného okna levé části.
 */
int pv_screen_left(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Pravý sloupec záložky Screen: karty CELL, CHARACTERS (zmenšený arch) a CHARACTER.
 * @param snap   Platný snímek; nesmí být NULL.
 * @param l      Sestavené rozvržení archu; nesmí být NULL.
 * @param colors Barvy indexů archu (pohled a paleta z voleb).
 * @pre Uvnitř podřízeného okna pravého sloupce.
 */
void pv_screen_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4]);

/**
 * @brief Text středu stavového řádku záložky Screen: buňka pod myší, jinak aktivní buňka.
 * @param snap Snímek; nesmí být NULL.
 * @param[out] buf  Výstup ("x 17  y 12  PCG 0x04C"); prázdný při neplatném snímku.
 * @param size Velikost výstupu.
 */
void pv_screen_status_mid(const st_PCG_SNAPSHOT *snap, char *buf, size_t size);

/**
 * @brief Karta CHARACTERS: zmenšený arch (tatáž textura jako záložka Characters) ve zvětšení 1x.
 *
 * Klik vybere znak (pv_select_code()), Shift + klik rozšíří výběr (kurzor na znak, kotva zůstane); tažení znaku pustí jeho kód (payload @ref PCG_DND_CODE,
 * `int`) třeba na buňku náhledu spritu; pravý klik otevře nabídku s breakpointem na zápis do znaku. Arch širší než karta se roluje vodorovně, výška karty
 * je nejvýš 256 logických px se svislým rolováním. Bez hlaviček os.
 *
 * @param snap   Platný snímek; nesmí být NULL.
 * @param l      Sestavené rozvržení archu; nesmí být NULL.
 * @param colors Barvy indexů archu.
 * @pre Uvnitř pravého sloupce.
 */
void pv_card_mini_sheet(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4]);

/** @brief Typ payloadu ImGui pro tažení kódu znaku (data: `int` kód 0 až 3FFh). */
#define PCG_DND_CODE "PCG_CODE"

/**
 * @brief Zahodí historii snímků: předchozí kopii rovin a značky změn (po dalším snímku je `Changed: 0`).
 *
 * Volá ji zavření okna a přepnutí režimu Live / Project (jinak by se celý rozdíl mezi
 * daty stroje a projektu ukázal jako změna). Textury neruší.
 */
void pv_history_reset(void);

/* ================================================================
 * Dokument: sprity a projekt (pcg_view_project.cpp)
 * ================================================================ */

/** @brief Vyprázdní dokument (žádné sprity, žádný aktivní, bez neuložené změny) a vrátí okno do režimu Live. */
void pv_project_reset(void);

/** @brief Je okno v režimu Project (ukazuje data projektu místo stroje)? */
bool pv_project_mode(void);

/** @brief Nese načtený projekt obsah VRAM (obrazovku)? Mimo režim Project false. */
bool pv_project_has_screen(void);

/** @brief Jméno souboru projektu bez cesty (pro pruh upozornění); prázdné mimo režim Project. */
const char *pv_project_name(void);

/**
 * @brief Snímek, ze kterého tělo kreslí: v režimu Live snímek stroje, v režimu Project snímek projektu.
 *
 * Snímek projektu nese roviny, paletu, port 0F0h a VRAM projektu (bez obrazovky nulovou);
 * tabulku barev a CG-ROM přebírá ze snímku stroje (vlastnost displeje a ROM, ne dat), když
 * je platný. Snímek projektu je vždy platný.
 *
 * @param live Snímek stroje od lepidla; nesmí být NULL.
 * @return @p live, nebo ukazatel na statický snímek projektu (platí do další změny projektu).
 */
const st_PCG_SNAPSHOT *pv_effective_snap(const st_PCG_SNAPSHOT *live);

/**
 * @brief Back to Live: režim Live, historie snímků zahozená, rozvržení archu Live vrácené.
 *
 * Rozvržení (šířka a úseky), které arch měl před prvním Open project..., se vrátí na arch
 * (pv_layout_apply()); změny rozvržení v režimu Project se tím zahodí. Sprity zůstanou.
 * Neuložené změny znaků projektu se zahodí (příznak pv_project_planes_dirty() se vynuluje)
 * a zásobník undo režimu Project se vyprázdní (pv_edit_project_undo_clear()).
 */
void pv_project_back_to_live(void);

/**
 * @brief Back to Live z lišty nebo z pruhu: s neuloženými změnami znaků projektu se nejdřív zeptá.
 *
 * Bez změn znaků (pv_project_planes_dirty() je false) přepne hned (pv_project_back_to_live()).
 * Jinak otevře potvrzení `Discard the changes to the project characters?` s destruktivním
 * tlačítkem Discard (kreslí ho pv_project_dialogs()); přepne se až po potvrzení.
 */
void pv_project_back_to_live_request(void);

/**
 * @brief Zapíše bajty znaků do rovin snímku projektu (cíl editace v režimu Project).
 *
 * Zkopíruje 24 bajtů každého znaku z množiny z @p plane do rovin projektu, nastaví příznak
 * neuložených změn znaků (pv_project_planes_dirty()) a označí dokument jako změněný
 * (pv_doc_touch()). Prázdná množina nic nezmění. Mimo režim Project nedělá nic.
 *
 * @param plane Roviny se zdrojovými bajty (pracovní kopie editoru); nesmí být NULL.
 * @param chars Znaky k zápisu; nesmí být NULL.
 */
void pv_project_set_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars);

/**
 * @brief Má projekt neuložené změny znaků (od načtení nebo uložení)?
 * @return true = editace v režimu Project změnila roviny projektu a projekt se od té doby neuložil.
 *         Mimo režim Project false.
 */
bool pv_project_planes_dirty(void);

/**
 * @brief Rozvržení Live zapamatované při přechodu do režimu Project.
 * @param[out] out Rozvržení; nesmí být NULL. Zapíše se jen při návratu true.
 * @return true = okno je v režimu Project a rozvržení Live je zapamatované; false = jinak.
 */
bool pv_project_live_layout(st_PCG_VIEW_LAYOUT *out);

/** @brief Open project...: potvrzení při neuložených spritech nebo změnách znaků projektu, pak souborový dialog (při příštím kreslení). */
void pv_project_open_request(void);

/** @brief Save project...: souborový dialog (při příštím kreslení). */
void pv_project_save_request(void);

/**
 * @brief Otevře projekt z textu (cesta Open project... po přečtení souboru).
 *
 * Když má dokument neuloženou změnu a aspoň jeden sprite, nebo má otevřený projekt neuložené
 * změny znaků (pv_project_planes_dirty()), text se odloží a otevře se potvrzení nahrazení;
 * projekt se načte po potvrzení (pv_project_dialogs()).
 * Úspěch: sprity z projektu (aktivní první), rozvržení archu ze `sheet` (při přechodu z režimu
 * Live si okno nejdřív zapamatuje rozvržení Live, pv_project_live_layout()), režim Project,
 * dokument bez neuložené změny, znaky bez neuložené změny, zásobník undo režimu Project prázdný,
 * historie snímků zahozená, zmrazení vypnuté. Neplatný `sheet`
 * ohlásí stavový řádek. Chyba otevře modál s důvodem a nic nezmění.
 *
 * @param text Text JSON; nesmí být NULL.
 * @param len  Délka textu.
 * @param name Jméno souboru bez cesty (pro pruh upozornění a modál chyby).
 * @return en_PCG_PROJECT_ERR, nebo -1 = čeká se na potvrzení.
 */
int pv_project_open_text(const char *text, size_t len, const char *name);

/**
 * @brief Složí text projektu z dat, která okno ukazuje.
 *
 * Roviny, paleta, port 0F0h a VRAM snímku (obrazovka vždy), rozvržení archu, které okno
 * ukazuje (pv_layout_current(); v režimu Project tedy rozvržení projektu), a všechny sprity
 * dokumentu.
 *
 * @param snap Snímek, který okno ukazuje (pv_effective_snap()); nesmí být NULL.
 * @return JSON (uvolnit g_free()), NULL při neplatném snímku nebo chybě generátoru.
 */
char *pv_project_save_text(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Dialogy projektu: potvrzení nahrazení spritů, souborové dialogy Open a Save a modál chyby.
 * @param snap Snímek, který okno ukazuje (pro Save); nesmí být NULL.
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void pv_project_dialogs(const st_PCG_SNAPSHOT *snap);

/** @brief Počet spritů v dokumentu (nejvýš @ref PCG_SPRITES_MAX). */
unsigned pv_doc_count(void);

/**
 * @brief Sprite dokumentu.
 * @param i Index.
 * @return Ukazatel do dokumentu (platí do další změny seznamu); NULL mimo rozsah. Kdo sprite
 *         přes ukazatel změní, zavolá pv_doc_touch().
 */
st_PCG_SPRITE *pv_doc_get(int i);

/** @brief Index aktivního spritu, -1 = žádný (prázdný seznam). */
int pv_doc_active(void);

/** @brief Nastaví aktivní sprite; index mimo rozsah se nepřijme. */
void pv_doc_set_active(int i);

/** @brief Má dokument změnu od posledního uložení nebo načtení projektu? */
bool pv_doc_dirty(void);

/** @brief Označí dokument jako změněný (po změně spritu přes pv_doc_get()). */
void pv_doc_touch(void);

/**
 * @brief Přidá sprite na konec seznamu.
 * @param s Platný sprite; jméno se při kolizi doplní o `_2`, `_3`, ... (zkrácené na 31 bajtů).
 * @return Index nového spritu, -1 = seznam je plný (@ref PCG_SPRITES_MAX).
 * @post Dokument je změněný; aktivní sprite se nemění.
 */
int pv_doc_add(const st_PCG_SPRITE *s);

/**
 * @brief Odebere sprite.
 * @param i Index.
 * @return false = index mimo rozsah.
 * @post Aktivní zůstane týž sprite; byl-li odebrán, stane se aktivním následující (poslední,
 *       když byl odebrán poslední; -1 u prázdného seznamu).
 */
bool pv_doc_remove(int i);

/**
 * @brief Zkopíruje sprite a vloží kopii hned za něj.
 * @param i Index.
 * @return Index kopie, -1 = mimo rozsah nebo plný seznam. Jméno kopie `<jméno>_copy`, při
 *         kolizi `_2`, `_3`, ...
 */
int pv_doc_duplicate(int i);

/**
 * @brief Posune sprite v seznamu.
 * @param i     Index.
 * @param delta Posun (-1 nahoru, +1 dolů).
 * @return false = cíl mimo seznam; aktivní sprite jde se svým řádkem.
 */
bool pv_doc_move(int i, int delta);

/**
 * @brief Přejmenuje sprite.
 * @param i    Index.
 * @param name Nové jméno.
 * @return false = index mimo rozsah, neplatné jméno (mz1500_pcg_sprite_name_valid()) nebo jméno
 *         jiného spritu (jména jsou jedinečná); sprite se pak nemění.
 */
bool pv_doc_rename(int i, const char *name);

/**
 * @brief První nepoužité jméno `<prefix>_1`, `<prefix>_2`, ...
 * @param prefix Předpona (platné jméno, např. "sprite").
 * @param[out] out Výstup; nesmí být NULL.
 * @param size Velikost výstupu (@ref PCG_SPRITE_NAME_MAX stačí).
 */
void pv_doc_unique_name(const char *prefix, char *out, size_t size);

/* ================================================================
 * Záložka Sprites (pcg_view_sprites.cpp)
 * ================================================================ */

/** @brief Vrátí stav záložky Sprites do výchozího stavu (kurzor buňky, úpravy, dialogy); texturu neruší. */
void pv_sprites_reset(void);

/** @brief Zruší texturu náhledu spritu (pcg_view_ui_release()). */
void pv_sprites_release(void);

/**
 * @brief Nový sprite v dokumentu: stane se aktivním a okno přepne na záložku Sprites.
 * @param s Platný sprite (jméno se při kolizi upraví).
 * @return Index, -1 = seznam je plný (pak zpráva ve stavovém řádku).
 */
int pv_sprites_add_and_show(const st_PCG_SPRITE *s);

/** @brief Řada 2 lišty záložky Sprites: Zoom, View, Palette. */
void pv_sprites_toolbar_row2(void);

/**
 * @brief Levá část záložky Sprites: pruh upozornění, seznam spritů a náhled aktivního spritu.
 * @param snap   Snímek; nesmí být NULL.
 * @param l      Sestavené rozvržení archu (aktivní znak pro Put character); nesmí být NULL.
 * @param colors Barvy indexů (pohled a paleta z voleb).
 * @return Číslo zobrazeného pruhu upozornění (pv_notice()).
 * @pre Uvnitř podřízeného okna levé části.
 */
int pv_sprites_left(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4]);

/**
 * @brief Pravý sloupec záložky Sprites: karty SPRITE, CHARACTERS a CHARACTER.
 * @param snap   Platný snímek; nesmí být NULL.
 * @param l      Sestavené rozvržení archu; nesmí být NULL.
 * @param colors Barvy indexů archu.
 */
void pv_sprites_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4]);

/**
 * @brief Text středu stavového řádku záložky Sprites: buňka spritu pod myší, jinak kurzor buňky.
 * @param[out] buf  Výstup; prázdný bez aktivního spritu.
 * @param size Velikost výstupu.
 */
void pv_sprites_status_mid(char *buf, size_t size);

/**
 * @brief Požádá o otevření dialogu Export (spritu nebo znaků) při příštím kreslení.
 * @param selection true = znaky výběru archu, false = aktivní sprite (bez aktivního spritu se nic nestane).
 */
void pv_text_export_open(bool selection);

/**
 * @brief Dialog Export spritu a znaků (modál a souborový dialog); volá se každý snímek uvnitř okna.
 *
 * Formáty ASM by character, ASM by plane, Hex (24 bytes per character) a u spritu PNG image.
 * Copy dá text do schránky, Save... ho po souborovém dialogu zapíše (pv_export_write_file()).
 * Data se berou ze snímku, který okno ukazuje, ve chvíli Copy nebo zápisu.
 *
 * @param snap Snímek (při neplatném se nic nekopíruje ani nezapisuje); nesmí být NULL.
 * @param l    Sestavené rozvržení archu (kódy výběru); nesmí být NULL.
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void pv_text_export_dialogs(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/* ================================================================
 * Editace znaků (pcg_view_edit.cpp)
 * ================================================================ */

/**
 * @brief Vrátí editor do výchozího stavu: oba zásobníky undo prázdné, schránka okna prázdná, žádný
 *        rozpracovaný tah, modál Write to Machine zavřený (test; zavření okna zásobníky ani schránku nemaže).
 */
void pv_edit_reset(void);

/** @brief Vyprázdní zásobník undo režimu Project (Open project, Back to Live). */
void pv_edit_project_undo_clear(void);

/**
 * @brief Je editace zakázaná?
 *
 * Zakázaná je při neplatném snímku a v režimu Live při zmrazeném pohledu (zápis by šel do
 * stroje, který okno právě neukazuje).
 *
 * @param snap Snímek, který okno ukazuje (pv_effective_snap()); nesmí být NULL.
 * @return true = nástroje a klávesy editace nic nedělají.
 */
bool pv_edit_blocked(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Dokončí jednorázovou operaci editace: zápis do cíle a jeden krok undo.
 *
 * Cíl podle režimu: Live = stroj (pcg_window_write_chars(), jeden příkaz fronty, obraz se
 * překreslí), Project = roviny projektu (pv_project_set_chars()). Po úspěšném zápisu vloží
 * krok do zásobníku aktivního režimu (mz1500_pcg_undo_push(), jen znaky, které se skutečně
 * změnily). Neúspěch zápisu do stroje = žádný krok undo a ve stavovém řádku
 * `Writing to the machine failed.` (UI_STATUS_ERROR).
 *
 * @param before Roviny před operací; nesmí být NULL.
 * @param after  Roviny po operaci; nesmí být NULL.
 * @param changed Znaky, které operace změnila; prázdná množina = nic se nestane (true).
 * @param label  Popis kroku pro undo (nepřeložený text z N_(), statický); smí být NULL.
 * @return true = zapsáno (nebo nebylo co).
 * @pre UI vlákno; v režimu Live blokuje do zpracování příkazu vláknem emulace.
 */
bool pv_edit_commit(const uint8_t before[3][MZ1500_PCG_PLANE_SIZE], const uint8_t after[3][MZ1500_PCG_PLANE_SIZE],
                    const st_PCG_EDIT_SET *changed, const char *label);

/** @brief Ukazatel na tři roviny (první rozměr pole `uint8_t [3][MZ1500_PCG_PLANE_SIZE]`). */
typedef uint8_t (*pv_plane_ptr)[MZ1500_PCG_PLANE_SIZE];

/**
 * @brief Začne jednorázovou operaci editace mimo modul editoru (načtení sady znaků).
 *
 * Roviny před operací i pracovní kopie se nastaví na roviny snímku; volající změní pracovní
 * kopii a dokončí operaci pv_edit_op_commit().
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @return Pracovní kopie rovin (statická, platí do další operace editoru); NULL = editace je
 *         zakázaná (pv_edit_blocked()) nebo na plátně probíhá tah či tažení tvaru.
 */
pv_plane_ptr pv_edit_op_begin(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Dokončí operaci z pv_edit_op_begin() jako pv_edit_commit() (zápis do cíle a jeden krok undo).
 * @param changed Znaky, které operace změnila; nesmí být NULL.
 * @param label   Popis kroku pro undo (N_()).
 * @return true = zapsáno (nebo nebylo co); false = zápis do stroje selhal.
 * @pre Předtím uspěl pv_edit_op_begin() a mezi tím neproběhla jiná operace editoru.
 */
bool pv_edit_op_commit(const st_PCG_EDIT_SET *changed, const char *label);

/**
 * @brief Undo, nebo redo v zásobníku aktivního režimu.
 *
 * Pracovní kopie = roviny snímku, který okno ukazuje; mz1500_pcg_undo_apply() do ní zapíše
 * bajty kroku, ty se zapíšou do cíle režimu (Live: znaky jedním příkazem) a teprve po úspěšném
 * zápisu znaků se zásobník posune (mz1500_pcg_undo_step()). Nese-li krok paletu (jen Write to
 * machine v zásobníku Live), zapíše se po posunu přes port 0F1h; její selhání ohlásí stavový
 * řádek chybou, zásobník ale zůstane posunutý, protože znaky už ve stroji jsou (paleta stroje pak
 * může být zapsaná jen zčásti). Selže-li zápis znaků, nezmění se nic. V režimu Live se před
 * zápisem spočítá, kolik znaků kroku mezitím změnil program (mz1500_pcg_undo_conflicts()); krok se
 * provede i tak a stavový řádek varuje.
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL. Při zakázané editaci nic.
 * @param redo false = undo, true = redo.
 * @param[out] conflicts Počet znaků kroku, které mezitím změnil program (jen Live; 0 v režimu
 *                       Project); smí být NULL.
 * @return PV_EDIT_OK; PV_EDIT_BLOCKED, PV_EDIT_BUSY (tah na plátně), PV_EDIT_NO_STEP (zásobník
 *         prázdný) a PV_EDIT_WRITE_FAILED nic nezmění; PV_EDIT_PAL_FAILED = znaky zapsané
 *         a zásobník posunutý, paleta ne.
 * @note Nevolá ImGui (zprávy jen do stavového řádku); vlákno UI.
 */
en_PV_EDIT_RES pv_edit_undo(const st_PCG_SNAPSHOT *snap, bool redo, unsigned *conflicts);

/**
 * @brief Smí se teď spustit jednorázová úprava?
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @return true = editace povolená (pv_edit_blocked() je false) a na plátně neprobíhá tah ani
 *         tažení tvaru.
 * @note Nevolá ImGui.
 */
bool pv_edit_ready_for(const st_PCG_SNAPSHOT *snap);

/**
 * @brief Geometrická úprava výběru jako jedné plochy (zrcadlo, otočení, posun o bod s rotací); jeden krok undo.
 *
 * Výběr větší než 8 x 8 znaků, výběr bez znaků a otočení nečtvercového výběru ohlásí stavový
 * řádek a nic nezmění. Cíl zápisu podle režimu (pv_edit_commit()).
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 * @param op   Úprava.
 * @param[out] changed Počet změněných znaků (0 = nebylo co měnit nebo chyba); smí být NULL.
 * @return PV_EDIT_OK, PV_EDIT_BLOCKED, PV_EDIT_BUSY, PV_EDIT_SEL_TOO_LARGE, PV_EDIT_SEL_NO_CHARS,
 *         PV_EDIT_NOT_SQUARE, nebo PV_EDIT_WRITE_FAILED (nic se nezapsalo, krok undo nevznikl).
 * @note Nevolá ImGui; vlákno UI; v režimu Live blokuje do zpracování zápisu vláknem emulace.
 */
en_PV_EDIT_RES pv_edit_transform(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, en_PCG_EDIT_XFORM op, unsigned *changed);

/**
 * @brief Inverze vybraných rovin všech znaků výběru (bajty `^= 0xFF`); jeden krok undo.
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 * @param mask Roviny: bit 0 modrá, bit 1 červená, bit 2 zelená (0 = nic, PV_EDIT_OK bez změny).
 * @param[out] changed Počet změněných znaků; smí být NULL.
 * @return PV_EDIT_OK, PV_EDIT_BLOCKED, PV_EDIT_BUSY, PV_EDIT_SEL_NO_CHARS (bez zprávy), nebo
 *         PV_EDIT_WRITE_FAILED.
 * @note Nevolá ImGui; vlákno UI.
 */
en_PV_EDIT_RES pv_edit_invert(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned mask, unsigned *changed);

/**
 * @brief Prohodí bajty dvou znaků výběru; jeden krok undo.
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 * @param[out] changed Počet změněných znaků; smí být NULL.
 * @return PV_EDIT_OK, PV_EDIT_BLOCKED, PV_EDIT_BUSY, PV_EDIT_NEED_TWO (výběr nemá právě dva
 *         znaky; zpráva ve stavovém řádku), nebo PV_EDIT_WRITE_FAILED.
 * @note Nevolá ImGui; vlákno UI.
 */
en_PV_EDIT_RES pv_edit_swap(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned *changed);

/**
 * @brief Delete: vymaže všechny znaky výběru archu (jeden krok undo).
 *
 * Nekontroluje pv_edit_ready_for() (dělá to volající: klávesa, tlačítko, vrstva MCP).
 *
 * @param snap Snímek, který okno ukazuje (platný, editace povolená); nesmí být NULL.
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 * @param[out] changed Počet změněných znaků; smí být NULL.
 * @return PV_EDIT_OK, PV_EDIT_SEL_NO_CHARS (výběr jen z prázdných míst, bez zprávy), nebo
 *         PV_EDIT_WRITE_FAILED.
 * @note Nevolá ImGui; vlákno UI.
 */
en_PV_EDIT_RES pv_edit_clear_selection(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned *changed);

/**
 * @brief Write to machine: zapíše odlišné znaky projektu (a volitelně jeho paletu) do stroje a vloží krok do zásobníku Live.
 *
 * Krok undo nese znaky, když se zapsaly, a paletu, když se zapsala i ona; při neúspěchu
 * zápisu znaků se krok nevloží. Úspěch ohlásí stavový řádek (`Wrote %u characters to the machine.`).
 *
 * @param live     Platný snímek stroje; nesmí být NULL.
 * @param project  Snímek projektu; nesmí být NULL.
 * @param with_pal Zapsat i paletu.
 * @param[out] written     Počet zapsaných znaků (0 při chybě); smí být NULL.
 * @param[out] pal_written Paleta se zapsala; smí být NULL.
 * @return PV_EDIT_OK, PV_EDIT_WRITE_FAILED (nic se nezapsalo), nebo PV_EDIT_PAL_FAILED (znaky
 *         zapsané, krok undo bez palety, paleta stroje může být zapsaná jen zčásti).
 * @pre Okno je v režimu Project (kontroluje volající). @note Nevolá ImGui; vlákno UI.
 */
en_PV_EDIT_RES pv_edit_write_machine(const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *project, bool with_pal, unsigned *written,
                                     bool *pal_written);

/**
 * @brief Copy bytes: text s bajty tří rovin všech znaků výběru (řádek `04C: B .. | R .. | G ..`) do schránky systému.
 * @param snap Platný snímek; nesmí být NULL.
 * @param a    Sestavené rozvržení archu; nesmí být NULL.
 */
void pv_copy_bytes(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a);

/**
 * @brief Zkopíruje obdélník výběru archu (znaky i prázdná místa) do schránky okna.
 *
 * Schránka okna je jedna, společná pro režim Live i Project, a neukládá se; vkládá se Ctrl+V
 * nebo tlačítkem vložení. Kopie čte snímek, který okno ukazuje (i zmrazený). Výběr s víc než
 * PCG_EDIT_CLIP_MAX pozicemi schránku nezmění a stavový řádek to ohlásí.
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL (při neplatném nic).
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 */
void pv_edit_copy(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Klávesy editace v záložce Characters.
 *
 * Oba pohledy: Ctrl+Z (undo), Ctrl+Y a Ctrl+Shift+Z (redo), Delete (vymazání znaků výběru),
 * Ctrl+V (vložení schránky okna od levého horního rohu výběru), Ctrl+I (inverze rovin podle
 * `opts.inv_mask`), H, V, R (zrcadlo vodorovně, svisle, otočení po směru hodinových ručiček;
 * jen výběr do 8 x 8 znaků, otočení jen čtvercový). Pohled Canvas navíc: Ctrl+C (Copy bytes
 * a kopie do schránky okna; v pohledu Sheet ji vyřizuje arch při fokusu), Ctrl + šipky (posun
 * obsahu plátna o bod s rotací), šipky (se Shift rozšíření výběru), nástroje B, E, G, U, L, I,
 * X (prohození barev A a B) a číslice 0 až 7 (i numerické; barva A, se Shift barva B).
 *
 * Platí, když má fokus okno PCG Editor (kořen i vnořená okna), žádný prvek není aktivní,
 * minulý snímek nebyl otevřený popup a neprobíhá tah ani tažení tvaru na plátně. Při zakázané
 * editaci platí jen šipky plátna a Ctrl+C. Každá úprava je jeden krok undo; úpravu, kterou
 * výběr nedovolí, ohlásí stavový řádek. Vyřízená klávesa se zamkne (ui_window_key_consume()).
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param l    Sestavené rozvržení archu (znaky výběru); nesmí být NULL.
 * @pre Uvnitř okna PCG Editor (mezi ui_window_begin() a ui_window_end()).
 */
void pv_edit_keys(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Zapíše znaky rozpracovaného tahu do cíle (jednou za snímek UI, na konci kreslení okna).
 *
 * Live: pcg_window_write_chars() s množinou znaků změněných od minulého zápisu; neúspěch tah
 * ukončí a ohlásí chybu ve stavovém řádku. Krok undo pak pokryje jen znaky, které se zapsaly,
 * a to ve stavu po posledním úspěšném zápisu (body nezapsané dávky v něm nejsou; příkaz fronty
 * při chybě nezapíše nic). Další pohyb s drženým tlačítkem nekreslí, nové tažení začne až po
 * puštění tlačítka. Project: pv_project_set_chars(). Bez rozpracovaného tahu nic.
 *
 * Když se plátno v tomto snímku nekreslilo a na plátně probíhá tažení (přepnutí pohledu nebo
 * záložky, zavřené okno během tahu), tažení skončí: náhled tvaru se zahodí, rozpracovaný tah
 * se dokončí (zbytek se zapíše a vznikne jeden krok undo). Stav tažení se vynuluje dřív, než
 * se tah dokončí, takže vnořené volání z dokončení tahu skončí normální cestou zápisu.
 */
void pv_edit_flush(void);

/**
 * @brief Přepínač pohledu záložky Characters `Sheet | Canvas` (začátek řady 2 v obou pohledech).
 * @return true = pohled se změnil.
 */
bool pv_chars_view_switch(void);

/**
 * @brief Řada 2 lišty v pohledu Canvas: přepínač pohledu, nástroje, transformace, schránka, undo a redo,
 *        Zoom, Grid, Palette.
 *
 * Skupiny se zalamují jako v pohledu Sheet (pv_group_place()). Nástroje jsou přepínače jedné
 * volby (`opts.cnv_tool`). Transformace: zrcadla, otočení (jen čtvercové plátno), posun o bod
 * do čtyř stran, inverze (nabídka se třemi rovinami a tlačítkem Invert; volba se uloží do
 * `opts.inv_mask`), vymazání, prohození (jen výběr se dvěma znaky); schránka: kopie (jako
 * Ctrl+C) a vložení. Při zakázané editaci jsou nástroje a úpravy zakázané s bublinou
 * `Unfreeze the view to edit.`; nástroje a geometrické úpravy také bez plátna (výběr větší
 * než 8 x 8 nebo bez znaků).
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param l    Sestavené rozvržení archu (znaky výběru); nesmí být NULL.
 */
void pv_canvas_toolbar_row2(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Levá část pohledu Canvas: pruh upozornění a plátno výběru archu.
 *
 * Plátno je výběr archu (mz1500_pcg_edit_canvas_from_sheet()) nejvýš 8 x 8 znaků: body jako
 * čtverce (zvětšení `opts.cnv_zoom`, Fit = největší celý počet px na bod, nejvýš 64), mřížka
 * bodů od 6 px (`opts.cnv_grid`), hranice znaků vždy, prázdná místa archu barvou karty, kód
 * znaku v rohu od 48 px na znak, obrys bodu pod myší. Barvy podle volby palety okna (pohled
 * Color). Myš: levé tlačítko barva A, pravé barva B, guma index 0, Ctrl + klik = kapátko;
 * tužka a guma kreslí tahem (zápis jednou za snímek, pv_edit_flush(), jeden krok undo po
 * puštění), obdélník a čára ukazují při tažení náhled a zapíší se po puštění (Esc náhled zruší),
 * výplň a kapátko klikem. Ctrl + kolečko mění `opts.cnv_zoom` o 1.
 *
 * @param snap Snímek, který okno ukazuje; nesmí být NULL (při neplatném se kreslí jen pruh).
 * @param l    Sestavené rozvržení archu; nesmí být NULL.
 * @return Číslo zobrazeného pruhu upozornění (pv_notice()).
 * @pre Uvnitř podřízeného okna levé části.
 */
int pv_canvas_left(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l);

/**
 * @brief Pravý sloupec pohledu Canvas: karty COLORS (barvy A a B), CHARACTERS (zmenšený arch) a CHARACTER.
 * @param snap   Platný snímek; nesmí být NULL.
 * @param l      Sestavené rozvržení archu; nesmí být NULL.
 * @param colors Barvy indexů archu (zmenšený arch).
 * @pre Uvnitř podřízeného okna pravého sloupce.
 */
void pv_canvas_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4]);

/**
 * @brief Text středu stavového řádku v pohledu Canvas: bod pod myší (`x 12  y 5  0x04D  index 6`).
 * @param snap Snímek, který okno ukazuje; nesmí být NULL.
 * @param[out] buf  Výstup; prázdný, když myš není nad bodem plátna.
 * @param size Velikost výstupu.
 */
void pv_canvas_status_mid(const st_PCG_SNAPSHOT *snap, char *buf, size_t size);

/**
 * @brief Probíhá na plátně tah nebo tažení tvaru?
 *
 * Tělo pak Esc nepoužije k zavření okna (zruší náhled tvaru) a klávesy editace nevyřizuje.
 *
 * @return true = tlačítko myši drží rozpracovanou operaci plátna.
 */
bool pv_canvas_busy(void);

/** @brief Write to machine...: otevře modál Write to Machine při příštím kreslení (jen v režimu Project). */
void pv_edit_write_request(void);

/**
 * @brief Modál Write to Machine; volá se každý snímek uvnitř okna.
 *
 * Text s počtem znaků projektu, které se liší od stroje, zaškrtávací pole
 * `Also write the palette (port 0xF1)` (při každém otevření vypnuté), Cancel / Write. Write
 * zapíše odlišné znaky projektu do stroje (pcg_window_write_chars()), volitelně paletu projektu
 * (pcg_window_write_palette()) a vloží jeden krok do zásobníku undo režimu Live (s paletou,
 * když se zapsala). Výsledek ohlásí stavový řádek.
 *
 * @param live Snímek stroje od lepidla; nesmí být NULL (při neplatném se nic nezapíše).
 * @param snap Snímek, který okno ukazuje (v režimu Project snímek projektu); nesmí být NULL.
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void pv_edit_dialogs(const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *snap);

/**
 * @brief Počet kroků undo (nebo redo) v zásobníku aktivního režimu.
 * @param redo false = undo, true = redo.
 * @return Počet kroků.
 */
unsigned pv_edit_undo_count(bool redo);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Zapamatuje si snímek posledního kreslení (pcg_view_ui_test_char()) a vyplní stav editoru do háčků testu.
 * @param snap Snímek, který okno ukazuje; ukazatel musí platit do dalšího kreslení.
 */
void pv_edit_test_state(const st_PCG_SNAPSHOT *snap);

/**
 * @brief [test] Snímek, který okno ukazovalo v posledním kreslení.
 * @return Ukazatel z pv_edit_test_state(); NULL, dokud okno nekreslilo.
 */
const st_PCG_SNAPSHOT *pv_edit_test_snap(void);
#endif

/* ================================================================
 * Sada znaků v souboru (pcg_view_files.cpp)
 * ================================================================ */

/** @brief Load characters...: otevře souborový dialog (nebo v testu nic) při příštím kreslení. */
void pv_files_load_request(void);

/** @brief Save characters...: otevře modál Save Characters při příštím kreslení. */
void pv_files_save_request(void);

/**
 * @brief Modály Save Characters, Load Characters a Load Failed a souborové dialogy sady znaků; volá se každý snímek uvnitř okna.
 *
 * Save Characters: Format (BIN po rovinách, BIN po znacích, PNG archu), u BIN From a Count, u PNG
 * Palette s varováním, když by obrázek nešel načíst zpět; Save... otevře souborový dialog
 * a zapíše soubor (pv_export_write_file()). Data jsou roviny snímku @p snap.
 *
 * Load Characters (po výběru souboru nejvýš 4 MB): jméno a velikost souboru, u BIN Format
 * a From, u PNG Palette; Load načte sadu do aktivního režimu jako jeden krok undo (Live = stroj,
 * Project = projekt). Chyba načtení otevře modál Load Failed s důvodem.
 *
 * @param snap Snímek, který okno ukazuje (pv_effective_snap()); nesmí být NULL.
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void pv_files_dialogs(const st_PCG_SNAPSHOT *snap);

/** @brief Zavře modály sady znaků a uvolní načtená data (test; v aplikaci se nevolá). */
void pv_files_reset(void);

#endif /* PCG_VIEW_INTERNAL_H */
