/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_view_internal.h
 * @brief Sdílený stav a pomocníci těla okna Character Generator pro soubory těla (jen C++).
 *
 * Tělo okna je rozdělené do několika souborů (`cg_view_ui.cpp` rám, lišta a stavový řádek,
 * další `cg_view_*.cpp`). Tato hlavička je jen pro ně: stav těla (@ref st_CG_VIEW_UI, jediná
 * instance v `cg_view_ui.cpp`, přístup přes cv_ui()) a pomocníci. Veřejné rozhraní okna je
 * v `cg_view_ui.h`.
 *
 * Soubory, které hlavičku vkládají, se překládají jen pod
 * `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 */

#ifndef CG_VIEW_INTERNAL_H
#define CG_VIEW_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "libs/imgui/imgui.h"

#include "emulator/debugger/cg/cg_edit.h"
#include "emulator/debugger/cg/cg_glyph.h"
#include "emulator/debugger/cg/cg_screen.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/uikit/ui_widgets.h"

/* ================================================================
 * Konstanty společné souborům těla
 * ================================================================ */

/** @brief Výchozí šířka okna v logických px. */
#define CG_WIN_W 1180.0f
/** @brief Výchozí výška okna v logických px. */
#define CG_WIN_H 760.0f
/** @brief Nejmenší šířka okna v logických px. */
#define CG_WIN_MIN_W 820.0f
/** @brief Nejmenší výška okna v logických px. */
#define CG_WIN_MIN_H 520.0f
/** @brief Šířka pravého sloupce karet v logických px. */
#define CG_RIGHT_W 360.0f
/** @brief Kolik snímků UI zůstane zpráva ve stavovém řádku (cv_status_message()). */
#define CG_STATUS_FRAMES 240
/** @brief Vnitřní okraj karty archu v logických px. */
#define CG_SHEET_PAD 8.0f
/** @brief Největší zoom, který volby Fit a Fit width použijí (ochrana proti obřím bodům u malého archu). */
#define CG_FIT_ZOOM_MAX 16
/** @brief Průhlednost černé, kterou se tlumí znaky shodné s CG-ROM (55 % = zůstane 45 % jasu). */
#define CG_DIM_ALPHA 0x8C

/* ================================================================
 * Textura a kotva zvětšení
 * ================================================================ */

/**
 * @brief Textura OpenGL archu.
 *
 * Invarianty: `tex == 0` znamená, že textura není vytvořená; při `tex != 0` platí `w`, `h`.
 * `failed == true` znamená, že glGenTextures() selhalo; textura se pak nezkouší znovu, dokud ji
 * cv_tex_release() nevynuluje. Vlastník: stav těla.
 */
typedef struct st_CV_TEX {
    unsigned tex;  /**< textura OpenGL (GLuint), 0 = není */
    unsigned w, h; /**< rozměr textury v bodech */
    bool failed;   /**< glGenTextures() selhalo, arch se nekreslí */
} st_CV_TEX;

/** @brief Formát dialogu Export (pořadí segmentů přepínače Format). */
typedef enum en_CV_EXPORT_FORMAT {
    CV_EXPORT_PNG = 0, /**< obrázek PNG (rozvržení, barvy, zvětšení a mřížka jako na obrazovce) */
    CV_EXPORT_ASM,     /**< zdroj ASM (cg_file_export_text(), CG_TEXT_ASM) */
    CV_EXPORT_HEX,     /**< hex text (cg_file_export_text(), CG_TEXT_HEX) */
} en_CV_EXPORT_FORMAT;

/** @brief Které znaky textový export vezme. */
typedef enum en_CV_EXPORT_TEXT_WHAT {
    CV_EXPORT_TEXT_SELECTION = 0, /**< znaky výběru po řádcích pozic, bez prázdných míst */
    CV_EXPORT_TEXT_SET,           /**< sada prvního znaku výběru (u jedné sady celý zdroj) */
    CV_EXPORT_TEXT_ALL,           /**< celý zdroj */
} en_CV_EXPORT_TEXT_WHAT;

/**
 * @brief Kotva zvětšení Ctrl + kolečkem: bod archu, který má po změně zvětšení zůstat pod kurzorem.
 *
 * Invarianty: při `pending == false` ostatní pole nemají význam.
 */
typedef struct st_CV_ZOOM_ANCHOR {
    bool pending; /**< při příštím kreslení srovnat rolování podle kotvy */
    float u, v;   /**< bod archu pod kurzorem v pozicích (i zlomek) */
    float vx, vy; /**< poloha kurzoru vůči levému hornímu rohu okna karty (px) */
} st_CV_ZOOM_ANCHOR;

/* ================================================================
 * Stav těla
 * ================================================================ */

/**
 * @brief Klíč dat, ke kterým patří předchozí kopie (změna klíče = kopie a značky se zahodí).
 *
 * Při jiném zdroji, posunu, pořadí bitů, počtu bajtů nebo regionu surového zdroje by se jinak
 * všechny znaky ukázaly jako změněné.
 */
typedef struct st_CV_DATA_KEY {
    int source;            /**< en_CG_SOURCE */
    unsigned bytes;        /**< počet bajtů zdroje */
    int order;             /**< en_CG_BITORDER */
    int region_kind;       /**< druh regionu zdroje */
    int region_sub_id;     /**< sub_id regionu zdroje */
    uint32_t region_offset; /**< posun zdroje v regionu */
} st_CV_DATA_KEY;

/**
 * @brief Stav těla okna (jediná instance, `cg_view_ui.cpp`; přístup cv_ui()).
 *
 * Výběr je obdélník **pozic** archu mezi kotvou (`anc_*`) a kurzorem (`cur_*`), včetně obou;
 * kurzor je aktivní pozice (klávesnice). Pozice se při změně rozvržení oříznou do archu.
 *
 * Invarianty: `n_blank`, `n_differs`, `n_changed` odpovídají polím `flags` a `changed_hold`
 * z posledního nezmrazeného kreslení; `prev_valid == false` znamená, že `prev` ještě nemá kopii
 * dat zdroje s klíčem `prev_key`; `changed_hold[i]` je počet snímků, po které ještě znak i nese
 * značku změny; `sheet_valid == false` vynutí nové vykreslení archu do textury.
 */
typedef struct st_CG_VIEW_UI {
    st_CG_VIEW_OPTS opts;               /**< volby ukládané do INI */
    bool frozen;                        /**< zmrazení pohledu (neukládá se) */
    uint8_t flags[CG_CHARS_MAX];        /**< příznaky CG_F_* znaků zobrazeného zdroje */
    uint8_t changed_hold[CG_CHARS_MAX]; /**< zbývající snímky značky změny (dohasínání) */
    uint8_t prev[CG_SRC_BYTES_MAX];     /**< data zobrazeného zdroje z minulého kreslení (pro Changed) */
    bool prev_valid;                    /**< `prev` obsahuje kopii pro `prev_key` */
    st_CV_DATA_KEY prev_key;            /**< klíč dat v `prev` */
    unsigned n_blank, n_differs, n_changed; /**< počty pro stavový řádek */
    unsigned chars;                     /**< počet znaků zobrazeného zdroje (0 = zdroj neplatí) */
    bool drawn_before;                  /**< tělo se už aspoň jednou kreslilo (`last_frame` platí) */
    int last_frame;                     /**< ImGui::GetFrameCount() posledního kreslení těla */
    char status_msg[320];               /**< zpráva stavového řádku (místo i pro dlouhé překlady v UTF-8) */
    en_UI_STATUS status_tone;           /**< tón zprávy */
    int status_frames;                  /**< zbývající snímky zprávy (0 = ukazují se počty) */
    unsigned anc_c, anc_r;              /**< kotva výběru (pozice) */
    unsigned cur_c, cur_r;              /**< kurzor výběru (aktivní pozice) */
    bool scroll_req;                    /**< při příštím kreslení odrolovat arch ke kurzoru */
    st_CV_ZOOM_ANCHOR sheet_anchor;     /**< kotva zvětšení archu Ctrl + kolečkem */
    uint32_t sheet_hash;                /**< otisk obsahu textury archu */
    bool sheet_valid;                   /**< textura archu odpovídá `sheet_hash` */
    st_CV_TEX tex;                      /**< textura archu */
    int hover;                          /**< znak pod myší (index ve zdroji), -1 = žádný */
    unsigned hover_c, hover_r;          /**< pozice pod myší (platí při `hover >= 0`) */
    unsigned visible_rows;              /**< kolik řádků archu je vidět (krok PgUp / PgDn), aspoň 1 */
    int zoom_px;                        /**< použité zvětšení archu (body obrazovky na bod znaku) */
    bool focus_char_field;              /**< při příštím kreslení dát fokus poli Character (Ctrl+G) */
    bool char_edit;                     /**< pole Character se právě upravuje (skok až po dokončení úpravy) */
    unsigned char_field_val;            /**< rozepsaná hodnota pole Character */
    bool width_custom;                  /**< volba šířky Custom (ukáže krokovač 4 až 64) */
    float group_w[17];                  /**< naměřené šířky skupin řady 2 lišty z minulého snímku (zalamování; index = skupina) */
    bool export_req;                    /**< otevřít dialog Export při příštím kreslení */
    bool export_open;                   /**< dialog Export je otevřený */
    int exp_format;                     /**< formát exportu (en_CV_EXPORT_FORMAT), výchozí PNG (neukládá se) */
    int exp_what;                       /**< PNG: co exportovat: 0 celý arch, 1 výběr (neukládá se) */
    int exp_scale;                      /**< PNG: zvětšení exportu 1 až 8, výchozí 2 (neukládá se) */
    bool exp_grid;                      /**< PNG: mřížka mezi znaky, výchozí vypnuto (neukládá se) */
    int exp_twhat;                      /**< text: co exportovat (en_CV_EXPORT_TEXT_WHAT), výchozí výběr (neukládá se) */
    int exp_bit7;                       /**< text: pořadí bitů výstupu (1 = levý bod v bitu 7); při otevření z volby `file_bit7` */
    char exp_label[33];                 /**< text ASM: návěští, jak ho uživatel napsal (nejvýš 32 znaků); výchozí "cg_chars" */
    bool error_open;                    /**< modál chyby exportu je otevřený */
    char error_text[640];               /**< text modálu chyby exportu */
    const char *error_title;            /**< titulek modálu chyby jako msgid (N_()); NULL = "Export Failed" */
    int cmp_ref;                        /**< zvolená předloha srovnání (en_CV_CMP_REF nebo CV_CMP_REF_VARIANT + index varianty); neukládá se */
    int flags_ref;                      /**< předloha, se kterou se naposledy počítaly příznaky (cv_ref_effective()); -1 = žádná */
    bool use_avail;                     /**< použití znaků obrazovky je k dispozici (cv_screen_usage() != NULL) v tomto snímku */
    unsigned n_used;                    /**< počet znaků zobrazeného zdroje s příznakem CG_F_USED */
    bool win_focus_req;                 /**< při příštím kreslení přenést okno do popředí (nástroj MCP `focus`) */
} st_CG_VIEW_UI;

/**
 * @brief Předloha srovnání (karta COMPARE a příznak Differs).
 *
 * Hodnoty od @ref CV_CMP_REF_VARIANT výš vybírají vestavěnou variantu cg_window_rom_variants()
 * (index = hodnota - @ref CV_CMP_REF_VARIANT).
 */
typedef enum en_CV_CMP_REF {
    CV_CMP_REF_CGROM = 0,  /**< současná CG-ROM stroje (zdroj CG-ROM snímku) */
    CV_CMP_REF_INSTALLED,  /**< CG-ROM nainstalované ROM bez úprav (`cgrom_orig` snímku) */
    CV_CMP_REF_VARIANT,    /**< první vestavěná varianta */
} en_CV_CMP_REF;

/**
 * @brief Data předlohy srovnání.
 * Invarianty: při návratu true z cv_ref() míří `data` na `bytes` platných bajtů (do konce snímku UI).
 */
typedef struct st_CV_REF {
    const uint8_t *data;  /**< data předlohy */
    unsigned bytes;       /**< platných bajtů */
    en_CG_BITORDER order; /**< pořadí bitů dat */
    const char *name;     /**< přeložené jméno předlohy (pravý náhled karty COMPARE) */
} st_CV_REF;

/**
 * @brief Předloha, která pro zobrazený zdroj skutečně platí.
 *
 * U zdroje CG-ROM se předloha CG-ROM (srovnání sama se sebou) nahradí @ref CV_CMP_REF_INSTALLED.
 *
 * @param snap Snímek.
 * @return en_CV_CMP_REF nebo CV_CMP_REF_VARIANT + index.
 */
int cv_ref_effective(const st_CG_SNAPSHOT *snap);

/**
 * @brief Má zobrazený zdroj protějšky v předlohách (CG-RAM, karta PCG-700, CG-ROM)?
 * @param snap Snímek.
 * @return true = srovnání s předlohou dává smysl (nabídka předlohy se kreslí).
 */
bool cv_ref_source_ok(const st_CG_SNAPSHOT *snap);

/**
 * @brief Data předlohy srovnání pro zobrazený zdroj.
 *
 * Protějšek znaku zdroje leží v předloze na offsetu cv_rom_offset() (předlohy mají tvar CG-ROM).
 *
 * @param snap Snímek.
 * @param[out] r Předloha (platí jen při true); smí být NULL.
 * @return false = zdroj nemá protějšky, nebo data předlohy nejsou (CG-ROM nedostupná,
 *         původní CG-ROM neznámá, varianta mimo seznam).
 */
bool cv_ref(const st_CG_SNAPSHOT *snap, st_CV_REF *r);

/** @brief Stav těla (jediná instance v cg_view_ui.cpp). */
st_CG_VIEW_UI *cv_ui(void);

/**
 * @brief Sada a rozvržení archu zobrazeného zdroje podle voleb.
 *
 * Sada: data zdroje, `bytes / 8` znaků, pořadí bitů zdroje. Rozvržení: sady zdroje,
 * `per_set = znaků / sad`, šířka z `opts.sheet_width`, umístění z `opts.sets_place` (u jedné
 * sady vždy pod sebou).
 *
 * @param snap Snímek.
 * @param[out] f Sada; nesmí být NULL.
 * @param[out] s Rozvržení; nesmí být NULL.
 * @return false = zdroj neplatí nebo nemá ani jeden znak (arch se nekreslí).
 */
bool cv_layout(const st_CG_SNAPSHOT *snap, st_CG_FONT *f, st_CG_SHEET *s);

/**
 * @brief Text kódu znaku pro hlavičky, kartu a stavový řádek.
 *
 * U zdroje se dvěma sadami `1:41` (sada 1 nebo 2, kód `first_code + pořadí` hex), u zdroje
 * s jednou sadou třímístné pořadí hex `041`.
 *
 * @param src  Zdroj.
 * @param s    Rozvržení zdroje.
 * @param ch   Index znaku ve zdroji.
 * @param[out] buf  Výstup ukončený nulou.
 * @param size Velikost výstupu.
 */
void cv_code_text(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch, char *buf, size_t size);

/**
 * @brief Obdélník výběru (normalizovaný, včetně obou okrajů).
 * @param[out] c0 Levý sloupec.
 * @param[out] r0 Horní řádek.
 * @param[out] c1 Pravý sloupec.
 * @param[out] r1 Dolní řádek.
 */
void cv_sel_rect(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1);

/**
 * @brief První znak výběru (po řádcích pozic).
 * @param s Rozvržení.
 * @return Index znaku; -1 = výběr obsahuje jen prázdná místa.
 */
int cv_sel_first(const st_CG_SHEET *s);

/**
 * @brief Arch znaků v podřízeném okně: hlavičky os, textura, mřížka, zvýraznění, výběr, myš, klávesy, bublina.
 *
 * @param snap Platný snímek se zdrojem, který má aspoň jeden znak.
 * @param f    Sada zobrazeného zdroje (cv_layout()).
 * @param s    Rozvržení (cv_layout()).
 * @param size Rozměr karty archu v px.
 * @pre UI vlákno, uvnitř levé části okna.
 */
void cv_sheet(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s, ImVec2 size);

/**
 * @brief Text středu stavového řádku: znak pod myší, jinak aktivní znak, a jeho pozice v archu ("1:41  x 1  y 2").
 * @param snap Snímek.
 * @param[out] buf  Výstup; prázdný = nic.
 * @param size Velikost výstupu.
 */
void cv_sheet_status_mid(const st_CG_SNAPSHOT *snap, char *buf, size_t size);

/**
 * @brief Vybere jediný znak a při příštím kreslení k němu odroluje arch.
 * @param s  Rozvržení.
 * @param ch Index znaku (mimo rozvržení = nic).
 */
void cv_select_char(const st_CG_SHEET *s, unsigned ch);

/**
 * @brief Copy bytes: do schránky text bajtů znaků výběru (po řádcích archu) a zpráva do stavového řádku.
 *
 * Řádek na znak: `1:41: 18 24 42 7E 42 42 42 00` (u zdroje s jednou sadou `041: ...`), bajty tak,
 * jak jsou ve zdroji.
 *
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje.
 */
void cv_copy_bytes(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Pravý sloupec: karty SELECTION, CHARACTER a COMPARE.
 * @param snap Platný snímek se zdrojem, který má aspoň jeden znak.
 * @param f    Sada zobrazeného zdroje.
 * @param s    Rozvržení.
 */
void cv_cards(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s);

/**
 * @brief Barvy znaku podle voleb Ink a Paper (přes tabulku barev snímku).
 * @param snap  Snímek.
 * @param[out] ink   Barva bodu (R, G, B, A).
 * @param[out] paper Barva pozadí (R, G, B, A).
 */
void cv_colors(const st_CG_SNAPSHOT *snap, uint8_t ink[4], uint8_t paper[4]);

/**
 * @brief Offset protějšku znaku v CG-ROM (`s * 800h + (first_code + i) * 8`).
 * @param src Zdroj s protějšky v CG-ROM.
 * @param s   Rozvržení zdroje.
 * @param ch  Index znaku.
 * @return Offset v regionu CG-ROM.
 */
unsigned cv_rom_offset(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch);

/**
 * @brief Složí obrázek exportu (celý arch nebo obdélník výběru) a zakóduje ho do PNG.
 *
 * Rozvržení, pořadí bitů, Ink a Paper jako na obrazovce (cg_export_compose()); zvýraznění,
 * výběr a tlumení se nekreslí.
 *
 * @param snap      Snímek.
 * @param selection true = jen obdélník výběru, false = celý arch.
 * @param scale     Zvětšení 1 až 8.
 * @param grid      Mřížka mezi znaky.
 * @param[out] len  Délka PNG; nesmí být NULL.
 * @return PNG v paměti (uvolnit g_free()), NULL při chybě (zdroj neplatí, neplatné volby, chyba kódování).
 */
uint8_t *cv_export_encode(const st_CG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, size_t *len);

/**
 * @brief Dialog Export PNG (modál), souborový dialog a modál chyby; volá se každý snímek uvnitř okna.
 * @param snap Snímek (při neplatném se nic nezapíše).
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void cv_export_dialogs(const st_CG_SNAPSHOT *snap);

/**
 * @brief Složí textový export (ASM nebo hex) zobrazeného zdroje (cg_file_export_text()).
 *
 * Znaky: výběr po řádcích pozic bez prázdných míst (cv_edit_sel_list()), sada prvního znaku
 * výběru (u jedné sady celý zdroj), nebo celý zdroj. Volá se jen při Copy, po souborovém dialogu
 * a z háčku testu, ne každý snímek (v testech zvýší počítadlo `export_text_calls`).
 *
 * @param snap  Snímek.
 * @param fmt   en_CG_TEXT_FORMAT.
 * @param what  en_CV_EXPORT_TEXT_WHAT.
 * @param bit7  Pořadí bitů výstupu: levý bod v bitu 7.
 * @param label Návěští ASM (upraví ho cg_file_asm_label()); NULL = "cg_chars".
 * @param[out] len Délka textu bez koncové nuly; smí být NULL.
 * @return Text ukončený nulou (uvolnit g_free()); NULL = zdroj bez znaků nebo žádný znak k exportu.
 */
char *cv_export_text(const st_CG_SNAPSHOT *snap, int fmt, int what, bool bit7, const char *label, size_t *len);

/**
 * @brief Připraví text modálu chyby zápisu souboru (příčina, soubor, chyba systému) a modál otevře.
 * @param title Titulek modálu jako msgid (N_(); překládá se až při kreslení), např. "Export Failed".
 * @param cause Přeložená příčina.
 * @param path  Cesta k souboru (UTF-8).
 * @param err_no errno, 0 = bez chyby systému.
 * @post `error_open` je true; modál kreslí cv_export_dialogs().
 */
void cv_export_error(const char *title, const char *cause, const char *path, int err_no);

/**
 * @brief Zapíše data do souboru (g_fopen(), cesty UTF-8) a ohlásí výsledek: úspěch ve stavovém řádku, chyba modálem.
 * @param title Titulek modálu chyby jako msgid (N_()).
 * @param path  Cílová cesta (UTF-8).
 * @param data  Data.
 * @param len   Délka.
 * @return true = soubor je zapsaný a zavřený bez chyby.
 */
bool cv_export_write_file(const char *title, const char *path, const void *data, size_t len);

/* ================================================================
 * Soubory sady znaků (cg_view_files.cpp)
 * ================================================================ */

/**
 * @brief Tlačítka Load characters a Save characters v řadě 1 lišty.
 *
 * Load je zakázané, když cv_edit_blocked() vrací důvod (bublina ho řekne); Save, když zdroj
 * nemá znaky. Stisk otevře souborový dialog (Load) nebo modál Save Characters.
 *
 * @param snap Snímek.
 * @pre Uvnitř nástrojové lišty okna.
 */
void cv_files_buttons(const st_CG_SNAPSHOT *snap);

/**
 * @brief Modály Save Characters, Load Characters a Load Failed a souborové dialogy; volá se každý snímek uvnitř okna.
 * @param snap Snímek (při neplatném se nic nezapíše ani nenačte).
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void cv_files_dialogs(const st_CG_SNAPSHOT *snap);

/**
 * @brief Uvolní obsah načítaného souboru a texturu náhledu a zavře modály souborů (zavření okna, test).
 * @post Žádná paměť souborů není držená.
 */
void cv_files_reset(void);

/**
 * @brief Který dialog souborů sady znaků je otevřený nebo čeká na otevření.
 * @return 0 žádný, 1 modál Save Characters, 2 modál Load Characters, 3 modál Load Failed,
 *         4 požadavek na souborový dialog (otevře se při příštím kreslení).
 */
int cv_files_dialog(void);

/**
 * @brief Volby načtení Load characters (prvky modálu Load Characters, háček testu nebo akce MCP).
 *
 * Invarianty: `by_address` jen s `mzf`; u PNG platí jen `to`. `count` 0 u map
 * CG_FILE_MAP_LINEAR = největší počet, který data od pozice a cíl od `to` dovolí.
 */
typedef struct st_CV_LOAD {
    bool mzf;        /**< číst tělo MZF (jinak celý soubor) */
    bool by_address; /**< MZF: `pos` je adresa v paměti Z80, ne offset v těle */
    uint32_t pos;    /**< offset v souboru nebo v těle, nebo adresa */
    unsigned count;  /**< In file order: počet znaků (0 = největší možný) */
    unsigned to;     /**< In file order a PNG: první cílový znak (index ve zdroji) */
    int map;         /**< en_CG_FILE_MAP */
    bool bit7;       /**< pořadí bitů souboru: levý bod v bitu 7 */
} st_CV_LOAD;

/** @brief Výsledek cv_files_load_run(): editace zobrazeného zdroje je zakázaná (cv_edit_blocked()); nic se nenačetlo. */
#define CV_LOAD_BLOCKED (-3)
/** @brief Výsledek cv_files_load_run(): zápis do stroje selhal (cg_window_write_error()); nic se nenačetlo. */
#define CV_LOAD_WRITE_FAILED (-2)
/** @brief Výsledek cv_files_load_run(): zdroj nemá znaky nebo obrázek PNG nejde dekódovat (důvod v textu, je-li). */
#define CV_LOAD_UNREADABLE (-1)

/**
 * @brief Načtení znaků do zobrazeného zdroje bez modálu: jeden zápis do stroje a jeden krok undo (jádro Load characters okna i akce MCP).
 *
 * Postup jako tlačítko Load modálu: kontrola editace (důvod do stavového řádku), dekódování PNG
 * (podle `png`) nebo kontrola binárních voleb (cg_file), zápis změněných znaků
 * (cv_edit_op_start(), cv_edit_op_finish()). Při úspěchu zpráva stavového řádku jako v okně
 * a u binárních dat uložení pořadí bitů do volby `file_bit7`. Modál Load Failed neotevírá:
 * důvod chyby vrátí v @p reason (přeložený při @p tr, jinak anglický msgid).
 *
 * @param snap   Snímek okna.
 * @param data   Obsah souboru. @param len Délka (0 = chyba).
 * @param png    Obsah je PNG (platí jen `lo->to`).
 * @param lo     Volby.
 * @param tr     true = důvod přeložit (okno); false = anglický text msgid (MCP).
 * @param[out] n       Znaků vzatých ze souboru (platí při CG_FILE_OK).
 * @param[out] changed Znaků, které se změnily (0 = data už sedí; nic se nezapsalo).
 * @param[out] reason  Důvod chyby; "" = bez textu (zákaz editace, zápis, zdroj bez znaků).
 * @param rsize  Velikost @p reason.
 * @return CG_FILE_OK; en_CG_FILE_ERR (chyba obsahu nebo voleb, důvod v @p reason);
 *         @ref CV_LOAD_UNREADABLE; @ref CV_LOAD_WRITE_FAILED; @ref CV_LOAD_BLOCKED.
 * @pre UI vlákno; ImGui nevolá.
 */
int cv_files_load_run(const st_CG_SNAPSHOT *snap, const uint8_t *data, size_t len, bool png, const st_CV_LOAD *lo, bool tr, unsigned *n,
                      unsigned *changed, char *reason, size_t rsize);

/**
 * @brief Obsah souboru Save characters ze zobrazeného zdroje (bez modálu; okno i akce MCP).
 * @param snap  Snímek.
 * @param png   true = arch PNG pevného tvaru (celý zdroj); false = holá binární data.
 * @param from  Binární data: první znak (index ve zdroji).
 * @param count Binární data: počet znaků.
 * @param bit7  Binární data: pořadí bitů souboru (levý bod v bitu 7).
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj bez znaků, rozsah mimo zdroj nebo chyba kódování.
 * @pre UI vlákno; ImGui nevolá.
 */
uint8_t *cv_files_save_encode(const st_CG_SNAPSHOT *snap, bool png, unsigned from, unsigned count, bool bit7, size_t *len);

/**
 * @brief Přečte soubor pro Load characters s mezí 4 MB (jako po souborovém dialogu okna).
 * @param path Cesta (UTF-8).
 * @param[out] out Obsah (uvolnit g_free()); NULL při chybě.
 * @param[out] len Délka.
 * @param[out] err_no errno chyby otevření nebo čtení (0 = bez chyby).
 * @return 0 přečteno (i prázdný soubor, `len` 0); 1 soubor nejde otevřít nebo číst; 2 soubor je větší než 4 MB.
 */
int cv_files_read_path(const char *path, uint8_t **out, size_t *len, int *err_no);

/**
 * @brief Začíná obsah signaturou PNG (Load characters ho pak čte jako arch PNG)?
 * @param data Obsah. @param len Délka.
 * @return true = PNG.
 */
bool cv_files_is_png_data(const uint8_t *data, size_t len);

/**
 * @brief Posune surový zdroj (volba `raw_offset`) o @p delta bajtů od použitého posunu, oříznuto do 0 až `velikost regionu - 8`.
 *
 * Když region surového zdroje ve snímku není (`raw_region_size < 8`, např. odpojené zařízení),
 * nedělá nic: meze nejsou známé a uložený posun zůstane pro chvíli, kdy se region vrátí.
 *
 * @param snap  Snímek (použitý posun a velikost regionu surového zdroje).
 * @param delta Posun v bajtech (záporný = zpět).
 */
void cv_raw_shift(const st_CG_SNAPSHOT *snap, long delta);

/**
 * @brief ASCII k display kódu podle tabulky EU nebo JP (sharpmz_display_cnv_from()).
 *
 * Tabulka monitoru převádí na kód znaku bez ohledu na sadu, proto platí pro obě sady stejně.
 *
 * @param code Display kód 0 až 0FFh.
 * @param jp   true = tabulka JP.
 * @return Kód ASCII; -1 = display kód nemá ekvivalent (převod tam a zpět nedá týž kód).
 */
int cv_ascii_of(unsigned code, bool jp);

/**
 * @brief Důvod, proč zdroj není k dispozici (pruh upozornění 2, modál Load Characters).
 * @param source en_CG_SOURCE.
 * @return Přeložený text; nikdy NULL.
 */
const char *cv_unavailable_text(int source);

/**
 * @brief Anglické jméno zdroje (klíč pro _()).
 * @param source en_CG_SOURCE.
 * @return Text; nikdy NULL.
 */
const char *cv_source_name(int source);

/**
 * @brief Uvolní texturu archu (v testech jen stav) a vynuluje příznak selhání.
 * @param t Textura.
 * @pre UI vlákno s platným kontextem GL.
 * @post `t->tex == 0`, `t->failed == false`.
 */
void cv_tex_release(st_CV_TEX *t);

/**
 * @brief Nahraje obraz do textury (vytvoří ji, při změně rozměru zruší a vytvoří znovu).
 *
 * Filtr GL_NEAREST (body ostré při zvětšení i zmenšení), okraje GL_CLAMP_TO_EDGE. Selhání
 * glGenTextures() nastaví `failed`; textura se pak nezkouší, dokud ji cv_tex_release() nevynuluje.
 * V testech nic nedělá.
 *
 * @param t    Textura (vlastník je volající).
 * @param rgba Obraz RGBA, řádky bez mezer; čte se jen během volání.
 * @param w    Šířka v bodech.
 * @param h    Výška v bodech.
 * @pre UI vlákno s platným kontextem GL.
 */
void cv_tex_upload(st_CV_TEX *t, const uint8_t *rgba, unsigned w, unsigned h);

/**
 * @brief Otisk FNV-1a (otisky obsahu textur a množin, ne kryptografie).
 * @param h    Průběžný otisk (začátek 2166136261).
 * @param data Data.
 * @param len  Délka v bajtech.
 * @return Nový otisk.
 */
uint32_t cv_fnv1a(uint32_t h, const void *data, size_t len);

/**
 * @brief Zvětšení plochy (arch, mapa obrazovky): pevná volba, nebo pro Fit a Fit width největší celý násobek,
 *        při kterém se plocha vejde.
 * @param opt_zoom Volba zoomu (@ref CG_VIEW_ZOOM_FIT, 1 až @ref CG_VIEW_ZOOM_MAX, @ref CG_VIEW_ZOOM_FIT_WIDTH).
 * @param avail_w  Dostupná šířka v px.
 * @param avail_h  Dostupná výška v px.
 * @param w_px     Šířka plochy v bodech znaků.
 * @param h_px     Výška plochy v bodech znaků.
 * @return Zvětšení 1 až @ref CG_FIT_ZOOM_MAX (pevná volba beze změny).
 */
int cv_fit_zoom(int opt_zoom, float avail_w, float avail_h, unsigned w_px, unsigned h_px);

/**
 * @brief Ctrl + kolečko nad plochou: zvětšení o stupeň, bod plochy pod kurzorem zůstane pod kurzorem.
 *
 * Nahoru o 1 (při skutečném zvětšení >= 8 beze změny), dolů skutečné - 1 oříznuté na 8, nikdy
 * pod 1; výsledek je pevná volba zapsaná do @p opt_zoom. Rolování se srovná v příštím snímku
 * (podle @p za), kdy ImGui zná nový rozměr obsahu.
 *
 * @param zoom     Skutečně použité zvětšení.
 * @param hovered  Myš je nad plochou.
 * @param hit_id   ID plochy (vlastník kolečka).
 * @param origin   Levý horní roh plochy na obrazovce.
 * @param unit     Velikost pozice plochy v px.
 * @param opt_zoom Volba zoomu plochy; při změně se přepíše.
 * @param za       Kotva zvětšení plochy.
 * @pre Uvnitř okna karty plochy (rolování se nastavuje jemu).
 */
void cv_wheel_zoom(int zoom, bool hovered, ImGuiID hit_id, ImVec2 origin, float unit, int *opt_zoom, st_CV_ZOOM_ANCHOR *za);

/**
 * @brief Zobrazený zdroj: položka snímku podle `opts.source` (po opravě volby).
 * @param snap Snímek; nesmí být NULL.
 * @return Ukazatel do snímku; nikdy NULL.
 */
const st_CG_SOURCE_INFO *cv_source(const st_CG_SNAPSHOT *snap);

/**
 * @brief Nabídka barvy stroje: políčko barvy a jméno.
 * @param id    ID prvku.
 * @param fmt   Přeložený formát náhledu s jedním %s.
 * @param snap  Snímek (tabulka barev).
 * @param value Barva 0 až 7.
 * @return true = barva se změnila.
 */
bool cv_color_combo(const char *id, const char *fmt, const st_CG_SNAPSHOT *snap, int *value);

/**
 * @brief Ukáže zprávu ve stavovém řádku na @ref CG_STATUS_FRAMES snímků (místo počtů).
 * @param text Přeložený text; NULL = prázdná zpráva.
 * @param tone Tón (barva) zprávy.
 */
void cv_status_message(const char *text, en_UI_STATUS tone);

/**
 * @brief Znaky zapsané oknem: předchozí kopie dat zobrazeného zdroje převezme jejich nové bajty.
 *
 * Značka Changed patří znakům, které změnil program; znaky zapsané oknem se jako změněné
 * neoznačí, protože po zápisu se v příštím snímku shodují s předchozí kopií. Když předchozí
 * kopie neplatí nebo patří jinému zdroji, nic se nestane.
 *
 * @param source Zdroj, do kterého se zapsalo (en_CG_SOURCE).
 * @param data   Obraz celého zdroje po zápisu (@p bytes bajtů).
 * @param bytes  Počet bajtů @p data.
 * @param chars  Zapsané znaky.
 */
void cv_prev_note_written(int source, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars);

/* ================================================================
 * Editor (cg_view_edit.cpp)
 * ================================================================ */

/** @brief Editace povolená. */
#define CG_EDIT_OK 0
/** @brief Editace zakázaná: snímek neplatí nebo zobrazený zdroj nemá data. */
#define CG_EDIT_BLOCKED_NO_DATA 1
/** @brief Editace zakázaná: zobrazený zdroj je jen ke čtení. */
#define CG_EDIT_BLOCKED_READ_ONLY 2
/** @brief Editace zakázaná: pohled je zmrazený (Freeze). */
#define CG_EDIT_BLOCKED_FROZEN 3

/**
 * @brief Proč teď nejde editovat zobrazený zdroj.
 *
 * Editovat jde jen zdroj CG-RAM, RAM karty PCG-700 nebo CG-ROM, který má data (`available`)
 * a jde zapisovat (`writable`), a to jen mimo zmrazení. Efektivní generátor karty PCG-700
 * a surový region jsou jen ke čtení.
 *
 * @param snap Snímek.
 * @return @ref CG_EDIT_OK nebo jeden z důvodů CG_EDIT_BLOCKED_* (v pořadí: data, jen ke čtení, Freeze).
 */
int cv_edit_blocked(const st_CG_SNAPSHOT *snap);

/**
 * @brief Proč teď nejde editovat zdroj @p source (nemusí být zobrazený).
 *
 * Stejná pravidla jako cv_edit_blocked() pro libovolný zdroj; pro operace, které zapisují do
 * jiného zdroje, než je zobrazený (Copy to CG-RAM se zobrazeným zdrojem CG-ROM).
 *
 * @param snap   Snímek.
 * @param source en_CG_SOURCE; mimo rozsah = @ref CG_EDIT_BLOCKED_NO_DATA.
 * @return @ref CG_EDIT_OK nebo důvod CG_EDIT_BLOCKED_*.
 */
int cv_edit_blocked_for(const st_CG_SNAPSHOT *snap, int source);

/**
 * @brief Přeložený text důvodu zákazu editace (bublina, stavový řádek).
 * @param reason Důvod z cv_edit_blocked().
 * @return Text; pro @ref CG_EDIT_OK prázdný řetězec.
 */
const char *cv_edit_blocked_text(int reason);

/**
 * @brief Ohlásí neúspěšný zápis do stroje ve stavovém řádku podle důvodu z lepidla (cg_window_write_error()).
 *
 * V minulosti historie kroku zpět řekne, co udělat, při odmítnutí záznamem vstupů v pauze mezi
 * hranicemi snímků také (obojí tónem varování); jinak obecná chyba.
 */
void cv_edit_write_failed(void);

/**
 * @brief Klávesy editace: Ctrl+Z, Ctrl+Y, Ctrl+Shift+Z, Delete (a další podle pohledu).
 *
 * Platí, když má fokus okno (kořen i vnořená okna), žádný prvek není aktivní, nad oknem nebyl
 * v minulém snímku popup a neprobíhá tah; klávesy s Alt nevyřizuje. Vyřízenou klávesu zamkne
 * (ui_window_key_consume()), takže ji nedostanou globální zkratky ani stroj. V pohledu Screen
 * vyřizuje jen undo a redo (výběr archu tam není vidět): znaků, při zapnutých úpravách textu
 * obrazovky jejich vlastní (cv_text_undo()).
 *
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (jen undo / redo).
 * @pre Uvnitř okna (mezi ui_window_begin() a ui_window_end()).
 */
void cv_edit_keys(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Zápis rozpracovaného tahu do stroje; volá se jednou za snímek UI po ui_window_end().
 *
 * Když tah běží a od posledního zápisu změnil znaky, zapíše je do cíle tahu. Když se plátno
 * v tomto snímku nekreslilo, tažení ukončí (zbytek tahu se zapíše a vznikne krok undo; náhled
 * tvaru se zahodí).
 */
void cv_edit_flush(void);

/**
 * @brief Ukončí tažení na plátně: rozpracovaný tah dokončí (zápis zbytku, krok undo), náhled tvaru zahodí.
 *
 * Volá se při zavření okna (cg_view_ui_release()). Stav tažení se nuluje před dokončením tahu.
 */
void cv_edit_end_drag(void);

/**
 * @brief Tlačítko Restore from CG-ROM řady 1 lišty s nabídkou rozsahů (Character, Selection, This set, Everything).
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (tlačítko zakázané).
 * @pre Uvnitř lišty řady 1.
 */
void cv_edit_restore_button(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Skupina Undo / Redo řady 2 lišty (bubliny s popisem kroku).
 * @param snap Snímek.
 */
void cv_edit_undo_group(const st_CG_SNAPSHOT *snap);

/**
 * @brief Skupina úprav řady 2 lišty: zrcadla, otočení, posun o bod s rotací (výběr do 8 x 8 znaků), inverze,
 *        vymazání (libovolný výběr), prohození (výběr se dvěma znaky).
 *
 * Nevhodný výběr nebo zakázaná editace tlačítka zakáže a bublina řekne důvod.
 *
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (vše zakázané).
 */
void cv_edit_transform_group(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Skupina schránky okna řady 2 lišty: Copy (i ze zdroje jen ke čtení a při Freeze) a Paste.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (vše zakázané).
 */
void cv_edit_clip_group(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Kopie znaků výběru do schránky okna (obraz znaků, levý bod v bitu 0); jde z každého zdroje, i při Freeze.
 *
 * Obdélník s víc než @ref CG_EDIT_CLIP_MAX pozicemi ohlásí stavový řádek a schránka se nezmění.
 *
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje.
 */
void cv_edit_copy(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Potvrzovací modál Restore from CG-ROM; volá se každý snímek uvnitř okna.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (potvrzení nic neudělá).
 */
void cv_edit_dialogs(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Počet kroků k vrácení (zopakování) v zásobníku editoru.
 * @param redo false = vrátit, true = zopakovat.
 * @return Počet kroků.
 */
unsigned cv_edit_undo_count(bool redo);

/** @brief Je otevřené potvrzení Restore from CG-ROM? */
bool cv_edit_restore_confirm_open(void);

/**
 * @brief Popis kroku na vrcholu zásobníku undo (nebo redo).
 * @param redo false = krok undo, true = krok redo.
 * @return Anglický msgid kroku (N_()), NULL = zásobník krok nemá. Platí do další změny zásobníku.
 */
const char *cv_edit_undo_label(bool redo);

/**
 * @brief Zdroj (en_CG_SOURCE), ke kterému patří krok na vrcholu zásobníku undo (nebo redo).
 * @param redo false = krok undo, true = krok redo.
 * @return Zdroj kroku, -1 = zásobník krok nemá.
 */
int cv_edit_undo_tag(bool redo);

/** @brief Obsahuje schránka okna znaky (Copy proběhlo a Paste je možné)? */
bool cv_edit_clip_valid(void);

/** @brief Vrátí editor do výchozího stavu: zásobník undo prázdný, žádný tah ani tažení, schránka prázdná. */
void cv_edit_reset(void);

/**
 * @brief Začne jednorázovou úpravu zvenku editoru (načtení sady ze souboru).
 *
 * Rozpracovaný tah na plátně nejdřív dokončí (vlastní krok undo), pak ověří, že zobrazený zdroj
 * jde upravovat, a připraví pracovní kopii jeho dat (kopie i stav před úpravou).
 *
 * @param snap Snímek.
 * @param[out] d Sada nad pracovní kopií (znaky a pořadí bitů zdroje); platí do cv_edit_op_finish().
 * @return @ref CG_EDIT_OK, nebo důvod zákazu z cv_edit_blocked() (pracovní kopie se nepřipraví).
 * @pre Jen vlákno UI.
 */
int cv_edit_op_start(const st_CG_SNAPSHOT *snap, st_CG_DATA *d);

/**
 * @brief Dokončí úpravu začatou cv_edit_op_start(): jeden zápis změněných znaků do stroje a jeden krok undo.
 * @param snap    Snímek (týž jako při startu).
 * @param changed Změněné znaky; prázdná = nic se nezapíše (true).
 * @param label   Popis kroku undo (N_()).
 * @return true = zapsáno; false = zápis selhal (důvod ve stavovém řádku, krok undo nevznikl).
 */
bool cv_edit_op_finish(const st_CG_SNAPSHOT *snap, const st_CG_CHARSET *changed, const char *label);

/**
 * @brief Jako cv_edit_op_start(), ale nad zdrojem @p source, který nemusí být zobrazený.
 *
 * Pracovní kopie a stav před úpravou jsou data zdroje @p source ze snímku; zákaz se posuzuje
 * cv_edit_blocked_for(). Krok undo dostane značku @p source, takže ho jde vrátit až se
 * zobrazeným zdrojem @p source (pravidlo editoru).
 *
 * @param snap   Snímek.
 * @param source Cílový zdroj (en_CG_SOURCE).
 * @param[out] d Sada nad pracovní kopií; platí do cv_edit_op_finish_to().
 * @return @ref CG_EDIT_OK, nebo důvod zákazu (pracovní kopie se nepřipraví).
 * @pre Jen vlákno UI.
 */
int cv_edit_op_start_to(const st_CG_SNAPSHOT *snap, int source, st_CG_DATA *d);

/**
 * @brief Dokončí úpravu začatou cv_edit_op_start_to(): zápis do zdroje @p source a jeden krok undo se značkou zdroje.
 * @param snap    Snímek (týž jako při startu).
 * @param source  Cílový zdroj, týž jako při startu.
 * @param changed Změněné znaky; prázdná = nic se nezapíše (true).
 * @param label   Popis kroku undo (N_()).
 * @return true = zapsáno; false = zápis selhal (důvod ve stavovém řádku, krok undo nevznikl).
 */
bool cv_edit_op_finish_to(const st_CG_SNAPSHOT *snap, int source, const st_CG_CHARSET *changed, const char *label);

/**
 * @brief Znaky výběru po řádcích pozic, bez prázdných míst a znaků mimo zdroj.
 * @param s     Rozvržení.
 * @param chars Počet znaků zdroje.
 * @param[out] out Indexy; místo pro @ref CG_CHARS_MAX položek.
 * @return Počet znaků.
 */
unsigned cv_edit_sel_list(const st_CG_SHEET *s, unsigned chars, uint16_t out[CG_CHARS_MAX]);

/* ================================================================
 * Akce okna jako funkce s výsledkem (tlačítka, klávesy i vrstva MCP)
 * ================================================================ */

/**
 * @brief Výsledek akce okna (cv_act_*()).
 *
 * Akce při každém výsledku kromě @ref CV_ACT_OK se změnami ve stroji nic nezapíše; zprávu
 * stavového řádku nastaví stejně jako při kliknutí (volající, který ji nechce, si stav okna
 * uloží a obnoví).
 */
typedef enum en_CV_ACT_RES {
    CV_ACT_OK = 0,        /**< hotovo; počet změněných znaků může být 0 (znaky už odpovídaly) */
    CV_ACT_BLOCKED,       /**< editace zakázaná (cv_edit_blocked() cílového zdroje) */
    CV_ACT_BUSY,          /**< probíhá tah nebo tažení na plátně */
    CV_ACT_TOO_LARGE,     /**< výběr větší než 8 x 8 znaků */
    CV_ACT_NO_CHARS,      /**< výběr nebo rozsah bez znaků */
    CV_ACT_NOT_SQUARE,    /**< otočení potřebuje čtvercový výběr */
    CV_ACT_NEED_TWO,      /**< výměna potřebuje právě dva znaky */
    CV_ACT_NOTHING,       /**< není krok undo (redo) */
    CV_ACT_OTHER_SOURCE,  /**< krok undo (redo) patří jinému zdroji */
    CV_ACT_NO_CGROM,      /**< zdroj nemá protějšky v CG-ROM, CG-ROM není dostupná nebo původní CG-ROM není známá */
    CV_ACT_WRONG_SOURCE,  /**< akce potřebuje zobrazený zdroj CG-ROM */
    CV_ACT_WRITE_FAILED   /**< zápis do stroje selhal (důvod cg_window_write_error()); stroj beze změny */
} en_CV_ACT_RES;

/**
 * @brief Geometrická úprava výběru (nejvýš 8 x 8 znaků) jako jedné plochy; jeden krok undo.
 * @param snap Snímek, který okno ukazuje.
 * @param s    Rozvržení zobrazeného zdroje.
 * @param op   Úprava (en_CG_XFORM: zrcadla, otočení, posuny).
 * @param[out] changed Počet změněných znaků; smí být NULL.
 * @return en_CV_ACT_RES.
 * @pre Vlákno UI. Funkce nevolá ImGui.
 */
int cv_act_transform(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, int op, unsigned *changed);

/** @brief Inverze znaků výběru (libovolně velký výběr); jeden krok undo. Parametry a výsledek jako cv_act_transform(). */
int cv_act_invert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed);

/** @brief Vymaže znaky výběru; jeden krok undo. Parametry a výsledek jako cv_act_transform(). */
int cv_act_clear(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed);

/** @brief Prohodí dva znaky výběru (právě dva znaky); jeden krok undo. Parametry a výsledek jako cv_act_transform(). */
int cv_act_swap(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed);

/**
 * @brief Vrátí nebo zopakuje krok undo nad zobrazeným zdrojem.
 *
 * Zásobník se posune až po úspěšném zápisu do stroje; znaky kroku, které mezitím změnil program,
 * se přepíšou a stavový řádek varuje.
 *
 * @param snap Snímek.
 * @param redo false = vrátit, true = zopakovat.
 * @param[out] changed   Počet znaků kroku; smí být NULL.
 * @param[out] conflicts Počet znaků změněných mezitím strojem; smí být NULL.
 * @param[out] label     Popis kroku (msgid, nepřeložený); smí být NULL.
 * @return en_CV_ACT_RES.
 * @pre Vlákno UI. Funkce nevolá ImGui.
 */
int cv_act_undo(const st_CG_SNAPSHOT *snap, bool redo, unsigned *changed, unsigned *conflicts, const char **label);

/** @brief Rozsah Restore from CG-ROM: první znak výběru. */
#define CV_RESTORE_CHAR 0
/** @brief Rozsah Restore from CG-ROM: všechny znaky výběru. */
#define CV_RESTORE_SELECTION 1
/** @brief Rozsah Restore from CG-ROM: sada prvního znaku výběru. */
#define CV_RESTORE_SET 2
/** @brief Rozsah Restore from CG-ROM: všechny znaky zdroje. */
#define CV_RESTORE_ALL 3

/**
 * @brief Obnoví znaky rozsahu z CG-ROM (bez potvrzení); jeden krok undo.
 * @param snap  Snímek.
 * @param s     Rozvržení zobrazeného zdroje.
 * @param scope Rozsah CV_RESTORE_* (@ref CV_RESTORE_CHAR až @ref CV_RESTORE_ALL).
 * @param[out] changed Počet změněných znaků (0 = znaky už odpovídaly); smí být NULL.
 * @return en_CV_ACT_RES.
 * @pre Vlákno UI. Funkce nevolá ImGui.
 */
int cv_act_restore(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, int scope, unsigned *changed);

/**
 * @brief CG-ROM > Revert: znaky CG-ROM stroje zpět podle nainstalované ROM (výběr nebo vše), bez potvrzení; jeden krok undo.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje (CG-ROM); NULL = zdroj nemá znaky.
 * @param all  true = všech 512 znaků, false = výběr.
 * @param[out] changed Počet změněných znaků (0 = CG-ROM není upravená nebo znaky už odpovídaly); smí být NULL.
 * @return en_CV_ACT_RES (@ref CV_ACT_WRONG_SOURCE = zobrazený zdroj není CG-ROM).
 * @pre Vlákno UI. Funkce nevolá ImGui.
 */
int cv_act_rom_revert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all, unsigned *changed);

/**
 * @brief CG-ROM > Copy to CG-RAM: znaky CG-ROM stroje do CG-RAM (výběr zobrazené CG-ROM nebo vše), bez potvrzení; jeden krok undo se značkou CG-RAM.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje (u výběru CG-ROM); u `all` smí být NULL.
 * @param all  true = všech 512 znaků, false = výběr.
 * @param[out] changed Počet změněných znaků (0 = CG-RAM už odpovídala); smí být NULL.
 * @return en_CV_ACT_RES (@ref CV_ACT_WRONG_SOURCE = výběr bez zobrazené CG-ROM; @ref CV_ACT_NO_CGROM = CG-ROM nedostupná).
 * @pre Vlákno UI. Funkce nevolá ImGui.
 */
int cv_act_rom_copy(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, bool all, unsigned *changed);

/**
 * @brief Obsah souboru Save as ROM: celá CG-ROM stroje, 4096 bajtů, levý bod v bitu 0.
 * @param snap Snímek.
 * @param[out] len Délka.
 * @return Data (uvolnit g_free()); NULL = zdroj CG-ROM nemá data.
 */
uint8_t *cv_rom_save_data(const st_CG_SNAPSHOT *snap, size_t *len);

/**
 * @brief Zapíše soubor bez modálu a bez zprávy (společné jádro zápisu exportů a Save as ROM).
 * @param path Cesta (UTF-8).
 * @param data Data.
 * @param len  Délka.
 * @param[out] stage Při chybě: 0 otevření, 1 zápis, 2 zavření; smí být NULL.
 * @param[out] err_no Při chybě errno; smí být NULL.
 * @return true = zapsáno celé.
 */
bool cv_write_file_raw(const char *path, const void *data, size_t len, int *stage, int *err_no);

/**
 * @brief Zpráva stavového řádku po uložení souboru (`Saved to <jméno>`), jako po kliknutí.
 * @param path Cesta (UTF-8).
 */
void cv_saved_message(const char *path);

/**
 * @brief Probíhá na plátně tah nebo tažení tvaru (Esc pak okno nezavře, klávesy editace neplatí)?
 * @return true = probíhá.
 */
bool cv_canvas_busy(void);

/**
 * @brief Přepínač pohledu `Sheet | Canvas | Screen` (volba `view`) na začátku řady 2 lišty.
 * @return true = pohled se změnil.
 */
bool cv_view_switch(void);

/**
 * @brief Skupina nástrojů plátna (tužka, guma, čára, obdélník, výplň) v řadě 2 lišty pohledu Canvas.
 *
 * Při zakázané editaci nebo bez plátna jsou nástroje zakázané a bublina řekne důvod.
 *
 * @param snap Snímek.
 */
void cv_canvas_tools_group(const st_CG_SNAPSHOT *snap);

/**
 * @brief Plátno (pohled Canvas): výběr archu jako plocha velkých bodů, myš a nástroje.
 *
 * Výběr větší než 8 x 8 znaků nebo bez znaků ukáže místo plátna text. Plocha plátna při objevení
 * v okně s fokusem převezme fokus klávesnice a šipky si přivlastní. Ctrl + kolečko mění volbu
 * `cnv_zoom` o 1.
 *
 * @param snap Platný snímek se zdrojem, který má aspoň jeden znak.
 * @param s    Rozvržení zobrazeného zdroje.
 * @param size Rozměr karty plátna v px.
 * @pre UI vlákno, uvnitř levé části okna.
 */
void cv_canvas(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, ImVec2 size);

/**
 * @brief Text středu stavového řádku v pohledu Canvas: bod pod myší a jeho znak ("x 12  y 5  1:41").
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje.
 * @param[out] buf  Výstup; prázdný = myš není nad bodem plátna.
 * @param size Velikost výstupu.
 */
void cv_canvas_status_mid(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, char *buf, size_t size);

/** @brief Doplní háčky testů pohledu Canvas (pohled, nástroj, bod pod myší, tažení); mimo testy nic. */
void cv_canvas_test_state(void);

/**
 * @brief Zmenšený arch celého zdroje (karta CHARACTERS pohledu Canvas): klik vybere znak, tažení obdélník, Shift + klik rozšíří výběr.
 * @param snap Snímek.
 * @param f    Sada zobrazeného zdroje.
 * @param s    Rozvržení.
 * @pre Uvnitř karty pravého sloupce.
 */
void cv_mini_sheet(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s);

/**
 * @brief Pravý sloupec pohledu Canvas: karty CHARACTERS (zmenšený arch), CHARACTER a COMPARE.
 * @param snap Platný snímek se zdrojem, který má aspoň jeden znak.
 * @param f    Sada zobrazeného zdroje.
 * @param s    Rozvržení.
 */
void cv_cards_canvas(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s);

/* ================================================================
 * Nabídka CG-ROM (cg_view_rom.cpp)
 * ================================================================ */

/**
 * @brief Tlačítko `CG-ROM` řady 1 lišty s nabídkou Revert selection, Revert everything,
 *        Copy to CG-RAM (Selection, Everything; jen stroj s CG-RAM), Save as ROM... a Use as user-defined ROM....
 *
 * Zakázané položky ukážou v bublině důvod. Revert jde jen se zobrazeným zdrojem CG-ROM a upravenou
 * CG-ROM; Copy to CG-RAM > Selection jen se zobrazeným zdrojem CG-ROM. Hromadné položky a Use as
 * user-defined ROM se ptají (cv_rom_dialogs()).
 *
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky (položky s výběrem jsou zakázané).
 * @pre Uvnitř lišty okna, UI vlákno.
 */
void cv_rom_button(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/**
 * @brief Potvrzovací modál nabídky CG-ROM a souborové dialogy Save as ROM a Use as user-defined ROM; volá se každý snímek uvnitř okna.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje; NULL = zdroj nemá znaky.
 */
void cv_rom_dialogs(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s);

/** @brief Otevře potvrzení Copy to CG-RAM > Everything (položka nabídky a akce pruhu upozornění 5). */
void cv_rom_copy_all_request(void);

/**
 * @brief Které potvrzení nabídky CG-ROM je otevřené.
 * @return 0 žádné, 1 Revert everything, 2 Copy to CG-RAM > Everything, 3 Use as user-defined ROM.
 */
int cv_rom_confirm_kind(void);

/** @brief Čeká nabídka CG-ROM na otevření souborového dialogu (Save as ROM, Use as user-defined ROM)? */
bool cv_rom_dialog_req(void);

/** @brief Zavře potvrzení a zahodí požadavky na souborové dialogy nabídky CG-ROM (zavření okna, test). */
void cv_rom_reset(void);

/* ================================================================
 * Pohled Screen (cg_view_screen.cpp)
 * ================================================================ */

/** @brief Vrátí stav pohledu Screen do výchozího stavu (kurzor buňky, kotva, otisky); texturu nechá. */
void cv_screen_reset(void);

/**
 * @brief Kurzor buňky mapy obrazovky.
 * @param[out] col Sloupec 0 až 39; nesmí být NULL.
 * @param[out] row Řádek 0 až 24; nesmí být NULL.
 */
void cv_screen_cursor(unsigned *col, unsigned *row);

/**
 * @brief Nastaví kurzor buňky mapy obrazovky (bez výběru znaku na archu).
 * @param col Sloupec 0 až 39 (větší se ořízne).
 * @param row Řádek 0 až 24 (větší se ořízne).
 */
void cv_screen_set_cursor(unsigned col, unsigned row);

/**
 * @brief Kreslí se mapa obrazovky (text na obrazovce je a jeho generátor je k dispozici)?
 * @param snap Snímek.
 */
bool cv_screen_has_map(const st_CG_SNAPSHOT *snap);

/**
 * @brief Kurzor na buňku a výběr jejího znaku v archu; když ho zdroj nemá, stavový řádek to řekne.
 * @param snap Snímek s mapou.
 * @param col  Sloupec 0 až 39.
 * @param row  Řádek 0 až 24.
 */
void cv_screen_pick(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row);

/**
 * @brief Uvolní texturu mapy obrazovky (v testech jen stav) a zneplatní její otisk.
 * @pre UI vlákno s platným kontextem GL.
 */
void cv_screen_release(void);

/**
 * @brief Levá část pohledu Screen: pruh upozornění, mapa textu 40 x 25 (nebo text, proč mapa není), kurzor buňky,
 *        výskyty vybraných znaků, obsluha myši a kláves.
 *
 * Mapu kreslí jen v režimech @ref CG_SCR_TEXT a @ref CG_SCR_MZ800_DMD0C s platným generátorem
 * (`scr.gen_source >= 0`). Klik a šipky vyberou v archu znak buňky (cg_screen_glyph_to_index()
 * zobrazeného zdroje; surový zdroj znaky obrazovky nemá); když ho zobrazený zdroj nemá, výběr se
 * nemění a stavový řádek to řekne. Dvojklik a Enter přepnou na pohled Canvas.
 *
 * @param snap Snímek; nesmí být NULL.
 * @pre Uvnitř levé části okna (`##cg_left`), UI vlákno.
 * @post Háčky testů `scr_*` odpovídají tomuto kreslení.
 */
void cv_screen_left(const st_CG_SNAPSHOT *snap);

/**
 * @brief Pravý sloupec pohledu Screen: karty CHARACTERS (zmenšený arch), CHARACTER a COMPARE.
 * @param snap Snímek; nesmí být NULL. Bez znaků zobrazeného zdroje se karty znaků nekreslí.
 * @pre Uvnitř pravé části okna (`##cg_right`).
 */
void cv_screen_right(const st_CG_SNAPSHOT *snap);

/**
 * @brief Text středu stavového řádku v pohledu Screen: buňka pod myší (jinak kurzor buňky) a její znak ("x 17  y 12  1:41").
 * @param snap Snímek.
 * @param[out] buf  Výstup; prázdný = mapa se nekreslí.
 * @param size Velikost výstupu.
 */
void cv_screen_status_mid(const st_CG_SNAPSHOT *snap, char *buf, size_t size);

/**
 * @brief Použití znaků obrazovky: počet buněk textu pro každý glyf (`sada * 256 + kód`).
 *
 * Počítá se jednou za snímek okna (a znovu při změně zobrazeného zdroje v témže snímku) podle
 * kódu a sady, ne podle obrazu znaku; jen když snímek platí, text obrazovky je k dispozici,
 * obrazovka není v režimu MZ-800 a zobrazený zdroj není surový. Při zmrazení se snímek nemění,
 * takže se nemění ani počty.
 *
 * @param snap Snímek.
 * @return Ukazatel na @ref CG_SCREEN_GLYPHS počtů (statické pole, platí do dalšího volání v jiném
 *         snímku), nebo NULL = použití není k dispozici.
 */
const uint16_t *cv_screen_usage(const st_CG_SNAPSHOT *snap);

/**
 * @brief Počet buněk obrazovky se znakem zobrazeného zdroje.
 * @param snap Snímek.
 * @param s    Rozvržení zobrazeného zdroje.
 * @param ch   Index znaku ve zdroji.
 * @return Počet buněk (0 = znak není na obrazovce nebo ho obrazovka kódem nemůže ukázat); -1 = použití není k dispozici.
 */
int cv_screen_char_use(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned ch);

/**
 * @brief Zdroj dat modulu cg_screen ze snímku (text, atributy, generátor obrazovky, offsety řádků,
 *        paleta MZ-1500 při `scr.palette_on`).
 * @param snap Snímek s `scr.gen_source` 0 až CG_SOURCE_COUNT - 1.
 * @param[out] src Zdroj (ukazatele do snímku; platí, dokud snímek žije). Nesmí být NULL.
 */
void cv_scr_src(const st_CG_SNAPSHOT *snap, st_CG_SCREEN_SRC *src);

/* ----------------------------------------------------------------
 * Úpravy textu obrazovky (cg_view_text.cpp)
 * ---------------------------------------------------------------- */

/** @brief Jsou úpravy textu obrazovky zapnuté? */
bool cv_text_on(void);

/** @brief Probíhá tah úprav textu? Esc pak okno nezavírá. */
bool cv_text_busy(void);

/** @brief Tlačítko Edit text lišty pohledu Screen. */
void cv_text_toggle_button(void);

/**
 * @brief Řada 3 lišty: nástroje, znak a barvy, které se píšou, undo a redo.
 * @param snap Snímek.
 */
void cv_text_toolbar(const st_CG_SNAPSHOT *snap);

/**
 * @brief Obsluha myši nad mapou při zapnutých úpravách; volá se v každém snímku, kdy se mapa kreslí.
 * @param snap    Snímek s mapou.
 * @param col     Sloupec pod myší oříznutý do mapy.
 * @param row     Řádek pod myší oříznutý do mapy.
 * @param hovered Myš je nad mapou.
 */
void cv_text_mouse(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row, bool hovered);

/**
 * @brief Nakreslí obrys taženého obdélníku.
 * @param dl   Kreslicí seznam mapy.
 * @param o    Levý horní roh mapy.
 * @param cell Strana buňky v bodech obrazovky.
 */
void cv_text_draw(ImDrawList *dl, ImVec2 o, float cell);

/**
 * @brief Psaní z klávesnice na kurzor (znaky, Backspace, Delete, Enter); jen při fokusu mapy. Při tahu myší nepíše.
 * @param snap Snímek s mapou.
 * @post Písmena, číslice, mezerník, Enter, Backspace a Delete jsou v tomto snímku zamčené pro zkratky.
 */
void cv_text_keys(const st_CG_SNAPSHOT *snap);

/**
 * @brief Vrátí (nebo zopakuje) poslední krok úprav textu; přepsání buněk programem ohlásí stavový řádek.
 *
 * Při zmrazení a bez textu na obrazovce (režim MZ-800) nezapíše nic, krok zůstane a stavový řádek řekne důvod.
 *
 * @param snap Snímek.
 * @param redo true = zopakovat.
 */
void cv_text_undo(const st_CG_SNAPSHOT *snap, bool redo);

/** @brief Ukončí tah (tužka uloží krok undo, obdélník se zahodí); bez tahu nedělá nic. */
void cv_text_finish(void);

/** @brief Konec snímku okna: když se mapa v tomto snímku nekreslila, ukončí tah. */
void cv_text_flush(void);

/** @brief Výchozí stav úprav textu včetně zahození undo. */
void cv_text_reset(void);

/**
 * @brief Karta CELL pohledu Screen: buňka, adresy znaku a atributu, znak, sada, atribut, barvy atributu,
 *        na MZ-1500 s paletou i barvy na obrazovce (řádek Palette), zdroj generátoru, tlačítko Show in
 *        Memory Browser.
 * @param snap Snímek.
 * @param ci   Údaje o buňce kurzoru; NULL = mapa neplatí (všechny hodnoty "-", tlačítko zakázané).
 * @pre Uvnitř pravé části okna.
 */
void cv_card_cell(const st_CG_SNAPSHOT *snap, const st_CG_SCREEN_CELL *ci);

/**
 * @brief Anglické jméno barvy stroje 0 až 7, přeložené (Black, Blue, Red, Magenta, Green, Cyan, Yellow, White).
 * @param color Barva 0 až 7 (vyšší bity se ignorují).
 * @return Přeložený text; platí do změny jazyka.
 */
const char *cv_color_name(unsigned color);

#ifdef MZTEST_HEADLESS
/** @brief [test] Zapisovatelný stav pro testy (soubory těla doplňují své položky). */
st_CG_VIEW_UI_TEST *cv_test(void);
#endif

#endif /* CG_VIEW_INTERNAL_H */
