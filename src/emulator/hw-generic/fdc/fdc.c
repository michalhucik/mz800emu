/**
 * @file fdc.c
 * @brief FDC subsystém - jediná implementace pro Sharp MZ-800/MZ-700/MZ-1500.
 *
 * Pokrývá vrstvy:
 *  - Sharp BUS (porty 0xD8-0xDF, IORQ handler)
 *  - Translation (inverze D0..D7 mezi BUS a chipem)
 *  - Drives (mechaniky 0..3, DSK image lifecycle)
 *  - cfgfile a CLI integrace ([FDC] sekce)
 *
 * Vrstvu Chip (vlastní WD279x logika) implementuje wd279x.c.
 *
 * Historicky existoval runtime dispatcher mezi dvěma implementacemi
 * (_old_ a _new_). OLD byla po stabilizaci NEW odstraněna a tenká
 * dispatcher vrstva byla nakonec rozpuštěna - implementace z fdc_new.c
 * se sloučila přímo sem.
 *
 * ## Konfigurační volby
 *
 *  - `[FDC] hd_patch=on|off` - HD Patch obvod (port 0xDF EINT logika).
 *    Default `off`. CLI override: `--fdc-hd-patch=on|off`.
 *  - `[FDC] bus_xlate=invert|passthrough` - polarita BUS translation
 *    vrstvy. Default `invert` (= Sharp default). `passthrough` je
 *    experimentální mód pro budoucí "true bus" ROM, kdy chip vidí
 *    stejné bity jako CPU. CLI override: `--fdc-bus-xlate=...`.
 *
 * ## Inverze konvence (per-port pravidlo)
 *
 * Sharp HW invertuje datovou sběrnici (D0..D7) **pouze** mezi CPU a
 * MB8876A (alias WD279x) chipem. Inverze je fyzicky umístěna mezi
 * chipem a sběrnicí, takže externí Sharp logic porty (MOTOR, SIDE,
 * DENSITY, EINT) za invertorem **nejsou** - prochází bez inverze.
 *
 * Pravidlo pro BUS xlate vrstvu (při `bus_xlate == INVERT`):
 *
 *  - Offsety 0..3 (porty 0xD8h - 0xDBh = CMDSTS/TRACK/SECTOR/DATA):
 *    inverze VŽDY v obou směrech (READ i WRITE).
 *  - Offsety 4..7 (porty 0xDCh - 0xDFh = MOTOR/SIDE/DENSITY/EINT):
 *    BYPASS - žádná inverze.
 *
 * Důsledek pro chip dispatch: pracuje s "true-bus" datasheet hodnotami
 * (RESTORE = 0x00, READ SECTOR = 0x80, atd.). Toto byla odlišnost vs.
 * _old_ impl, která měla inverzi per-register uvnitř chipu (CMDSTS port
 * byl "half-inverted" - Command write bez inverze, Status read s inverzí).
 * Současná varianta je ekvivalentní, jen symetrická vůči datasheetu.
 *
 * Reference: mz800-knowledge/public/reference/agent/hw/16-floppy.md
 * (Sharp invertuje data + side).
 *
 * License: GPLv3.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <strings.h>
#include <unistd.h>             /* W_OK pro g_access() (Linux: glib/gstdio.h nezahrnuje tranzitivně) */

#include <glib.h>
#include <glib/gstdio.h>

#include "fdc_cli.h"

#include "fdc.h"
#include "fdc_request.h"
#include "../mediafile/mediafile_writer.h"
#include "wd279x.h"
#include "baseui/baseui.h"
#include "baseui/baseui_filechooser.h"
#include "cfgmain.h"
#include "emulator/emulator_measuring.h"
#include "emulator/mzarch/interrupt.h"
#include "libs/generic_driver/memory_driver.h"
#include "generic_driver/file_driver.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/dsk/dsk.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "recent_media/recent_media.h"
#include "media_unsaved.h"
#include "i18n.h"
#if MZARCH == 800
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "mzarch/mz800/gdg/mz800_gdgclk.h"
#endif

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/hwlog.h"
#include "debugger/bp_event.h"
#endif

/**
 * @brief Stav všech instancí FDC subsystému.
 *
 * Pole `FDC_INSTANCE_COUNT` řadičů (FDC0 = primární, FDC1 = sekundární).
 * Default `bus_xlate` je `INVERT` (Sharp), `hd_patch` je 1 (on) -
 * typický stav reálné Sharp MZ-800 sestavy s instalovaným HD Patch
 * obvodem (= port 0xDF EINT logika připojená). User který používá
 * raw / unpatched FDC vypne v menu Devices -> FDC -> "HD Patch enabled".
 * Pole FDC0 se přepíše cfgfile + CLI v `fdc_init`. Zbývající fields
 * (wd279x, drive[]) se nulují v `fdc_init` přes memset.
 *
 * @note Etapa 1: aktivní je pouze FDC0; FDC1 je inertní placeholder
 *       (disconnected) - zatím bez napojení na IORQ/menu/konfiguraci.
 */
st_FDC g_fdc[FDC_INSTANCE_COUNT] = {
    [FDC0] = {
        .index = FDC0,
        .connected = FDC_DISCONNECTED,
        .hd_patch = 1,
        .bus_xlate = FDC_BUS_XLATE_INVERT
    },
    [FDC1] = {
        .index = FDC1,
        .connected = FDC_DISCONNECTED,
        .hd_patch = 1,
        .bus_xlate = FDC_BUS_XLATE_INVERT
    }
};

/**
 * @brief Nenulová hodnota = fdc_mount_dskfile() nezapisuje do historie naposledy vložených médií.
 *
 * Nastavuje jen fdc_init_instance() po dobu obnovy vložení z INI (hlavní
 * vlákno při startu, emu vlákno ještě neběží), proto bez zámku.
 */
static int s_fdc_recent_hold = 0;

/* Forward declarations: pomocné funkce implementované v Drives / Mount
 * sekci níže. */
static void fdc_drive_close(st_FDC *fdc, unsigned drive_id);
static void fdc_drive_close_ex(st_FDC *fdc, unsigned drive_id, int save);
static int fdc_drive_flush_to_file(st_FDDrive *drv);
static int fdc_find_other_holder(const st_FDC *fdc, unsigned drive_id, const st_FDC_FILEID *id, int writers_only);

/**
 * @brief Vrátí název cfgfile sekce pro danou instanci FDC.
 *
 * FDC0 používá historickou sekci "FDC" (beze změny kvůli zpětné
 * kompatibilitě INI). FDC1 používá novou sekci "FDC1".
 *
 * @param fdc instance FDC řadiče (NULL = vrátí "FDC").
 * @return statický C-string s názvem sekce, nikdy NULL.
 */
const char *fdc_cfg_section_name(const st_FDC *fdc)
{
    if (fdc && fdc->index == FDC1)
        return "FDC1";
    return "FDC";
}

/* ------------------------------------------------------------------ */
/* cfgfile registrace a CLI override                                  */
/* ------------------------------------------------------------------ */

/**
 * @brief Parsuje řetězec bus_xlate ("invert"/"passthrough") na enum.
 *
 * Case-insensitive. Při neznámé hodnotě vrátí INVERT.
 *
 * @param s vstupní řetězec (NULL = vrátí INVERT bez varování)
 * @return en_FDC_BUS_XLATE hodnota
 */
static en_FDC_BUS_XLATE fdc_parse_bus_xlate_string(const char *s)
{
    if (!s)
        return FDC_BUS_XLATE_INVERT;
    if (strcasecmp(s, "passthrough") == 0)
        return FDC_BUS_XLATE_PASSTHROUGH;
    if (strcasecmp(s, "invert") == 0)
        return FDC_BUS_XLATE_INVERT;
    fprintf(stderr, "WARN: unknown FDC bus_xlate '%s', falling back to 'invert'\n", s);
    return FDC_BUS_XLATE_INVERT;
}

/**
 * @brief Vrací string reprezentaci bus_xlate pro INI uložení.
 */
static const char *fdc_bus_xlate_to_string(en_FDC_BUS_XLATE x)
{
    return (x == FDC_BUS_XLATE_PASSTHROUGH) ? "passthrough" : "invert";
}

const char *fdc_dskpath_keyname(st_FDC *fdc, unsigned drive_id)
{
    /* Per-instance klíče. FDC0 zachovává historické "wd279x_fddX_dskpath"
     * kvůli zpětné kompatibilitě INI; FDC1 má vlastní namespace "fdc1_...". */
    static const char *names_fdc0[4] = {
        "wd279x_fdd0_dskpath",
        "wd279x_fdd1_dskpath",
        "wd279x_fdd2_dskpath",
        "wd279x_fdd3_dskpath"
    };
    static const char *names_fdc1[4] = {
        "fdc1_fdd0_dskpath",
        "fdc1_fdd1_dskpath",
        "fdc1_fdd2_dskpath",
        "fdc1_fdd3_dskpath"
    };
    if (!fdc || drive_id >= 4)
        return NULL;
    return (fdc->index == FDC1) ? names_fdc1[drive_id] : names_fdc0[drive_id];
}

const char *fdc_readonly_keyname(st_FDC *fdc, unsigned drive_id)
{
    static const char *names_fdc0[4] = {
        "wd279x_fdd0_readonly",
        "wd279x_fdd1_readonly",
        "wd279x_fdd2_readonly",
        "wd279x_fdd3_readonly"
    };
    static const char *names_fdc1[4] = {
        "fdc1_fdd0_readonly",
        "fdc1_fdd1_readonly",
        "fdc1_fdd2_readonly",
        "fdc1_fdd3_readonly"
    };
    if (!fdc || drive_id >= 4)
        return NULL;
    return (fdc->index == FDC1) ? names_fdc1[drive_id] : names_fdc0[drive_id];
}

int fdc_cfg_get_readonly(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= 4)
        return 0;
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(fdc));
    if (!cmod) return 0;
    const char *keyname = fdc_readonly_keyname(fdc, drive_id);
    if (!keyname) return 0;
    CFGELM *elm = cfgmodule_get_element_by_name(cmod, (char *)keyname);
    if (!elm) return 0;
    return cfgelement_get_bool_value(elm) ? 1 : 0;
}

void fdc_cfg_set_readonly(st_FDC *fdc, unsigned drive_id, int value)
{
    if (!fdc || drive_id >= 4) return;
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(fdc));
    if (!cmod) return;
    const char *keyname = fdc_readonly_keyname(fdc, drive_id);
    if (!keyname) return;
    CFGELM *elm = cfgmodule_get_element_by_name(cmod, (char *)keyname);
    if (!elm) return;
    cfgelement_set_bool_value(elm, value ? 1 : 0);
}

const char *fdc_storage_mode_keyname(st_FDC *fdc, unsigned drive_id)
{
    static const char *names_fdc0[4] = {
        "wd279x_fdd0_storage_mode",
        "wd279x_fdd1_storage_mode",
        "wd279x_fdd2_storage_mode",
        "wd279x_fdd3_storage_mode"
    };
    static const char *names_fdc1[4] = {
        "fdc1_fdd0_storage_mode",
        "fdc1_fdd1_storage_mode",
        "fdc1_fdd2_storage_mode",
        "fdc1_fdd3_storage_mode"
    };
    if (!fdc || drive_id >= 4)
        return NULL;
    return (fdc->index == FDC1) ? names_fdc1[drive_id] : names_fdc0[drive_id];
}

const char *fdc_cfg_get_storage_mode(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= 4) return "cached";
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(fdc));
    if (!cmod) return "cached";
    const char *keyname = fdc_storage_mode_keyname(fdc, drive_id);
    if (!keyname) return "cached";
    char *v = cfgmodule_get_element_text_value_by_name(cmod, (char *)keyname);
    if (!v || !*v) return "cached";
    /* Sanitize - vrátit jen známé hodnoty (volající očekává validní string). */
    if (strcmp(v, "direct") == 0) return "direct";
    if (strcmp(v, "discard") == 0) return "discard";
    return "cached";
}

void fdc_cfg_set_storage_mode(st_FDC *fdc, unsigned drive_id, const char *value)
{
    if (!fdc || drive_id >= 4) return;
    if (!value) value = "cached";
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(fdc));
    if (!cmod) return;
    const char *keyname = fdc_storage_mode_keyname(fdc, drive_id);
    if (!keyname) return;
    CFGELM *elm = cfgmodule_get_element_by_name(cmod, (char *)keyname);
    if (!elm) return;
    cfgelement_set_text_value(elm, value);
}

/**
 * @brief Zapíše DSK cestu dané mechaniky do cfgfile elementu.
 *
 * Aktualizuje TEXT element `wd279x_fddX_dskpath` v sekci `[FDC]`, aby
 * se mount perzistoval do INI při exitu. Pokud sekce nebo klíč nejsou
 * registrované, funkce je no-op.
 *
 * @param fdc      instance FDC řadiče (NULL = no-op).
 * @param drive_id index mechaniky (0..3).
 * @param value    C-string s cestou (prázdný řetězec = umounted).
 */
void fdc_cfg_set_dskpath(st_FDC *fdc, unsigned drive_id, const char *value)
{
    if (!fdc || drive_id >= 4)
        return;

    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(fdc));
    if (!cmod)
        return;

    const char *keyname = fdc_dskpath_keyname(fdc, drive_id);
    if (!keyname)
        return;

    CFGELM *elm = cfgmodule_get_element_by_name(cmod, (char *)keyname);
    if (!elm)
        return;

    cfgelement_set_text_value(elm, (value ? value : ""));
}

/**
 * @brief Zaregistruje cfgfile sekci dané instance FDC a její klíče.
 *
 * Vytvoří modul sekce `fdc_cfg_section_name(fdc)` v g_cfgmain (FDC0 =
 * `[FDC]`, FDC1 = `[FDC1]`) a registruje klíče:
 *  - `hd_patch` (BOOL) - 0/1, handler bind na `fdc->hd_patch`
 *  - `bus_xlate` (TEXT) - "invert" / "passthrough"
 *  - `<prefix>_fdd0_dskpath` .. `_fdd3_dskpath` (TEXT) - cesty k DSK
 *    obrazům per drive (prefix dle fdc_dskpath_keyname).
 *  - `<prefix>_fdd0_readonly` .. `_fdd3_readonly` (BOOL) - persistent
 *    user R/O toggle.
 *  - `<prefix>_fdd0_storage_mode` .. `_fdd3_storage_mode` (TEXT) -
 *    "cached" | "direct" | "discard".
 *
 * @param fdc instance FDC řadiče (určuje sekci i prefix klíčů).
 * @return ukazatel na modul (nikdy NULL - chyba alokace = abort).
 */
static int tolerate_invalid_dsk;

static CFGMOD *fdc_register_cfgmodule(st_FDC *fdc, unsigned connected_default)
{
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)fdc_cfg_section_name(fdc));

    CFGELM *elm;

    /* connected - BOOL, default připojen pro FDC0, odpojen pro FDC1.
     * Persistuje stav připojení řadiče přes restart (dřív se nastavoval
     * natvrdo a uživatelská volba se zapomněla). Handler bind na
     * fdc->connected -> menu toggle se uloží do INI při exitu. */
    elm = cfgmodule_register_new_element(cmod, "connected", CFGENTYPE_BOOL,
                                         connected_default ? 1 : 0);
    cfgelement_set_handlers(elm, (void *)&fdc->connected, (void *)&fdc->connected);

    /* hd_patch - BOOL, default 1 (= HD Patch obvod osazen, typický stav
     * Sharp MZ-800 sestavy). User vypne pro raw / unpatched FDC. */
    elm = cfgmodule_register_new_element(cmod, "hd_patch", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&fdc->hd_patch, (void *)&fdc->hd_patch);

    if (fdc->index == FDC0) {
        elm = cfgmodule_register_new_element(cmod, "tolerate_invalid_dsk_descriptors", CFGENTYPE_BOOL, 0);
        cfgelement_set_handlers(elm, &tolerate_invalid_dsk, &tolerate_invalid_dsk);
    }

    /* bus_xlate - TEXT, default "invert". */
    elm = cfgmodule_register_new_element(cmod, "bus_xlate", CFGENTYPE_TEXT, "invert");
    (void)elm;
#if MZARCH == 800
    if (fdc->index == FDC0)
        cfgmodule_register_new_element(cmod, "controller", CFGENTYPE_KEYWORD, 0,
                                       0, "WD279x", 1, "SFD800", -1);
#endif

    /* <prefix>_fddX_dskpath - TEXT, default "". Bez handlerů / propagate_cb -
     * implementace si je čte manuálně po cfgmodule_parse(). */
    for (unsigned i = 0; i < 4; i++)
    {
        elm = cfgmodule_register_new_element(cmod, (char *)fdc_dskpath_keyname(fdc, i), CFGENTYPE_TEXT, "");
        (void)elm;
    }

    /* <prefix>_fddX_readonly - BOOL, default 0. Persistent user preference.
     * Když ON, chip odmítá WRITE bez ohledu na FS atributy souboru. */
    for (unsigned i = 0; i < 4; i++)
    {
        elm = cfgmodule_register_new_element(cmod, (char *)fdc_readonly_keyname(fdc, i), CFGENTYPE_BOOL, 0);
        (void)elm;
    }

    /* <prefix>_fddX_storage_mode - TEXT, default "cached". Hodnoty:
     *  - "cached"  = DSK obraz v RAM, sync při reset/umount/exit/manual
     *  - "direct"  = file_driver, immediate writes do souboru
     *  - "discard" = DSK obraz v RAM, NIKDY se nesynchronizuje
     */
    for (unsigned i = 0; i < 4; i++)
    {
        elm = cfgmodule_register_new_element(cmod, (char *)fdc_storage_mode_keyname(fdc, i), CFGENTYPE_TEXT, "cached");
        (void)elm;
    }

    return cmod;
}

/**
 * @brief Aplikuje cfgfile + CLI override na `fdc->bus_xlate` a `fdc->hd_patch`.
 *
 * Volá se po `cfgmodule_parse()`. Vytahuje TEXT hodnoty z cfgfile
 * (bus_xlate) a přeloží je na enum. CLI flagy mají prioritu - pokud
 * jsou zadány, přepíší hodnotu z cfgfile i samotný cfgfile záznam,
 * aby se volba persistovala při exitu.
 *
 * CLI flagy `--fdc-bus-xlate` / `--fdc-hd-patch` se aplikují pouze na
 * FDC0; FDC1 zatím vlastní CLI flagy nemá (konfiguruje se jen přes INI
 * sekci `[FDC1]`).
 *
 * @param cmod registrovaný cfg modul dané instance.
 * @param fdc  instance FDC řadiče.
 */
static void fdc_apply_cfg_and_cli(CFGMOD *cmod, st_FDC *fdc)
{
    /* === bus_xlate === */
    char *xlate_str = cfgmodule_get_element_text_value_by_name(cmod, "bus_xlate");
    fdc->bus_xlate = fdc_parse_bus_xlate_string(xlate_str);

    /* CLI override jen pro FDC0 (FDC1 nemá registrované --fdc1-* flagy). */
    if (fdc->index != FDC0)
        return;

    const char *cli_xlate = sdlapp_option_value("--fdc-bus-xlate");
    if (cli_xlate)
    {
        fdc->bus_xlate = fdc_parse_bus_xlate_string(cli_xlate);
        CFGELM *e = cfgmodule_get_element_by_name(cmod, "bus_xlate");
        if (e)
            cfgelement_set_text_value(e, fdc_bus_xlate_to_string(fdc->bus_xlate));
    }

    /* === hd_patch === BOOL je propagován přes set_handlers automaticky.
     * CLI ho přebije pokud zadán. */
    const char *cli_hd = sdlapp_option_value("--fdc-hd-patch");
    if (cli_hd)
    {
        /* sdlapp_options validátor BOOL_ON_OFF zaručil přesně "on" | "off". */
        int v = (strcmp(cli_hd, "on") == 0) ? 1 : 0;
        fdc->hd_patch = v;
        CFGELM *e = cfgmodule_get_element_by_name(cmod, "hd_patch");
        if (e)
            cfgelement_set_bool_value(e, v);
    }
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

/**
 * @brief Inicializuje jednu instanci FDC řadiče.
 *
 * Registruje cfg sekci instance, naparsuje konfiguraci, inicializuje
 * chip + mechaniky, napojí HD Patch ref a auto-mountne DSK obrazy z INI.
 *
 * @param fdc               instance FDC řadiče.
 * @param default_connected výchozí stav connected (FDC_CONNECTED /
 *                          FDC_DISCONNECTED) - použije se jako default
 *                          cfg klíče `connected`, pokud INI hodnotu nemá.
 *                          Uživatelská volba z menu persistuje přes restart.
 */
static void fdc_init_instance(st_FDC *fdc, unsigned default_connected)
{
    /* Krok 1: registrace cfg sekce instance ([FDC] / [FDC1]). Default
     * connect stavu (FDC0 on / FDC1 off) je defaultní hodnota cfg klíče. */
    CFGMOD *cmod = fdc_register_cfgmodule(fdc, default_connected);

    /* Krok 2: parse cfgfile + propagate hodnot do bind variables
     * (connected, hd_patch jdou přes set_handlers). */
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);

    /* Krok 3: dotáhnout TEXT klíče (bus_xlate) ručně + CLI override. */
    fdc_apply_cfg_and_cli(cmod, fdc);

    /* Krok 4: vynuluj wd279x a drive[] (cfg fields hd_patch/bus_xlate
     * už jsou nastavené, ostatní stav začíná z čistého). */
    memset(&fdc->wd279x, 0, sizeof(fdc->wd279x));
    memset(&fdc->drive[0], 0, sizeof(fdc->drive));

    wd279x_init(&fdc->wd279x);
#if MZARCH == 800
    if (fdc->index == FDC0) {
        const char *controller = sdlapp_option_value("--fdc-controller");
        fdc->wd279x.wd1773 = controller ? !strcmp(controller, "sfd800") :
            cfgmodule_get_element_keyword_value_by_name(cmod, "controller") == 1;
        if (fdc->wd279x.wd1773) wd279x_reset(&fdc->wd279x);
    }
#endif

    /* Drives: vše umounted. memset výše už struct vynuloval; tyto
     * explicit zápisy slouží jako čitelná dokumentace invariantů. */
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        fdc->drive[i].mounted = 0;
        fdc->drive[i].handler_valid = 0;
        fdc->drive[i].geometry_valid = 0;
        fdc->drive[i].readonly = 0;
        fdc->drive[i].filename[0] = 0x00;
    }

    /* Napoj chip na drives array - chip potřebuje přístup pro READ/WRITE
     * SECTOR. Musí být po init, protože init si pamatuje původní pointer. */
    wd279x_attach_drives(&fdc->wd279x, &fdc->drive[0]);

    /* Napoj per-instance HD Patch konfiguraci na chip (port 0xDFh EINT
     * INT logika). Musí být po wd279x_init (ten ref přežívá memset). */
    fdc->wd279x.hd_patch_ref = &fdc->hd_patch;

    /* Connect stav: nastaven už v Kroku 2 přes cfg propagate klíče
     * `connected` (persistuje uživatelskou volbu z menu přes restart;
     * memset wd279x/drive[] výše se ho netýká). */

    /* Auto-mount z cfgfile: pro každou mechaniku vytáhni `<prefix>_fddX_dskpath`
     * TEXT klíč a pokud není prázdný, otevři DSK obraz. Mount je nezávislý
     * na connect stavu (obrazy jsou připravené, jakmile user řadič připojí).
     * Při neúspěchu open zůstane drive umounted a chyba se vypíše na stderr.
     *
     * CLI --fdd / --fdd<N> (fdc_cli.h) má přednost: místo cesty z INI se
     * vloží obraz z příkazové řádky (a jeho cesta se zapíše do INI jako
     * z menu). CLI disk do odpojeného řadiče nebo obraz, který nejde
     * otevřít, = chyba, kterou ohlásí fdc_cli_report(). */
    for (unsigned i = 0; i < FDC_NUM_DRIVES && i < 4; i++)
    {
        const char *cli_path = fdc_cli_dsk_path(fdc->index, i);
        if (cli_path)
        {
            unsigned cli_drive = fdc->index * FDC_NUM_DRIVES + i;
            if (!fdc->connected)
            {
                const char *sec = fdc_cfg_section_name(fdc);
                char *msg = g_strdup_printf("--fdd: floppy drive %u belongs to the FD controller %s, "
                                            "which is not connected (connect it in the menu or set "
                                            "[%s] connected = 1 in the INI)", cli_drive, sec, sec);
                fdc_cli_note_failure(msg);
                g_free(msg);
                continue;
            }
            fdc_mount_dskfile(fdc, i, (char *)cli_path);
            if (!fdc->drive[i].mounted)
            {
                char *msg = g_strdup_printf("--fdd: cannot open DSK image in floppy drive %u: %s",
                                            cli_drive, cli_path);
                fdc_cli_note_failure(msg);
                g_free(msg);
            }
            continue;
        }
        char *path = cfgmodule_get_element_text_value_by_name(cmod, (char *)fdc_dskpath_keyname(fdc, i));
        if (path && path[0] != 0x00)
        {
            /* Obnova vložení z minulého běhu není nové vložení: do historie
             * naposledy vložených médií se nezapisuje (pořadí ani čas se
             * startem emulátoru nemění). */
            s_fdc_recent_hold = 1;
            fdc_mount_dskfile(fdc, i, path);
            s_fdc_recent_hold = 0;
        }
    }
}

void fdc_init(void)
{
    /* FDC0 (primární, porty 0xD8h-0xDFh) - defaultně připojen. */
    fdc_init_instance(&g_fdc[FDC0], FDC_CONNECTED);

    /* FDC1 (sekundární, porty 0x58h-0x5Fh) - defaultně odpojen; uživatel
     * jej připojí v menu Devices -> FD Controller. */
    fdc_init_instance(&g_fdc[FDC1], FDC_DISCONNECTED);
}

void fdc_reset(void)
{
    /* HW reset emulovaného stroje - před resetem chipu sync cached
     * DSK obrazů na disk. User očekává, že reset nezahodí už zapsaná
     * data (sync se děje při reset, umount, exit, manual). Aplikuje se
     * na všechny instance. */
    for (unsigned n = 0; n < FDC_INSTANCE_COUNT; n++)
    {
        st_FDC *fdc = &g_fdc[n];
        for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
        {
            (void)fdc_drive_flush_to_file(&fdc->drive[i]);
        }
        wd279x_reset(&fdc->wd279x);
    }
    /* Pozn.: HW reset nezavírá DSK obrazy - mount zůstává. */
}

void fdc_exit(void)
{
    /* Zavři handlery všech mechanik = uvolní RAM buffery s obsahem
     * DSK obrazů (případně zavře FILE* u DIRECT módu). NEvoláme
     * `fdc_umount()` - ten by smazal INI klíče `<prefix>_fddX_dskpath`,
     * čímž by se persistovaný mount stav ztratil pro příští start.
     * Lifecycle exit zavírá jen runtime stav. Pokrývá všechny instance.
     * Bez ukládání (rc-save E2b): poslední pokus o uložení udělala příprava
     * ukončení (media_exit_at_exit()) a uvolnění nesmí znovu otevřít
     * originál, který příprava možná nechala neúplný, ani smazat kopii. */
    for (unsigned n = 0; n < FDC_INSTANCE_COUNT; n++)
    {
        for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
        {
            fdc_drive_close_ex(&g_fdc[n], i, 0);
        }
    }
}

/* ------------------------------------------------------------------ */
/* BUS / Translation vrstva                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief Test zda port-offset spadá do rozsahu portů MB8876A chipu
 *        (= za invertorem na Sharp boardu).
 *
 * Sharp inverze datové sběrnice se týká pouze portů 0xD8h - 0xDBh
 * (CMDSTS, TRACK, SECTOR, DATA = offsety 0..3). Externí Sharp logic
 * porty 0xDCh - 0xDFh (MOTOR, SIDE, DENSITY, EINT = offsety 4..7)
 * NEJSOU za invertorem - prochází bez inverze.
 *
 * @param offset port offset (0..7, již maskovaný před voláním).
 * @return 1 pokud offset je chip port (inverze povolena), 0 jinak.
 */
static inline int fdc_offset_is_chip_port(int offset)
{
    return (offset >= 0 && offset <= 3) ? 1 : 0;
}

int fdc_is_active(const st_FDC *fdc)
{
    return fdc->connected && (fdc->index == FDC0 || !g_fdc[FDC0].connected || !g_fdc[FDC0].wd279x.wd1773);
}

void fdc_advance_sfd800(void)
{
#if MZARCH == 800
    if (g_fdc[FDC0].connected && g_fdc[FDC0].wd279x.wd1773) {
        const uint64_t ticks = gdg_get_total_ticks();
        const uint64_t us = (ticks / GDGCLK_REAL_BASE) * 1000000u +
                            (ticks % GDGCLK_REAL_BASE) * 1000000u / GDGCLK_REAL_BASE;
        wd1773_advance(&g_fdc[FDC0].wd279x, (uint32_t)us);
    }
#endif
}

int fdc_set_sfd800(int enabled)
{
#if MZARCH == 800
    st_FDC *primary = &g_fdc[FDC0];
    if (primary->wd279x.wd1773 != (enabled != 0)) {
        for (unsigned f = 0; f < FDC_INSTANCE_COUNT; ++f)
            for (unsigned i = 0; i < FDC_NUM_DRIVES; ++i)
                if (g_fdc[f].drive[i].handler_valid && !fdc_drive_save_before_release(&g_fdc[f], i)) return 0;
        primary->wd279x.wd1773 = enabled != 0;
        wd279x_reset(&primary->wd279x);
        CFGMOD *module = cfgroot_get_module_by_name(g_cfgmain, "FDC");
        cfgelement_set_keyword_value(cfgmodule_get_element_by_name(module, "controller"), enabled ? 1 : 0);
    }
    primary->connected = FDC_CONNECTED;
    return 1;
#else
    (void)enabled;
    return 0;
#endif
}

int fdc_read_byte(st_FDC *fdc, int i_addroffset, uint8_t *io_data)
{
    if (!fdc || !io_data)
        return 0;

    if (fdc->wd279x.wd1773) {
        const unsigned signals = sfd800_decode((uint16_t)i_addroffset, false, false, true, false);
        if (!(signals & SFD800_FDC)) return 0;
        fdc_advance_sfd800();
        *io_data = sfd800_data_bus(wd1773_read(&fdc->wd279x, (unsigned)i_addroffset));
        return 0;
    }
    uint8_t chip_value = 0xFF;
    int rc = wd279x_read_byte(&fdc->wd279x, i_addroffset, &chip_value);

    /* BUS xlate inverze: aplikuje se jen na chip porty (offsety 0..3).
     * Externí Sharp logic porty (4..7) jdou bez inverze. Viz file-level
     * komentář, sekce "Inverze konvence". */
    int do_invert = (fdc->bus_xlate == FDC_BUS_XLATE_INVERT)
                    && fdc_offset_is_chip_port(i_addroffset & 0x07);
    if (do_invert)
    {
        *io_data = (uint8_t)~chip_value;
    }
    else
    {
        *io_data = chip_value;
    }

    /* Po I/O na FDC se může změnit stav /INT (HD Patch EINT režim);
     * notifikuj mzarch interrupt manager. */
    mzarch_interrupt_manager();
    return rc;
}

int fdc_write_byte(st_FDC *fdc, int i_addroffset, uint8_t *io_data)
{
    if (!fdc || !io_data)
        return 0;

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* trace-suite hwlog: zaznamenat FDC write. Payload (per HW-log_format_CZ.md):
     *   [0] = addroffset (0..7)
     *   [1] = value (raw byte na sběrnici; před BUS xlate inverzí)
     *   [2..5] = rezervováno
     */
    if (TEST_TRACE_HWLOG_DISPATCH)
    {
        uint8_t payload[6] = {
            (uint8_t)(i_addroffset & 0xff),
            *io_data, 0, 0, 0, 0
        };
        hwlog_record(HWLOG_CHIP_FDC, HWLOG_FDC_REGISTER_WRITE, payload);
    }
#endif

    if (fdc->wd279x.wd1773) {
        const unsigned signals = sfd800_decode((uint16_t)i_addroffset, false, true, false, false);
        fdc_advance_sfd800();
        if (signals & SFD800_FDC)
            wd1773_write(&fdc->wd279x, (unsigned)i_addroffset, sfd800_data_bus(*io_data));
        else
            wd1773_board_write(&fdc->wd279x, signals, *io_data);
        return 0;
    }
    uint8_t chip_value = *io_data;
    /* BUS xlate inverze: aplikuje se jen na chip porty (offsety 0..3).
     * Externí Sharp logic porty (4..7) jdou bez inverze. Viz file-level
     * komentář, sekce "Inverze konvence". */
    int do_invert = (fdc->bus_xlate == FDC_BUS_XLATE_INVERT)
                    && fdc_offset_is_chip_port(i_addroffset & 0x07);
    if (do_invert)
    {
        chip_value = (uint8_t)~chip_value;
    }

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* trace-suite hwlog: HWLOG_FDC_COMMAND_ISSUED.
     * Emit dekódovaného command typu při zápisu na FDCPORT_CMDSTS (= command
     * write). REGISTER_WRITE výše loguje raw BUS byte (před inverzí),
     * COMMAND_ISSUED loguje true-bus dekódovaný typ + kontext mechaniky.
     *
     * Payload (6 B):
     *   [0] cmd_type    - en_WD279X_COMMAND_TYPE
     *   [1] side        - chip->SIDE & 0x01
     *   [2] track_reg   - chip->regTRACK (true-bus)
     *   [3] sector_reg  - chip->regSECTOR (true-bus)
     *   [4] cmd_flags   - dolní 4 bity raw cmd (= update / side / multi)
     *   [5] raw_cmd     - true-bus command byte
     *
     * Pozn.: eventlog ring přenese jen prvních 4 B (= cmd_type/side/T/S).
     * Flags + raw cmd zůstávají v hwlog disk chunku pro off-line parser. */
    /* FDCPORT_CMDSTS = 0 (= wd279x_internal.h, neimportujeme - veřejné API
     * fdc.c drží jen wd279x.h vlastní mapping bus offsetu). */
    if (TEST_TRACE_HWLOG_DISPATCH
        && (i_addroffset & 0x07) == 0)
    {
        en_WD279X_COMMAND_TYPE cmd_type =
            wd279x_decode_command_type(chip_value);
        uint8_t cmd_payload[6] = {
            (uint8_t) cmd_type,
            (uint8_t)(fdc->wd279x.SIDE & 0x01),
            fdc->wd279x.regTRACK,
            fdc->wd279x.regSECTOR,
            (uint8_t)(chip_value & 0x0F),
            chip_value
        };
        hwlog_record(HWLOG_CHIP_FDC, HWLOG_FDC_COMMAND_ISSUED, cmd_payload);
    }
#endif

    int rc = wd279x_write_byte(&fdc->wd279x, i_addroffset, &chip_value);

    /* Po I/O na FDC se může změnit stav /INT (HD Patch EINT režim);
     * notifikuj mzarch interrupt manager. */
    mzarch_interrupt_manager();

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* HWE - HW event BP hook (irq:fdc). Předáváme aktuální IRQ level
     * (0/1); HWE.2 enforce vrstva rozhodne dle trigger condition
     * (level/edge). */
    if (g_bp_event_active[BP_EVENT_IRQ_FDC])
    {
        int cur_irq = wd279x_get_interrupt_state(&fdc->wd279x) ? 1 : 0;
        bp_event_fire(BP_EVENT_IRQ_FDC, cur_irq);
    }
#endif
    return rc;
}

int fdc_get_interrupt_state(void)
{
    /* /INT linka je sdílená - agreguj (OR) přes všechny připojené
     * instance. Odpojený řadič na linku nepřispívá. */
    int state = 0;
    for (unsigned n = 0; n < FDC_INSTANCE_COUNT; n++)
    {
        if (fdc_is_active(&g_fdc[n]))
            state |= wd279x_get_interrupt_state(&g_fdc[n].wd279x);
    }
    return state;
}

/* ------------------------------------------------------------------ */
/* Drives / Mount                                                      */
/* ------------------------------------------------------------------ */

int fdc_get_tolerate_invalid_dsk(void)
{
    return tolerate_invalid_dsk;
}

void fdc_set_tolerate_invalid_dsk(int enabled)
{
    tolerate_invalid_dsk = !!enabled;
}

static int fdc_validate_dsk_file(const char *path, char *message, size_t length)
{
    st_HANDLER handler;
    if (!generic_driver_open_file(&handler, &g_file_driver, (char *)path, FILE_DRIVER_OPMODE_RO)) {
        g_strlcpy(message, "Cannot open image for validation", length);
        return -1;
    }
    const int result = dsk_validate_layout(&handler, tolerate_invalid_dsk, false, message, length);
    generic_driver_close(&handler);
    return result;
}

/**
 * @brief Test zda má drive nesynchronizované změny v cached módu.
 *
 * @param drv mechanika.
 * @return 1 = ano (CACHED mode + memspec.updated), 0 = ne (jiný mode nebo bez změn).
 */
static int drive_has_unsaved_changes_internal(st_FDDrive *drv)
{
    if (!drv || !drv->handler_valid)
        return 0;
    if (drv->readonly)
        return 0;
    if (drv->storage_mode != FDC_STORAGE_CACHED)
        return 0;
    /* CACHED mode používá memory handler - kontroluj jen tam.
     * DIRECT / DISCARD používají file handler (DIRECT) nebo memory bez sync (DISCARD). */
    if (drv->handler.type != HANDLER_TYPE_MEMORY)
        return 0;
    return drv->handler.spec.memspec.updated ? 1 : 0;
}

/**
 * @brief Číslo mechaniky přes oba řadiče (0-7) podle ukazatele na její stav.
 * @param drv mechanika z pole `g_fdc[].drive[]`.
 * @return FDC_GLOBAL_DRIVE_NO(), nebo -1, když @p drv do `g_fdc` nepatří.
 */
static int fdc_drive_global_no(const st_FDDrive *drv)
{
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++)
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++)
            if (&g_fdc[f].drive[n] == drv)
                return FDC_GLOBAL_DRIVE_NO(f, n);
    return -1;
}

/**
 * @brief Označuje `filename` mechaniky soubor, ze kterého byl obraz načten?
 *
 * Stejné porovnání identity jako fdc_drive_save_target_ok(), ale bez zprávy
 * uživateli: identita souboru `filename` zjištěná teď proti identitě uložené
 * při vložení (`fileid`). Používá se před novým otevřením téhož obrazu
 * (fdc_drive_set_write_protect(), E26b R3), které čte soubor `filename`.
 *
 * @param drv mechanika s vloženým obrazem.
 * @return 1 = tentýž soubor; 0 = jiný soubor nebo obraz, který ze souboru
 *         nepochází (`file_backed == 0`).
 * @pre Emu vlákno, pozastavená emulace nebo zásah device_request.
 * @note Stav mechaniky nemění.
 */
static int fdc_drive_filename_is_loaded_file(const st_FDDrive *drv)
{
    if (!drv->file_backed)
        return 0;
    st_FDC_FILEID target;
    fdc_fileid_init(&target, drv->filename);
    const int same = fdc_fileid_same(&drv->fileid, &target) ? 1 : 0;
    fdc_fileid_clear(&target);
    return same;
}

/**
 * @brief Pojistka: smí se kopie obrazu z paměti zapsat do souboru `filename`?
 *
 * Disk se neuloží do jiného souboru, než ze kterého byl načten. Pole
 * `filename` mechaniky totiž nemusí označovat soubor, jehož obsah mechanika
 * drží: načtení snapshotu záznamu vstupů ho přepisuje jménem ze snapshotu
 * a obraz znovu nevkládá (snap_fdc.c; běžné načtení snapshotu vložená média
 * nemění, pojistka je druhá obrana). Zápis celé kopie do takového souboru by přepsal
 * cizí obraz.
 *
 * Porovnává identitu souboru `filename` zjištěnou teď (fdc_fileid_init():
 * jedno otevření souboru) s identitou uloženou při vložení (`fileid`):
 *  - shoda (stejný klíč cesty, nebo stejné číslo souboru) = zápis povolen;
 *  - cílový soubor neexistuje nebo nejde zjistit jeho číslo: rozhoduje
 *    jen klíč cesty. Stejná cesta = zápis povolen (soubor smazaný za běhu
 *    se uložením obnoví jako dřív), jiná cesta = zápis odmítnut;
 *  - obraz nasazený z paměti (`file_backed == 0`, přehrání vstupů) žádný
 *    soubor nedrží a `filename` je jen jmenovka = zápis odmítnut.
 *
 * Odmítnutí kvůli jinému souboru ohlásí uživateli (baseui_show_message_tr():
 * okno se zprávou a stderr; fronta zpráv shodné zprávy po sobě slučuje;
 * při výslovném zahození, media_unsaved_discarding(), jen stderr),
 * odmítnutí u obrazu z paměti jen záznamem na stderr. Obojí zapíše jako
 * poslední selhání uložení (media_unsaved_note()).
 *
 * Co pojistka nepozná: soubor, který jiný program za běhu nahradil jiným
 * souborem téhož jména (klíč cesty se shoduje dál, fdc_fileid.h).
 *
 * @param drv mechanika s platným handlerem a neprázdným `filename`.
 * @return 1 = zápis do `filename` je bezpečný, 0 = nezapisovat.
 * @pre Emu vlákno, pozastavená emulace nebo ukončování (fdc_exit()).
 * @note Mění jen frontu zpráv a záznam selhání (media_unsaved.h); stav
 *       mechaniky ani příznak změn nemění.
 */
static int fdc_drive_save_target_ok(const st_FDDrive *drv)
{
    if (!drv->file_backed)
    {
        fprintf(stderr, "fdc: the image '%s' in FDD %d was not loaded from a file, not saved\n",
                drv->filename, fdc_drive_global_no(drv));
        media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                           "the image was not loaded from a file");
        return 0;
    }
    st_FDC_FILEID target;
    fdc_fileid_init(&target, drv->filename);
    const int same = fdc_fileid_same(&drv->fileid, &target) ? 1 : 0;
    fdc_fileid_clear(&target);
    if (same)
        return 1;
    media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                       "the drive now refers to a different image file than the one it was loaded from");
    /* výslovné zahození: uživatel o chybě ví, jen stderr (media_unsaved.h) */
    if (media_unsaved_discarding())
        fprintf(stderr, "fdc: the disk in FDD %d was not saved: the drive refers to a different image file\n",
                fdc_drive_global_no(drv));
    else
        baseui_show_message_tr(1, N_("The disk in FDD %d was not saved: the drive now refers to a different image file than the one it was loaded from. Re-insert the image to continue."),
                               fdc_drive_global_no(drv));
    return 0;
}

/**
 * @brief Interní: bezpečně uloží kopii obrazu v paměti do jeho souboru.
 *
 * Společná operace synchronizace (fdc_drive_flush_to_file()) i výslovného
 * uložení (fdc_drive_force_save_to_file()): generic_driver_save_memory_safe()
 * zapíše nejdřív úplnou obnovovací kopii vedle originálu (když tam nejde,
 * do `<adresář profilu>/rescue`, media_unsaved_rescue_dir()) a pak přepíše
 * originál bez počátečního zkrácení. Originál smazaný za běhu vytvoří znovu
 * jako nový soubor (GENERIC_DRIVER_SAVE_CREATE_MISSING; soubor, který
 * mezitím vznikl jinak, nepřepíše), jak to slibuje
 * fdc_drive_save_target_ok().
 *
 * Soubor, který od vložení nebo posledního uložení změnil jiný program
 * (`fileprint`), se nepřepíše, dokud to uživatel nepotvrdí
 * (media_unsaved_overwrite_allowed()): vznikne jen úplná obnovovací kopie
 * a uložení skončí chybou s příznakem media_unsaved_note_file_changed().
 * Kontroly, zda se smí zapisovat (režim,
 * ochrana, vlastnictví souboru, cílový soubor), dělá volající.
 *
 * Úspěch: `memspec.updated` = 0 a kopie je smazaná. Selhání: `updated`
 * zůstává, řádek na stderr a media_unsaved_note() s fází, chybou a cestou
 * k úplné kopii, pokud zůstala (selhal přepis originálu; originál může být
 * neúplný). Selhání kopie originál nezměnilo; zůstala-li úplná kopie
 * z dřívějšího neúspěšného uložení, hlášení uvede i ji (nese starší stav).
 * Selhala-li i náhradní kopie, hlášení uvede i její chybu.
 *
 * @param drv  Mechanika s platným paměťovým handlerem a neprázdným `filename`.
 * @param what Popis operace pro stderr (anglicky, "flush", "force-save").
 * @return 1 = obraz je celý v souboru, 0 = selhání.
 * @pre Emu vlákno (nebo ukončování) pod device_state_lock() volajícího.
 * @post `drv->rescue` popisuje výsledek (fdc_drive_rescue_path()).
 */
static int fdc_drive_save_image(st_FDDrive *drv, const char *what)
{
    char *fallback = media_unsaved_rescue_dir();
    const int changed = (!media_unsaved_overwrite_allowed(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv))
                         && fdc_fileprint_file_changed(&drv->fileprint, drv->filename)) ? 1 : 0;
    /* cíl prošel fdc_drive_save_target_ok(): soubor smazaný za běhu se smí znovu vytvořit */
    if (EXIT_SUCCESS == generic_driver_save_memory_safe(&drv->handler, drv->filename, fallback,
                                                        changed ? GENERIC_DRIVER_SAVE_RESCUE_ONLY : GENERIC_DRIVER_SAVE_CREATE_MISSING,
                                                        &drv->rescue))
    {
        g_free(fallback);
        drv->handler.spec.memspec.updated = 0;
        /* z paměti, ne ze souboru: zápis jiného programu hned po uložení se tak pozná */
        fdc_fileprint_data(&drv->fileprint, drv->handler.spec.memspec.ptr, drv->handler.spec.memspec.size);
        return 1;
    }
    if (changed)
    {
        g_free(fallback);
        char *note = media_unsaved_changed_reason(&drv->rescue);
        fprintf(stderr, "fdc: failed to %s DSK image '%s' of FDD %d: %s\n",
                what, drv->filename, fdc_drive_global_no(drv), note);
        media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename, "%s", note);
        media_unsaved_note_file_changed();
        g_free(note);
        return 0;
    }
    /* rozepsaný originál je naše práce, ne změna jiného programu: opakování ho smí přepsat */
    if (drv->rescue.fail_phase > GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN)
        fdc_fileprint_file(&drv->fileprint, drv->filename);
    const int err = drv->rescue.fail_errno;
    const char *phase = generic_driver_save_phase_name(drv->rescue.fail_phase);
    const char *rescue = generic_driver_rescue_path(&drv->rescue);
    const int orig_touched = (drv->rescue.fail_phase >= GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN) ? 1 : 0;
    /* selhala i kopie v náhradním adresáři: dopsat do hlášení */
    char *fb_note = (drv->rescue.fallback_phase != GENERIC_DRIVER_SAVE_PHASE_NONE)
        ? g_strdup_printf("; a rescue copy in '%s' failed too (%s: %s)", fallback ? fallback : "",
                          generic_driver_save_phase_name(drv->rescue.fallback_phase),
                          g_strerror(drv->rescue.fallback_errno))
        : g_strdup("");
    if (rescue && !orig_touched)
    {
        /* nová kopie selhala, originál tento pokus nezměnil; starší úplná
         * kopie z dřívějšího neúspěšného uložení zůstala */
        fprintf(stderr, "fdc: failed to %s DSK image '%s' of FDD %d (%s: %s%s); this attempt did not change the file, "
                        "a rescue copy from an earlier failed save is in '%s'\n",
                what, drv->filename, fdc_drive_global_no(drv), phase, g_strerror(err), fb_note, rescue);
        media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                           "can't write the file: %s (%s%s); a rescue copy from an earlier failed save is in '%s'",
                           g_strerror(err), phase, fb_note, rescue);
    }
    else if (rescue)
    {
        /* originál se neotevřel = beze změny; jinak může být neúplný */
        const char *state = (drv->rescue.fail_phase == GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN)
                                ? "this attempt did not change the file" : "the file may be incomplete";
        fprintf(stderr, "fdc: failed to %s DSK image '%s' of FDD %d (%s: %s); %s, "
                        "a complete copy of the image is in '%s'\n",
                what, drv->filename, fdc_drive_global_no(drv), phase, g_strerror(err), state, rescue);
        media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                           "can't write the file (%s: %s); %s, a complete copy of the image is in '%s'",
                           phase, g_strerror(err), state, rescue);
    }
    else
    {
        fprintf(stderr, "fdc: failed to %s DSK image '%s' of FDD %d (%s: %s%s); the file is unchanged\n",
                what, drv->filename, fdc_drive_global_no(drv), phase, g_strerror(err), fb_note);
        media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                           "can't write the file: %s (%s%s)", g_strerror(err), phase, fb_note);
    }
    g_free(fb_note);
    g_free(fallback);
    return 0;
}

/**
 * @brief Pokud byl obsah DSK obrazu v paměti modifikován, ulož ho zpět
 *        do původního souboru.
 *
 * Podle storage mode:
 *  - CACHED: fdc_drive_save_image() zapíše obsah RAM bufferu bezpečnou
 *    operací (úplná obnovovací kopie, pak přepis originálu bez počátečního
 *    zkrácení; úspěch jen při úplném zápisu, synchronizaci a zavření)
 *  - DIRECT: dopíše vyrovnávací paměť stdio do souboru (fflush(), E28 N23):
 *    předání souboru jinému médiu musí mít zápisy fyzicky v souboru
 *  - DISCARD: no-op (změny se zahodí - úmysl)
 *
 * Zapisuje se jen do souboru, ze kterého byl obraz načten
 * (fdc_drive_save_target_ok()); jinak se nezapíše nic a změny zůstanou
 * v paměti i s příznakem neuložených změn. Selhání zapíše jako poslední
 * selhání uložení (media_unsaved_note(): soubor a důvod).
 *
 * @param drv mechanika s otevřeným handlerem.
 * @return 1 = OK (nebo nebylo nutné), 0 = selhání zápisu nebo zápis
 *         odmítnutý pojistkou cílového souboru.
 */
static int fdc_drive_flush_to_file(st_FDDrive *drv)
{
    if (!drv || !drv->handler_valid)
        return 1;
    if (drv->handler.type == HANDLER_TYPE_FILE)
    {
        /* DIRECT (E28 N23): zápisy z vyrovnávací paměti stdio do souboru */
        if (EXIT_SUCCESS != generic_driver_flush_file(&drv->handler))
        {
            const int err = errno;
            fprintf(stderr, "%s(%d): failed to flush DSK image '%s' to file: %s\n",
                    __FILE__, __LINE__, drv->filename, strerror(err));
            media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, fdc_drive_global_no(drv), drv->filename,
                               "can't write the file: %s", g_strerror(err));
            return 0;
        }
        return 1;
    }
    if (drv->storage_mode != FDC_STORAGE_CACHED)
        return 1; /* DISCARD = úmyslně zahodit. */
    if (drv->readonly)
        return 1; /* R/O = updated by neměl být nastaven, pro jistotu skip. */
    if (!drive_has_unsaved_changes_internal(drv))
        return 1; /* Žádné změny - nic neflushovat. */
    if (drv->filename[0] == 0x00)
        return 1;
    if (!fdc_drive_save_target_ok(drv))
        return 0; /* jiný soubor, než ze kterého byl obraz načten */

    return fdc_drive_save_image(drv, "flush");
}

int fdc_sync_drive(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    return fdc_drive_flush_to_file(&fdc->drive[drive_id]);
}

int fdc_drive_save_before_release(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 1;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->handler_valid)
        return 1;
    const int no = FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id);
    /* v témže zásahu už zahozené: znovu neukládat (media_unsaved.h) */
    if (media_unsaved_discarded(MEDIA_UNSAVED_KIND_FDD, no))
        return 1;
    if (fdc_drive_flush_to_file(drv))
        return 1;
    if (!media_unsaved_discard_failed(MEDIA_UNSAVED_KIND_FDD, no, drv->filename))
        return 0;
    /* Výslovné zahození: zavření (fdc_drive_close()) kopii už neukládá.
     * Příznak se vrátí, když zásah nakonec neproběhne a obraz zůstane
     * (media_unsaved_discard_clear_updated()). DIRECT nemá co zahodit;
     * vyrovnávací paměť stdio zkusí zapsat fclose(). */
    if (drv->handler.type == HANDLER_TYPE_MEMORY)
        media_unsaved_discard_clear_updated(MEDIA_UNSAVED_KIND_FDD, no, &drv->handler.spec.memspec.updated);
    return 1;
}

int fdc_drive_check_replace(st_FDC *fdc, unsigned drive_id, const char *new_path)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES || !new_path || !new_path[0])
        return 0;
    char message[160];
    if (fdc_validate_dsk_file(new_path, message, sizeof(message)) >= 0) return 0;
    fprintf(stderr, "FDD: %s: %s\n", new_path, message);
    baseui_show_message(0, "%s: %s", new_path, message);
    return -1;
}

int fdc_drive_has_unsaved_changes(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    return drive_has_unsaved_changes_internal(&fdc->drive[drive_id]);
}

int fdc_drive_fs_readonly(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    return fdc->drive[drive_id].fs_readonly ? 1 : 0;
}

int fdc_drive_has_ram_changes(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->handler_valid)
        return 0;
    if (drv->handler.type != HANDLER_TYPE_MEMORY)
        return 0;
    return drv->handler.spec.memspec.updated ? 1 : 0;
}

int fdc_drive_force_save_to_file(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->handler_valid)
        return 0;
    if (drv->handler.type != HANDLER_TYPE_MEMORY)
        return 0;
    if (drv->filename[0] == 0x00)
        return 0;
    /* Soubor patří jiné mechanice (invariant jediné mechaniky se zápisem):
     * paměťový obraz se "změnami" tu může mít i chráněná mechanika, protože
     * oprava hlavičky DSK při vložení nastavuje memspec.updated. */
    if (drv->shared_readonly)
    {
        fprintf(stderr, "fdc: DSK image '%s' is shared with another drive and write-protected here, not saved\n",
                drv->filename);
        return 0;
    }
    /* Obraz karty Unicard s Read-only SD (`force_discard`, E26b R1): kopie
     * v paměti se na SD nesmí dostat ani na výslovný pokyn (invariant 2).
     * Atribut je jednosměrný, platí i po vypnutí Read-only SD. */
    if (drv->force_discard)
    {
        fprintf(stderr, "fdc: the image '%s' in FDD %d belongs to the Unicard card with a read-only SD card, not saved\n",
                drv->filename, fdc_drive_global_no(drv));
        baseui_show_message_tr(1, N_("The image was not saved: the Unicard card holds it without writing it back (read-only SD card)."));
        return 0;
    }
    /* Totéž platí pro mechaniku chráněnou jen volbou uživatele nebo právy
     * souboru, když tentýž soubor drží se zápisem jiná mechanika: zápis
     * celé kopie by přepsal, co ta druhá do souboru uložila. */
    if (drv->file_backed)
    {
        const int writer = fdc_find_other_holder(fdc, drive_id, &drv->fileid, 1);
        if (writer >= 0)
        {
            baseui_show_message_tr(1, N_("The disk in FDD %d was not saved: the image is also inserted in FDD %d, which may write to it."),
                                   FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), writer);
            return 0;
        }
        /* Soubor zapisuje jiné médium (Quick Disk, RAM disk; E26 N15): kopie
         * v paměti je starší než jeho zápisy, uložení by je přepsalo. */
        const char *media_writer = mediafile_writer_find(&drv->fileid, MEDIAFILE_SUBSYS_FDC);
        if (media_writer)
        {
            fprintf(stderr, "fdc: DSK image '%s' is written by %s, FDD %d not saved\n",
                    drv->filename, media_writer, FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id));
            baseui_show_message_tr(1, N_("The image was not saved: another medium writes to its file."));
            return 0;
        }
    }
    if (!fdc_drive_save_target_ok(drv))
        return 0; /* jiný soubor, než ze kterého byl obraz načten */
    return fdc_drive_save_image(drv, "force-save");
}

const char *fdc_drive_rescue_path(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return NULL;
    return generic_driver_rescue_path(&fdc->drive[drive_id].rescue);
}

/**
 * @brief Interní: mechanika zavřela nebo vložila obraz, nová generace média.
 *
 * Jediné dvě cesty, kterými projde každá změna vloženého obrazu FDD:
 * fdc_drive_close() (vysunutí, výměna, nové otevření, odpojení, chyba
 * vložení, ukončení, nasazení a vrácení obrazu replay, MOUNT karty Unicard)
 * a úspěšné vložení (fdc_mount_dskfile_ex(), fdc_mount_dsk_buffer()).
 * Souhlas se zahozením (media_unsaved.h) pak platí jen pro vložení, které
 * dialog ukázal, i když nové vložení má stejnou cestu nebo je pevným
 * odkazem na týž soubor. Zápis sektoru generaci nemění.
 *
 * @param fdc      Řadič.
 * @param drive_id Mechanika (0..FDC_NUM_DRIVES-1).
 */
static void fdc_drive_note_medium_change(const st_FDC *fdc, unsigned drive_id)
{
    media_unsaved_generation_bump(MEDIA_UNSAVED_KIND_FDD, FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id));
}

/**
 * @brief Interní: zavře otevřený handler a vyresetuje mount stav mechaniky.
 *
 * Pokud je `handler_valid != 0` a @p save je nenulové, před close flushne
 * modifikace zpět do souboru (CACHED mode, fdc_drive_flush_to_file()); pak
 * zavolá generic_driver_close() (uvolní RAM buffer / file handle; DIRECT
 * při fclose() dopíše vyrovnávací paměť stdio). Následně vynuluje
 * filename, geometrii a všechny stavové flagy. UI notifikaci NEVOLÁ - to je odpovědnost volajícího.
 * Mechanika, která něco držela (handler, `mounted` nebo jméno), dostane
 * novou generaci média (fdc_drive_note_medium_change()).
 * Obnovovací kopii z neúspěšného uložení (`rescue`) zapomene a soubor kopie
 * nechá na disku; jeho cestu vypíše na stderr. Výsledek uložení při
 * zavření se zahazuje: zásahy uživatele (vysunutí, výměna, režim) ukládají
 * předem (fdc_drive_save_before_release()) a odmítnou se, když to nejde; ukončení
 * ukládá v přípravě (media_exit_prepare()) a uvolňuje bez uložení
 * (fdc_exit(), @p save = 0).
 *
 * Idempotentní - opakované volání na již umounted drive je no-op.
 *
 * @param fdc instance FDC řadiče (NULL = no-op).
 * @param drive_id index mechaniky (0..FDC_NUM_DRIVES-1).
 * @param save 1 = před zavřením uložit změny (fdc_drive_flush_to_file());
 *             0 = jen uvolnit (kopii v paměti zahodit bez pokusu o zápis).
 */
static void fdc_drive_close_ex(st_FDC *fdc, unsigned drive_id, int save)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;

    st_FDDrive *drv = &fdc->drive[drive_id];
    /* Médium mizí (i obraz, jehož handler už zavřela chyba, nebo jen jméno
     * a `mounted` ze snapshotu záznamu vstupů): souhlas se zahozením
     * vydaný pro ně neplatí pro nic, co se vloží potom. */
    const int had_medium = (drv->handler_valid || drv->mounted || drv->filename[0]) ? 1 : 0;

    if (drv->handler_valid)
    {
        /* Před close flushni modifikace zpět do souboru - jinak by změny
         * z WRITE SECTOR / WRITE TRACK byly při unmount ztracené
         * (memory_driver_close_cb jen uvolní RAM buffer). Při ukončení
         * uložila změny už příprava ukončení (save = 0). */
        if (save)
            (void)fdc_drive_flush_to_file(drv);
        generic_driver_close(&drv->handler);
        drv->handler_valid = 0;
    }
    drv->filename[0] = 0x00;
    drv->mounted = 0;
    drv->readonly = 0;
    drv->user_readonly = 0;
    drv->fs_readonly = 0;
    /* Sdílení souboru končí s obrazem: ostatní mechaniky si svou ochranu
     * kvůli sdílení nechávají (sundá ji jen uživatel), jen už ji sundat jde. */
    drv->shared_readonly = 0;
    drv->replay_protect = 0;
    drv->file_backed = 0;
    drv->share_notice = 0;
    drv->cfg_keep = 0;
    drv->force_discard = 0;
    fdc_fileid_clear(&drv->fileid);
    memset(&drv->fileprint, 0, sizeof(drv->fileprint));
    /* Obnovovací kopie patří zavřenému obrazu: zapomenout ji (soubor zůstává,
     * jsou v něm zachráněná data), aby ji uložení jiného obrazu nepoužilo
     * ani nesmazalo. */
    if (generic_driver_rescue_path(&drv->rescue))
        fprintf(stderr, "fdc: FDD %d: the complete copy of the image from the last failed save stays in '%s'\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), generic_driver_rescue_path(&drv->rescue));
    generic_driver_rescue_forget(&drv->rescue);
    drv->storage_mode = FDC_STORAGE_CACHED;
    drv->geometry_valid = 0;
    memset(&drv->geometry, 0, sizeof(drv->geometry));
    /* st_HANDLER strukturu nemažeme - po close je její obsah neplatný
     * a další open ji přepíše. */
    if (had_medium) {
        wd1773_media_removed(&fdc->wd279x, drive_id);
        fdc_drive_note_medium_change(fdc, drive_id);
    }
}

/**
 * @brief Interní: zavře obraz mechaniky a předtím uloží změny (fdc_drive_close_ex() se save = 1).
 *
 * Cesta vysunutí, výměny, nového otevření, odpojení a nasazení obrazu
 * replay; ukončení emulátoru uvolňuje bez uložení (fdc_exit()).
 *
 * @param fdc instance FDC řadiče (NULL = no-op).
 * @param drive_id index mechaniky (0..FDC_NUM_DRIVES-1).
 */
static void fdc_drive_close(st_FDC *fdc, unsigned drive_id)
{
    fdc_drive_close_ex(fdc, drive_id, 1);
}

/**
 * @brief Je mechanika chráněná vlastním důvodem, tedy bez ohledu na ochranu po přehrání?
 *
 * Podle tohoto stavu se vede evidence zapisovatelů a otevírá soubor v režimu
 * DIRECT: ochrana po přehrání (`replay_protect`) je dočasná, po jejím zrušení
 * mechanika zapisuje dál, takže soubor musí držet jako zapisovatel celou dobu.
 *
 * @param drv Mechanika.
 * @return 1 = volba uživatele, soubor jen pro čtení nebo sdílení, jinak 0.
 * @pre Mechanika s obrazem ze souboru (`file_backed`); u obrazu z paměti platí
 *      jen výsledné `readonly`.
 */
static int fdc_drive_own_readonly(const st_FDDrive *drv)
{
    return (drv->user_readonly || drv->fs_readonly || drv->shared_readonly) ? 1 : 0;
}

/**
 * @brief Najde jinou mechaniku, která drží tentýž soubor obrazu.
 *
 * Prochází všechny mechaniky obou řadičů (i odpojeného: obraz v něm zůstává
 * vložený a při ukončení se ukládá) v pořadí FDC0 FD0..FD3, FDC1 FD0..FD3.
 * Počítají se jen obrazy vložené ze souboru (`file_backed`; pole `mounted`
 * se nepoužívá, načtení snapshotu záznamu vstupů ho přepisuje hodnotou ze snapshotu).
 *
 * @param fdc          Řadič mechaniky, která se z hledání vynechá (NULL = nevynechat žádnou).
 * @param drive_id     Vynechaná mechanika.
 * @param id           Hledaná identita souboru.
 * @param writers_only 1 = jen mechaniky se zápisem (fdc_drive_own_readonly() == 0,
 *                     i dočasně chráněné po přehrání záznamu).
 * @return Číslo mechaniky přes oba řadiče (0-7), nebo -1.
 * @note Jen porovnává uložené identity; na souborový systém nesahá.
 */
static int fdc_find_other_holder(const st_FDC *fdc, unsigned drive_id, const st_FDC_FILEID *id, int writers_only)
{
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++)
    {
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++)
        {
            const st_FDDrive *o = &g_fdc[f].drive[n];
            if (&g_fdc[f] == fdc && n == drive_id)
                continue;
            if (!o->file_backed)
                continue;
            if (writers_only && fdc_drive_own_readonly(o))
                continue;
            if (fdc_fileid_same(&o->fileid, id))
                return FDC_GLOBAL_DRIVE_NO(f, n);
        }
    }
    return -1;
}

const char *fdc_file_writer(const st_FDC_FILEID *id)
{
    if (!id || !id->path_key)
        return NULL;
    /* Mechanika v režimu DISCARD (i `force_discard`) do souboru nezapisuje,
     * zapisovatelem tedy není (E25b H2). */
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++)
    {
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++)
        {
            const st_FDDrive *o = &g_fdc[f].drive[n];
            if (!o->file_backed || fdc_drive_own_readonly(o) || o->storage_mode == FDC_STORAGE_DISCARD)
                continue;
            if (fdc_fileid_same(&o->fileid, id))
                return "FDD drive";
        }
    }
    return NULL;
}

void fdc_mount_dskfile_ex(st_FDC *fdc, unsigned drive_id, char *filename, unsigned attrs)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;
    if (!filename)
        return;

    st_FDDrive *drv = &fdc->drive[drive_id];

    /* Obraz, který v mechanice už je (nové otevření, ale i vložení téže
     * cesty): historie naposledy vložených médií se nemění. */
    const int same_image = (drv->mounted && (strcmp(drv->filename, filename) == 0)) ? 1 : 0;

    /* Atributy mechaniky určuje volající (en_FDC_MOUNT_ATTR), ne shoda
     * jména: vložení téže cesty uživatelem `cfg_keep` zruší, nové otevření
     * (fdc_drive_reopen()) předá atributy, které mechanika měla. Zavření
     * níže je vynuluje, nastaví se znovu až po úspěšném otevření. */
    const int keep_cfg = (attrs & FDC_MOUNT_KEEP_CFG) ? 1 : 0;
    const int force_discard = (attrs & FDC_MOUNT_DISCARD) ? 1 : 0;
    /* INI se při neúspěchu nemění, pokud ho volající nevlastní: obraz bez
     * zápisu do INI, vrácení obrazu z INI (karta Unicard, konec přehrání). */
    const int ini_keep_on_fail = (keep_cfg || (attrs & FDC_MOUNT_INI_KEEP_ON_FAIL)) ? 1 : 0;

    /* Stejný obraz ve více mechanikách (fdc.h): identita nového souboru a
     * to, zda mechanika tentýž soubor už drží (pak se její ochrana kvůli
     * sdílení zachová). Zjišťuje se před zavřením, které identitu smaže. */
    st_FDC_FILEID new_id;
    fdc_fileid_init(&new_id, filename);
    const int same_file = (drv->mounted && drv->file_backed && fdc_fileid_same(&drv->fileid, &new_id)) ? 1 : 0;
    const int prev_shared = same_file ? drv->shared_readonly : 0;

    char layout_message[160];
    const int layout = fdc_validate_dsk_file(filename, layout_message, sizeof(layout_message));
    if (layout < 0) {
        fprintf(stderr, "FDD: %s: %s\n", filename, layout_message);
        baseui_show_message(0, "%s: %s", filename, layout_message);
        /* Internal reopen and Unicard handoff report failure via an empty slot.
         * A user-requested replacement keeps its existing medium. */
        if (ini_keep_on_fail && drv->mounted) {
            fdc_drive_close(fdc, drive_id);
            ui_fdc_set_dsk(drive_id, drv->filename);
        }
        if (!drv->mounted && !ini_keep_on_fail) fdc_cfg_set_dskpath(fdc, drive_id, "");
        fdc_fileid_clear(&new_id);
        return;
    }

    /* Remount: nejdřív zavřít předchozí mount (uvolní RAM buffer). */
    fdc_drive_close(fdc, drive_id);

    if (filename[0] == 0x00)
    {
        fdc_fileid_clear(&new_id);
        /* Prázdné jméno = umount. Stav je už vyresetovaný, jen UI a INI. */
        fdc_cfg_set_dskpath(fdc, drive_id, "");
        ui_fdc_set_dsk(drive_id, drv->filename);
        return;
    }

    /* Uložíme filename ještě před open - usnadní debug v případě chyby. */
    size_t maxlen = sizeof(drv->filename) - 1;
    strncpy(drv->filename, filename, maxlen);
    drv->filename[maxlen] = 0x00;

    /* Načti konfiguraci storage_mode + user_readonly. */
    const char *mode_str = fdc_cfg_get_storage_mode(fdc, drive_id);
    if (strcmp(mode_str, "direct") == 0)
        drv->storage_mode = FDC_STORAGE_DIRECT;
    else if (strcmp(mode_str, "discard") == 0)
        drv->storage_mode = FDC_STORAGE_DISCARD;
    else
        drv->storage_mode = FDC_STORAGE_CACHED;
    /* Vynucený DISCARD (obraz karty Unicard s Read-only SD): kopie v paměti,
     * nic zpět do souboru, bez ohledu na INI. */
    if (force_discard || layout > 0)
        drv->storage_mode = FDC_STORAGE_DISCARD;

    /* --fdd-readonly (fdc_cli.h) chrání mechaniku jen pro tento běh, do INI
     * se nezapisuje. FDC_MOUNT_RO_OVERRIDE (obraz z dočasného souboru, MCP
     * `bytes_b64` s `ro`): volba ochrany jen pro toto vložení místo INI. */
    const int cfg_readonly = (attrs & FDC_MOUNT_RO_OVERRIDE) ? ((attrs & FDC_MOUNT_RO_ON) ? 1 : 0)
                                                             : fdc_cfg_get_readonly(fdc, drive_id);
    drv->user_readonly = (cfg_readonly || fdc_cli_readonly(fdc->index, drive_id)) ? 1 : 0;
    drv->fs_readonly = (g_access(drv->filename, W_OK) == 0) ? 0 : 1;

    /* Ochrana kvůli sdílení: nové vložení ji dostane, když soubor drží
     * kterákoliv jiná mechanika; nové otevření téhož obrazu si ji ponechá a
     * dostane ji i tehdy, když soubor mezitím drží se zápisem jiná mechanika
     * (pojistka invariantu). */
    const int holder_writer = fdc_find_other_holder(fdc, drive_id, &new_id, 1);
    const int holder_any = (holder_writer >= 0) ? holder_writer : fdc_find_other_holder(fdc, drive_id, &new_id, 0);
    /* Soubor, do kterého zapisuje jiné médium (RAM disk, Quick Disk), dostane
     * mechanika chráněný stejně (E25 P2, mediafile_writer.h). */
    const char *media_writer = mediafile_writer_find(&new_id, MEDIAFILE_SUBSYS_FDC);
    if (media_writer)
        fprintf(stderr, "FDD: image '%s' is written by %s; drive %u gets it write-protected\n",
                filename, media_writer, drive_id);
    const int shared = (media_writer != NULL)
                       || (same_file ? ((prev_shared || holder_writer >= 0) ? 1 : 0) : ((holder_any >= 0) ? 1 : 0));
    const int share_is_new = (shared && !prev_shared) ? 1 : 0;

    const int own_readonly = (drv->user_readonly || drv->fs_readonly || shared) ? 1 : 0;
    const int replay_protect = (attrs & FDC_MOUNT_REPLAY_PROTECT) ? 1 : 0;
    drv->readonly = (own_readonly || replay_protect) ? 1 : 0;

    /* Otevři DSK obraz - způsob závisí na storage_mode:
     *  - CACHED / DISCARD: memory driver (in-RAM kopie)
     *  - DIRECT: file driver (operace přímo na FS souboru)
     *
     * DIRECT s vlastní ochranou (= FS write-protected nebo user pref):
     *   open mode = RO ("rb"), writes selžou.
     * DIRECT s RW: open mode = RW ("r+b"). Ochrana po přehrání na tom nic
     * nemění, zápisy při ní odmítá stav handleru; její zrušení pak nemusí
     * soubor otevírat znovu. */
    st_HANDLER *h = NULL;
    st_DRIVER *driver = NULL;
    if (drv->storage_mode == FDC_STORAGE_DIRECT)
    {
        driver = &g_file_driver;
        en_FILE_DRIVER_OPEN_MODE om = own_readonly ? FILE_DRIVER_OPMODE_RO : FILE_DRIVER_OPMODE_RW;
        h = generic_driver_open_file(&drv->handler, driver, drv->filename, om);
    }
    else
    {
        driver = &g_memory_driver_static;
        h = generic_driver_open_memory_from_file(&drv->handler, driver, drv->filename);
    }

    if ((h == NULL) || (driver->err != GENERIC_DRIVER_ERROR_NONE) || (drv->handler.err != HANDLER_ERROR_NONE))
    {
        fprintf(stderr, "%s(%d): failed to open DSK image '%s' (mode=%s): %s\n",
                __FILE__, __LINE__, drv->filename, mode_str,
                generic_driver_error_message(&drv->handler, driver));
        /* Při neúspěchu vrátíme drive do umounted stavu. INI vyčistíme
         * (kromě ini_keep_on_fail: INI drží obraz, který volajícímu nepatří). */
        drv->filename[0] = 0x00;
        fdc_fileid_clear(&new_id);
        if (!ini_keep_on_fail)
            fdc_cfg_set_dskpath(fdc, drive_id, "");
        ui_fdc_set_dsk(drive_id, drv->filename);
        return;
    }
    drv->handler_valid = 1;
    /* Od teď mechanika soubor drží; identitu uvolní fdc_drive_close(). */
    drv->fileid = new_id;
    drv->file_backed = 1;
    drv->shared_readonly = shared;
    drv->replay_protect = replay_protect;

    /* DSK header repair (in-memory walk přes Track-Info magic stringy)
     * funguje jen pro memory handler. Pro DIRECT mode skip - oprava by
     * vyžadovala read/walk celého obrazu přes file driver, což je drahé;
     * power-users s DIRECT módem by měli mít DSK image bez header bugů. */
    if (drv->storage_mode != FDC_STORAGE_DIRECT)
    {
        /* otisk souboru dřív, než opravu hlavičky dostane kopie v paměti */
        fdc_fileprint_data(&drv->fileprint, drv->handler.spec.memspec.ptr, drv->handler.spec.memspec.size);
        if (layout > 0) {
            if (dsk_validate_layout(&drv->handler, true, true, layout_message, sizeof(layout_message)) < 0) {
                fdc_drive_close_ex(fdc, drive_id, 0);
                return;
            }
            fprintf(stderr, "FDD: %s: %s; changes will be discarded\n", drv->filename, layout_message);
            baseui_show_message_tr(0, N_("Recovered DSK descriptors in memory. Changes to this disk will be discarded."));
        }
    }

    generic_driver_set_handler_readonly_status(&drv->handler, drv->readonly);

    /* Načti geometrii (počet stop, stran, velikost obrazu). */
    if (EXIT_SUCCESS != dsk_get_geometry(&drv->handler, &drv->geometry))
    {
        fprintf(stderr, "%s(%d): failed to read DSK geometry '%s': %s\n",
                __FILE__, __LINE__, drv->filename,
                dsk_error_message(&drv->handler, driver));
        /* Geometrie selhala - obraz považujeme za nepoužitelný. Zavřeme
         * handler a vrátíme se do umounted stavu. INI vyčistíme (kromě
         * ini_keep_on_fail). */
        fdc_drive_close(fdc, drive_id);
        if (!ini_keep_on_fail)
            fdc_cfg_set_dskpath(fdc, drive_id, "");
        ui_fdc_set_dsk(drive_id, drv->filename);
        return;
    }
    drv->geometry_valid = 1;
    drv->mounted = 1;
    /* nové vložení (i téže cesty): dřívější souhlas se zahozením neplatí */
    fdc_drive_note_medium_change(fdc, drive_id);

    /* Úspěšný mount - aktualizuj INI klíč. Při auto-mount z init flow
     * zapisujeme tu samou hodnotu (idempotent), při ručním UI mount
     * persistujeme novou cestu pro příští spuštění. Obraz z dočasného
     * souboru (keep_cfg) INI nemění a mechanika si to pamatuje; stejně tak
     * vynucený DISCARD (pro fdc_drive_reopen()). */
    drv->cfg_keep = keep_cfg;
    drv->force_discard = force_discard;
    if (!keep_cfg)
        fdc_cfg_set_dskpath(fdc, drive_id, drv->filename);
    ui_fdc_set_dsk(drive_id, drv->filename);

    if (share_is_new)
    {
        /* Záznam pro běh bez okna (start z INI, příkazová řádka, MCP, Unicard);
         * okno nebo pole `warning` přidá volající přes fdc_drive_take_share_notice(). */
        const int holder = (media_writer && holder_writer < 0) ? FDC_SHARE_OTHER_MEDIUM : holder_any;
        drv->share_notice = holder + 1;
        /* jiné médium už ohlásil záznam nahoře, kde se zapisovatel hledá */
        if (holder != FDC_SHARE_OTHER_MEDIUM)
            fprintf(stderr, "fdc: the image '%s' is already inserted in FDD %d, inserted write-protected in FDD %d\n",
                    drv->filename, holder, FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id));
    }

    /* Jediné místo, kde vložení diskety ze souboru uspěje (menu, zkratka,
     * overlay menu, příkazová řádka, MCP, Unicard): zápis do historie.
     * MCP a Unicard drží zápis pozastavený (recent_media_suspend()); dočasný
     * soubor (keep_cfg) se nezapisuje nikdy. */
    if (!same_image && !s_fdc_recent_hold && !keep_cfg)
        recent_media_add(RECENT_MEDIA_DSK, drv->filename);
}

void fdc_mount_dskfile(st_FDC *fdc, unsigned drive_id, char *filename)
{
    fdc_mount_dskfile_ex(fdc, drive_id, filename, 0);
}

void fdc_mount_dskfile_keep_cfg(st_FDC *fdc, unsigned drive_id, char *filename)
{
    if (!filename || filename[0] == 0x00)
        return;
    fdc_mount_dskfile_ex(fdc, drive_id, filename, FDC_MOUNT_KEEP_CFG);
}

unsigned fdc_drive_mount_attrs(const st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    const st_FDDrive *drv = &fdc->drive[drive_id];
    return (drv->cfg_keep ? FDC_MOUNT_KEEP_CFG : 0u) | (drv->force_discard ? FDC_MOUNT_DISCARD : 0u)
           | (drv->replay_protect ? FDC_MOUNT_REPLAY_PROTECT : 0u);
}

void fdc_drive_reopen(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES || !fdc->drive[drive_id].mounted)
        return;
    /* Kopie: nové otevření přepisuje `filename` mechaniky. */
    char *pathdup = g_strdup(fdc->drive[drive_id].filename);
    fdc_mount_dskfile_ex(fdc, drive_id, pathdup, fdc_drive_mount_attrs(fdc, drive_id));
    g_free(pathdup);
}

void fdc_mount_dskfile_keep_cfg_discard(st_FDC *fdc, unsigned drive_id, char *filename)
{
    if (!filename || filename[0] == 0x00)
        return;
    fdc_mount_dskfile_ex(fdc, drive_id, filename, FDC_MOUNT_KEEP_CFG | FDC_MOUNT_DISCARD);
}

int fdc_drive_set_discard(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->mounted || !drv->handler_valid)
        return 0;
    /* DISCARD je od teď atribut mechaniky: nové otevření ho zachová */
    if (drv->storage_mode == FDC_STORAGE_DISCARD)
    {
        drv->force_discard = 1;
        return 1;
    }
    if (drv->storage_mode == FDC_STORAGE_CACHED)
    {
        /* změny z doby před přepnutím patří do souboru */
        (void)fdc_sync_drive(fdc, drive_id);
        drv->storage_mode = FDC_STORAGE_DISCARD;
        drv->force_discard = 1;
        return 1;
    }
    size_t size = 0;
    uint8_t *data = fdc_drive_copy_image(fdc, drive_id, &size);
    if (!data)
        return 0;
    generic_driver_close(&drv->handler);
    st_HANDLER *h = generic_driver_open_memory(&drv->handler, &g_memory_driver_static, (uint32_t)size);
    if ((h == NULL) || (g_memory_driver_static.err != GENERIC_DRIVER_ERROR_NONE) || (drv->handler.err != HANDLER_ERROR_NONE))
    {
        fprintf(stderr, "%s(%d): cannot copy DSK image '%s' into memory\n", __FILE__, __LINE__, drv->filename);
        g_free(data);
        drv->handler_valid = 0;
        fdc_drive_close(fdc, drive_id);
        ui_fdc_set_dsk(drive_id, drv->filename);
        return 0;
    }
    memcpy(drv->handler.spec.memspec.ptr, data, size);
    g_free(data);
    generic_driver_set_handler_readonly_status(&drv->handler, drv->readonly);
    drv->storage_mode = FDC_STORAGE_DISCARD;
    drv->force_discard = 1;
    return 1;
}

uint8_t *fdc_drive_copy_image(st_FDC *fdc, unsigned drive_id, size_t *size)
{
    if (size)
        *size = 0;
    if (!fdc || drive_id >= FDC_NUM_DRIVES || !size)
        return NULL;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->mounted || !drv->handler_valid)
        return NULL;

    if (drv->handler.type == HANDLER_TYPE_MEMORY)
    {
        st_HANDLER_MEMSPC *ms = &drv->handler.spec.memspec;
        if (!ms->ptr || ms->size == 0)
            return NULL;
        *size = ms->size;
        return (uint8_t *)g_memdup2(ms->ptr, ms->size);
    }

    /* DIRECT: obsah je v souboru, zápisy jdou přes FILE* - nejdřív flush. */
    if (drv->handler.spec.filespec.fh)
        fflush(drv->handler.spec.filespec.fh);
    gchar *data = NULL;
    gsize len = 0;
    if (!g_file_get_contents(drv->filename, &data, &len, NULL) || len == 0)
    {
        g_free(data);
        return NULL;
    }
    *size = len;
    return (uint8_t *)data;
}

int fdc_mount_dsk_buffer(st_FDC *fdc, unsigned drive_id, const uint8_t *data, size_t size,
                         int readonly, const char *label)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES || !data || size == 0 || size > G_MAXUINT32)
        return EXIT_FAILURE;

    st_FDDrive *drv = &fdc->drive[drive_id];
    fdc_drive_close(fdc, drive_id);

    st_HANDLER *h = generic_driver_open_memory(&drv->handler, &g_memory_driver_static, (uint32_t)size);
    if ((h == NULL) || (g_memory_driver_static.err != GENERIC_DRIVER_ERROR_NONE) || (drv->handler.err != HANDLER_ERROR_NONE))
    {
        fprintf(stderr, "%s(%d): cannot allocate DSK image '%s' (%u B)\n", __FILE__, __LINE__,
                label ? label : "", (unsigned)size);
        return EXIT_FAILURE;
    }
    memcpy(drv->handler.spec.memspec.ptr, data, size);
    drv->handler_valid = 1;

    g_strlcpy(drv->filename, label ? label : "replay", sizeof(drv->filename));
    drv->storage_mode = FDC_STORAGE_DISCARD;
    drv->user_readonly = readonly ? 1 : 0;
    drv->fs_readonly = 0;
    drv->readonly = drv->user_readonly;
    generic_driver_set_handler_readonly_status(&drv->handler, drv->readonly);

    if (EXIT_SUCCESS != dsk_get_geometry(&drv->handler, &drv->geometry))
    {
        fprintf(stderr, "%s(%d): invalid DSK image '%s'\n", __FILE__, __LINE__, drv->filename);
        fdc_drive_close(fdc, drive_id);
        ui_fdc_set_dsk(drive_id, drv->filename);
        return EXIT_FAILURE;
    }
    drv->geometry_valid = 1;
    drv->mounted = 1;
    /* nové vložení z paměti (replay): dřívější souhlas se zahozením neplatí */
    fdc_drive_note_medium_change(fdc, drive_id);
    ui_fdc_set_dsk(drive_id, drv->filename);
    return EXIT_SUCCESS;
}

void fdc_umount_keep_cfg(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;
    fdc_drive_close(fdc, drive_id);
    ui_fdc_set_dsk(drive_id, fdc->drive[drive_id].filename);
}

void fdc_umount(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;

    fdc_drive_close(fdc, drive_id);
    /* Vyčisti INI klíč - umount se má persistovat (jinak by se při dalším
     * startu obraz znovu auto-mountnul z perzistentní cesty). */
    fdc_cfg_set_dskpath(fdc, drive_id, "");
    ui_fdc_set_dsk(drive_id, fdc->drive[drive_id].filename);
}

/* ------------------------------------------------------------------ */
/* Stejný obraz ve více mechanikách (kontrakt v fdc.h)                 */
/* ------------------------------------------------------------------ */

int fdc_drive_shared_readonly(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    const st_FDDrive *drv = &fdc->drive[drive_id];
    return (drv->file_backed && drv->shared_readonly) ? 1 : 0;
}

int fdc_drive_shared_with(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc_drive_shared_readonly(fdc, drive_id))
        return -1;
    const st_FDDrive *drv = &fdc->drive[drive_id];
    const int other = fdc_find_other_holder(fdc, drive_id, &drv->fileid, 1);
    if (other >= 0)
        return other;
    if (mediafile_writer_find(&drv->fileid, MEDIAFILE_SUBSYS_FDC))
        return FDC_SHARE_OTHER_MEDIUM;
    return fdc_find_other_holder(fdc, drive_id, &drv->fileid, 0);
}

int fdc_drive_write_blocker(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return -1;
    const st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->file_backed)
        return -1;
    return fdc_find_other_holder(fdc, drive_id, &drv->fileid, 1);
}

int fdc_drive_replay_protected(const st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    return fdc->drive[drive_id].replay_protect ? 1 : 0;
}

void fdc_drive_set_replay_protect(st_FDC *fdc, unsigned drive_id, int on)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;
    st_FDDrive *drv = &fdc->drive[drive_id];
    if (!drv->handler_valid || !drv->file_backed || (drv->replay_protect ? 1 : 0) == (on ? 1 : 0))
        return;
    /* Chráněná mechanika kopii neukládá: co čeká, uložit předem. Neúspěch
     * ochraně nebrání, změny zůstanou v kopii a uloží se po jejím zrušení. */
    if (on)
        (void)fdc_drive_flush_to_file(drv);
    drv->replay_protect = on ? 1 : 0;
    drv->readonly = (fdc_drive_own_readonly(drv) || drv->replay_protect) ? 1 : 0;
    generic_driver_set_handler_readonly_status(&drv->handler, drv->readonly);
}

int fdc_drive_set_write_protect(st_FDC *fdc, unsigned drive_id, int readonly, int *blocker)
{
    if (blocker)
        *blocker = -1;
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return -2;

    st_FDDrive *drv = &fdc->drive[drive_id];
    /* Chrání-li mechaniku jen přehrání záznamu, stačí tento důvod zrušit:
     * soubor drží jako zapisovatel celou dobu, není co převzít ani otevírat. */
    if (!readonly && drv->replay_protect && !fdc_drive_own_readonly(drv))
    {
        fdc_cfg_set_readonly(fdc, drive_id, 0);
        fdc_drive_set_replay_protect(fdc, drive_id, 0);
        return 0;
    }
    if (!readonly)
    {
        int other = fdc_drive_write_blocker(fdc, drive_id);
        if (other >= 0)
        {
            if (blocker)
                *blocker = other;
            fprintf(stderr, "fdc: FDD %d stays write-protected, the image '%s' is also inserted in FDD %d, which may write to it\n",
                    FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename, other);
            return -1;
        }
        /* Soubor zapisuje jiné médium (RAM disk, Quick Disk; E25b H3): volba
         * se odmítne celá, INI ani mechanika se nemění. */
        const char *media_writer = (drv->mounted && drv->file_backed)
                                       ? mediafile_writer_find(&drv->fileid, MEDIAFILE_SUBSYS_FDC)
                                       : NULL;
        if (media_writer)
        {
            fprintf(stderr, "fdc: FDD %d stays write-protected, the image '%s' is written by %s\n",
                    FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename, media_writer);
            return -3;
        }
    }

    if (!drv->mounted)
    {
        fdc_cfg_set_readonly(fdc, drive_id, readonly ? 1 : 0);
        return 0;
    }

    /* Převzetí zápisu ze souboru (E26b R3, E26c S4): nové otevření čte
     * soubor `filename`, který po snapshotu záznamu vstupů může označovat
     * jiný soubor, než ze kterého byl obraz načten; mechanika by pak začala
     * zapisovat do cizího obrazu. Odmítne se celé. Zapnutí ochrany do
     * souboru nezapisuje, kontrola cíle se ho netýká; obraz z paměti
     * řeší podmínka níž. */
    if (!readonly && drv->file_backed && !fdc_drive_filename_is_loaded_file(drv))
    {
        fprintf(stderr, "fdc: FDD %d refers to '%s', not the file the image was loaded from; protection not changed\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename);
        return -4;
    }

    /* Obraz z paměti (`file_backed == 0`, přehrání vstupů) soubor nemá,
     * `filename` je jen jmenovka: nové otevření by ho nenačetlo, nebo by
     * načetlo jiný soubor téhož jména. Nezmění se nic (E26c S4). */
    if (!drv->file_backed)
    {
        fprintf(stderr, "fdc: FDD %d: the image '%s' was not loaded from a file and cannot be opened again; protection not changed\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename);
        return -5;
    }

    /* Uložení předem (E26c): nové otevření mechaniku zavře a zavření
     * kopii se změnami (CACHED) ukládá; selhání by tam jen ohlásilo
     * a změny zahodilo. Proto se uloží tady a při neúspěchu se nezmění
     * nic. */
    if (!fdc_drive_flush_to_file(drv))
    {
        fprintf(stderr, "fdc: FDD %d: the image '%s' could not be saved; protection not changed\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename);
        return -6;
    }

    /* Nové otevření předem (E26c S1): když soubor nejde otevřít (smazaný
     * soubor), nezmění se nic a mechanika obraz drží dál. */
    FILE *probe = g_fopen(drv->filename, "rb");
    if (!probe)
    {
        fprintf(stderr, "fdc: FDD %d: the image '%s' cannot be opened again; protection not changed\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename);
        return -5;
    }
    fclose(probe);

    /* Převzetí v DIRECT (E27 N18, jako Quick Disk): mechanika bez ochrany
     * zapisuje přímo do souboru, nové otevření by soubor, který pro zápis
     * otevřít nejde, otevřelo jen pro čtení. Zrušení ochrany se pak odmítne
     * a nezmění nic. Mechaniku chráněnou souborem jen pro čtení
     * (`fs_readonly`, zjištěno při vložení) zrušení ochrany uživatele
     * nepřebírá: volba se uloží a nové otevření ji nechá chráněnou souborem
     * (E27b T1, jako CACHED). */
    if (!readonly && drv->storage_mode == FDC_STORAGE_DIRECT && !drv->fs_readonly)
    {
        FILE *wprobe = g_fopen(drv->filename, "r+b");
        if (!wprobe)
        {
            fprintf(stderr, "fdc: FDD %d: the image '%s' cannot be opened for writing; protection not changed\n",
                    FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), drv->filename);
            return -7;
        }
        fclose(wprobe);
    }

    /* Vypnutí ruší i ochranu kvůli sdílení: nové otevření téhož obrazu ji
     * jinak zachovává (fdc_mount_dskfile()). */
    const int prev_cfg = fdc_cfg_get_readonly(fdc, drive_id) ? 1 : 0;
    if (!readonly)
    {
        drv->shared_readonly = 0;
        drv->replay_protect = 0;
    }

    /* Nové otevření bere ochranu z INI (fdc_mount_dskfile_ex()), proto se
     * volba zapíše před ním. Když otevření přesto selže (obraz nejde
     * přečíst), vrátí se předchozí volba a cesta v INI zůstane
     * (FDC_MOUNT_INI_KEEP_ON_FAIL; E26b R4, E26c S1). Kopie jména: nové
     * otevření `filename` mechaniky přepisuje a neúspěch ho maže. */
    char *pathdup = g_strdup(drv->filename);
    fdc_cfg_set_readonly(fdc, drive_id, readonly ? 1 : 0);
    fdc_mount_dskfile_ex(fdc, drive_id, pathdup, fdc_drive_mount_attrs(fdc, drive_id) | FDC_MOUNT_INI_KEEP_ON_FAIL);
    int rc = 0;
    if (!drv->mounted)
    {
        fdc_cfg_set_readonly(fdc, drive_id, prev_cfg);
        fprintf(stderr, "fdc: FDD %d: the image '%s' cannot be opened again\n",
                FDC_GLOBAL_DRIVE_NO(fdc->index, drive_id), pathdup);
        rc = -5;
    }
    g_free(pathdup);
    return rc;
}

int fdc_drive_take_share_notice(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return -1;
    st_FDDrive *drv = &fdc->drive[drive_id];
    int other = drv->share_notice - 1;
    drv->share_notice = 0;
    return other;
}

void fdc_enforce_single_writer(void)
{
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++)
    {
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++)
        {
            st_FDDrive *drv = &g_fdc[f].drive[n];
            if (!drv->handler_valid || !drv->file_backed)
                continue;
            int protect = drv->shared_readonly;
            if (!protect && !fdc_drive_own_readonly(drv))
            {
                /* Zápis si nechává první v pořadí: hledá se dřívější
                 * mechanika se zápisem na tentýž soubor. */
                int other = fdc_find_other_holder(&g_fdc[f], n, &drv->fileid, 1);
                protect = (other >= 0 && other < FDC_GLOBAL_DRIVE_NO(f, n)) ? 1 : 0;
            }
            if (!protect)
                continue;
            drv->shared_readonly = 1;
            drv->readonly = 1;
            generic_driver_set_handler_readonly_status(&drv->handler, 1);
        }
    }
}

/**
 * @brief Callback file chooseru po výběru DSK obrazu.
 *
 * Předaný `user_data` je drive_id zabalený přes `GINT_TO_POINTER`.
 * Běží v UI vlákně (file chooser při renderu), proto mount jen zařadí
 * (fdc_request_mount()); kontrolu připojení řadiče a délky cesty a samotný
 * fdc_mount_dskfile() provede emu vlákno.
 *
 * @note user_data nese zabalený identifikátor `(fdc_index << 8) | drive_id`
 *       (viz fdc_ui_mount) - callback tak ví, do které instance FDC a
 *       mechaniky mountovat.
 */
static void fdc_ui_mount_cb(baseui_fchooser_t *fch)
{
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
        return;
    };

    int packed = GPOINTER_TO_INT(fch->user_data);
    unsigned fdc_index = ((unsigned)packed >> 8) & 0xFF;
    unsigned drive_id = (unsigned)packed & 0xFF;
    if (fdc_index >= FDC_INSTANCE_COUNT)
    {
        baseui_filechooser_destroy(fch);
        return;
    }
    if (fch->state != BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        /* Cancel / zavření dialogu bez výběru - mount necháváme BEZE ZMĚNY
         * (dřív se zde volal umount, takže Cancel omylem odmountoval
         * stávající obraz). */
        baseui_filechooser_destroy(fch);
        return;
    };

    const char *filename = fch->selected_filePathName;
    if (filename && strlen(filename) >= sizeof(g_fdc[fdc_index].drive[drive_id].filename))
    {
        baseui_show_message(0, "Sorry, filepath is too big (%d).", (int)strlen(filename));
    }
    else if (filename)
    {
        fdc_request_mount(fdc_index, drive_id, filename);
    };

    baseui_filechooser_destroy(fch);

    emulator_measuring_frame_timing_reset();
}

void fdc_ui_mount(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return;

    if (!fdc->connected)
    {
        baseui_show_message(0, "Can't mount DSK image into FDC%u FD%d, because the FD controller is not connected.", fdc->index, drive_id);
        return;
    };

    GString *str = g_string_new(NULL);
    g_string_append_printf(str, _("Select DSK image file for FDC%u drive FD%d"), fdc->index, drive_id);
    /* user_data nese zabalený (fdc_index << 8) | drive_id - callback tak ví,
     * do které instance FDC mountovat (jinak má jen drive_id). */
    int packed = (int)((fdc->index << 8) | drive_id);
    baseui_fchooser_t *fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_DSK, str->str, ".dsk", NULL, NULL, fdc->drive[drive_id].filename, fdc_ui_mount_cb, GINT_TO_POINTER(packed));
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    };
    g_string_free(str, TRUE);
}

const char *fdc_get_dsk_filepath(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return NULL;
    return fdc->drive[drive_id].filename;
}

int fdc_test_drive_id_mounted(st_FDC *fdc, unsigned drive_id)
{
    if (!fdc || drive_id >= FDC_NUM_DRIVES)
        return 0;
    return (int)fdc->drive[drive_id].mounted;
}

/* ------------------------------------------------------------------ */
/* UI callback fallback (no-op stub)                                   */
/* ------------------------------------------------------------------ */

/**
 * @brief Default UI hook - no-op stub.
 *
 * Volání `ui_fdc_set_dsk` je interně používáno implementací při
 * mount/umount jako notifikace UI. Pokud aplikace nemá UI vrstvu
 * registrující vlastní symbol, použije se tento weak fallback.
 */
__attribute__((weak)) void ui_fdc_set_dsk(unsigned drive_id, char *dsk_filename)
{
    (void)drive_id;
    (void)dsk_filename;
}
