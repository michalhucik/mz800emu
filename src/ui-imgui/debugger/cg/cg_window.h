/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_window.h
 * @brief Okno Character Generator (prohlížeč a editor znaků CG-RAM, CG-ROM a PCG-700) - vstupní body volané ze společných souborů UI.
 *
 * Funkce existují ve všech binárkách; v sestavě bez debuggeru mají prázdná těla. Lepidlo
 * (`cg_window.cpp`) jednou za snímek UI naplní snímek stavu stroje (zdroje znaků podle stroje)
 * a předá ho tělu okna (`cg_view_ui.cpp`); úpravy znaků zapisuje do stroje jediný příkaz fronty
 * debuggeru (cg_window_write()).
 *
 * Viditelnost okna drží `g_gui->showCgEditorWindow`; neukládá se. Volby okna se ukládají do INI
 * sekce [CG_EDITOR_UI] (imgui_cg_window_cfg_init()).
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef CG_WINDOW_H
#define CG_WINDOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/cg/cg_edit.h"
#include "emulator/debugger/cg/cg_text.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "emulator/mcp/mcp_cg.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Po kolika plněních snímku se nejvýš jednou opakuje výčet regionů, když region zobrazeného surového zdroje chybí.
 *
 * Výčet generaci rozložení zvýší jen tehdy, když ho někdo udělá; zařízení připojené za běhu
 * (Memext, RAMdisk) by bez opakovaného výčtu zůstalo pro okno neviditelné. Odstup omezuje cenu
 * výčtu (může mít stovky regionů) na jeden asi za sekundu při 60 snímcích UI za sekundu.
 */
#define CG_WINDOW_RESCAN_FILLS 60u

/**
 * @brief Naplní snímek stavu stroje a nakreslí okno Character Generator.
 *
 * Při zmrazení se snímek neplní (tělo kreslí z posledního). Při zavření okna (křížek, Esc)
 * uvolní texturu archu (cg_view_ui_release()). V sestavě bez debuggeru nic nedělá.
 *
 * @param p_open Příznak otevření (typicky `&g_gui->showCgEditorWindow`); nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui, `*p_open == true`.
 */
void cg_window_render(bool *p_open);

/**
 * @brief Otevře nebo zavře okno Character Generator (zkratka Alt+X a položka nabídky).
 *
 * Zavření je totéž jako zavření křížkem nebo z MCP: cg_view_ui_release() zruší zmrazení,
 * rozpracovaný tah (zapíše se), modály souborů a potvrzení nabídky CG-ROM. Bez `g_gui` nic
 * nedělá. V sestavě bez debuggeru nic nedělá.
 *
 * @pre UI vlákno.
 * @post `g_gui->showCgEditorWindow` je opačné než před voláním.
 */
void cg_window_toggle(void);

/**
 * @brief Zaregistruje modul konfigurace [CG_EDITOR_UI] s volbami okna.
 *
 * Volá se jednou při startu UI (i v bezhlavém režimu, aby uložení INI sekci nepřepsalo).
 * Opakované volání nic nedělá. V sestavě bez debuggeru nic nedělá.
 *
 * @pre g_cfgmain existuje; UI vlákno.
 */
void imgui_cg_window_cfg_init(void);

/**
 * @brief Seznam regionů debuggeru pro nabídku surového zdroje okna.
 *
 * Obsahuje připojené regiony s velikostí aspoň 8 bajtů v pořadí výčtu regionů. Seznam se
 * obnoví jen při změně generace rozložení regionů (dbgapi_regions_layout_gen()), ne každé volání.
 *
 * @param[out] out Ukazatel na pole položek; platí do příštího volání; nesmí být NULL.
 * @return Počet položek; v sestavě bez debuggeru 0 (`*out` pak NULL).
 * @pre UI vlákno.
 */
unsigned cg_window_raw_regions(const st_CG_RAW_REGION **out);

/**
 * @brief Časový limit zápisu do stroje v ms (jako okna Memory Browser a PCG Editor; úvaha, ne měření).
 */
#define CG_WINDOW_WRITE_TIMEOUT_MS 1000

/**
 * @brief Výsledek posledního zápisu do stroje (cg_window_write_error()).
 *
 * Tělo okna podle něj skládá text stavového řádku; hodnoty se nikam neukládají.
 */
typedef enum en_CG_WRITE_ERR {
    CG_WRITE_OK = 0,           /**< zápis uspěl, nebo nebylo co zapsat */
    CG_WRITE_ERR_FAILED,       /**< obecné selhání: zdroj nejde zapisovat, region nenalezen, fronta plná, časový limit, ukončování emulátoru, chyba obsluhy */
    CG_WRITE_ERR_HISTORY_PAST, /**< stroj je v minulosti historie kroku zpět: okno nezapisuje (zápis by zahodil historii za tímto bodem), příkaz se neodeslal */
    CG_WRITE_ERR_REPLAY_PAUSE  /**< záznam vstupů (replay) zápis odmítl: emulace stojí v pauze mezi hranicemi snímků (po kroku nebo na breakpointu) */
} en_CG_WRITE_ERR;

/**
 * @brief Zapíše znaky do paměti zdroje jedním příkazem fronty debuggeru s překreslením obrazu.
 *
 * Každý znak množiny @p chars zapíše 8 bajty `data + c * 8` na offset `c * 8` regionu zdroje;
 * po sobě jdoucí znaky jdou jednou položkou příkazu `DBGAPI_CMD_REGIONS_WRITE_MULTI`
 * (`refresh_screen = 1`, původ `DBGAPI_CMD_ORIGIN_USER`). Příkaz vyřizuje vlákno emulace mezi
 * instrukcemi (v pauze hned, za běhu na konci snímku); dávka je vůči programu atomická a zapíše
 * vše, nebo nic. Při změně rozložení regionů (`DBGAPI_REGIONS_ERR_STALE`) jeden nový výčet
 * a opakování.
 *
 * Zapisovatelné zdroje: @ref CG_SOURCE_CGRAM (jen MZ-800, region `REGION_KIND_CGRAM_700`)
 * a @ref CG_SOURCE_PCG700_RAM (jen MZ-700 s připojenou kartou, region `REGION_KIND_DEVICE` se
 * sub_id `slot * 16`) a @ref CG_SOURCE_CGROM (všechny stroje, region `REGION_KIND_CGROM`). Zápis
 * do CG-RAM jde přímo do roviny I, mimo registr WF. Zápis do CG-ROM mění obě kopie CG-ROM v jádře
 * (rom_cgrom_write(): paměť ROM pro procesor i data vykreslovače); úprava zmizí s novou instalací
 * ROM.
 *
 * Historie kroku zpět: když je stroj v minulosti osy (replay_hist_in_past()), zápis se odmítne
 * bez odeslání příkazu (stejně jako příkazy MCP bez `on_history_change`); jádro by jinak historii
 * za tímto bodem tiše zahodilo a přešlo do živého běhu. Záznam vstupů: za běhu a v pauze na
 * hranici snímku se zápis zaznamená jako událost záznamu, v pauze mezi hranicemi snímků ho brána
 * záznamu odmítne. Odmítnutí se pozná podle toho, že příkaz skončil neúspěchem, aniž by běžela
 * jeho obsluha (`out_count` zůstal na počáteční hodnotě); jen tehdy si zápis vezme text odmítnutí
 * (replay_take_refusal()). Při jiné chybě zápis cizí text odmítnutí nebere. Důvod posledního
 * neúspěchu vrací cg_window_write_error().
 *
 * @param src   Zdroj okna.
 * @param data  Obraz celého zdroje (@p bytes bajtů, v pořadí bitů zdroje); nesmí být NULL.
 * @param bytes Počet bajtů @p data.
 * @param chars Zapisované znaky; nesmí být NULL.
 * @return true = zapsáno (prázdná množina: true bez příkazu); false = stroj v minulosti historie,
 *         odmítnutí záznamem vstupů, zdroj není zapisovatelný nebo dostupný, znak mimo zdroj nebo
 *         region, region nenalezen, fronta plná, časový limit, ukončování emulátoru, chyba obsluhy
 *         (stroj se pak nezměnil). V sestavě bez debuggeru false.
 * @pre UI vlákno; volající nedrží device_state_lock() (čekání na vlákno emulace by uváznulo).
 * @post Data platí jen po dobu volání (příkaz se vyřídí synchronně); cg_window_write_error()
 *       vrací výsledek tohoto volání.
 */
bool cg_window_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars);

/**
 * @brief Zapíše změny textu obrazovky do VRAM znaků a atributů jedním příkazem s překreslením obrazu.
 *
 * Zapisuje jen bajty, jejichž stav před a po se liší, a to na všech strojích. Vyřízení, odmítnutí
 * v minulosti historie a při záznamu vstupů i vlákno jako cg_window_write().
 *
 * @param c Změny; `n == 0` smí být NULL.
 * @param n Počet změn, nejvýš CG_SCREEN_VRAM.
 * @return true = zapsáno, nebo nebylo co; false = stroj se nezměnil (důvod cg_window_write_error()).
 *         V sestavě bez debuggeru false.
 */
bool cg_window_write_text(const st_CG_TEXT_CHANGE *c, unsigned n);

/**
 * @brief Výsledek posledního zápisu (cg_window_write(), cg_window_write_text()).
 * @return @ref CG_WRITE_OK po úspěchu (i prázdné množině), jinak důvod neúspěchu; před prvním
 *         zápisem @ref CG_WRITE_OK. V sestavě bez debuggeru @ref CG_WRITE_ERR_FAILED.
 * @pre UI vlákno.
 */
en_CG_WRITE_ERR cg_window_write_error(void);

/** @brief Velikost obrazu ROM "all in one" (dolní ROM 1000h, CG-ROM 1000h, horní ROM 2000h bajtů). */
#define CG_WINDOW_ROM_IMAGE_SIZE 0x4000u

/**
 * @brief Složí obraz ROM 16 KB pro uložení: dolní ROM, CG-ROM z parametru, horní ROM.
 *
 * Pořadí je to, v jakém uživatelskou ROM s volbou "all in one" čte emulátor
 * (rom_user_defined_rom_area_load()): 0000h až 0FFFh dolní ROM, 1000h až 1FFFh CG-ROM,
 * 2000h až 3FFFh horní ROM. Dolní a horní ROM se kopírují ze zdroje nainstalované ROM
 * (rom_monitor_copy(), bez patche CMT hacku) pod jedním držením device_state_lock(); ROM bez
 * horní části dá v horní části samé 0FFh.
 *
 * @param cgrom    CG-ROM (4096 bajtů v pořadí emulátoru); nesmí být NULL.
 * @param out      Výstup; nesmí být NULL.
 * @param out_size Velikost výstupu; aspoň @ref CG_WINDOW_ROM_IMAGE_SIZE.
 * @return true = složeno; false = malý výstup, není nainstalovaná ROM nebo sestava bez debuggeru.
 * @pre UI vlákno; volající nedrží device_state_lock().
 * @post Zámek stavu zařízení není držený.
 */
bool cg_window_rom_image(const uint8_t *cgrom, uint8_t *out, size_t out_size);

/** @brief Jak Use as user-defined ROM změní uloženou variantu patche CMT hacku (st_CG_USER_ROM_PLAN::cmthack_change). */
typedef enum en_CG_USER_ROM_CMTHACK_CHANGE {
    CG_USER_ROM_CMTHACK_SAME = 0,   /**< uložená varianta se nemění, nebo nebyla Custom */
    CG_USER_ROM_CUSTOM_TO_DEFAULT,  /**< Custom -> Default */
    CG_USER_ROM_CUSTOM_TO_DISABLED, /**< Custom -> Disabled (nainstalovaná ROM CMT hack nepodporuje) */
} en_CG_USER_ROM_CMTHACK_CHANGE;

/**
 * @brief Co udělá Use as user-defined ROM s ohledem na CMT hack (plnění cg_window_user_rom_plan()).
 *
 * Invarianty: `from_cmthack` platí jen u nainstalované uživatelské ROM, pak `cmthack_to ==
 * cmthack_from == ROM_CMTHACK_CUSTOM`; `cmthack_change != CG_USER_ROM_CMTHACK_SAME` jen při
 * `cmthack_from == ROM_CMTHACK_CUSTOM` a `cmthack_to != cmthack_from`.
 */
typedef struct st_CG_USER_ROM_PLAN {
    bool from_cmthack;  /**< nainstalovaná ROM pochází z CMT hacku (uživatelská ROM s variantou CUSTOM a zapnutým hackem); akce se odmítne */
    int cmthack_from;   /**< en_ROM_CMTHACK uložená teď v nastavení uživatelské ROM */
    int cmthack_to;     /**< en_ROM_CMTHACK, kterou akce uloží */
    int cmthack_change; /**< en_CG_USER_ROM_CMTHACK_CHANGE (pro text potvrzení) */
} st_CG_USER_ROM_PLAN;

/**
 * @brief Zjistí plán Use as user-defined ROM (pro text potvrzení a zákaz položky).
 *
 * Pod device_state_lock() přečte nainstalovaný řádek ROM, uloženou variantu patche CMT hacku
 * a stav hacku. Pravidla jsou tatáž jako v cg_window_use_as_user_rom().
 *
 * @param[out] out Plán; nesmí být NULL (jinak false).
 * @return true = plán vyplněný; false = NULL nebo sestava bez debuggeru (plán vynulovaný).
 * @pre UI vlákno; volající nedrží device_state_lock().
 */
bool cg_window_user_rom_plan(st_CG_USER_ROM_PLAN *out);

/**
 * @brief Nastaví soubor jako uživatelskou ROM "all in one" a vybere ji (dva zásahy do ROM).
 *
 * Pod device_state_lock() zkopíruje stávající nastavení uživatelské ROM z `g_rom` (cesty
 * a volby), po odemknutí ho upraví: `allinone = ROM_BOOL_YES`, `allinone_fp = path`, ostatní
 * cesty a nastavení ROM pro CMT hack beze změny kromě varianty patche `cmthack_type`: je-li
 * nainstalovaná uživatelská ROM, zůstane její; jinak `ROM_CMTHACK_DISABLED`, když nainstalovaná
 * ROM CMT hack nepodporuje (`ROM_CONFIG_FLAG_CMTHACK_INCOMP`), a `ROM_CMTHACK_DEFAULT`
 * v ostatních případech (přepnutí tak zapnutý CMT hack nevypne; uložená varianta CUSTOM se tím
 * změní). Pak zařadí rom_request_set_user_defined() a rom_request_select() s řádkem uživatelské
 * ROM, v tomto pořadí. Na provedení nečeká (provede ho vlákno emulace mezi instrukcemi; při
 * přehrávání nebo nahrávání záznamu vstupů je emulátor odmítne a ohlásí sám).
 *
 * Když nainstalovaná ROM pochází z CMT hacku (st_CG_USER_ROM_PLAN::from_cmthack), nic nezařadí
 * a vrátí false: monitor by se vzal z ROM hacku a po přepnutí by se znovu nainstalovala ROM
 * hacku se starou CG-ROM.
 *
 * @param path Cesta k souboru ROM (UTF-8); nesmí být NULL ani prázdná.
 * @return true = oba zásahy zařazené; false = sestava nemá řádek uživatelské ROM, neplatná
 *         cesta, nainstalovaná ROM je z CMT hacku, zásah nešel zařadit nebo sestava bez debuggeru.
 * @pre UI vlákno; volající nedrží device_state_lock().
 * @post Zámek stavu zařízení není držený.
 */
bool cg_window_use_as_user_rom(const char *path);

/** @brief Nejvíc vestavěných variant CG-ROM, které vrátí cg_window_rom_variants(). */
#define CG_ROM_VARIANTS_MAX 32

/**
 * @brief Vestavěná varianta CG-ROM (předloha karty COMPARE).
 * Invarianty: `data` míří na neměnné pole 4096 bajtů v pořadí emulátoru (levý bod v bitu 0);
 * `name` je anglický popis řádku ROM (klíč pro _()). Obojí žije po celý běh programu.
 */
typedef struct st_CG_ROM_VARIANT {
    const char *name;    /**< popis řádku ROM (`description`, klíč pro _()) */
    const uint8_t *data; /**< CG-ROM řádku (`rom_cgrom`), 4096 bajtů */
} st_CG_ROM_VARIANT;

/**
 * @brief Vestavěné varianty CG-ROM této sestavy.
 *
 * Projde `g_rom_config->roms`: jen řádky `ROM_CONFIG_TYPE_ROM`, `enabled`, s `rom_cgrom != NULL`
 * (uživatelská ROM data nemá); řádky s `ROM_CONFIG_FLAG_DEVELOPMENT` jen ve vývojovém režimu
 * (jako menu ROM). Řádky se stejným polem `rom_cgrom` se vezmou jen jednou (první v pořadí
 * tabulky). Seznam se sestaví při prvním volání a znovu jen po změně vývojového režimu; data jsou
 * neměnná pole, čtou se bez zámku.
 *
 * @param[out] out Pole variant (platí do dalšího volání se změněným vývojovým režimem); smí být NULL.
 * @return Počet variant (nejvýš @ref CG_ROM_VARIANTS_MAX); v sestavě bez debuggeru 0.
 * @pre UI vlákno.
 */
unsigned cg_window_rom_variants(const st_CG_ROM_VARIANT **out);

/**
 * @brief Má sestava řádek uživatelské ROM (`ROM_CONFIG_FLAG_USER_DEFINED`)?
 * @return true = má; v sestavě bez debuggeru false.
 * @note Libovolné vlákno (konfigurace ROM je neměnná).
 */
bool cg_window_has_user_rom(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Naplní snímek jako při kreslení (i při zmrazení beze změny) a vrátí ho.
 * @return Snímek lepidla; platí do dalšího volání.
 */
const st_CG_SNAPSHOT *cg_window_test_fill(void);

/**
 * @brief [test] Vykoná volání MCP jako háček dispatch, bez kontroly okna emulátoru.
 *
 * Obnoví snímek okna (ne při Freeze), naplní čerstvý snímek MCP se surovým zdrojem podle
 * `call->src` a předá volání vrstvě těla (cg_view_mcp_run()).
 *
 * @param call Volání; nesmí být NULL. Obraz `call->rgba` uvolní volající přes free().
 */
void cg_window_test_mcp(st_MCP_CG_CALL *call);

/**
 * @brief [test] Čerstvý snímek posledního volání cg_window_test_mcp().
 * @return Snímek lepidla pro volání MCP; platí do dalšího volání.
 */
const st_CG_SNAPSHOT *cg_window_test_mcp_snap(void);

/** @brief [test] Zahodí nalezená ID regionů, seznam regionů surového zdroje, počítadla a háčky zápisu. */
void cg_window_test_reset(void);

/**
 * @brief [test] Kolik příkazů zápisu lepidlo odeslalo od cg_window_test_reset() (volání s prázdnou množinou ani náhrada zápisu se nepočítají).
 * @return Počet příkazů.
 */
unsigned cg_window_test_write_calls(void);

/**
 * @brief [test] Od n-tého volání cg_window_write() s neprázdnou množinou (počítáno od cg_window_test_reset()) vrací zápis false a nic nezapíše.
 * @param n Pořadí volání (1 = hned první); 0 = vypnuto.
 */
void cg_window_test_write_fail_from(unsigned n);

/**
 * @brief [test] Důvod, který ohlásí zápis odmítnutý háčkem cg_window_test_write_fail_from() (cg_window_write_error()).
 * @param err Důvod; výchozí (po cg_window_test_reset()) @ref CG_WRITE_ERR_FAILED.
 */
void cg_window_test_write_fail_reason(en_CG_WRITE_ERR err);

/**
 * @brief [test] Náhrada polohy v historii kroku zpět, kterou zápis čte (replay_hist_in_past()).
 * @param past -1 = skutečná poloha (výchozí po cg_window_test_reset()), 0 = živě, 1 = v minulosti.
 */
void cg_window_test_hist_past(int past);

/**
 * @brief [test] Náhrada celého zápisu (pro testy těla s ručně složeným snímkem jiného stroje).
 * @param fn Funkce volaná místo zápisu se stejnými parametry jako cg_window_write(); NULL = vypnuto.
 */
void cg_window_test_write_override(bool (*fn)(en_CG_SOURCE, const uint8_t *, unsigned, const st_CG_CHARSET *));

/**
 * @brief [test] Kolikrát lepidlo udělalo výčet regionů (dbgapi_regions_refresh()) od cg_window_test_reset().
 * @return Počet výčtů.
 */
unsigned cg_window_test_lookups(void);

/**
 * @brief [test] Kolikrát se snímek okna naplnil při kreslení (měřítko odstupu opakovaného výčtu).
 * @return Počet plnění; volání MCP ho nemění.
 */
unsigned cg_window_test_fills(void);

/**
 * @brief [test] Příštích @p n čtení regionů snímku (okna i MCP) ohlásí selhání, jako by se
 *        sestava změnila (data se přečtou, plnění je považuje za neúplná).
 * @param n Počet čtení; 0 = vypnuto (výchozí po cg_window_test_reset()).
 */
void cg_window_test_read_fail(unsigned n);
#endif

#ifdef __cplusplus
}
#endif

#endif /* CG_WINDOW_H */
