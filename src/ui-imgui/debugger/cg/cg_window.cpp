/**
 * @file   cg_window.cpp
 * @brief  Lepidlo okna Character Generator: snímek stavu stroje, registrace a volby v INI (viz cg_window.h).
 *
 * Jednou za snímek UI naplní @ref st_CG_SNAPSHOT podle stroje:
 *  - CG-RAM (jen MZ-800) z regionu `REGION_KIND_CGRAM_700` (sub_id 0, 1000h bajtů),
 *  - CG-ROM ze regionu `REGION_KIND_CGROM` (sub_id 0, 1000h bajtů; všechny stroje),
 *  - surový zdroj z regionu podle voleb těla (`raw_kind`, `raw_sub_id`) od posunu `raw_offset`,
 *    nejvýš 1000h bajtů (`REGION_KIND_LOGICAL` čte bankovaný pohled procesoru bez vedlejších účinků),
 *  - na MZ-700 RAM karty PCG-700 a efektivní generátor: kopie z instance karty
 *    (pcg700_devbus_instance()) pod device_state_lock(), v jednom držení zámku i s příznakem
 *    připojení a zapnutí kreslení z karty,
 *  - na MZ-800 registr DMD z kopie stavu GDG (gdg_mirror_snapshot()),
 *  - tabulku barev displeje podle zvoleného schématu (display_get_default_color_schema()).
 *
 * ID regionů se hledají jen poprvé, při změně generace rozložení (dbgapi_regions_layout_gen()),
 * nejvýš jednou navíc po neúspěšném čtení a při chybějícím regionu zobrazeného surového zdroje
 * s odstupem @ref CG_WINDOW_RESCAN_FILLS plnění (zařízení připojené za běhu se tak objeví i bez
 * cizího výčtu); chybějící region nevede k výčtu každý snímek.
 * Čtení regionů za běhu emulace je bez zámku a bez vedlejších účinků, ale není atomické (bajty
 * mohou být z různých okamžiků snímku emulace); v pauze je kopie přesná. Při zmrazení se snímek
 * neplní.
 *
 *  - stav CG-ROM: původní CG-ROM nainstalované ROM, popis ROM a příznak úpravy (cw_fill_cgrom_state()),
 *  - text obrazovky (`scr`): prvních 400h bajtů regionů `REGION_KIND_VRAM_700_CHAR` a `_ATTR`;
 *    režim kreslení textu z DMD (MZ-800), generátor, ze kterého stroj kreslí (MZ-800 CG-RAM,
 *    MZ-700 CG-ROM nebo efektivní generátor karty PCG-700 při zapnutém kreslení z karty,
 *    MZ-1500 CG-ROM), offsety řádků z čítače adresy řádku v kopii stavu GDG (MZ-800, jinak
 *    r * 40), na MZ-700 příznak zařízení, které kreslí řádky samo (v držení zámku karty), na
 *    MZ-1500 zapnutou vrstvu PCG a paletu portu 0F1h z kopie stavu GDG.
 *
 * Úpravy znaků zapisuje cg_window_write() jediným příkazem fronty debuggeru
 * (`DBGAPI_CMD_REGIONS_WRITE_MULTI` s překreslením obrazu) do CG-RAM (MZ-800), do RAM karty
 * PCG-700 (MZ-700) nebo do CG-ROM (všechny stroje). Jinou cestou okno do stroje nezapisuje; v minulosti historie kroku zpět
 * nezapisuje vůbec a důvod neúspěchu drží pro tělo (cg_window_write_error()). V testech (MZTEST_HEADLESS) neběží
 * vlákno emulace a příkaz se vykoná přímo skutečnou obsluhou (cw_submit()).
 *
 * Nástroje MCP znakového generátoru (`cg_*`): imgui_cg_window_cfg_init() zaregistruje v dispatch
 * MCP háček cw_mcp_hook() (i v `--headless` a `--mcp-pipe`). Háček naplní druhý snímek
 * (`mcp_snap`) toutéž funkcí jako snímek okna, ale vždy (i při Freeze) a se surovým zdrojem podle
 * požadavku MCP, a předá volání vrstvě těla cg_view_mcp_run(). Zápisy z volání MCP jdou
 * s původem DBGAPI_CMD_ORIGIN_MCP (člen `origin`), z okna s DBGAPI_CMD_ORIGIN_USER.
 *
 * Volby těla (zdroj, rozvržení archu, zoom, barvy, zvýraznění, tabulka ASCII, surový zdroj, pohled,
 * volby plátna a volby mapy pohledu Screen) se ukládají do INI sekce [CG_EDITOR_UI] (imgui_cg_window_cfg_init(), vlastník
 * CFGOWNER_UI); viditelnost okna, zmrazení, schránka okna a historie undo ne.
 *
 * Části podle stroje jsou pod `#if MZARCH == ...`; testy se překládají s MZARCH = 800 a lepidlo
 * v nich čte skutečné jádro MZ-800. V sestavě bez debuggeru jsou veřejné funkce prázdné (volají
 * je společné soubory UI).
 *
 * @par Vlákna
 * Jen UI vlákno. Pod zámkem stavu zařízení se jen kopírují bajty (žádné kreslení, žádný příkaz
 * fronty debuggeru).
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

#include "ui-imgui/debugger/cg/cg_window.h"
#include "mzarch/mzarch_config.h"

/* memset() potřebují i prázdná těla buildu bez debuggeru */
#include <string.h>

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED)

#include <stdio.h>

#include <glib.h>

#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

/* hlavičky jádra mají vlastní extern "C" */
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/device_request.h"
#include "emulator/display.h"
#include "emulator/emulator.h"
#include "emulator/hw-generic/memory/rom.h"
#include "emulator/hw-generic/memory/rom_config.h"
#include "emulator/hw-generic/memory/rom_request.h"
#include "emulator/hw-generic/cmt/cmthack.h"
#include "emulator/replay.h"
#include "emulator/mcp/mcp_cg.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/cg/cg_view_mcp.h"
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
#include "emulator/mcp/dispatch.h"
#endif
#ifdef MZTEST_HEADLESS
#include "emulator/debugger/dbgapi_emu.h"
#else
/* dbgapi_ui.h má vlastní extern "C" a tahá glib.h */
#include "emulator/debugger/dbgapi_ui.h"
#endif
#if MZARCH == 800
#include "emulator/mzarch/mz800/gdg/mz800_gdg_mirror.h"
#endif
#if MZARCH == 1500
#include "emulator/mzarch/mz1500/gdg/mz1500_gdg_mirror.h"
#endif
#if MZARCH == 700
#include "emulator/hw-generic/devbus/devbus.h"
#include "emulator/mzarch/mz700/devices/pcg700/pcg700_core.h"
#include "emulator/mzarch/mz700/devices/pcg700/pcg700_devbus.h"
#endif

/** @brief Velikost regionů CG-RAM a CG-ROM v bajtech (dvě sady po 256 znacích). */
#define CW_CG_SIZE 0x1000u

/**
 * @brief Počáteční `out_count` příkazu zápisu: obsluha příkazu ho vždy přepíše, zůstane-li po
 *        vyřízení, obsluha neběžela (příkaz odmítla brána záznamu vstupů nebo podmínka revize).
 */
#define CW_OUT_NOT_RUN (-0x7FFF)

/**
 * @brief Nalezený region jednoho zdroje.
 *
 * Invarianty: `found == true` znamená, že `desc` je popis z výčtu s generací `st_CG_WINDOW::gen`.
 */
typedef struct st_CW_REGION {
    bool found;          /**< region je ve výčtu */
    st_REGION_DESC desc; /**< popis regionu (ID, druh, logical_base, velikost, zápis) */
} st_CW_REGION;

/**
 * @brief Stav lepidla.
 *
 * Invarianty: `looked_up == false` znamená, že výčet ještě neproběhl; jinak `cgram`, `cgrom`
 * a `raw` odpovídají výčtu s generací `gen` (`raw` pro dvojici `raw_kind`, `raw_sub_id`). Nový
 * výčet (dbgapi_regions_refresh()) proběhne nejvýš jednou za změnu generace, nejvýš jednou navíc
 * po neúspěšném čtení (`retried` pro plnění snímku okna při kreslení, `mcp_retried` pro plnění
 * kvůli volání MCP - snímek MCP i snímek okna obnovený během volání; každý zvlášť, výčet, který
 * změní generaci, ať ho udělala kterákoliv cesta, vrátí oba) a při chybějícím regionu zobrazeného
 * surového zdroje nejvýš jednou za
 * @ref CG_WINDOW_RESCAN_FILLS plnění snímku okna při kreslení (`lookup_fill`; plnění kvůli
 * volání MCP se nepočítají), ne každý snímek. Seznam `list` je
 * z výčtu s generací `list_gen`; obnoví se jen při změně generace. `mcp_raw` se hledá v cache
 * posledního výčtu při každém plnění `mcp_snap` (volání MCP); chybějící region vede nejvýš
 * k jednomu výčtu na volání. `origin` je DBGAPI_CMD_ORIGIN_MCP jen po dobu volání háčku MCP,
 * jinak DBGAPI_CMD_ORIGIN_USER (nula ze zero-init).
 */
typedef struct st_CG_WINDOW {
    st_CG_SNAPSHOT snap; /**< snímek předávaný tělu */
    st_CG_SNAPSHOT mcp_snap; /**< čerstvý snímek pro volání MCP (vždy plněný, surový zdroj podle požadavku) */
    st_CG_SNAPSHOT *snap_saved; /**< kopie `snap` před obnovou kvůli volání MCP (g_new, vlastní lepidlo); mimo cw_mcp_run() NULL */
    st_CW_REGION mcp_raw;    /**< region surového zdroje volání MCP */
    en_DBGAPI_CMD_ORIGIN origin; /**< původ zápisů do stroje (okno / MCP) */
    uint32_t gen;        /**< generace rozložení, pro kterou platí nalezené regiony */
    bool looked_up;      /**< výčet regionů už proběhl */
    bool retried;        /**< plnění snímku okna při kreslení: pro generaci `gen` už proběhl opakovaný výčet po neúspěšném čtení */
    bool mcp_retried;    /**< plnění kvůli volání MCP (snímek MCP i snímek okna): totéž jako `retried`, zvlášť (volání MCP nespotřebuje pokus kreslení) */
    st_CW_REGION cgram;  /**< region CG-RAM (jen MZ-800) */
    st_CW_REGION cgrom;  /**< region CG-ROM */
    st_CW_REGION pcg;    /**< region RAM karty PCG-700 (jen MZ-700 s připojenou kartou; cíl zápisu) */
    st_CW_REGION raw;    /**< region surového zdroje (podle `raw_kind`, `raw_sub_id`) */
    st_CW_REGION vchr;   /**< region VRAM znaků textu (REGION_KIND_VRAM_700_CHAR, sub_id 0) */
    st_CW_REGION vattr;  /**< region VRAM atributů textu (REGION_KIND_VRAM_700_ATTR, sub_id 0) */
    int raw_kind;        /**< druh regionu, pro který platí `raw` */
    int raw_sub_id;      /**< sub_id regionu, pro který platí `raw` */
    unsigned lookups;    /**< počet výčtů (pro testy) */
    unsigned fills;      /**< počet plnění snímku (měřítko odstupu opakovaného výčtu) */
    unsigned lookup_fill; /**< hodnota `fills` při posledním výčtu */
    st_CG_RAW_REGION *list;   /**< seznam regionů pro nabídku surového zdroje (g_malloc, vlastní lepidlo) */
    unsigned list_count;      /**< počet položek seznamu */
    uint32_t list_gen;        /**< generace, ze které je seznam (0 = seznam ještě není) */
} st_CG_WINDOW;

/** @brief Stav lepidla. */
static st_CG_WINDOW s_cw;

/**
 * @brief Najde region podle druhu a sub_id v posledním výčtu.
 * @param kind   Druh regionu.
 * @param sub_id sub_id.
 * @param[out] r Výsledek.
 */
static void cw_find(en_REGION_KIND kind, int sub_id, st_CW_REGION *r)
{
    r->found = dbgapi_regions_find_kind(kind, sub_id, &r->desc);
}

/**
 * @brief Nový výčet regionů a vyhledání regionů zdrojů.
 * @post `looked_up == true`; `gen` je generace výčtu; když se generace proti předchozí změnila
 *       (nebo jde o první výčet), `retried` i `mcp_retried` jsou false, ať výčet udělala kterákoliv cesta.
 */
static void cw_lookup_ids(void)
{
    const bool first = !s_cw.looked_up;
    const uint32_t gen_before = s_cw.gen;
    dbgapi_regions_refresh();
    s_cw.lookups++;
    s_cw.lookup_fill = s_cw.fills;
#if MZARCH == 800
    cw_find(REGION_KIND_CGRAM_700, 0, &s_cw.cgram);
#else
    s_cw.cgram.found = false;
#endif
    s_cw.pcg.found = false;
#if MZARCH == 700
    {
        /* region RAM karty: první region zařízení ve slotu karty (sub_id slot * 16) */
        int slot = -1;
        bool connected = false;
        device_state_lock();
        slot = pcg700_devbus_slot();
        connected = slot >= 0 && devbus_is_connected(slot);
        device_state_unlock();
        if (connected) cw_find(REGION_KIND_DEVICE, slot * 16, &s_cw.pcg);
    }
#endif
    cw_find(REGION_KIND_CGROM, 0, &s_cw.cgrom);
    cw_find(REGION_KIND_VRAM_700_CHAR, 0, &s_cw.vchr);
    cw_find(REGION_KIND_VRAM_700_ATTR, 0, &s_cw.vattr);
    const st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    s_cw.raw_kind = o->raw_kind;
    s_cw.raw_sub_id = o->raw_sub_id;
    if (o->raw_kind >= 0 && o->raw_kind < (int)REGION_KIND_COUNT) {
        cw_find((en_REGION_KIND)o->raw_kind, o->raw_sub_id, &s_cw.raw);
    } else {
        s_cw.raw.found = false;
    }
    s_cw.looked_up = true;
    s_cw.gen = dbgapi_regions_layout_gen();
    if (first || s_cw.gen != gen_before) {
        /* nová generace: pokus po selhání čtení mají znovu snímek okna i volání MCP */
        s_cw.retried = false;
        s_cw.mcp_retried = false;
    }
}

/**
 * @brief Najde region surového zdroje po změně voleb `raw_kind` / `raw_sub_id` (v cache posledního výčtu, bez nového výčtu).
 */
static void cw_raw_follow_opts(void)
{
    const st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    if (o->raw_kind == s_cw.raw_kind && o->raw_sub_id == s_cw.raw_sub_id) return;
    s_cw.raw_kind = o->raw_kind;
    s_cw.raw_sub_id = o->raw_sub_id;
    if (o->raw_kind >= 0 && o->raw_kind < (int)REGION_KIND_COUNT) {
        cw_find((en_REGION_KIND)o->raw_kind, o->raw_sub_id, &s_cw.raw);
    } else {
        s_cw.raw.found = false;
    }
}

/**
 * @brief Výchozí hodnoty položky zdroje (nepřítomný, neplatný, bez regionu).
 * @param s Položka.
 */
static void cw_source_clear(st_CG_SOURCE_INFO *s)
{
    s->present = false;
    s->available = false;
    s->writable = false;
    s->bytes = 0;
    s->sets = 1;
    s->first_code = 0;
    s->order = CG_BIT0_LEFT;
    s->rom_comparable = false;
    s->region_kind = -1;
    s->region_sub_id = 0;
    s->region_offset = 0;
    s->bus_base = 0xFFFFFFFFu;
}

/**
 * @brief Přečte zdroj z celého regionu CG-RAM nebo CG-ROM (dvě sady po 256 znacích).
 * @param s              Položka zdroje.
 * @param r              Nalezený region.
 * @param rom_comparable Zdroj má protějšky v CG-ROM.
 * @return false = region je nalezený, ale čtení nevrátilo celou délku (důvod k novému výčtu).
 */
static bool cw_read_cg_region(st_CG_SOURCE_INFO *s, const st_CW_REGION *r, bool rom_comparable)
{
    s->present = true;
    s->sets = 2;
    s->rom_comparable = rom_comparable;
    if (!r->found) return true; /* region v sestavě není: zdroj neplatí, výčet ale nepomůže */
    s->region_kind = (int)r->desc.kind;
    s->region_sub_id = r->desc.sub_id;
    s->writable = r->desc.writable != 0;
    s->bus_base = r->desc.logical_base;
    if (r->desc.size < CW_CG_SIZE) return false;
    if (dbgapi_regions_read(r->desc.id, 0, s->data, CW_CG_SIZE) != (int)CW_CG_SIZE) return false;
    s->bytes = CW_CG_SIZE;
    s->available = true;
    return true;
}

/**
 * @brief Přečte surový zdroj: nejvýš @ref CG_SRC_BYTES_MAX bajtů regionu od posunu z voleb.
 *
 * Posun větší než `velikost - 8` se pro čtení ořízne na největší platný; snímek nese skutečně
 * použitý posun v `region_offset`. Délka se zaokrouhlí dolů na násobek 8. Volby se nemění.
 * Odpojený region nebo region menší než 8 bajtů = zdroj neplatí (bez nového výčtu).
 *
 * @param sn     Cílový snímek (okna nebo MCP).
 * @param r      Region surového zdroje (`s_cw.raw` okna, `s_cw.mcp_raw` volání MCP).
 * @param offset Posun v bajtech (záporný = 0).
 * @param bit7   Levý bod znaku je v bitu 7.
 * @return false = region je nalezený a připojený, ale čtení nevrátilo požadovanou délku.
 */
static bool cw_read_raw(st_CG_SNAPSHOT *sn, const st_CW_REGION *r, int offset, bool bit7)
{
    st_CG_SOURCE_INFO *s = &sn->src[CG_SOURCE_RAW];
    cw_source_clear(s);
    s->present = true;
    s->order = bit7 ? CG_BIT7_LEFT : CG_BIT0_LEFT;
    sn->raw_name[0] = 0;
    sn->raw_region_size = 0;
    if (!r->found || !r->desc.connected || r->desc.size < CG_CHAR_BYTES) return true;
    snprintf(sn->raw_name, sizeof(sn->raw_name), "%s", r->desc.name);
    sn->raw_region_size = r->desc.size;
    uint32_t off = offset > 0 ? (uint32_t)offset : 0u;
    if (off > r->desc.size - CG_CHAR_BYTES) off = r->desc.size - CG_CHAR_BYTES;
    uint32_t len = r->desc.size - off;
    if (len > CG_SRC_BYTES_MAX) len = CG_SRC_BYTES_MAX;
    len -= len % CG_CHAR_BYTES;
    s->region_kind = (int)r->desc.kind;
    s->region_sub_id = r->desc.sub_id;
    s->region_offset = off;
    s->writable = r->desc.writable != 0;
    s->bus_base = (r->desc.logical_base != 0xFFFFFFFFu) ? r->desc.logical_base + off : 0xFFFFFFFFu;
    if (dbgapi_regions_read(r->desc.id, off, s->data, len) != (int)len) return false;
    s->bytes = len;
    s->available = true;
    return true;
}

/**
 * @brief Přečte text obrazovky: prvních 400h bajtů regionů VRAM znaků a atributů do `scr.chr` a `scr.attr`.
 *
 * Nastaví `scr.available` (obě čtení vrátila 400h bajtů), adresy na sběrnici a region znaků pro
 * Memory Browser. Režim, generátor a offsety řádků doplní cw_fill_snapshot().
 *
 * @param sn Cílový snímek.
 * @return false = region je nalezený, ale čtení nevrátilo celou délku (důvod k novému výčtu).
 */
static bool cw_read_screen(st_CG_SNAPSHOT *sn)
{
    st_CG_SCREEN_SNAP *s = &sn->scr;
    s->available = false;
    s->chr_bus = 0xD000u;
    s->attr_bus = 0xD800u;
    s->chr_kind = (int)REGION_KIND_VRAM_700_CHAR;
    s->chr_sub_id = 0;
    if (!s_cw.vchr.found || !s_cw.vattr.found) return true; /* region v sestavě není: výčet nepomůže */
    if (s_cw.vchr.desc.size < CG_SCREEN_VRAM || s_cw.vattr.desc.size < CG_SCREEN_VRAM) return true;
    if (dbgapi_regions_read(s_cw.vchr.desc.id, 0, s->chr, CG_SCREEN_VRAM) != (int)CG_SCREEN_VRAM) return false;
    if (dbgapi_regions_read(s_cw.vattr.desc.id, 0, s->attr, CG_SCREEN_VRAM) != (int)CG_SCREEN_VRAM) return false;
    s->available = true;
    return true;
}

/**
 * @brief Požadavek na surový zdroj snímku: region (druh, sub_id), posun a pořadí bitů.
 *
 * Snímek okna bere hodnoty z voleb těla, snímek MCP z požadavku (`st_MCP_CG_SRC_REQ`); u volání
 * MCP s jiným zdrojem než "region" je `kind` = -1 (surový zdroj bez regionu).
 */
typedef struct st_CW_RAW_REQ {
    bool mcp;    /**< false = snímek okna (region `s_cw.raw`), true = snímek MCP (region `s_cw.mcp_raw`) */
    int kind;    /**< druh regionu (en_REGION_KIND), -1 = žádný */
    int sub_id;  /**< sub_id regionu */
    int offset;  /**< posun v bajtech */
    bool bit7;   /**< levý bod znaku je v bitu 7 */
    bool by_mcp; /**< plnění kvůli volání MCP: snímek okna se nepočítá do `s_cw.fills` (odstup výčtu měří kreslení), pokus po selhání čtení je `s_cw.mcp_retried` */
} st_CW_RAW_REQ;

/**
 * @brief Najde region surového zdroje požadavku MCP v cache posledního výčtu (bez nového výčtu).
 * @param q Požadavek.
 */
static void cw_mcp_raw_find(const st_CW_RAW_REQ *q)
{
    if (q->kind >= 0 && q->kind < (int)REGION_KIND_COUNT) {
        cw_find((en_REGION_KIND)q->kind, q->sub_id, &s_cw.mcp_raw);
    } else {
        s_cw.mcp_raw.found = false;
    }
}

#ifdef MZTEST_HEADLESS
/** @brief [test] Kolik příštích volání cw_read_regions() ohlásí selhání (cg_window_test_read_fail()). */
static unsigned s_test_read_fail = 0;
#endif

/**
 * @brief Přečte regionové zdroje (CG-RAM, CG-ROM, surový zdroj) a text obrazovky podle nalezených ID.
 * @param sn Cílový snímek. @param q Surový zdroj.
 * @return false = některé čtení nalezeného regionu selhalo.
 */
static bool cw_read_regions(st_CG_SNAPSHOT *sn, const st_CW_RAW_REQ *q)
{
    bool ok = true;
    cw_source_clear(&sn->src[CG_SOURCE_CGRAM]);
    cw_source_clear(&sn->src[CG_SOURCE_CGROM]);
#if MZARCH == 800
    if (!cw_read_cg_region(&sn->src[CG_SOURCE_CGRAM], &s_cw.cgram, true)) ok = false;
#endif
    if (!cw_read_cg_region(&sn->src[CG_SOURCE_CGROM], &s_cw.cgrom, false)) ok = false;
    if (!cw_read_raw(sn, q->mcp ? &s_cw.mcp_raw : &s_cw.raw, q->offset, q->bit7)) ok = false;
    if (!cw_read_screen(sn)) ok = false;
#ifdef MZTEST_HEADLESS
    if (s_test_read_fail > 0) {
        s_test_read_fail--;
        ok = false;
    }
#endif
    return ok;
}

#if MZARCH == 700
/**
 * @brief Zdroje karty PCG-700: kopie RAM karty, efektivního generátoru a příznaků pod zámkem stavu zařízení.
 *
 * Zdroje jsou na MZ-700 vždy `present`; bez připojené karty `available == false`. Region RAM
 * karty je `REGION_KIND_DEVICE` se sub_id `slot * 16` (první region zařízení); efektivní
 * generátor region nemá. V témže držení zámku přečte i příznak `scr.device_rows` (zařízení
 * nahrazuje kreslení řádku: `g_devbus_hooks.row`, dynamický stav sběrnice, který UI čte pod
 * device_state_lock()).
 *
 * @param sn Cílový snímek.
 * @pre UI vlákno; volající zámek stavu zařízení nedrží.
 */
static void cw_fill_pcg700(st_CG_SNAPSHOT *sn)
{
    st_CG_SOURCE_INFO *ram = &sn->src[CG_SOURCE_PCG700_RAM];
    st_CG_SOURCE_INFO *eff = &sn->src[CG_SOURCE_PCG700_EFFECTIVE];
    cw_source_clear(ram);
    cw_source_clear(eff);
    ram->present = eff->present = true;
    ram->sets = eff->sets = 2;
    ram->first_code = 0x80;
    ram->rom_comparable = eff->rom_comparable = true;

    bool connected = false;
    bool display = false;
    bool device_rows = false;
    int slot = -1;
    device_state_lock();
    slot = pcg700_devbus_slot();
    connected = slot >= 0 && devbus_is_connected(slot);
    if (connected) {
        const st_PCG700 *p = pcg700_devbus_instance();
        memcpy(ram->data, p->ram, PCG700_RAM_SIZE);
        memcpy(eff->data, p->effective, PCG700_CGROM_SIZE);
        display = pcg700_core_display_enabled(p);
    }
    /* zařízení s náhradou kreslení řádku (karta 80 sloupců): obraz stroje není text 40 x 25 */
    device_rows = g_devbus_hooks.row != NULL;
    device_state_unlock();
    sn->scr.device_rows = device_rows;

    sn->pcg700_connected = connected;
    sn->pcg700_display = connected && display;
    if (connected) {
        ram->available = eff->available = true;
        ram->bytes = PCG700_RAM_SIZE;
        eff->bytes = PCG700_CGROM_SIZE;
        ram->writable = true;
        ram->region_kind = (int)REGION_KIND_DEVICE;
        ram->region_sub_id = slot * 16;
    }
}
#endif

/**
 * @brief Stav CG-ROM ve snímku: původní CG-ROM nainstalované ROM, popis ROM a příznak úpravy.
 *
 * Pod jedním držením device_state_lock() se jen kopírují bajty a popis nainstalované ROM
 * (rom_cgrom_original_copy(), `g_rom.rom_cfg`); příznak `cgrom_modified` se pak spočítá bez zámku
 * porovnáním dat zdroje CG-ROM (přečtených z regionu) s původní CG-ROM.
 *
 * @param sn Cílový snímek.
 * @pre UI vlákno; volající zámek stavu zařízení nedrží; zdroj CG-ROM ve snímku je už přečtený.
 * @post Zámek stavu zařízení není držený.
 */
static void cw_fill_cgrom_state(st_CG_SNAPSHOT *sn)
{
#if MZARCH == 800
    sn->cgrom_drawn = false; /* MZ-800 kreslí text z CG-RAM */
#else
    sn->cgrom_drawn = true;
#endif
    sn->cgrom_orig_valid = false;
    sn->rom_user_defined = false;
    sn->rom_name[0] = 0;
    device_state_lock();
    const st_ROM_CONFIG_ROW *row = g_rom.rom_cfg;
    if (row != NULL && g_rom.cgrom_orig != NULL) {
        rom_cgrom_original_copy(sn->cgrom_orig);
        sn->cgrom_orig_valid = true;
        sn->rom_user_defined = ROM_CFG_TEST_FLAG(row, ROM_CONFIG_FLAG_USER_DEFINED) != 0;
        snprintf(sn->rom_name, sizeof(sn->rom_name), "%s", row->description ? row->description : "");
    }
    device_state_unlock();
    const st_CG_SOURCE_INFO *rom = &sn->src[CG_SOURCE_CGROM];
    sn->cgrom_modified = sn->cgrom_orig_valid && rom->available && rom->bytes == ROM_SIZE_CGROM &&
                         memcmp(rom->data, sn->cgrom_orig, ROM_SIZE_CGROM) != 0;
}

/**
 * @brief Naplní snímek stavu stroje (okna nebo volání MCP).
 *
 * Snímek okna (`q->mcp == false`) bere surový zdroj z voleb těla a při chybějícím regionu
 * zobrazeného surového zdroje dělá nový výčet s odstupem @ref CG_WINDOW_RESCAN_FILLS plnění.
 * Snímek MCP bere surový zdroj z @p q a při chybějícím nebo odpojeném regionu udělá nejvýš jeden
 * nový výčet za volání. Zmrazení okna (Freeze) řeší volající.
 *
 * @param sn Cílový snímek. @param q Surový zdroj.
 * @post `valid` = tabulka barev je k dispozici a aspoň jeden zdroj platí; stav CG-ROM
 *       (`cgrom_*`, `rom_*`) odpovídá přečteným datům (cw_fill_cgrom_state()); `running` =
 *       emulace v tu chvíli nebyla v pauze.
 */
static void cw_fill_into(st_CG_SNAPSHOT *sn, const st_CW_RAW_REQ *q)
{
#if MZARCH == 800
    sn->machine = CG_MACHINE_MZ800;
#elif MZARCH == 700
    sn->machine = CG_MACHINE_MZ700;
#else
    sn->machine = CG_MACHINE_MZ1500;
#endif

    /* výčet jen poprvé a při změně generace (chybějící regiony nevedou k výčtu každý snímek) */
    if (!s_cw.looked_up || dbgapi_regions_layout_gen() != s_cw.gen) cw_lookup_ids();
    if (q->mcp) cw_mcp_raw_find(q);
    else cw_raw_follow_opts();
    /* pokus po selhání čtení: snímek okna při kreslení má svůj, plnění kvůli volání MCP (snímek
     * MCP i snímek okna) společný druhý */
    bool *retried = (q->mcp || q->by_mcp) ? &s_cw.mcp_retried : &s_cw.retried;
    bool rescanned = false;
    if (!cw_read_regions(sn, q) && !*retried) {
        /* čtení nalezeného regionu selhalo: sestava se mohla změnit, aniž by výčet udělal někdo
         * jiný; jeden nový výčet a pokus, pro tuto generaci už jen jednou (výčet, který generaci
         * změní, vrátí pokusy oběma) */
        *retried = true;
        cw_lookup_ids();
        rescanned = true;
        if (q->mcp) cw_mcp_raw_find(q);
        (void)cw_read_regions(sn, q);
    }
    if (q->mcp) {
        /* region surového zdroje volání MCP chybí nebo je odpojený: nejvýš jeden nový výčet za volání */
        const bool raw_missing = !s_cw.mcp_raw.found || !s_cw.mcp_raw.desc.connected;
        if (q->kind >= 0 && raw_missing && !rescanned) {
            cw_lookup_ids();
            *retried = false;
            cw_mcp_raw_find(q);
            (void)cw_read_regions(sn, q);
        }
    } else {
        if (!q->by_mcp) s_cw.fills++;
        /* region zobrazeného surového zdroje chybí nebo je odpojený: zařízení se mohlo připojit, aniž
         * by výčet udělal někdo jiný (generace se mění jen výčtem); nový výčet s odstupem, ne každý
         * snímek. Výčet, který rozložení změní, zvýší generaci a tím obnoví i nabídku regionů. */
        const st_CG_VIEW_OPTS *o = cg_view_ui_opts();
        const bool raw_missing = !s_cw.raw.found || !s_cw.raw.desc.connected;
        if (o->source == CG_SOURCE_RAW && raw_missing && s_cw.fills - s_cw.lookup_fill >= CG_WINDOW_RESCAN_FILLS) {
            cw_lookup_ids();
            *retried = false;
            (void)cw_read_regions(sn, q);
        }
    }

    /* zdroje karty PCG-700 (na MZ-700 je vyplní cw_fill_pcg700()) */
    cw_source_clear(&sn->src[CG_SOURCE_PCG700_RAM]);
    cw_source_clear(&sn->src[CG_SOURCE_PCG700_EFFECTIVE]);

    sn->dmd = 0;
    sn->mz800_picture_mode = false;
    sn->pcg700_connected = false;
    sn->pcg700_display = false;
    /* text obrazovky: výchozí hodnoty (bez čítače adresy řádku r * 40), stroj je upřesní */
    st_CG_SCREEN_SNAP *scr = &sn->scr;
    scr->mode = CG_SCR_TEXT;
    scr->rows_regular = true;
    scr->pcg1500_layer = false;
    scr->palette_on = false;
    for (unsigned i = 0; i < 8u; i++) scr->palette[i] = (uint8_t)i;
    scr->device_rows = false;
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++) scr->row_off[r] = (uint16_t)(r * CG_SCREEN_COLS);
    int gen = CG_SOURCE_CGROM;
#if MZARCH == 800
    st_GDG_MIRROR_MZ800 m;
    gdg_mirror_snapshot(&m);
    sn->dmd = (uint8_t)(m.regDMD & 0x0F);
    sn->mz800_picture_mode = (sn->dmd & 0x08) == 0; /* bit 3 DMD = 0: režim MZ-800 */
    if (sn->mz800_picture_mode) scr->mode = CG_SCR_MZ800_GRAPHICS;
    else if (sn->dmd & 0x04) scr->mode = CG_SCR_MZ800_DMD0C; /* DMD 0Ch až 0Fh */
    gen = CG_SOURCE_CGRAM;
    /* offset řádku textu r = (čítač adresy řádku * 40) mod 1024 (vykreslovač textu MZ-800) */
    for (unsigned r = 0; r < CG_SCREEN_ROWS; r++)
        scr->row_off[r] = (uint16_t)((m.text_row_addr[r] * CG_SCREEN_COLS) & (CG_SCREEN_VRAM - 1u));
    scr->rows_regular = m.text_rows_regular != 0;
#elif MZARCH == 700
    cw_fill_pcg700(sn);
    if (sn->pcg700_connected && sn->pcg700_display) gen = CG_SOURCE_PCG700_EFFECTIVE;
#else
    {
        st_GDG_MIRROR_MZ1500 m1500;
        gdg_mirror_snapshot(&m1500);
        scr->pcg1500_layer = m1500.dmd_mode1500 != 0;
        /* paleta 0F1h působí na text i při vypnuté vrstvě PCG (framebuffer_MZ1500_palette_colormap()) */
        scr->palette_on = true;
        for (unsigned i = 0; i < 8u; i++) scr->palette[i] = (uint8_t)(m1500.mode1500_color[i] & 0x07);
    }
#endif
    scr->gen_source = sn->src[gen].available ? gen : -1;
    cw_fill_cgrom_state(sn);

    bool any = false;
    for (int i = 0; i < CG_SOURCE_COUNT; i++) {
        if (sn->src[i].available) any = true;
    }
    const uint32_t *table = display_get_default_color_schema();
    if (table) memcpy(sn->color_rgb, table, sizeof(sn->color_rgb));
    sn->valid = table != NULL && any;
    /* příznak pauzy se čte bez zámku: údaj je jen informativní (zda čtení bylo přesné) */
    sn->running = !EMULATOR_TEST_PAUSED;
}

/**
 * @brief Naplní snímek okna (surový zdroj z voleb těla); při zmrazení nic nedělá.
 * @param by_mcp Plnění kvůli volání MCP (nepočítá se do odstupu opakovaného výčtu okna).
 * @post Viz cw_fill_into().
 */
static void cw_fill_window(bool by_mcp)
{
    if (cg_view_ui_frozen()) return;
    const st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    const st_CW_RAW_REQ q = {false, o->raw_kind, o->raw_sub_id, o->raw_offset, o->raw_bit7 != 0, by_mcp};
    cw_fill_into(&s_cw.snap, &q);
}

/**
 * @brief Naplní snímek okna při kreslení; při zmrazení nic nedělá.
 * @post Viz cw_fill_into().
 */
static void cw_fill_snapshot(void)
{
    cw_fill_window(false);
}

#if defined(MZ800EMU_CFG_MCP_SERVER_ENABLED) || defined(MZTEST_HEADLESS)
/**
 * @brief Obnova snímku okna pro tělo během volání MCP a její vrácení (cg_view_mcp_set_refill()).
 *
 * `undo == false`: při Freeze nic; jinak před první obnovou v témže volání uloží kopii snímku
 * okna do `s_cw.snap_saved` a snímek naplní podle současných voleb. `undo == true`: vrátí snímek
 * okna z kopie (bez předchozí obnovy nic).
 *
 * @param undo false = obnovit, true = vrátit stav před obnovou.
 * @pre Vlákno UI, uvnitř cw_mcp_run() (kopii uvolní cw_mcp_run() po návratu těla).
 */
static void cw_mcp_refill(bool undo)
{
    if (undo) {
        if (s_cw.snap_saved != NULL) memcpy(&s_cw.snap, s_cw.snap_saved, sizeof(s_cw.snap));
        return;
    }
    if (cg_view_ui_frozen()) return;
    if (s_cw.snap_saved == NULL) {
        s_cw.snap_saved = g_new(st_CG_SNAPSHOT, 1);
        memcpy(s_cw.snap_saved, &s_cw.snap, sizeof(s_cw.snap));
    }
    cw_fill_window(true);
}

/**
 * @brief Vykoná volání MCP nad čerstvým snímkem; kontrolu okna emulátoru dělá volající.
 *
 * Snímek okna obnoví jako při kreslení (při Freeze ne; plnění se nepočítá do odstupu výčtu
 * okna), čerstvý snímek `mcp_snap` naplní vždy se surovým zdrojem podle `call->src` (zdroj
 * "region"; jinak bez regionu). Po dobu volání je původ zápisů DBGAPI_CMD_ORIGIN_MCP a tělo
 * smí snímek okna obnovit (cw_mcp_refill(): `WIN_SET`, které mění zdroj, region zdroje "region"
 * nebo zmrazení, kontroluje výběr a počítá stav z rozvržení nového zdroje; po chybě snímek vrátí
 * z kopie, kterou funkce po návratu těla uvolní). Požadavek vrstvy na
 * otevření nastaví `g_gui->showCgEditorWindow` (je-li `g_gui`); zavření okno zavře stejně jako
 * křížek (cg_view_ui_release(): zmrazení, tah, modály a potvrzení se ruší) a stav v odpovědi
 * `WIN_SET` spočítá až po uvolnění.
 *
 * @param call Volání; vlastní ho dispatch, platí do návratu.
 * @pre Vlákno UI, mimo snímek ImGui. Funkce nevolá ImGui.
 * @post `s_cw.origin == DBGAPI_CMD_ORIGIN_USER`; tělo nemá funkci obnovy snímku;
 *       `s_cw.snap_saved == NULL`.
 */
static void cw_mcp_run(st_MCP_CG_CALL *call)
{
    cw_fill_window(true);
    st_CW_RAW_REQ q = {true, -1, 0, 0, false, true};
    if (call->src.source == (int)CG_SOURCE_RAW) {
        q.kind = call->src.region_kind;
        q.sub_id = call->src.region_sub_id;
        q.offset = (int)call->src.region_offset;
        q.bit7 = call->src.region_bit7;
    }
    cw_fill_into(&s_cw.mcp_snap, &q);
    int req = -1;
    const bool was_open = g_gui ? g_gui->showCgEditorWindow : false;
    s_cw.origin = DBGAPI_CMD_ORIGIN_MCP;
    /* nový zdroj nebo region okna platí až v obnoveném snímku okna: tělo si ho obnoví samo */
    cg_view_mcp_set_refill(cw_mcp_refill);
    cg_view_mcp_run(call, &s_cw.snap, &s_cw.mcp_snap, was_open, &req);
    cg_view_mcp_set_refill(NULL);
    g_free(s_cw.snap_saved);
    s_cw.snap_saved = NULL;
    s_cw.origin = DBGAPI_CMD_ORIGIN_USER;
    if (req == 1) {
        if (g_gui) g_gui->showCgEditorWindow = true;
    } else if (req == 0) {
        /* zavření z MCP = zavření křížkem: zmrazení, tah, modály a potvrzení se ruší */
        if (g_gui) g_gui->showCgEditorWindow = false;
        cg_view_ui_release();
        if (call->op == MCP_CG_OP_WIN_SET && call->result == MCP_CG_OK) {
            /* stav v odpovědi až po uvolnění (zmrazení je zrušené) */
            int req2 = -1;
            call->op = MCP_CG_OP_WIN_GET;
            cg_view_mcp_run(call, &s_cw.snap, &s_cw.mcp_snap, false, &req2);
            call->op = MCP_CG_OP_WIN_SET;
        }
    }
}
#endif

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
/**
 * @brief Testovací výjimka: nástroje okna obslouží volání MCP i bez okna emulátoru.
 *
 * Slouží jen testům v MCP pipe (`--headless`): proměnná prostředí
 * `MZ800EMU_TEST_CG_WINDOW_NO_GUI` = `1` dovolí nástrojům okna (`cg_window_*`) pracovat nad
 * stavem těla okna. Proměnná se čte jednou, při prvním volání (g_once_init_enter()).
 * Jen s volbou MZ_TEST_HOOKS (define MZ800EMU_TEST_HOOKS); bez ní (distribuce)
 * je výjimka vždy vypnutá.
 *
 * @return true = výjimka je zapnutá.
 * @pre Vlákno UI.
 */
static bool cw_mcp_no_gui_allowed(void)
{
#ifdef MZ800EMU_TEST_HOOKS
    static gsize s_init = 0;
    static bool s_allowed = false;
    if (g_once_init_enter(&s_init)) {
        const char *v = g_getenv("MZ800EMU_TEST_CG_WINDOW_NO_GUI");
        s_allowed = (v != NULL && strcmp(v, "1") == 0);
        g_once_init_leave(&s_init, 1);
    }
    return s_allowed;
#else
    return false;
#endif
}

/**
 * @brief Háček dispatch MCP pro nástroje znakového generátoru (`cg_*`).
 *
 * Nástroje okna (operace WIN_*) bez okna emulátoru (`g_gui == NULL` nebo `g_gui->win == NULL`,
 * tedy `--headless`, `--mcp-pipe` nebo zavřené hlavní okno) vrátí MCP_CG_NO_GUI a nic nezmění,
 * pokud není zapnutá testovací výjimka (cw_mcp_no_gui_allowed()). Nástroje stavu stroje okno
 * emulátoru nepotřebují. Dokud vlákno emulace nedokončilo inicializaci stroje (požadavek hned
 * po hello v `--mcp-pipe`) a od začátku úklidu při konci (emulator_is_initialized() = false),
 * vrátí MCP_CG_NOT_READY a nic nečte: mapa paměti není připravená a čtení regionu z vlákna UI
 * by spadlo.
 * Dál cw_mcp_run().
 *
 * @param call Volání; vlastní ho dispatch, platí do návratu. Háček vyplní výstupní pole.
 * @pre Vlákno UI, mimo snímek ImGui (úloha cfgmain_ui_call()).
 */
static void cw_mcp_hook(st_MCP_CG_CALL *call)
{
    if (!emulator_is_initialized()) {
        call->result = MCP_CG_NOT_READY;
        return;
    }
    const bool win_op = call->op == MCP_CG_OP_WIN_GET || call->op == MCP_CG_OP_WIN_SET || call->op == MCP_CG_OP_WIN_ACTION;
    if (win_op && (!g_gui || (!g_gui->win && !cw_mcp_no_gui_allowed()))) {
        call->result = MCP_CG_NO_GUI;
        return;
    }
    cw_mcp_run(call);
}
#endif

extern "C" void cg_window_render(bool *p_open)
{
    cw_fill_snapshot();
    cg_view_ui_render(&s_cw.snap, p_open);
    if (!*p_open) cg_view_ui_release();
}

extern "C" void cg_window_toggle(void)
{
    if (!g_gui) return;
    g_gui->showCgEditorWindow = !g_gui->showCgEditorWindow;
    /* zavření zkratkou nebo nabídkou = zavření křížkem */
    if (!g_gui->showCgEditorWindow) cg_view_ui_release();
}

extern "C" unsigned cg_window_raw_regions(const st_CG_RAW_REGION **out)
{
    const uint32_t gen = dbgapi_regions_layout_gen();
    if (s_cw.list_gen == 0 || gen != s_cw.list_gen) {
        /* seznam jen poprvé a při změně rozložení; výčet sám plní cache a vrací generaci */
        int n = 0;
        uint32_t g = 0;
        st_REGION_DESC *d = dbgapi_regions_enumerate_dup_gen(&n, &g);
        s_cw.lookups++;
        g_free(s_cw.list);
        s_cw.list = NULL;
        s_cw.list_count = 0;
        if (d && n > 0) {
            s_cw.list = (st_CG_RAW_REGION *)g_malloc0_n((gsize)n, sizeof(st_CG_RAW_REGION));
            for (int i = 0; i < n; i++) {
                if (!d[i].connected || d[i].size < CG_CHAR_BYTES) continue;
                st_CG_RAW_REGION *e = &s_cw.list[s_cw.list_count++];
                e->kind = (int)d[i].kind;
                e->sub_id = d[i].sub_id;
                e->size = d[i].size;
                snprintf(e->name, sizeof(e->name), "%s", d[i].name);
            }
        }
        g_free(d);
        s_cw.list_gen = g ? g : 1u;
    }
    *out = s_cw.list;
    return s_cw.list_count;
}

#ifdef MZTEST_HEADLESS
/** @brief [test] Počet odeslaných příkazů zápisu. */
static unsigned s_test_write_sent = 0;
/** @brief [test] Počet neprázdných zápisů (cg_window_write(), cg_window_write_text()). */
static unsigned s_test_write_calls = 0;
/** @brief [test] Od kolikátého volání zápis selže (0 = vypnuto). */
static unsigned s_test_write_fail_from = 0;
/** @brief [test] Náhrada celého zápisu (NULL = vypnuto). */
static bool (*s_test_write_override)(en_CG_SOURCE, const uint8_t *, unsigned, const st_CG_CHARSET *) = NULL;
/** @brief [test] Důvod zápisu odmítnutého háčkem s_test_write_fail_from. */
static en_CG_WRITE_ERR s_test_write_fail_reason = CG_WRITE_ERR_FAILED;
/** @brief [test] Náhrada polohy v historii kroku zpět (-1 = skutečná). */
static int s_test_hist_past = -1;
#endif

/** @brief Výsledek posledního zápisu (cg_window_write(), cg_window_write_text()). */
static en_CG_WRITE_ERR s_write_err = CG_WRITE_OK;

/**
 * @brief Je stroj v minulosti historie kroku zpět (v testech případně náhrada)?
 * @return true = v minulosti osy.
 */
static bool cw_hist_in_past(void)
{
#ifdef MZTEST_HEADLESS
    if (s_test_hist_past >= 0) return s_test_hist_past != 0;
#endif
    return replay_hist_in_past();
}

/**
 * @brief Odešle příkaz dávkového zápisu regionů a počká na jeho vyřízení.
 *
 * V aplikaci synchronní odeslání do fronty debuggeru (vyřídí ho vlákno emulace). V testech
 * (MZTEST_HEADLESS, vlákno emulace neběží) se příkaz vykoná přímo skutečnou obsluhou
 * (dbgapi_emu_dispatch()) na vlákně volajícího. Původ příkazu je `s_cw.origin` (okno nebo MCP).
 *
 * @param prm Parametry příkazu; položky a jejich data platí po dobu volání.
 * @return Stav odeslání (DBGAPI_SUBMIT_OK = obsluha uspěla).
 * @pre UI vlákno, bez device_state_lock().
 */
static en_DBGAPI_SUBMIT_STATUS cw_submit(st_DBGAPI_REGIONS_WRITE_MULTI_PARAM *prm)
{
#ifdef MZTEST_HEADLESS
    s_test_write_sent++;
    st_DBGAPI_CMDRQ rq;
    memset(&rq, 0, sizeof(rq));
    rq.cmd = DBGAPI_CMD_REGIONS_WRITE_MULTI;
    rq.cmd_state = DBGAPI_CMDSTATE_PENDING;
    rq.cmd_origin = s_cw.origin;
    rq.data_ptr = prm;
    dbgapi_emu_dispatch(&rq);
    return rq.success ? DBGAPI_SUBMIT_OK : DBGAPI_SUBMIT_FAILED;
#else
    return dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_REGIONS_WRITE_MULTI, s_cw.origin, prm, NULL,
                                        CG_WINDOW_WRITE_TIMEOUT_MS);
#endif
}

/**
 * @brief Nalezený region zapisovatelného zdroje.
 * @param src Zdroj.
 * @return Region lepidla; NULL = zdroj se na tomto stroji nezapisuje.
 */
static const st_CW_REGION *cw_write_region(en_CG_SOURCE src)
{
    /* CG-ROM na všech strojích: zápis regionu mění obě kopie v jádře (rom_cgrom_write()) */
    if (src == CG_SOURCE_CGROM) return &s_cw.cgrom;
#if MZARCH == 800
    if (src == CG_SOURCE_CGRAM) return &s_cw.cgram;
#elif MZARCH == 700
    if (src == CG_SOURCE_PCG700_RAM) return &s_cw.pcg;
#endif
    (void)src;
    return NULL;
}

/**
 * @brief Je karta PCG-700 připojená (na jiném stroji než MZ-700 true)?
 * @return true = zápis do RAM karty má smysl hledat.
 * @pre Volající nedrží device_state_lock().
 */
static bool cw_pcg700_connected(void)
{
#if MZARCH == 700
    device_state_lock();
    const int slot = pcg700_devbus_slot();
    const bool connected = slot >= 0 && devbus_is_connected(slot);
    device_state_unlock();
    return connected;
#else
    return true;
#endif
}

/** @brief Souvislý úsek zápisu do regionu lepidla. */
typedef struct st_CW_RUN {
    const st_CW_REGION *region; /**< region; popis se po novém výčtu čte znovu */
    uint32_t off;               /**< offset v regionu */
    uint32_t len;               /**< počet bajtů, > 0 */
    const uint8_t *data;        /**< zapisované bajty */
} st_CW_RUN;

/** @brief Nejvíc úseků jednoho zápisu: každá druhá buňka textu ve VRAM znaků i atributů. */
#define CW_RUNS_MAX CG_SCREEN_VRAM
G_STATIC_ASSERT(CW_RUNS_MAX >= CG_EDIT_RUNS_MAX && CW_RUNS_MAX <= DBGAPI_REGIONS_WRITE_MULTI_MAX_ITEMS);

/**
 * @brief Smí se teď zapisovat? Nastaví důvod posledního zápisu na obecné selhání, nebo na minulost historie.
 *
 * V minulosti historie kroku zpět by jádro zápis provedlo a historii za tímto bodem tiše
 * zahodilo; okno se chová jako MCP bez on_history_change: zápis odmítne a nic neodešle.
 *
 * @return false = zápis odmítnut, důvod je v `s_write_err`.
 */
static bool cw_write_begin(void)
{
    s_write_err = CG_WRITE_ERR_FAILED;
#ifdef MZTEST_HEADLESS
    s_test_write_calls++;
#endif
    if (cw_hist_in_past()) {
        s_write_err = CG_WRITE_ERR_HISTORY_PAST;
        return false;
    }
#ifdef MZTEST_HEADLESS
    if (s_test_write_fail_from != 0 && s_test_write_calls >= s_test_write_fail_from) {
        s_write_err = s_test_write_fail_reason;
        return false;
    }
#endif
    return true;
}

/**
 * @brief Zapíše úseky jedním příkazem (vše, nebo nic) s překreslením obrazu; výsledek je i v `s_write_err`.
 *
 * Při změně rozložení regionů jeden nový výčet a opakování.
 *
 * @param runs Úseky.
 * @param n    Počet úseků 1 až CW_RUNS_MAX.
 * @return true = zapsáno.
 * @pre Prošlo cw_write_begin(); UI vlákno bez device_state_lock().
 */
static bool cw_write_runs(const st_CW_RUN *runs, unsigned n)
{
    static st_DBGAPI_REGIONS_WRITE_ITEM items[CW_RUNS_MAX];
    if (!s_cw.looked_up || dbgapi_regions_layout_gen() != s_cw.gen) cw_lookup_ids();
    /* region nenalezený (zařízení se mohlo připojit bez cizího výčtu): jeden nový výčet */
    for (unsigned i = 0; i < n; i++) {
        if (runs[i].region->found) continue;
        cw_lookup_ids();
        break;
    }
    for (int attempt = 0; attempt < 2; attempt++) {
        uint32_t total = 0;
        for (unsigned i = 0; i < n; i++) {
            const st_CW_REGION *r = runs[i].region;
            if (!r->found || !r->desc.writable || !r->desc.connected) return false;
            if (runs[i].off + runs[i].len > r->desc.size) return false; /* úsek mimo region */
            items[i].region_id = r->desc.id;
            items[i].offset = runs[i].off;
            items[i].data = runs[i].data;
            items[i].len = runs[i].len;
            total += runs[i].len;
        }
        st_DBGAPI_REGIONS_WRITE_MULTI_PARAM prm;
        memset(&prm, 0, sizeof(prm));
        prm.items = items;
        prm.count = n;
        prm.layout_gen = s_cw.gen;
        prm.refresh_screen = 1;
        /* obsluha příkazu out_count vždy přepíše (nejdřív na -1); hodnota CW_OUT_NOT_RUN po
         * vyřízení tedy znamená, že obsluha neběžela - příkaz odmítla brána před ní */
        prm.out_count = CW_OUT_NOT_RUN;
        prm.out_failed_item = -1;
        const en_DBGAPI_SUBMIT_STATUS st = cw_submit(&prm);
        if (st == DBGAPI_SUBMIT_OK && prm.out_count == (int)total) {
            s_write_err = CG_WRITE_OK;
            return true;
        }
        if (prm.out_count != DBGAPI_REGIONS_ERR_STALE) {
            /* při záznamu vstupů příkaz zapisující regiony odmítne brána záznamu jen v pauze mezi
             * hranicemi snímků (replay_dbg_before()). Odmítnutí tohoto zápisu = příkaz vyřízený
             * s neúspěchem, aniž by běžela obsluha; text odmítnutí si pak zápis vezme (brána ho
             * právě přepsala, takže patří tomuto zápisu). Při jiné chybě se text nebere: starší
             * neodebraný text patří někomu jinému (MCP) a zápis ho nesmí přisvojit ani smazat */
            if (st == DBGAPI_SUBMIT_FAILED && prm.out_count == CW_OUT_NOT_RUN && g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_RECORDING) {
                char refusal[REPLAY_STATUS_TEXT_MAX];
                replay_take_refusal(refusal, sizeof(refusal));
                if (refusal[0]) s_write_err = CG_WRITE_ERR_REPLAY_PAUSE;
            }
            return false;
        }
        /* sestava regionů se mezitím změnila: jeden nový výčet a opakování */
        cw_lookup_ids();
    }
    return false;
}

extern "C" bool cg_window_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    static st_CG_RUN runs[CG_EDIT_RUNS_MAX];
    static st_CW_RUN out[CG_EDIT_RUNS_MAX];
    s_write_err = CG_WRITE_OK;
    const unsigned n = cg_charset_runs(chars, runs);
    if (n == 0) return true;
    if (!cw_write_begin()) return false;
#ifdef MZTEST_HEADLESS
    if (s_test_write_override) {
        const bool ok = s_test_write_override(src, data, bytes, chars);
        s_write_err = ok ? CG_WRITE_OK : CG_WRITE_ERR_FAILED;
        return ok;
    }
#endif
    const st_CW_REGION *region = cw_write_region(src);
    if (!region) return false;
    if (src == CG_SOURCE_PCG700_RAM && !cw_pcg700_connected()) return false;
    for (unsigned i = 0; i < n; i++) {
        const uint32_t off = (uint32_t)runs[i].first * CG_CHAR_BYTES;
        const uint32_t len = (uint32_t)runs[i].count * CG_CHAR_BYTES;
        if (off + len > bytes) return false; /* znak mimo data zdroje */
        out[i] = {region, off, len, data + off};
    }
    return cw_write_runs(out, n);
}

extern "C" bool cg_window_write_text(const st_CG_TEXT_CHANGE *c, unsigned n)
{
    static uint8_t data[2][CG_SCREEN_VRAM]; /* znaky, atributy */
    static st_CW_RUN out[CW_RUNS_MAX];
    bool changed[2][CG_SCREEN_VRAM];
    memset(changed, 0, sizeof(changed));
    s_write_err = CG_WRITE_OK;
    for (unsigned i = 0; i < n; i++) {
        const unsigned off = c[i].off % CG_SCREEN_VRAM;
        data[0][off] = c[i].chr1;
        data[1][off] = c[i].attr1;
        changed[0][off] = c[i].chr0 != c[i].chr1;
        changed[1][off] = c[i].attr0 != c[i].attr1;
    }
    unsigned runs = 0;
    for (int k = 0; k < 2; k++) {
        for (unsigned i = 0; i < CG_SCREEN_VRAM;) {
            const unsigned first = i;
            while (i < CG_SCREEN_VRAM && changed[k][i]) i++;
            if (i > first) out[runs++] = {k ? &s_cw.vattr : &s_cw.vchr, first, i - first, data[k] + first};
            else i++;
        }
    }
    if (runs == 0) return true;
    if (!cw_write_begin()) return false;
    return cw_write_runs(out, runs);
}

extern "C" en_CG_WRITE_ERR cg_window_write_error(void)
{
    return s_write_err;
}

extern "C" bool cg_window_rom_image(const uint8_t *cgrom, uint8_t *out, size_t out_size)
{
    if (cgrom == NULL || out == NULL || out_size < CG_WINDOW_ROM_IMAGE_SIZE) return false;
    bool ok = false;
    device_state_lock();
    if (g_rom.rom_cfg != NULL && g_rom.mz700rom != NULL) {
        /* pořadí "all in one" podle st_ROM_AREA: dolní ROM, CG-ROM, horní ROM */
        rom_monitor_copy(out, out + ROM_SIZE_0000 + ROM_SIZE_CGROM);
        ok = true;
    }
    device_state_unlock();
    if (ok) memcpy(out + ROM_SIZE_0000, cgrom, ROM_SIZE_CGROM);
    return ok;
}

/** @brief Řádek uživatelské ROM v konfiguraci ROM sestavy; NULL = sestava ho nemá. */
static const st_ROM_CONFIG_ROW *cw_user_rom_row(void)
{
    if (g_rom_config == NULL || g_rom_config->roms == NULL) return NULL;
    for (const st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++) {
        if (r->type == ROM_CONFIG_TYPE_ROM && ROM_CFG_TEST_FLAG(r, ROM_CONFIG_FLAG_USER_DEFINED)) return r;
    }
    return NULL;
}

extern "C" bool cg_window_has_user_rom(void)
{
    return cw_user_rom_row() != NULL;
}

extern "C" unsigned cg_window_rom_variants(const st_CG_ROM_VARIANT **out)
{
    static st_CG_ROM_VARIANT list[CG_ROM_VARIANTS_MAX];
    static unsigned count = 0;
    static int built_dev = -1; /* vývojový režim, pro který je seznam sestavený; -1 = ještě ne */
    const int dev = EMULATOR_TEST_DEVELOPMENT_MODE ? 1 : 0;
    if (built_dev != dev) {
        built_dev = dev;
        count = 0;
        if (g_rom_config != NULL && g_rom_config->roms != NULL) {
            for (const st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE && count < CG_ROM_VARIANTS_MAX; r++) {
                if (r->type != ROM_CONFIG_TYPE_ROM || !r->enabled || r->rom_cgrom == NULL) continue;
                if ((r->flags & ROM_CONFIG_FLAG_DEVELOPMENT) && !dev) continue;
                bool dup = false;
                for (unsigned i = 0; i < count; i++) dup = dup || list[i].data == (const uint8_t *)r->rom_cgrom;
                if (dup) continue;
                list[count].name = r->description ? r->description : "";
                list[count].data = (const uint8_t *)r->rom_cgrom;
                count++;
            }
        }
    }
    if (out) *out = list;
    return count;
}

/**
 * @brief Plán Use as user-defined ROM ze stavu `g_rom` a `g_cmthack`.
 *
 * Nainstalovaná ROM pochází z CMT hacku, když je to uživatelská ROM s variantou patche
 * `ROM_CMTHACK_CUSTOM` a hack je zapnutý (`g_cmthack.load_patch_installed`): rom_install() pak
 * instaluje vlastní ROM hacku, ne hlavní uživatelskou ROM. Varianta patche, kterou akce uloží:
 * u nainstalované uživatelské ROM zůstane, jinak `ROM_CMTHACK_DISABLED` (ROM bez podpory hacku)
 * nebo `ROM_CMTHACK_DEFAULT`.
 *
 * @param[out] out Plán; nesmí být NULL.
 * @pre Volající drží device_state_lock().
 */
static void cw_user_rom_plan_locked(st_CG_USER_ROM_PLAN *out)
{
    const st_ROM_CONFIG_ROW *cur = g_rom.rom_cfg;
    const bool cur_user = ROM_CFG_TEST_FLAG(cur, ROM_CONFIG_FLAG_USER_DEFINED) != 0;
    const bool cur_incomp = ROM_CFG_TEST_FLAG(cur, ROM_CONFIG_FLAG_CMTHACK_INCOMP) != 0;
    out->cmthack_from = (int)g_rom.user_defined_cmthack_type;
    out->from_cmthack = cur_user && g_rom.user_defined_cmthack_type == ROM_CMTHACK_CUSTOM && g_cmthack.load_patch_installed;
    /* varianta patche: u uživatelské ROM zůstane její; jinak podle podpory hacku nainstalované ROM,
     * aby přepnutí zapnutý CMT hack nevypnulo */
    if (cur_user) out->cmthack_to = out->cmthack_from;
    else out->cmthack_to = cur_incomp ? (int)ROM_CMTHACK_DISABLED : (int)ROM_CMTHACK_DEFAULT;
    out->cmthack_change = CG_USER_ROM_CMTHACK_SAME;
    if (out->cmthack_from == (int)ROM_CMTHACK_CUSTOM && out->cmthack_to != out->cmthack_from) {
        out->cmthack_change = out->cmthack_to == (int)ROM_CMTHACK_DEFAULT ? CG_USER_ROM_CUSTOM_TO_DEFAULT : CG_USER_ROM_CUSTOM_TO_DISABLED;
    }
}

extern "C" bool cg_window_user_rom_plan(st_CG_USER_ROM_PLAN *out)
{
    if (out == NULL) return false;
    memset(out, 0, sizeof(*out));
    device_state_lock();
    cw_user_rom_plan_locked(out);
    device_state_unlock();
    return true;
}

extern "C" bool cg_window_use_as_user_rom(const char *path)
{
    const st_ROM_CONFIG_ROW *row = cw_user_rom_row();
    if (row == NULL || path == NULL || path[0] == 0) return false;

    /* kopie stávajícího nastavení pod zámkem (řetězce do vlastních kopií), složení až po odemknutí */
    st_ROM_USER_DEFINED_SETTINGS s;
    memset(&s, 0, sizeof(s));
    st_CG_USER_ROM_PLAN plan;
    memset(&plan, 0, sizeof(plan));
    char *mz700_fp, *cgrom_fp, *mz800_fp, *ch_all_fp, *ch_mz700_fp, *ch_cgrom_fp, *ch_mz800_fp;
    device_state_lock();
    cw_user_rom_plan_locked(&plan);
    if (plan.from_cmthack) {
        /* monitor by byl z ROM hacku a po přepnutí by se znovu nainstalovala ROM hacku se starou CG-ROM */
        device_state_unlock();
        return false;
    }
    s.cmthack_allinone = g_rom.user_defined_cmthack_allinone;
    mz700_fp = g_strdup(g_rom.user_defined_mz700_fp);
    cgrom_fp = g_strdup(g_rom.user_defined_cgrom_fp);
    mz800_fp = g_strdup(g_rom.user_defined_mz800_fp);
    ch_all_fp = g_strdup(g_rom.user_defined_cmthack_allinone_fp);
    ch_mz700_fp = g_strdup(g_rom.user_defined_cmthack_mz700_fp);
    ch_cgrom_fp = g_strdup(g_rom.user_defined_cmthack_cgrom_fp);
    ch_mz800_fp = g_strdup(g_rom.user_defined_cmthack_mz800_fp);
    device_state_unlock();

    s.allinone = ROM_BOOL_YES;
    s.allinone_fp = path;
    s.mz700_fp = mz700_fp;
    s.cgrom_fp = cgrom_fp;
    s.mz800_fp = mz800_fp;
    s.cmthack_allinone_fp = ch_all_fp;
    s.cmthack_mz700_fp = ch_mz700_fp;
    s.cmthack_cgrom_fp = ch_cgrom_fp;
    s.cmthack_mz800_fp = ch_mz800_fp;
    s.cmthack_type = (en_ROM_CMTHACK)plan.cmthack_to;

    const bool ok = rom_request_set_user_defined(&s) != 0 && rom_request_select(row) != 0;
    g_free(mz700_fp);
    g_free(cgrom_fp);
    g_free(mz800_fp);
    g_free(ch_all_fp);
    g_free(ch_mz700_fp);
    g_free(ch_cgrom_fp);
    g_free(ch_mz800_fp);
    return ok;
}

/**
 * @brief Zaregistruje prvek typu UNSIGNED navázaný na pole voleb.
 * @param cmod Modul.
 * @param name Jméno prvku v INI.
 * @param var  Pole voleb (`int`, hodnoty nezáporné; typ UNSIGNED zapisuje `unsigned` stejné velikosti).
 * @param def  Výchozí hodnota.
 * @param min  Nejmenší hodnota.
 * @param max  Největší hodnota.
 */
static void cw_reg_unsigned(CFGMOD *cmod, const char *name, int *var, int def, int min, int max)
{
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)name, CFGENTYPE_UNSIGNED, def, min, max);
    if (elm) cfgelement_set_handlers(elm, (void *)var, (void *)var);
}

/**
 * @brief Zaregistruje prvek typu BOOL navázaný na pole voleb.
 * @param cmod Modul.
 * @param name Jméno prvku v INI.
 * @param var  Pole voleb (`int` 0 nebo 1).
 * @param def  Výchozí hodnota.
 */
static void cw_reg_bool(CFGMOD *cmod, const char *name, int *var, int def)
{
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)name, CFGENTYPE_BOOL, def);
    if (elm) cfgelement_set_handlers(elm, (void *)var, (void *)var);
}

extern "C" void imgui_cg_window_cfg_init(void)
{
    static bool registered = false;
    if (registered) return;
    registered = true;
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    /* háček MCP v GUI i bez okna (okno emulátoru háček zjistí sám) a i když registrace INI selže;
     * odregistrace se nedělá: cfgmain_exit_finish() po zastavení MCP zastaví požadavky na vlákno
     * UI dřív, než se ruší UI */
    mcp_dispatch_set_cg_hook(cw_mcp_hook);
#endif
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"CG_EDITOR_UI");
    if (!cmod) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    /* výchozí zdroj: CG-RAM na MZ-800 (z ní se kreslí text), jinde CG-ROM; zdroj, který stroj nemá, tělo opraví */
#if MZARCH == 800
    const int def_source = CG_SOURCE_CGRAM;
#else
    const int def_source = CG_SOURCE_CGROM;
#endif
    cw_reg_unsigned(cmod, "source", &o->source, def_source, 0, CG_SOURCE_COUNT - 1);
    cw_reg_unsigned(cmod, "sheet_width", &o->sheet_width, CG_VIEW_DEFAULT_WIDTH, (int)CG_SHEET_WIDTH_MIN, (int)CG_SHEET_WIDTH_MAX);
    cw_reg_unsigned(cmod, "sets_place", &o->sets_place, CG_SETS_STACKED, CG_SETS_STACKED, CG_SETS_SIDE);
    /* zoom: 0 Fit, 1 až 8 pevné zvětšení, 9 Fit width (výchozí) */
    cw_reg_unsigned(cmod, "zoom", &o->zoom, CG_VIEW_ZOOM_FIT_WIDTH, CG_VIEW_ZOOM_FIT, CG_VIEW_ZOOM_FIT_WIDTH);
    cw_reg_bool(cmod, "grid", &o->grid, 1);
    /* barvy stroje 0 až 7: bílá na černé */
    cw_reg_unsigned(cmod, "ink", &o->ink, 7, 0, 7);
    cw_reg_unsigned(cmod, "paper", &o->paper, 0, 0, 7);
    cw_reg_bool(cmod, "hl_differs", &o->hl_differs, 0);
    cw_reg_bool(cmod, "hl_changed", &o->hl_changed, 1);
    cw_reg_bool(cmod, "ascii_jp", &o->ascii_jp, 0);
    /* surový zdroj: region (druh a sub_id), posun v bajtech, pořadí bitů */
    cw_reg_unsigned(cmod, "raw_kind", &o->raw_kind, (int)REGION_KIND_LOGICAL, 0, (int)REGION_KIND_COUNT - 1);
    cw_reg_unsigned(cmod, "raw_sub_id", &o->raw_sub_id, 0, 0, 0xFFFF);
    cw_reg_unsigned(cmod, "raw_offset", &o->raw_offset, 0, 0, 0xFFFFFF);
    cw_reg_bool(cmod, "raw_bit7", &o->raw_bit7, 0);
    /* pohled (0 arch, 1 plátno, 2 mapa obrazovky) a volby plátna: zvětšení 0 Fit až 7, mřížka bodů, nástroj */
    cw_reg_unsigned(cmod, "view", &o->view, CG_VIEW_SHEET, CG_VIEW_SHEET, CG_VIEW_SCREEN);
    cw_reg_unsigned(cmod, "cnv_zoom", &o->cnv_zoom, 0, 0, CG_CNV_ZOOM_MAX);
    cw_reg_bool(cmod, "cnv_grid", &o->cnv_grid, 1);
    cw_reg_unsigned(cmod, "cnv_tool", &o->cnv_tool, CG_TOOL_PENCIL, 0, CG_TOOL_COUNT - 1);
    /* soubory sady znaků (Load, Save, textový export): poslední pořadí bitů souboru */
    cw_reg_bool(cmod, "file_bit7", &o->file_bit7, 0);
    /* pohled Screen: zvětšení mapy (0 Fit výchozí, 1 až 8 pevné, 9 Fit width), mřížka buněk, obrys výskytů znaků výběru */
    cw_reg_unsigned(cmod, "scr_zoom", &o->scr_zoom, CG_VIEW_ZOOM_FIT, CG_VIEW_ZOOM_FIT, CG_VIEW_ZOOM_FIT_WIDTH);
    cw_reg_bool(cmod, "scr_grid", &o->scr_grid, 1);
    cw_reg_bool(cmod, "scr_hl_sel", &o->scr_hl_sel, 1);
    /* zvýraznění Used on screen v archu */
    cw_reg_bool(cmod, "hl_used", &o->hl_used, 0);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

#ifdef MZTEST_HEADLESS
extern "C" const st_CG_SNAPSHOT *cg_window_test_fill(void)
{
    cw_fill_snapshot();
    return &s_cw.snap;
}

extern "C" void cg_window_test_mcp(st_MCP_CG_CALL *call)
{
    cw_mcp_run(call);
}

extern "C" const st_CG_SNAPSHOT *cg_window_test_mcp_snap(void)
{
    return &s_cw.mcp_snap;
}

extern "C" void cg_window_test_reset(void)
{
    g_free(s_cw.list);
    memset(&s_cw, 0, sizeof(s_cw));
    s_test_write_sent = 0;
    s_test_write_calls = 0;
    s_test_write_fail_from = 0;
    s_test_write_override = NULL;
    s_test_write_fail_reason = CG_WRITE_ERR_FAILED;
    s_test_hist_past = -1;
    s_write_err = CG_WRITE_OK;
    s_test_read_fail = 0;
}

extern "C" unsigned cg_window_test_lookups(void)
{
    return s_cw.lookups;
}

extern "C" unsigned cg_window_test_fills(void)
{
    return s_cw.fills;
}

extern "C" void cg_window_test_read_fail(unsigned n)
{
    s_test_read_fail = n;
}

extern "C" unsigned cg_window_test_write_calls(void)
{
    return s_test_write_sent;
}

extern "C" void cg_window_test_write_fail_from(unsigned n)
{
    s_test_write_fail_from = n;
}

extern "C" void cg_window_test_write_override(bool (*fn)(en_CG_SOURCE, const uint8_t *, unsigned, const st_CG_CHARSET *))
{
    s_test_write_override = fn;
}

extern "C" void cg_window_test_write_fail_reason(en_CG_WRITE_ERR err)
{
    s_test_write_fail_reason = err;
}

extern "C" void cg_window_test_hist_past(int past)
{
    s_test_hist_past = past;
}
#endif

#else /* bez debuggeru: prázdná těla */

extern "C" void cg_window_render(bool *p_open)
{
    (void)p_open;
}

extern "C" void cg_window_toggle(void)
{
}

extern "C" void imgui_cg_window_cfg_init(void)
{
}

extern "C" unsigned cg_window_raw_regions(const st_CG_RAW_REGION **out)
{
    if (out) *out = NULL;
    return 0;
}

extern "C" bool cg_window_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    (void)src;
    (void)data;
    (void)bytes;
    (void)chars;
    return false;
}

extern "C" bool cg_window_write_text(const st_CG_TEXT_CHANGE *c, unsigned n)
{
    (void)c;
    (void)n;
    return false;
}

extern "C" en_CG_WRITE_ERR cg_window_write_error(void)
{
    return CG_WRITE_ERR_FAILED;
}

extern "C" bool cg_window_rom_image(const uint8_t *cgrom, uint8_t *out, size_t out_size)
{
    (void)cgrom;
    (void)out;
    (void)out_size;
    return false;
}

extern "C" bool cg_window_user_rom_plan(st_CG_USER_ROM_PLAN *out)
{
    if (out) memset(out, 0, sizeof(*out));
    return false;
}

extern "C" bool cg_window_use_as_user_rom(const char *path)
{
    (void)path;
    return false;
}

extern "C" bool cg_window_has_user_rom(void)
{
    return false;
}

extern "C" unsigned cg_window_rom_variants(const st_CG_ROM_VARIANT **out)
{
    if (out) *out = NULL;
    return 0;
}

#endif
