/**
 * @file   ui_chip.h
 * @brief  Sdílené prvky oken stavu čipu: zvýraznění změny, pás registru s bitovými buňkami, seznam registrů,
 *         bitové buňky, příznak, hex hodnota, porovnávací tabulka, tabulka "jméno hodnota", pruh údajů
 *         a nadpis oddílu.
 *
 * Doplňuje ui_widgets.h. Prvky jsou jen pro čtení (nic neovládají); barvy
 * berou z tokenů, rozměry jsou v logických pixelech krát měřítko UI
 * (ui_px()). Čísla, hex hodnoty a výčty se kreslí neproporcionálním písmem.
 *
 * Zvýraznění změny: volající drží pro každou sledovanou hodnotu paměť
 * st_UI_CHANGE (typicky statické pole okna). Hodnota, která se změnila po
 * aspoň UI_CHANGE_QUIET_S klidu, se po dobu UI_CHANGE_HOLD_S kreslí jantarově
 * (UI_COL_AMBER); hodnota měněná častěji (běžící čítač) po prvním bliknutí
 * zůstává bez zvýraznění. Pozorování začíná prvním vzorkem po vynulování
 * paměti (okno, které se v minulém snímku nekreslilo, paměť nuluje,
 * ui_change_frame_gap()) nebo po snímcích, ve kterých se paměť nevolala
 * (skrytá záložka). Co se dělo před začátkem pozorování, není známo, a bere
 * se jako neklid: první vzorek změnou není a změna zvýrazní až po
 * UI_CHANGE_QUIET_S klidu od začátku pozorování, takže hodnota měněná stále
 * po otevření okna ani po přepnutí záložky nezabliká.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui a uvnitř okna.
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

#ifndef UI_CHIP_H
#define UI_CHIP_H

#include <stdint.h>

#ifdef __cplusplus
#include "libs/imgui/imgui.h"
#else
#include <stdbool.h>
#endif

#include "ui-imgui/uikit/ui_widgets.h"

/* ================================================================
 * Rozměry v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Jak dlouho po změně je hodnota jantarová, v sekundách. */
#define UI_CHANGE_HOLD_S 0.5
/**
 * @brief Nejkratší klid před změnou, která se zvýrazní, v sekundách.
 *
 * Změna hodnotu zvýrazní jen tehdy, když od předchozí změny téže hodnoty
 * (nebo od začátku pozorování, je-li to první změna) uplynula aspoň tato
 * doba. Hodnota měněná častěji (běžící čítač) proto po prvním bliknutí
 * zůstává bez zvýraznění a po otevření okna nezabliká vůbec.
 */
#define UI_CHANGE_QUIET_S 0.5

/** @brief Strana buňky bitu. */
#define UI_BIT_CELL 22.0f
/** @brief Mezera mezi buňkami bitů. */
#define UI_BIT_CELL_GAP 2.0f
/** @brief Zaoblení rohů buňky bitu. */
#define UI_BIT_CELL_RADIUS 3.0f
/** @brief Velikost písma čísel bitů a popisků nad buňkami a pod nimi. */
#define UI_BIT_CAPTION_FONT 10.0f
/** @brief Mezera mezi popisky nad buňkami a buňkami. */
#define UI_BIT_CAPTION_GAP 2.0f
/** @brief Nejmenší vodorovná mezera mezi sousedními popisky nad buňkami. */
#define UI_BIT_CAPTION_SPACING 8.0f
/** @brief Strana buňky masky (ui_mask_cells()). */
#define UI_MASK_CELL 20.0f
/** @brief Strana buňky bitu v buňce porovnávací tabulky (ui_cmp_cell_reg()). */
#define UI_CMP_BIT_CELL 16.0f
/** @brief Velikost písma tabulek stavu čipu (jména, hodnoty, výčty). */
#define UI_CHIP_FONT 13.0f
/** @brief Velikost písma hex hodnoty v pásu registru. */
#define UI_BAND_HEX_FONT 18.0f
/** @brief Velikost písma hex hodnoty v řádku seznamu registrů. */
#define UI_REG_LIST_HEX_FONT 15.0f
/** @brief Vodorovný vnitřní okraj pásu registru a seznamu registrů. */
#define UI_BAND_PAD_X 12.0f
/** @brief Svislý vnitřní okraj pásu registru. */
#define UI_BAND_PAD_Y 8.0f
/** @brief Mezera mezi částmi pásu (jméno, hex, buňky, dekódování). */
#define UI_BAND_GAP 16.0f
/** @brief Výška řádku dekódování v pásu registru. */
#define UI_BAND_DECODE_ROW_H 16.0f
/** @brief Největší počet řádků dekódování jednoho pásu. */
#define UI_BAND_DECODE_MAX 12
/** @brief Největší počet polí bitů jednoho pásu (ui_reg_band_fields()). */
#define UI_BAND_FIELDS_MAX 8
/** @brief Výška řádku seznamu registrů. */
#define UI_REG_LIST_ROW_H 32.0f
/** @brief Výška řádku porovnávací tabulky a tabulky "jméno hodnota". */
#define UI_CMP_ROW_H 24.0f
/** @brief Největší počet sloupců hodnot porovnávací tabulky. */
#define UI_CMP_COLUMNS_MAX 8
/** @brief Mezera mezi sloupci porovnávací tabulky a mezi jménem a hodnotou tabulky "jméno hodnota". */
#define UI_CMP_COL_GAP 16.0f
/** @brief Největší podíl šířky porovnávací tabulky, který smí zabrat sloupec jmen. */
#define UI_CMP_NAME_MAX_FRAC 0.34f
/** @brief Mezera mezi dvojicemi pruhu údajů (ui_strip_*()). */
#define UI_STRIP_GAP 24.0f
/** @brief Průměr kontrolky příznaku (ui_flag()). */
#define UI_FLAG_LED 8.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Popis jednoho pole bitů v pásu registru.
 *
 * Invariant: `7 >= hi >= lo >= 0`.
 */
typedef struct {
    int hi;              /**< nejvyšší bit pole */
    int lo;              /**< nejnižší bit pole */
    const char *caption; /**< krátký popisek pod buňkami; smí být NULL */
} st_UI_BITFIELD;

/**
 * @brief Paměť zvýraznění změny jedné hodnoty.
 *
 * Nulová inicializace (memset) = bez historie. Paměť drží volající; při
 * zavřeném okně (i při skryté záložce) se neaktualizuje. Po otevření ji
 * okno nuluje (ui_change_frame_gap()); po snímcích bez volání začne
 * ui_change_update() pozorování znovu sama.
 *
 * Invarianty: `seen == false` znamená, že ostatní pole nemají význam;
 * při `seen == true` je `quiet_from > 0` a `quiet_from` není menší než čas
 * prvního vzorku současného pozorování; `lit_at <= quiet_from`; `lit_at == 0`
 * znamená, že žádná změna zvýraznění nezaložila.
 */
typedef struct {
    uint64_t last;     /**< poslední viděná hodnota */
    uint64_t prev;     /**< hodnota před poslední změnou (maska změny = last ^ prev) */
    double quiet_from; /**< začátek současného klidu: čas ImGui poslední změny, před první změnou čas prvního vzorku
                            pozorování (minulost před ním je neznámá a bere se jako neklid) */
    double lit_at;     /**< čas změny, která založila poslední zvýraznění (přišla po klidu); 0 = nikdy */
    int seen_frame;    /**< číslo snímku ImGui posledního volání ui_change_update(); 0 bez kontextu ImGui */
    bool seen;         /**< false do prvního volání (první hodnota není změna) */
} st_UI_CHANGE;

/**
 * @brief Zaznamená hodnotu do paměti změny a řekne, zda je právě zvýrazněná.
 *
 * První volání po vynulování paměti hodnotu jen uloží a začne pozorování
 * (`quiet_from` = současný čas). Pozorování začne znovu stejně i tehdy, když
 * se paměť v minulém snímku ImGui nevolala (skrytá záložka okna, řádek mimo
 * viditelnou část): hodnota viděná po takové mezeře změnou není, i když se
 * mezitím změnila. Hodnota jiná než poslední viděná je změna. Změna založí
 * zvýraznění jen tehdy, když od posledního z (předchozí změna, první vzorek
 * pozorování) uplynulo aspoň UI_CHANGE_QUIET_S. Zvýrazněno je, dokud od
 * zakládající změny uplynulo méně než UI_CHANGE_HOLD_S; další změny během té
 * doby zvýraznění neprodlužují a nové nezakládají.
 *
 * Mezera ve snímcích se pozná jen s kontextem ImGui; bez něj (testy s časem
 * z ui_change_test_set_time()) se volání berou jako souvislá.
 *
 * @param c     Paměť změny; NULL = bez sledování (vrací false).
 * @param value Současná hodnota.
 * @return true = hodnota se má kreslit jantarově.
 * @pre Uvnitř snímku ImGui (čas se bere z ImGui::GetTime()), nebo s časem vnuceným ui_change_test_set_time().
 * @post `c->seen` je true, `c->last == value` a `c->seen_frame` je současný snímek.
 */
bool ui_change_update(st_UI_CHANGE *c, uint64_t value);

/**
 * @brief Maska bitů, které se mají kreslit jantarově.
 *
 * @param c     Paměť změny; NULL = 0.
 * @param value Současná hodnota (obvykle `c->last`).
 * @param prev  Hodnota před poslední změnou (obvykle `c->prev`).
 * @return `value ^ prev`, je-li paměť právě zvýrazněná; jinak 0.
 * @pre Jako ui_change_update().
 */
uint64_t ui_change_mask(const st_UI_CHANGE *c, uint64_t value, uint64_t prev);

/**
 * @brief Zjistí, zda se okno v minulém snímku nekreslilo, a zapamatuje si současný snímek.
 *
 * Okno volá jednou za snímek, ve kterém kreslí obsah. Vrátí-li true, má
 * vynulovat své paměti st_UI_CHANGE: po otevření se začíná bez historie.
 *
 * @param last_frame Číslo snímku posledního kreslení (statická proměnná okna, počáteční hodnota libovolná).
 * @return true = minulý snímek se okno nekreslilo (nebo jde o první volání).
 * @pre Uvnitř snímku ImGui; @p last_frame není NULL.
 */
bool ui_change_frame_gap(int *last_frame);

/**
 * @brief [test] Vnutí čas pro zvýraznění změny místo ImGui::GetTime().
 * @param time_s Čas v sekundách; záporný = zpět na čas ImGui.
 */
void ui_change_test_set_time(double time_s);

/**
 * @brief Začne pás registru: kartu přes zbývající šířku obsahu okna se jménem registru a štítkem pod ním.
 *
 * Skladba:
 * @code
 *   ui_reg_band_begin(_("Control word"), _("last written"));
 *   ui_reg_band_value(cw, 8, &s_chg);
 *   ui_reg_band_fields(fields, 4);
 *   ui_reg_band_decode("SC", text, false);
 *   ui_reg_band_end();
 *   ui_tooltip(...);
 * @endcode
 *
 * Pás se celý vykreslí až v ui_reg_band_end() (texty se kopírují, nejvýš
 * UI_BAND_DECODE_MAX řádků dekódování). Pásy téhož okna mají sloupec jmen
 * stejně široký (podle nejširšího jména z minulého snímku).
 *
 * @param name Přeložené jméno registru; NULL = prázdné.
 * @param tag  Přeložený štítek pod jménem (směr, původ hodnoty); NULL nebo prázdný = bez štítku. Dlouhý štítek
 *             se zalomí na víc řádků.
 * @pre Uvnitř okna; pásy se nevnořují.
 * @post Volající MUSÍ zavolat ui_reg_band_end().
 */
void ui_reg_band_begin(const char *name, const char *tag);

/**
 * @brief Hodnota pásu: hex s předponou "0x" a řada buněk bitů s čísly bitů nad nimi (nejvyšší bit vlevo).
 *
 * @param value Hodnota registru.
 * @param bits  Počet bitů, 1 až 8.
 * @param chg   Paměť změny; NULL = bez zvýraznění. Jantarově se kreslí hex hodnota a buňky bitů změněných při
 *              poslední změně.
 * @pre Mezi ui_reg_band_begin() a ui_reg_band_end().
 */
void ui_reg_band_value(unsigned value, int bits, st_UI_CHANGE *chg);

/**
 * @brief Hodnota pásu jako ui_reg_band_value() s vlastními popisky nad buňkami a se zašedlými buňkami.
 *
 * @param value    Hodnota registru.
 * @param bits     Počet bitů, 1 až 8.
 * @param chg      Paměť změny; NULL = bez zvýraznění.
 * @param captions Popisky nad buňkami místo čísel bitů, @p bits položek, první patří nejvyššímu bitu;
 *                 NULL = čísla bitů. Rozteč buněk se rozšíří podle nejširšího popisku.
 * @param dim_mask Maska bitů, jejichž buňky se kreslí zašedle a bez výplně (hodnota není směrodatná).
 * @pre Mezi ui_reg_band_begin() a ui_reg_band_end().
 */
void ui_reg_band_value_ex(unsigned value, int bits, st_UI_CHANGE *chg, const char *const *captions, unsigned dim_mask);

/**
 * @brief Pole bitů pásu: svorka pod buňkami pole a pod ní popisek.
 *
 * @param fields Pole bitů (kopírují se); popisek širší než pole přesahuje do stran.
 * @param count  Počet polí, nejvýš UI_BAND_FIELDS_MAX.
 * @pre Po ui_reg_band_value() téhož pásu.
 */
void ui_reg_band_fields(const st_UI_BITFIELD *fields, int count);

/**
 * @brief Přidá řádek dekódování do pravé části pásu.
 *
 * Řádek, který se do pásu nevejde, se zkrátí výpustkou a celý je v bublině.
 *
 * @param tag    Krátké označení bitů neproporcionálním písmem vedlejší barvou (např. "D3-D1"); NULL = bez označení.
 * @param text   Přeložený text; NULL = prázdný.
 * @param dimmed true = text vedlejší barvou.
 * @pre Mezi ui_reg_band_begin() a ui_reg_band_end(); nejvýš UI_BAND_DECODE_MAX řádků (další se zahodí).
 */
void ui_reg_band_decode(const char *tag, const char *text, bool dimmed);

/**
 * @brief Další řádky dekódování začnou nový sloupec vpravo od dosavadních.
 * @pre Mezi ui_reg_band_begin() a ui_reg_band_end().
 */
void ui_reg_band_decode_column(void);

/**
 * @brief Poznámka pod řádky dekódování (malé písmo, vedlejší barva, přes všechny sloupce dekódování).
 * @param text Přeložený text; NULL nebo prázdný = bez poznámky.
 * @pre Mezi ui_reg_band_begin() a ui_reg_band_end().
 */
void ui_reg_band_note(const char *text);

/**
 * @brief Uzavře a vykreslí pás registru.
 * @pre Předcházelo ui_reg_band_begin().
 * @post Poslední položkou ImGui je jméno registru se štítkem (bublinu přidá ui_tooltip()); další prvek
 *       následuje s mezerou UI_ROW_GAP.
 */
void ui_reg_band_end(void);

/**
 * @brief Začne seznam registrů: kartu přes zbývající šířku obsahu okna s jedním řádkem na registr.
 *
 * @param id Řetězec pro ID seznamu (ImGui::PushID()).
 * @return true = seznam je otevřený a volající MUSÍ zavolat ui_reg_list_end(); false = okno se nekreslí.
 * @pre Uvnitř okna; seznamy se nevnořují a nesmějí ležet uvnitř tabulky ImGui (kreslí do vlastních vrstev).
 */
bool ui_reg_list_begin(const char *id);

/**
 * @brief Řádek seznamu registrů: jméno, hex hodnota, buňky bitů a poznámka.
 *
 * Hex hodnoty a buňky všech řádků mají společné levé hrany. Čísla bitů
 * jsou jednou nad buňkami prvního řádku. Poznámka, která se nevejde, se
 * zkrátí výpustkou a celá je v bublině. Uvnitř ImGui::BeginDisabled() se
 * řádek kreslí zašedle.
 *
 * @param name  Přeložené jméno registru.
 * @param value Hodnota.
 * @param bits  Počet bitů, 1 až 8.
 * @param note  Poznámka vedlejší barvou; NULL nebo prázdná = bez poznámky.
 * @param chg   Paměť změny; NULL = bez zvýraznění.
 * @pre Mezi ui_reg_list_begin() a ui_reg_list_end().
 * @post Poslední položkou ImGui je jméno registru (bublinu přidá ui_tooltip()).
 */
void ui_reg_list_row(const char *name, unsigned value, int bits, const char *note, st_UI_CHANGE *chg);

/**
 * @brief Uzavře seznam registrů.
 * @pre ui_reg_list_begin() vrátila true.
 * @post Další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_reg_list_end(void);

/**
 * @brief Řada buněk bitů (nejvyšší bit vlevo), svisle vystředěná na řádek textu současného písma.
 *
 * Buňka s hodnotou 1 má výplň UI_COL_SELECTED a číslici hlavní barvou,
 * buňka s hodnotou 0 jen okraj a číslici vedlejší barvou: stav se liší
 * výplní, ne jen barvou. Buňky změněných bitů mají číslici a okraj jantarově.
 *
 * @param value        Hodnota.
 * @param bits         Počet bitů, 1 až 8.
 * @param captions     Popisky nad buňkami, @p bits položek (první patří nejvyššímu bitu); NULL = bez popisků.
 * @param changed_mask Maska bitů kreslených jantarově (ui_change_mask()).
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je celá řada.
 */
void ui_bit_cells(unsigned value, int bits, const char *const *captions, uint64_t changed_mask);

/**
 * @brief Řada buněk masky: buňka nese vlastní popisek a je vyplněná, když je její bit nastavený.
 *
 * Pro masky, jejichž bity mají jména (roviny VRAM I až IV). Nejnižší bit
 * je vlevo. Řada je svisle vystředěná na řádek textu současného písma.
 *
 * @param mask         Maska.
 * @param count        Počet buněk, 1 až 8.
 * @param labels       Popisky buněk, @p count položek (první patří bitu 0).
 * @param changed_mask Maska bitů kreslených jantarově.
 * @pre Uvnitř okna; @p labels není NULL.
 * @post Poslední položkou ImGui je celá řada.
 */
void ui_mask_cells(unsigned mask, int count, const char *const *labels, uint64_t changed_mask);

/**
 * @brief Příznak: kontrolka (0 = dutý kroužek, 1 = plný zelený kruh) a číslice neproporcionálním písmem.
 * @param on Stav příznaku.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je příznak.
 */
void ui_flag(bool on);

/**
 * @brief Hex hodnota neproporcionálním písmem současné velikosti: předpona "0x" vedlejší barvou a číslice.
 * @param value   Hodnota.
 * @param digits  Počet číslic, 1 až 8 (doplňuje se nulami, velká písmena).
 * @param changed true = číslice jantarově.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je hodnota.
 */
void ui_hex_text(unsigned value, int digits, bool changed);

/**
 * @brief Otevře porovnávací tabulku: jména řádků vlevo a stejně široké sloupce hodnot vedle sebe.
 *
 * Tabulka leží přes zbývající šířku obsahu okna. Záhlaví sloupců je
 * verzálkami malým písmem vedlejší barvou (předpona hex čísla "0x" zůstává
 * malá); první sloupec (jména) záhlaví nemá. Sloupec jmen má šířku nejširšího jména z minulého snímku, nejvýš
 * UI_CMP_NAME_MAX_FRAC šířky tabulky (delší jméno se zkrátí výpustkou).
 *
 * @param id           Řetězec pro ID tabulky (ImGui::PushID()).
 * @param columns      Přeložená záhlaví sloupců hodnot.
 * @param column_count Počet sloupců hodnot, 1 až UI_CMP_COLUMNS_MAX.
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_cmp_table_end(); false = nekreslí se.
 * @pre Uvnitř okna; porovnávací tabulky se nevnořují.
 */
bool ui_cmp_table_begin(const char *id, const char *const *columns, int column_count);

/**
 * @brief Začne další řádek porovnávací tabulky výšky UI_CMP_ROW_H se jménem v prvním sloupci.
 * @param name Přeložené jméno řádku.
 * @pre Uvnitř otevřené porovnávací tabulky.
 * @post Poslední položkou ImGui je jméno (bublinu přidá ui_tooltip()); další buňka patří prvnímu sloupci hodnot.
 */
void ui_cmp_row(const char *name);

/**
 * @brief Začne další řádek porovnávací tabulky dané výšky (řádek s kresbou).
 * @param name      Přeložené jméno řádku.
 * @param h_logical Výška řádku v logických px.
 * @pre Jako ui_cmp_row().
 */
void ui_cmp_row_ex(const char *name, float h_logical);

/**
 * @brief Textová buňka porovnávací tabulky (neproporcionální písmo).
 *
 * Text, který se do sloupce nevejde, se zkrátí výpustkou a celý je v bublině.
 *
 * @param text   Text; NULL = prázdná buňka.
 * @param dimmed true = vedlejší barvou.
 * @param chg    Paměť změny; NULL = bez zvýraznění.
 * @param value  Hodnota, podle které se pozná změna (číslo výčtu, čítač).
 * @pre Po ui_cmp_row(); buněk nejvýš tolik, kolik má tabulka sloupců (další se zahodí).
 */
void ui_cmp_cell_text(const char *text, bool dimmed, st_UI_CHANGE *chg, uint64_t value);

/**
 * @brief Buňka porovnávací tabulky s hodnotou hex a desítkově, např. "0x01A4  420".
 * @param value  Hodnota.
 * @param digits Počet hex číslic, 1 až 8.
 * @param chg    Paměť změny; NULL = bez zvýraznění.
 * @pre Jako ui_cmp_cell_text().
 */
void ui_cmp_cell_hexdec(unsigned value, int digits, st_UI_CHANGE *chg);

/**
 * @brief Buňka porovnávací tabulky s příznakem (kontrolka a číslice jako ui_flag()).
 * @param on  Stav příznaku.
 * @param chg Paměť změny; NULL = bez zvýraznění (při změně je číslice jantarová).
 * @pre Jako ui_cmp_cell_text().
 */
void ui_cmp_cell_flag(bool on, st_UI_CHANGE *chg);

/**
 * @brief Buňka porovnávací tabulky s registrem: hex hodnota a řada malých buněk bitů bez popisků.
 *
 * Pro registry, jejichž bity okno nepojmenovává (registry SIO). Hex hodnota
 * leží na levé hraně sloupce, buňky bitů (strana UI_CMP_BIT_CELL, nejvyšší
 * bit vlevo) za ní; ve všech řádcích tabulky mají stejné hrany.
 *
 * @param value Hodnota registru.
 * @param bits  Počet bitů, 1 až 8 (užší registr má buňky zarovnané k nejnižšímu bitu osmibitových).
 * @param chg   Paměť změny; NULL = bez zvýraznění. Jantarově se kreslí hex hodnota a buňky změněných bitů.
 * @pre Jako ui_cmp_cell_text().
 */
void ui_cmp_cell_reg(unsigned value, int bits, st_UI_CHANGE *chg);

/**
 * @brief Buňka porovnávací tabulky s hex hodnotou a textem za ní, např. "0x20  SECTOR_READ".
 *
 * Text, který se do sloupce nevejde, se zkrátí výpustkou a celý je v bublině.
 *
 * @param value  Hodnota.
 * @param digits Počet hex číslic, 1 až 8.
 * @param text   Text za hodnotou (neproporcionální písmo); NULL nebo prázdný = jen hex hodnota.
 * @param dimmed true = číslice i text vedlejší barvou.
 * @param chg    Paměť změny (podle @p value); NULL = bez zvýraznění.
 * @pre Jako ui_cmp_cell_text().
 */
void ui_cmp_cell_hex(unsigned value, int digits, const char *text, bool dimmed, st_UI_CHANGE *chg);

/**
 * @brief Buňka porovnávací tabulky s cestou k souboru.
 *
 * Cesta širší než sloupec se zkrátí uprostřed (začátek, "..." a konec)
 * a celá je v bublině; šířka sloupce se nemění.
 *
 * @param path   Cesta (UTF-8); NULL nebo prázdná = prázdná buňka.
 * @param dimmed true = vedlejší barvou.
 * @pre Jako ui_cmp_cell_text().
 */
void ui_cmp_cell_path(const char *path, bool dimmed);

/**
 * @brief Buňka porovnávací tabulky pro vlastní kresbu: vrátí její obdélník.
 * @param[out] min Levý horní roh plochy buňky (bez mezery mezi sloupci).
 * @param[out] max Pravý dolní roh plochy buňky.
 * @return true = buňka je vidět a volající do ní smí kreslit (ImGui::GetWindowDrawList()).
 * @pre Jako ui_cmp_cell_text(); ukazatele nejsou NULL.
 * @post Poslední položkou ImGui je plocha buňky.
 */
bool ui_cmp_cell_custom(ImVec2 *min, ImVec2 *max);

/**
 * @brief Příští řádek porovnávací tabulky oddělí od předchozího silnější linka (hranice skupin řádků).
 * @pre Uvnitř otevřené porovnávací tabulky.
 */
void ui_cmp_divider(void);

/**
 * @brief Uzavře porovnávací tabulku.
 * @pre ui_cmp_table_begin() vrátila true.
 * @post Další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_cmp_table_end(void);

/**
 * @brief Otevře tabulku "jméno hodnota": jména vlevo vedlejší barvou, hodnoty se společnou levou hranou.
 *
 * Tabulka leží přes zbývající šířku obsahu (uvnitř buňky tabulky ImGui
 * přes šířku buňky). Hodnotu řádku kreslí volající libovolnými prvky
 * (ui_kv_text(), ui_flag(), ui_hex_text(), ui_mask_cells(), ...). Levá
 * hrana hodnot je podle nejširšího jména z minulého snímku.
 *
 * @param id Řetězec pro ID tabulky (ImGui::PushID()).
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_kv_table_end(); false = nekreslí se.
 * @pre Uvnitř okna; tabulky "jméno hodnota" se nevnořují.
 */
bool ui_kv_table_begin(const char *id);

/**
 * @brief Začne řádek tabulky "jméno hodnota" výšky UI_CMP_ROW_H.
 * @param name Přeložené jméno; při přetečení se zkrátí výpustkou.
 * @pre Uvnitř otevřené tabulky "jméno hodnota".
 * @post Poslední položkou ImGui je jméno (bublinu přidá ui_tooltip()); kurzor stojí na levé hraně hodnot
 *       a platí písmo tabulky (UI_CHIP_FONT), takže další prvky tvoří hodnotu řádku.
 */
void ui_kv_row(const char *name);

/**
 * @brief Textová hodnota řádku tabulky "jméno hodnota" (neproporcionální písmo).
 *
 * Text, který se do řádku nevejde, se zkrátí výpustkou a celý je v bublině.
 *
 * @param text   Text; NULL = prázdný.
 * @param dimmed true = vedlejší barvou.
 * @param chg    Paměť změny; NULL = bez zvýraznění.
 * @param value  Hodnota, podle které se pozná změna.
 * @pre Po ui_kv_row().
 * @post Poslední položkou ImGui je text.
 */
void ui_kv_text(const char *text, bool dimmed, st_UI_CHANGE *chg, uint64_t value);

/**
 * @brief Uzavře tabulku "jméno hodnota".
 * @pre ui_kv_table_begin() vrátila true.
 * @post Další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_kv_table_end(void);

/**
 * @brief Začne pruh údajů: řadu dvojic "jméno hodnota" malým písmem, která se při nedostatku místa zalomí.
 * @pre Uvnitř okna; pruhy se nevnořují.
 * @post Volající MUSÍ zavolat ui_strip_end().
 */
void ui_strip_begin(void);

/**
 * @brief Dvojice pruhu údajů s příznakem (kontrolka a číslice).
 * @param name Přeložené jméno.
 * @param on   Stav příznaku.
 * @param chg  Paměť změny; NULL = bez zvýraznění.
 * @pre Mezi ui_strip_begin() a ui_strip_end().
 * @post Poslední položkou ImGui je dvojice (bublinu přidá ui_tooltip()).
 */
void ui_strip_flag(const char *name, bool on, st_UI_CHANGE *chg);

/**
 * @brief Dvojice pruhu údajů s textovou hodnotou.
 * @param name  Přeložené jméno.
 * @param value Hodnota; NULL = prázdná.
 * @param mono  true = hodnota neproporcionálním písmem.
 * @param tone  Barva hodnoty: UI_STATUS_IDLE vedlejší, UI_STATUS_WARN jantarová, UI_STATUS_OK zelená,
 *              UI_STATUS_ERROR červená, jinak hlavní barva textu (UI_STATUS_REC).
 * @param chg   Paměť změny; NULL = bez zvýraznění.
 * @param chg_value Hodnota, podle které se pozná změna.
 * @pre Mezi ui_strip_begin() a ui_strip_end().
 * @post Poslední položkou ImGui je dvojice (bublinu přidá ui_tooltip()).
 */
void ui_strip_text(const char *name, const char *value, bool mono, en_UI_STATUS tone, st_UI_CHANGE *chg, uint64_t chg_value);

/**
 * @brief Dvojice pruhu údajů s hex hodnotou (předpona "0x" vedlejší barvou, číslice neproporcionálním písmem).
 * @param name   Přeložené jméno.
 * @param value  Hodnota.
 * @param digits Počet hex číslic, 1 až 8.
 * @param chg    Paměť změny; NULL = bez zvýraznění.
 * @pre Mezi ui_strip_begin() a ui_strip_end().
 * @post Poslední položkou ImGui je dvojice (bublinu přidá ui_tooltip()).
 */
void ui_strip_hex(const char *name, unsigned value, int digits, st_UI_CHANGE *chg);

/**
 * @brief Uzavře pruh údajů.
 * @pre Předcházelo ui_strip_begin().
 * @post Další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_strip_end(void);

/**
 * @brief Nadpis oddílu okna stavu čipu: verzálky malým písmem vedlejší barvou a linka do pravého okraje obsahu.
 * @param caption Přeložený nadpis; NULL nebo prázdný = jen linka.
 * @pre Uvnitř okna.
 */
void ui_chip_section(const char *caption);

#ifdef __cplusplus
}

/**
 * @brief [test] Obdélník buňky naposledy kreslené řady ui_bit_cells(), buněk pásu nebo řádku seznamu registrů.
 * @param bit Číslo bitu (0 = nejnižší); mimo rozsah vrací nulový obdélník.
 * @return Rám buňky (x0, y0, x1, y1) v souřadnicích obrazovky.
 */
ImVec4 ui_chip_test_cell_rect(int bit);

/**
 * @brief [test] Obdélník hex hodnoty naposledy kresleného řádku seznamu registrů nebo pásu.
 * @return Obdélník (x0, y0, x1, y1) včetně předpony "0x".
 */
ImVec4 ui_chip_test_hex_rect(void);

/**
 * @brief [test] Obdélník textu naposledy kreslené buňky porovnávací tabulky.
 * @return Obdélník (x0, y0, x1, y1); x0 je levá hrana sloupce.
 */
ImVec4 ui_chip_test_cmp_cell_rect(void);

/**
 * @brief [test] Levá hrana hodnot tabulky "jméno hodnota" v naposledy začatém řádku.
 * @return Souřadnice x v pixelech obrazovky.
 */
float ui_chip_test_kv_value_x(void);
#endif

#endif /* UI_CHIP_H */
