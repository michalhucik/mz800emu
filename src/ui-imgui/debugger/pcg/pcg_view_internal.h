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

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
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
 * @pre UI vlákno; blokuje do zpracování příkazu vláknem emulace (s časovým limitem).
 */
void pv_bp_create(const st_PCG_BP_SPEC *spec);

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
 */
void pv_edit_undo(const st_PCG_SNAPSHOT *snap, bool redo);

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
