/*
 * File:   mz800_framebuffer.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 5. července 2015, 8:43
 *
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

#ifndef MZ800_FRAMEBUFFER_H
#define MZ800_FRAMEBUFFER_H
#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>
#include "hw-generic/gdg/video.h"

typedef enum en_SCRSTS
{
    SCRSTS_IS_NOT_CHANGED = 0,
    SCRSTS_PREVIOUS_IS_CHANGED,
    SCRSTS_THIS_IS_CHANGED,
} en_SCRSTS;

typedef enum en_FBSTATE
{
    FB_STATE_NOT_CHANGED = 0,
    FB_STATE_SCREEN_CHANGED = (1 << 0),
    FB_STATE_BORDER_CHANGED = (1 << 1),
} en_FBSTATE;

#define GDG_FRAMEBUFFER_PIXBUF_COUNT 3
#define GDG_FRAMEBUFFER_PIXBUF_SIZE (VIDEO_DISPLAY_WIDTH * VIDEO_DISPLAY_HEIGHT)

typedef struct gdg_framebuffer_t
{
    uint8_t pixbuff[GDG_FRAMEBUFFER_PIXBUF_COUNT][GDG_FRAMEBUFFER_PIXBUF_SIZE];
    uint8_t *pixels;
    int pixels_id;

    en_FBSTATE framebuffer_state; /**< nenulova hodnota, pokud je potreba zobrazit novy obsah framebufferu */
    en_SCRSTS screen_changes; /**< nenulova hodnota, pokud v tomto nebo predchozim snimku probehly zmeny */
    en_SCRSTS border_changes; /**< nenulova hodnota, pokud v tomto nebo predchozim snimku probehly zmeny */

    bool flag_20ms_passed;    /**< pokud prave nebezime v Normal speed, tak tento flag zajisti, ze iface_video provede aktualizaci snimku */
} gdg_framebuffer_t;

extern gdg_framebuffer_t g_framebuffer;

extern void framebuffer_init(void);

extern void framebuffer_MZ800_current_screen_row_fill(unsigned last_pixel);
extern void framebuffer_MZ800_all_screen_rows_fill(void);

/**
 * @brief Nakreslí aktuální řádek canvasu v režimu MZ-700 (na konci HBLN).
 *
 * Nedělá nic, pokud řádek už nakreslilo přepnutí režimu uprostřed řádku
 * (g_gdg.mz700_skip_row == beam_row + 1).
 *
 * @pre Emu vlákno; aktuální řádek je v canvasu.
 */
extern void framebuffer_update_MZ700_current_screen_row(void);

/**
 * @brief Nejmenší konec M-cyklu zápisu (sloupec), po kterém buňky 0 a 1 řádku režimu MZ-700 zápis už neukážou.
 *
 * Na MZ-800 se znak zapsaný do buňky 0 řádku ukáže ještě s T1 zápisu ve
 * sloupci 113, od 114 už ne (emu-experiments gdg-meas, měření 19, test 5:
 * 115 průchodů, shodně s C modelem netlistu). Buňka 1 má na stroji stejnou
 * mez (měření 21, test 1: 96 průchodů; C model gdg-mz800 58f3d0e totéž).
 * Konec M-cyklu zápisu bez čekání je T1 + 15.
 */
#define FB_MZ700_CELL0_READ_E 129u

/**
 * @brief Ohlásí zápis do textové VRAM režimu MZ-700 (znak nebo atribut) před jeho provedením.
 *
 * Řádek režimu MZ-700 se kreslí najednou na konci HBLN (sloupec 154)
 * s obsahem VRAM v tu chvíli. Stroj ale buňky 0 a 1 čte dřív: zápis, jehož
 * M-cyklus končí ve sloupcích FB_MZ700_CELL0_READ_E až 153 řádku canvasu, se
 * v nich na tom řádku neukáže (ukáže se až na dalším řádku). Funkce si
 * takový zápis zapamatuje (řádek, offset, původní bajt; nejvýš dva na řádek,
 * víc jich do 25 bodů nevejde) a
 * framebuffer_update_MZ700_current_screen_row() pak buňku nakreslí
 * s původním bajtem, pokud zápis mířil na její znak nebo atribut. Atribut
 * buňky 1 a další buňky řádku nejsou měřené; další buňky se neupravují.
 * V DMD 0Ch až 0Fh se neuplatní (neměřeno).
 *
 * @param addr Offset ve VRAM (1000h až 1FFFh: znaky od 1000h, atributy od 1800h).
 * @pre Emu vlákno; čas GDG je synchronizovaný na konec M-cyklu zápisu;
 *      bajt na @p addr ještě není přepsaný.
 * @post Zapamatované zápisy platí jen pro aktuální řádek.
 */
extern void framebuffer_MZ700_text_write_before(uint16_t addr);

/**
 * @brief Obraz aktuálního řádku při přepnutí DMD z režimu MZ-800 do MZ-700
 *        nebo zpět.
 *
 * Nový režim se na obraze projeví od bodu canvasu @p x (spočítá ho
 * gdg_write_regDMD() podle měření U7); body před ním zůstanou ve starém
 * režimu. Při přechodu do režimu MZ-700 se volá dvakrát: před změnou DMD
 * (@p done = 0, dokreslí grafiku po @p x) a po ní (@p done = 1, nakreslí
 * zbytek řádku v režimu MZ-700). Při přechodu z režimu MZ-700 stačí volání
 * s @p done = 0: nakreslí část řádku před @p x v režimu MZ-700 a grafiku od
 * @p x nechá na kreslení s paprskem (g_gdg.canvas_split_x). Poslední buňka
 * před @p x má vlastní vzor, ale barvy z paletových registrů, tedy atribut
 * předchozí buňky (u buňky 0 viz gdg_palette_after_mz700()); do 640x200 je
 * užší. Při přechodu do režimu MZ-700 má první buňka grafický bajt jako vzor
 * a bajt roviny II jako atribut. Totéž platí pro DMD 0Ch až 0Fh, kde má
 * buňka navíc druhou polovinu.
 *
 * Část řádku v režimu MZ-700 se kreslí hned, s obsahem VRAM v okamžiku
 * zápisu DMD (zápis CPU do textové VRAM se na stroji ve viditelné části
 * řádku stejně projeví až od dalšího řádku).
 *
 * @param x Bod canvasu, od kterého platí nový režim (může být < 0 nebo
 *          >= VIDEO_CANVAS_WIDTH: celý řádek nový, resp. starý režim).
 *          VIDEO_CANVAS_WIDTH při přechodu z režimu MZ-700 znamená přepnutí
 *          hned za buňkou 39, ta má tedy barvy z paletových registrů.
 * @param new_dmd Nová hodnota DMD; bit MZ-700 určuje směr přechodu.
 * @param done Nenulové = volání po změně registru DMD.
 * @pre Emu vlákno; čas GDG je konec M-cyklu zápisu DMD. Při přechodu
 *      z režimu MZ-700 jsou paletové registry už po gdg_palette_after_mz700().
 * @post g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED.
 *
 * Přepnutí do režimu MZ-700 a zpět na jednom řádku: režim MZ-700 platí jen
 * mezi oběma místy přepnutí, body před prvním zůstávají v grafice (místo
 * prvního přepnutí si funkce pamatuje do konce řádku).
 */
extern void framebuffer_mode700_switch(int x, unsigned new_dmd, int done);

/**
 * @brief Promítne do aktuálního řádku přepnutí mezi DMD 08h až 0Bh a 0Ch až 0Fh (oba s bitem MZ-700).
 *
 * Řádek v režimu MZ-700 se kreslí celý najednou na konci HBLN; změna bitu 2
 * registru DMD uvnitř okna canvasu by se tak ukázala až od dalšího řádku.
 * Na stroji platí nový režim od hrany registru DMD (emu-experiments
 * gdg-meas, měření 19 test 2: 08h -> 0Ch 5 průchodů shodně s C modelem
 * netlistu; 0Ch -> 08h o 2 px později než model). Volá se dvakrát: před
 * změnou DMD (@p done = 0; když řádek ještě nakreslený není a přepnutí padne
 * do okna, nakreslí ho ve starém režimu a zruší kreslení na konci HBLN)
 * a po ní (@p done = 1; body od @p x překreslí v novém režimu).
 *
 * Mezi hranou registru (bod @p x - 6) a prvním bodem nového režimu leží
 * přechodové body ze staré buňky: do 0Ch čtyři (bity 5, 6 a 7 vzoru po 1 px
 * a jeden bod v barvě popředí buňky), do 08h šest (tři bity druhé poloviny
 * buňky 0Ch, každý 2 px). Změřeno jen pro T1 zápisu 180 až 184 s obsahem
 * měřicího programu; čtvrtý bod do 0Ch má C model netlistu u části obsahu
 * jiný (hypotéza).
 *
 * @param x Bod canvasu, od kterého platí nový režim: sloupec hrany registru
 *          + 6 (může být < 0 nebo >= VIDEO_CANVAS_WIDTH: celý řádek nový,
 *          resp. starý režim). V 0Ch až 0Fh leží bod canvasu i ve sloupci
 *          152 + i, hrana registru tedy v bodě @p x - 4.
 * @param rendered Nenulové = řádek už je nakreslený (konec M-cyklu zápisu
 *          leží v okně canvasu nebo za ním).
 * @param done Nenulové = volání po změně registru DMD.
 * @pre Emu vlákno; čas GDG je konec M-cyklu zápisu DMD; starý i nový DMD
 *      mají bit MZ-700.
 * @post g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED.
 */
extern void framebuffer_mode700_variant_switch(int x, int rendered, int done);

/**
 * @brief Zapomene stav kreslení vázaný na jeden řádek rastru.
 *
 * Pomocný řádek režimu 640 (kam je nakreslený) a místo přepnutí 320 -> 640
 * platí jen v řádku, kde vznikly. Volá se na konci každého řádku (událost
 * MZEVENT_GDG_SCREEN_ROW_END) a po načtení snapshotu, aby stav nepřešel
 * na stejný řádek dalšího snímku.
 *
 * @pre Emu vlákno (nebo pozastavená emulace).
 * @post Další kreslení řádku v režimu 640 začne načtením od začátku bajtu,
 *       žádný řádek nemá zaznamenané přepnutí 320 -> 640.
 */
extern void framebuffer_row_state_reset(void);

/**
 * @brief Na konci viditelné části řádku porovná jeho geometrii s geometrií, se kterou je ve framebufferu nakreslený.
 *
 * Geometrie řádku (bit 2 DMD v okamžiku hran začátku canvasu, konce canvasu
 * a konce borderu, zkrácení řádku CKSW) určuje, kterým sloupcům patří canvas,
 * border a zatemnění (152, 153, 792, 793 a 911 až 927). Když se liší (změna
 * režimu 320 / 640 zápisem DMD, resetem nebo jinou cestou, změna CKSW),
 * označí obraz i border ke kreslení: border tohoto řádku a další řádky
 * se nakreslí hned, řádky před ním v příštím snímku. Starý obsah tak zůstane
 * nejvýš do konce rozpracovaného snímku, ať geometrii změnilo cokoliv.
 * Je to jediné místo, které kvůli geometrii border ke kreslení označuje:
 * zápis DMD, zápis CKSW ani gdg_reset() to nedělají (gdg_reset() označí
 * border jen při změně jeho barvy).
 *
 * Volá se z události MZEVENT_GDG_AFTER_LAST_VISIBLE_PIXEL (po načtení CKSW
 * v HBLN_START, tedy s konečnou délkou řádku) před kreslením borderu.
 *
 * @pre Emu vlákno; g_gdg.beam_row je řádek, jehož viditelná část právě skončila.
 * @post Při jiné geometrii: g_framebuffer.border_changes a screen_changes =
 *       SCRSTS_THIS_IS_CHANGED. Geometrie řádku je zapamatovaná.
 */
extern void framebuffer_row_geometry_check(void);

/**
 * @brief Zapamatuje všem řádkům ustálenou geometrii podle současného DMD a CKSW.
 *
 * Pro místa, kde je celý framebuffer nakreslený (nebo načtený) podle
 * ustáleného stavu: start emulátoru (prázdný framebuffer), úplné překreslení
 * framebuffer_border_all_rows_fill() a načtení snapshotu (pixely ze snapshotu).
 * Řádky, které se pak nakreslí s jinou geometrií, najde
 * framebuffer_row_geometry_check().
 *
 * @pre Emu vlákno (nebo pozastavená emulace); g_gdg.regDMD a g_gdg.cksw platí.
 * @post Geometrie všech řádků = režim 640 podle bitu 2 DMD na všech hranách,
 *       zkrácení podle CKSW.
 */
extern void framebuffer_row_geometry_assume_steady(void);

extern void framebuffer_update_MZ700_all_rows(void);
/**
 * @brief Zápis CPU do VRAM v režimu MZ-800: dokreslí aktuální řádek po poslední buňku, kterou už video fetch přečetl.
 *
 * Volá se před vlastním zápisem; čas GDG je konec M-cyklu zápisu. Buňky do
 * meze FB_VRAM_WR_FETCHED_AHEAD sloupců za koncem M-cyklu se nakreslí se
 * starým obsahem (na stroji čte video fetch buňku asi 33,5 px před jejím
 * začátkem, měření U8), další buňky už ukážou nový.
 *
 * @pre Emu vlákno; režim MZ-800.
 * @post g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED.
 */
extern void framebuffer_MZ800_screen_changed(void);

/**
 * @brief O kolik tiků před koncem M-cyklu zápisu na 0F0h se změní paleta na obraze.
 *
 * Na skutečném MZ-800 se nová barva objeví 3,5 nebo 4,5 px po sestupné hraně
 * /IORQ, v rastru 2 px (měření analyzátorem, emu-experiments gdg-meas, první
 * měření: 1717 přechodů), tedy 11,5 nebo 10,5 px před koncem M-cyklu.
 * V mřížce emulátoru je to 12 nebo 11 sloupců (bod režimu 320 má 2 sloupce).
 */
#define GDG_PALETTE_WR_LEAD_TICKS 11u

/**
 * @brief Předstih přepnutí rozlišení (DMD, 320 <-> 640) před koncem M-cyklu zápisu na 0CEh.
 *
 * Registr DMD se na skutečném MZ-800 taktuje v 334 + 16k px a zápis převezme,
 * když sestupná hrana /IORQ P přišla nejpozději 1,5 px před hranou (jedno
 * pravidlo pro přepnutí rozlišení, režim MZ-700 i hrany řádku; viz
 * GDG_DMD_REG_WR_LEAD v mz800_gdg.c). Hranice bajtu režimu 320 (sloupec
 * 154 + 16k, 340 + 16k px) leží 6 px za hranou registru, přepnutí na ní tedy
 * platí pro konec M-cyklu nejvýš 8 sloupců za hranicí.
 *
 * Změřeno analyzátorem (emu-experiments gdg-meas): první měření, test 4,
 * 1441 zápisů - zpoždění od P po začátek přechodu -2,5 až 12,5 px; měření 8,
 * U19 - zápis s P = 622,5 px (0,5 px za hranou 622) se projeví až na další
 * hranici (5 z 5 průchodů). Do 2026-11-24 tu bylo 10: první měření jsem četl
 * jako "hranice 340 + 16k aspoň 5,5 px po P", hranice v něm ale byla 338 + 16k
 * (souřadnice režimu 640), a emulátor bral zápis o 2 px déle než stroj
 * (ověřeno stejným skriptem explore1.py nad během v emulátoru: -4,5 až 10,5).
 */
#define GDG_DMD_WR_LEAD_TICKS 8u

/**
 * @brief Předstih zápisu registrů scrollu (01CFh až 05CFh) před koncem M-cyklu.
 *
 * Nový offset platí od nejbližší hranice 16 px, která na skutečném MZ-800
 * leží 11,5 až 26,5 px po sestupné hraně /IORQ (měření analyzátorem,
 * emu-experiments gdg-meas, první měření: 1363 zápisů offsetu; v krajních
 * polohách 11,5 a 12,5 px asi pětina zápisů platí až od další hranice, tedy
 * 27,5 a 28,5 px). Zápis nejvýš 7 sloupců za hranicí totiž zastihne buňku při
 * čtení a její bajty jdou ze složené adresy, viz
 * framebuffer_MZ800_scroll_write_end(); s obsahem prvního měření vypadá taková
 * buňka v části poloh jako stará (výpočet 30 %, na stroji 17 ze 78 zápisů).
 * Do 2026-11-24 tu bylo 2 a emulátor dával 12,5 až 27,5 px (stejný skript
 * explore1.py nad během v emulátoru), o 1 px později. Změřen je jen offset
 * (SOF); pro SW, SSA a SEA se používá stejný předstih (U4: SSA 11,5 až 28,5,
 * SEA 8,5 až 28,5, SW 11,5 až 26,5 px, hruběji).
 */
#define GDG_SCROLL_WR_LEAD_TICKS 3u

/**
 * @brief Začátek zápisu do registru GDG, který mění obraz canvasu (režim MZ-800).
 *
 * Volá se před změnou registru; čas GDG je konec M-cyklu zápisu. Místo změny
 * na řádku leží @p lead sloupců před koncem M-cyklu, při @p align16 zaokrouhlené
 * nahoru na hranici 16 sloupců canvasu. Aktuální řádek dokreslí po místo
 * změny se starou hodnotou registru. Když je řádek už nakreslený dál (uzavřený
 * řádek, dokreslení po paprsek při pauze), vrátí kreslení na místo změny
 * a zbytek nechá překreslit funkci framebuffer_MZ800_reg_write_end().
 *
 * @param lead    Předstih místa změny před koncem M-cyklu (sloupce).
 * @param align16 Nenulové = místo změny na nejbližší další hranici 16 sloupců.
 * @pre Emu vlákno; registr drží starou hodnotu; režim MZ-800 (DMD bit 3 = 0).
 * @post g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED. Po změně
 *       registru musí následovat framebuffer_MZ800_reg_write_end().
 */
extern void framebuffer_MZ800_reg_write_begin(unsigned lead, int align16);

/**
 * @brief Konec zápisu do registru GDG: překreslí část řádku za místem změny.
 *
 * Volá se po změně registru. Dělá něco jen tehdy, když
 * framebuffer_MZ800_reg_write_begin() vrátila kreslení zpět: tehdy dokreslí
 * řádek s novou hodnotou registru tam, kam byl nakreslený předtím.
 *
 * @pre Emu vlákno; předcházelo framebuffer_MZ800_reg_write_begin().
 */
extern void framebuffer_MZ800_reg_write_end(void);

/**
 * @brief Začátek zápisu do registru scrollu (SOF, SW, SSA, SEA) v režimu MZ-800.
 *
 * Jako framebuffer_MZ800_reg_write_begin() s předstihem GDG_SCROLL_WR_LEAD_TICKS;
 * navíc zapamatuje buňku, ve které leží místo změny, a její starou adresu.
 *
 * @pre Emu vlákno; registry drží staré hodnoty; režim MZ-800; čas GDG je konec M-cyklu.
 * @post Po změně registru musí následovat framebuffer_MZ800_scroll_write_end().
 */
extern void framebuffer_MZ800_scroll_write_begin(void);

/**
 * @brief Konec zápisu do registru scrollu: dokreslí řádek a buňku, kterou zápis zastihl při čtení.
 *
 * GDG posílá adresu do VRAM nadvakrát: řádkovou (dolních 8 bitů offsetu)
 * a sloupcovou (horních 5 bitů), sloupcovou zvlášť pro roviny I + III a pak
 * II + IV. Nový offset scrollu může padnout mezi ně. Podle vzdálenosti místa
 * změny od začátku buňky (0 až 15 bodů):
 * - 1: všechny roviny z adresy (stará & 0FFh) | (nová & 1F00h),
 * - 2 až 4: roviny I a III ze staré adresy, II a IV ze složené,
 * - 5 až 15: celá buňka ze staré adresy (framebuffer_MZ800_reg_write_begin()),
 * - 0: celá buňka z nové adresy.
 *
 * Zdroj: C model netlistu GDG (emu-experiments gdg-fuzz2, nález N14), pro SOF
 * v 320x200 potvrzeno na MZ-800 (gdg-meas, měření 19 test 6, sof19.py).
 * Vzdálenost 0 je na stroji neostrá mez: ve 4 průchodech z 5 zachytil
 * řádkovou adresu uprostřed překlápění (část bitů stará, část nová, obě
 * roviny ze stejné adresy). Tady platí model. 640x200 a registry SW, SSA a SEA
 * na stroji neměřeno.
 *
 * @pre Emu vlákno; předcházelo framebuffer_MZ800_scroll_write_begin(); registry drží nové hodnoty.
 * @post Smíšená buňka je nakreslená celá (další zápis do registru přijde nejdřív o 55 bodů dál).
 */
extern void framebuffer_MZ800_scroll_write_end(void);

/**
 * @brief Body na rozhraní při přepnutí mezi grafickými režimy (DMD 00h až 07h) uprostřed řádku.
 *
 * Volá se po framebuffer_MZ800_reg_write_end() u zápisu DMD mezi režimy
 * MZ-800. Přepnutí platí v buňce k (hranice 340 + 16k px, sloupec
 * 154 + 16k, viz GDG_DMD_WR_LEAD_TICKS), ale dekodér barev přejde na nový
 * režim dřív, než se načte buňka k: posuvné registry všech čtyř rovin nesou
 * ještě bajty buňky k - 1. Mění se sloupce 148 + 16k až 153 + 16k:
 * - 320 -> 320 (jiné roviny nebo počet barev): 150 až 153 jsou body 6 a 7
 *   buňky k - 1 dekódované novým režimem (C model netlistu GDG,
 *   emu-experiments gdg-fuzz nález N2) [na stroji neměřeno];
 * - 640 -> 320: 148, 149 barva starého režimu pro bit 4 lichého bajtu o buňky
 *   k - 1 (rovina II, s rovinou IV), 150, 151 nový režim s bity
 *   (o5, o5, o3_5, o3_5), 152, 153 totéž s bitem 6. Úsek položky 3 je
 *   2 px za každý jedničkový bit o5 a o6 (U19 pro 04h -> 00h: 00h / FFh 4 px,
 *   AAh / 55h 2 px, sedí přesně). Model netlistu dává o jeden posun navíc;
 *   varianta bez něj sedí s měřením (výklad, že na čipu chybí hrana
 *   z multiplexeru hodin, je hypotéza). Pro ostatní dvojice režimů je totéž
 *   pravidlo převzaté bez měření;
 * - 320 -> 640: 148 zůstává, 149 a 150 bity 6 a 7 sudého bajtu (roviny I
 *   a III) buňky k - 1 v barvách nového režimu, 151 barva dvou jedniček
 *   (položka 1 v 04h a 05h, 3 v 06h a 07h), od 152 normální 640 buňky k
 *   (U19 pro 00h -> 04h: přechod 2 px černá, 1 px modrá, sedí; ostatní
 *   dvojice podle C modelu);
 * - 640 -> 640 (jiné roviny nebo počet barev): 149 až 151 jsou body 13 až 15
 *   buňky k - 1 a 152, 153 body 0 a 1 buňky k dekódované novým režimem
 *   (C model) [na stroji neměřeno].
 * Platí i pro poslední hranu registru v canvasu (sloupec 788): mění se jen
 * body buňky 39, buňka k už neexistuje.
 * Přepnutí v první buňce canvasu neověřeno, beze změny.
 *
 * @param old_dmd DMD před zápisem.
 * @param new_dmd DMD po zápisu.
 * @param lead GDG_DMD_WR_LEAD_TICKS (jako u framebuffer_MZ800_reg_write_begin()).
 * @pre Emu vlákno; čas GDG je konec M-cyklu zápisu; řádek je dokreslený po místo přepnutí.
 * @post Nedělá nic, pokud je některý z režimů MZ-700 (bit 3) nebo místo přepnutí leží mimo canvas.
 */
extern void framebuffer_MZ800_resolution_switch(unsigned old_dmd, unsigned new_dmd, unsigned lead);

extern void framebuffer_border_current_row_fill(void);

/**
 * @brief Opraví konec borderu aktuálního řádku po změně geometrie, která přišla až po jeho nakreslení.
 *
 * O konci borderu (1114 px, v režimech 640 1113 px) rozhodne i zápis DMD,
 * jehož M-cyklus končí až ve sloupcích 928 až 930 (GDG_GEOM_BE_LAST_E), tedy
 * po uzavření viditelné části řádku. Funkce nastaví poslední bod borderu
 * podle g_gdg.geom640_be (border, nebo zatemnění) a zapíše geometrii řádku.
 * C model netlistu GDG (emu-experiments gdg-fuzz, nález N6); na stroji
 * změřeno jen rozmezí.
 *
 * @pre Emu vlákno; g_gdg.geom640_be už má novou hodnotu.
 * @post Nedělá nic, pokud viditelná část aktuálního řádku ještě není uzavřená
 *       nebo řádek není vidět.
 */
extern void framebuffer_border_end_refresh(void);

/**
 * @brief Nakreslí border a zatemnění všech řádků podle současného DMD, CKSW a barvy borderu.
 *
 * Úplné překreslení (mzarch_forced_full_screen_refresh()): ustálený stav bez
 * změn uprostřed snímku.
 *
 * @pre Emu vlákno (nebo pozastavená emulace).
 * @post Všechny řádky mají zapamatovanou ustálenou geometrii
 *       (framebuffer_row_geometry_assume_steady()).
 */
extern void framebuffer_border_all_rows_fill(void);
/**
 * @brief Dokreslí border aktuálního řádku starou barvou až po paprsek.
 *
 * Pro místa, kde se obraz má srovnat s časem GDG beze změny barvy (návrat
 * z kroku debuggeru). Pro zápis barvy slouží framebuffer_border_write().
 *
 * @pre Emu vlákno.
 * @post g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED.
 */
extern void framebuffer_border_changed(void);

/**
 * @brief Zápis nové barvy borderu: dokreslí aktuální řádek po místo změny.
 *
 * Volá se z obsluhy zápisu na port 06CFh před změnou g_gdg.regBOR. Čas GDG
 * (g_gdg.total_elapsed.ticks) je konec M-cyklu zápisu. Na skutečném MZ-800
 * se barva na výstupu RGBI změní už během zápisového pulzu, 1,5 nebo 2,5 px
 * po sestupné hraně /IORQ a jen na sudém px od hrany HSYNC (měření
 * analyzátorem, emu-experiments gdg-meas, první měření: 1846 přechodů).
 * V mřížce emulátoru je to sudý ze sloupců o GDG_BORDER_WR_LEAD_TICKS
 * a GDG_BORDER_WR_LEAD_TICKS + 1 před koncem M-cyklu. To platí pro 320x200
 * a režim MZ-700. V režimech s bitem 2 registru DMD (640x200, 0Ch až 0Fh)
 * má změna rastr 1 px a padne vždy o GDG_BORDER_WR_LEAD_TICKS + 1 před
 * konec M-cyklu (emu-experiments gdg-meas, měření 19, test 4: DMD 04h, 06h
 * a 0Ch, 30 průchodů; 0Dh až 0Fh neměřeno, podle modelu netlistu).
 *
 * Do místa změny nakreslí starou barvu. Když je řádek ve framebufferu už
 * uzavřený (konec viditelné části se zpracoval mezi místem změny a koncem
 * M-cyklu), přebarví border od místa změny novou barvou.
 *
 * @param new_value Nová barva borderu (IGRB, 0-15).
 * @pre Emu vlákno; g_gdg.regBOR ještě drží starou barvu.
 * @post g_framebuffer.border_changes = SCRSTS_THIS_IS_CHANGED;
 *       g_gdg.last_updated_border_pixel posunutý na místo změny.
 */
extern void framebuffer_border_write(unsigned new_value);

/**
 * @brief O kolik tiků před koncem M-cyklu zápisu na 06CFh se změní barva borderu.
 *
 * V 320x200 a v režimu MZ-700 padne změna na sudý sloupec: o tuto hodnotu,
 * nebo o 1 víc; v režimech s bitem 2 registru DMD vždy o 1 víc. Viz
 * framebuffer_border_write().
 */
#define GDG_BORDER_WR_LEAD_TICKS 13u

/**
 * @brief Dokreslí celý framebuffer po zastavení emulace v cmthack a dokončí snímek.
 *
 * Projde všechny řádky od aktuálního: canvas kreslí při příznaku změn obrazu,
 * border při příznaku změn borderu a oboje u řádku nakresleného s jinou
 * geometrií, než jakou má teď (viz framebuffer_row_geometry_check()).
 * Aktuální řádek kreslí s jeho geometrií, ostatní podle DMD.
 *
 * @pre Emu vlákno, emulace stojí.
 * @post Při změně obsahu framebuffer_screen_done(); stav kreslení
 *       aktuálního řádku je obnovený.
 */
extern void framebuffer_flush_full_screen(void);

#define framebudef_set_flag_20ms_passed() (g_framebuffer.flag_20ms_passed = true)
#define framebudef_clear_flag_20ms_passed() (g_framebuffer.flag_20ms_passed = false)
#define framebudef_get_flag_20ms_passed() (g_framebuffer.flag_20ms_passed)

#define framebuffer_get_state() (g_framebuffer.framebuffer_state)
#define framebuffer_get_screen_changes() (g_framebuffer.screen_changes)
#define framebuffer_get_border_changes() (g_framebuffer.border_changes)

#ifdef __cplusplus
}
#endif

#endif /* MZ800_FRAMEBUFFER_H */
