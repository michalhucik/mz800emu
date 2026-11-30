/**
 * @file   pcg_window.cpp
 * @brief  Lepidlo okna PCG Editor pro MZ-1500: snímek stavu stroje, registrace a volby v INI (viz pcg_window.h).
 *
 * Jednou za snímek UI naplní @ref st_PCG_SNAPSHOT:
 *  - roviny PCG ze tří regionů `REGION_KIND_PCG_1500` (sub_id 0 až 2, 2000h bajtů),
 *  - kódy a povolení PCG z regionů `REGION_KIND_VRAM_700_CHAR` a `REGION_KIND_VRAM_700_ATTR`
 *    (offset 400h, 400h bajtů),
 *  - paletu 0F1h a DMD z kopie stavu GDG (gdg_mirror_snapshot()),
 *  - tabulku barev displeje podle zvoleného schématu (display_get_default_color_schema()).
 * ID regionů se hledají jen při změně generace rozložení (dbgapi_regions_layout_gen())
 * nebo po neúspěšném čtení; čtení samo nový výčet nedělá. Čtení za běhu emulace je bez
 * zámku a bez vedlejších účinků, ale není atomické (roviny mohou být z různých okamžiků
 * snímku emulace); v pauze je kopie přesná. Při zmrazení se snímek neobnovuje.
 *
 * Mimo MZ-1500 a v sestavě bez debuggeru jsou veřejné funkce prázdné (volají je
 * společné soubory UI).
 *
 * @par Vlákna
 * Jen UI vlákno.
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

#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "mzarch/mzarch_config.h"

#if (MZARCH == 1500) && defined(MZ800EMU_CFG_DEBUGGER_ENABLED)

#include <string.h>

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/display.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_gdg_mirror.h"
}

/** @brief Délka čtené části VRAM (kódy PCG, bajty PCGHI). */
#define PW_VRAM_PART_LEN 0x400u
/** @brief Offset části PCG v regionech VRAM 700 char a attr (0D400h a 0DC00h). */
#define PW_VRAM_PART_OFFSET 0x400u

/**
 * @brief Stav lepidla.
 *
 * Invarianty: `ids_valid == true` znamená, že `id_plane`, `id_vchar` a `id_vattr` jsou ID
 * regionů z výčtu s generací `gen`; `looked_up == false` znamená, že výčet ještě neproběhl.
 * Nový výčet (dbgapi_regions_refresh()) proběhne nejvýš jednou za změnu generace a nejvýš
 * jednou navíc po neúspěšném čtení (`retried`), ne každý snímek.
 */
typedef struct st_PCG_WINDOW {
    st_PCG_SNAPSHOT snap; /**< snímek předávaný tělu */
    uint32_t gen;         /**< generace rozložení, pro kterou platí ID */
    bool looked_up;       /**< výčet regionů už proběhl */
    bool retried;         /**< pro generaci `gen` už proběhl opakovaný výčet po neúspěšném čtení */
    bool ids_valid;       /**< ID regionů jsou nalezená */
    int id_plane[3];      /**< ID regionů rovin PCG 1 až 3 */
    int id_vchar;         /**< ID regionu VRAM 700 char */
    int id_vattr;         /**< ID regionu VRAM 700 attr */
} st_PCG_WINDOW;

/** @brief Stav lepidla. */
static st_PCG_WINDOW s_pw;

/**
 * @brief Najde ID regionů rovin a VRAM v novém výčtu.
 * @post `ids_valid` říká, zda se našly všechny; `gen` je generace výčtu.
 */
static void pw_lookup_ids(void)
{
    dbgapi_regions_refresh();
    st_REGION_DESC d;
    bool ok = true;
    for (int i = 0; i < 3; i++) {
        if (dbgapi_regions_find_kind(REGION_KIND_PCG_1500, i, &d)) {
            s_pw.id_plane[i] = d.id;
        } else {
            ok = false;
        }
    }
    if (dbgapi_regions_find_kind(REGION_KIND_VRAM_700_CHAR, 0, &d)) s_pw.id_vchar = d.id;
    else ok = false;
    if (dbgapi_regions_find_kind(REGION_KIND_VRAM_700_ATTR, 0, &d)) s_pw.id_vattr = d.id;
    else ok = false;
    s_pw.ids_valid = ok;
    s_pw.looked_up = true;
    s_pw.gen = dbgapi_regions_layout_gen();
}

/**
 * @brief Přečte roviny a VRAM z regionů.
 * @return true = všechna čtení vrátila celou délku.
 */
static bool pw_read_regions(void)
{
    for (int i = 0; i < 3; i++) {
        if (dbgapi_regions_read(s_pw.id_plane[i], 0, s_pw.snap.plane[i], MZ1500_PCG_PLANE_SIZE) != (int)MZ1500_PCG_PLANE_SIZE) return false;
    }
    if (dbgapi_regions_read(s_pw.id_vchar, PW_VRAM_PART_OFFSET, s_pw.snap.vram_code, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    if (dbgapi_regions_read(s_pw.id_vattr, PW_VRAM_PART_OFFSET, s_pw.snap.vram_hi, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    return true;
}

/**
 * @brief Naplní snímek stavu stroje; při zmrazení nic nedělá.
 * @post `snap.valid` říká, zda se čtení podařilo.
 */
static void pw_fill_snapshot(void)
{
    if (pcg_view_ui_frozen()) return;

    /* výčet jen poprvé a při změně generace (chybějící regiony nevedou k výčtu každý snímek) */
    if (!s_pw.looked_up || dbgapi_regions_layout_gen() != s_pw.gen) {
        pw_lookup_ids();
        s_pw.retried = false;
    }
    bool ok = s_pw.ids_valid && pw_read_regions();
    if (!ok && s_pw.ids_valid && !s_pw.retried) {
        /* čtení selhalo s nalezenými ID: sestava se mohla změnit, aniž by výčet udělal někdo
         * jiný; jeden nový výčet a pokus, pro tuto generaci už jen jednou */
        s_pw.retried = true;
        const uint32_t gen_before = s_pw.gen;
        pw_lookup_ids();
        if (s_pw.gen != gen_before) s_pw.retried = false;
        ok = s_pw.ids_valid && pw_read_regions();
    }

    st_GDG_MIRROR_MZ1500 m;
    gdg_mirror_snapshot(&m);
    for (int i = 0; i < 8; i++) s_pw.snap.palette[i] = (uint8_t)(m.mode1500_color[i] & 0x07);
    s_pw.snap.dmd = m.regDMD;

    const uint32_t *table = display_get_default_color_schema();
    if (table) {
        memcpy(s_pw.snap.color_rgb, table, sizeof(s_pw.snap.color_rgb));
    } else {
        ok = false;
    }
    s_pw.snap.valid = ok;
}

extern "C" void pcg_window_render(bool *p_open)
{
    pw_fill_snapshot();
    pcg_view_ui_render(&s_pw.snap, p_open);
    if (!*p_open) pcg_view_ui_release();
}

extern "C" void pcg_window_focus_char(unsigned code)
{
    pcg_view_ui_focus_char(code);
    if (g_gui) g_gui->showPcgEditorWindow = true;
}

/**
 * @brief Háček načtení prvku `layout_sections`: text úseků -> rozvržení okna.
 *
 * Text drží prvek (vlastník je knihovna cfg, cfgelement_get_text_value()); tělo si ho jen
 * přečte a rozvržení určí hned. Chybný, neplatný nebo prázdný text (prvek v INI chybí,
 * výchozí hodnota "") dá jeden úsek z `layout_group` (INI ze starší verze okna). Prvky `layout_width`
 * a `layout_group` jsou registrované dřív, takže jsou v tu chvíli už načtené.
 *
 * @param e    st_CFGELEMENT* prvku `layout_sections`.
 * @param data Nepoužito.
 * @pre Vlákno UI (modul má vlastníka CFGOWNER_UI).
 */
static void pw_cfg_propagate_sections(void *e, void *data)
{
    (void)data;
    (void)pcg_view_ui_layout_load_text(cfgelement_get_text_value((CFGELM *)e));
}

/**
 * @brief Háček uložení prvku `layout_sections`: rozvržení okna -> text úseků.
 *
 * cfgelement_set_text_value() text zkopíruje do paměti prvku (cfgcommon_set_text()), buffer
 * na zásobníku tedy stačí.
 *
 * @param e    st_CFGELEMENT* prvku `layout_sections`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 * @post Textová hodnota prvku odpovídá úsekům, které arch ukazuje.
 */
static void pw_cfg_save_sections(void *e, void *data)
{
    (void)data;
    char buf[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(buf, sizeof(buf));
    cfgelement_set_text_value((CFGELM *)e, buf);
}

/**
 * @brief Háček uložení prvku `layout_width`: šířka rozvržení k uložení (pcg_view_ui_layout_for_save()).
 *
 * Šířka se ukládá z téhož rozvržení jako úseky: při neplatné kombinaci na liště (blok širší
 * než arch) se uloží šířka posledního platného rozvržení, ne šířka z lišty.
 *
 * @param e    st_CFGELEMENT* prvku `layout_width`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 */
static void pw_cfg_save_width(void *e, void *data)
{
    (void)data;
    st_PCG_VIEW_LAYOUT l;
    pcg_view_ui_layout_for_save(&l);
    cfgelement_set_unsigned_value((CFGELM *)e, l.width);
}

/**
 * @brief Háček uložení prvku `layout_group`: předvolba prvního úseku rozvržení k uložení (u vlastního pravidla 0).
 * @param e    st_CFGELEMENT* prvku `layout_group`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 */
static void pw_cfg_save_group(void *e, void *data)
{
    (void)data;
    st_PCG_VIEW_LAYOUT l;
    pcg_view_ui_layout_for_save(&l);
    const en_PCG_VIEW_GROUP g = l.sec[0].group;
    cfgelement_set_unsigned_value((CFGELM *)e,
                                  (g == PCG_VIEW_GROUP_2X2_ROWS || g == PCG_VIEW_GROUP_2X2_COLS) ? (unsigned)g : (unsigned)PCG_VIEW_GROUP_NONE);
}

/**
 * @brief Zaregistruje prvky voleb okna do modulu [PCG_EDITOR_UI].
 *
 * Prvky ukazují přímo do struktury voleb těla (pcg_view_ui_opts()); hodnoty mimo rozsah
 * tělo při kreslení opraví. Typ BOOL pracuje s `int`; typ UNSIGNED zapisuje `unsigned`
 * do pole typu `int` (stejná velikost, hodnoty jsou nezáporné).
 *
 * Úseky rozvržení jsou v prvku `layout_sections` (typ TEXT, háčky
 * pw_cfg_propagate_sections() a pw_cfg_save_sections()), např. `000:1x1;100:2x2c;200:c2,2,16,1`.
 * Prvek `layout_group` zůstává kvůli INI ze starší verze okna bez úseků: ukládá se předvolba prvního úseku
 * (u vlastního pravidla 0) a použije se, jen když `layout_sections` chybí nebo je neplatný.
 * `layout_width`, `layout_group` a `layout_sections` se ukládají háčky ze stejného rozvržení
 * (pcg_view_ui_layout_for_save()), aby šířka a úseky v INI vždy patřily k sobě.
 *
 * @param cmod Modul konfigurace s vlastníkem CFGOWNER_UI.
 */
static void pw_register_persistence(CFGMOD *cmod)
{
    st_PCG_VIEW_OPTS *o = pcg_view_ui_opts();
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"layout_width", CFGENTYPE_UNSIGNED, PCG_VIEW_DEFAULT_WIDTH, PCG_VIEW_WIDTH_MIN,
                                                 PCG_VIEW_WIDTH_MAX);
    /* šířka, předvolba a úseky se načítají do voleb těla, ukládají se z jednoho rozvržení (háčky uložení) */
    cfgelement_set_handlers(elm, (void *)&o->layout_width, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_width, NULL);
    elm = cfgmodule_register_new_element(cmod, (char *)"layout_group", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_GROUP_NONE, (int)PCG_VIEW_GROUP_NONE,
                                         (int)PCG_VIEW_GROUP_2X2_COLS);
    cfgelement_set_handlers(elm, (void *)&o->layout_group, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_group, NULL);
    elm = cfgmodule_register_new_element(cmod, (char *)"layout_sections", CFGENTYPE_TEXT, (char *)"");
    cfgelement_set_propagate_cb(elm, pw_cfg_propagate_sections, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_sections, NULL);
    /* zoom: 0 Fit, 1 až 8 pevné zvětšení, 9 Fit width (výchozí pro nové INI); dosavadní hodnoty zachovávají význam */
    elm = cfgmodule_register_new_element(cmod, (char *)"zoom", CFGENTYPE_UNSIGNED, PCG_VIEW_ZOOM_FIT_WIDTH, PCG_VIEW_ZOOM_FIT,
                                         PCG_VIEW_ZOOM_FIT_WIDTH);
    cfgelement_set_handlers(elm, (void *)&o->zoom, (void *)&o->zoom);
    elm = cfgmodule_register_new_element(cmod, (char *)"view", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_COLOR, (int)PCG_VIEW_COLOR, (int)PCG_VIEW_GREEN);
    cfgelement_set_handlers(elm, (void *)&o->view, (void *)&o->view);
    elm = cfgmodule_register_new_element(cmod, (char *)"palette_mode", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_PAL_MACHINE, (int)PCG_VIEW_PAL_MACHINE,
                                         (int)PCG_VIEW_PAL_IDENTITY);
    cfgelement_set_handlers(elm, (void *)&o->palette_mode, (void *)&o->palette_mode);
    elm = cfgmodule_register_new_element(cmod, (char *)"hl_used", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&o->hl_used, (void *)&o->hl_used);
    elm = cfgmodule_register_new_element(cmod, (char *)"hl_changed", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&o->hl_changed, (void *)&o->hl_changed);
}

extern "C" void imgui_pcg_window_cfg_init(void)
{
    static bool registered = false;
    if (registered) return;
    registered = true;
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"PCG_EDITOR_UI");
    if (!cmod) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    pw_register_persistence(cmod);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

#else /* mimo MZ-1500 nebo bez debuggeru: prázdná těla */

extern "C" void pcg_window_render(bool *p_open)
{
    (void)p_open;
}

extern "C" void pcg_window_focus_char(unsigned code)
{
    (void)code;
}

extern "C" void imgui_pcg_window_cfg_init(void)
{
}

#endif
