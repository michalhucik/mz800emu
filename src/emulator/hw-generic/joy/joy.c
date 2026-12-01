/* 
 * File:   joy.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 1. února 2018, 9:20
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

#include "main.h"
#include <stdlib.h>
#include <glib.h>

#include "mzarch/mzarch.h"
#include "joy.h"
#include "cfgmain.h"

#if HAVE_JOY
#include "iface/iface_joy.h"
#else
#define iface_joy_open_configured_joyid(x) (EXIT_FAILURE)
#define iface_joy_scan(x) (0xff)
#endif


st_JOY g_joy;


/** @brief Výchozí živý zdroj: SDL přes iface_joy (bez joysticku 0FFh). */
static uint8_t joy_host_scan_sdl ( en_JOY_DEVID joy_devid ) {
    return iface_joy_scan ( joy_devid );
}


/**
 * @brief Zadržení vstupu hostitelského joysticku (joy_host_hold()); atomicky.
 *
 * Zapisuje UI vlákno, čte emu vlákno v joy_host_scan().
 */
static gint s_host_hold = 0;


uint8_t joy_host_scan ( en_JOY_DEVID joy_devid ) {
    if ( g_atomic_int_get ( &s_host_hold ) ) return 0xff;
    return g_joy.host_scan ( joy_devid );
}


uint8_t joy_host_scan_raw ( en_JOY_DEVID joy_devid ) {
    return g_joy.host_scan ( joy_devid );
}


void joy_host_hold ( bool hold ) {
    g_atomic_int_set ( &s_host_hold, hold ? 1 : 0 );
}


bool joy_host_is_held ( void ) {
    return g_atomic_int_get ( &s_host_hold ) != 0;
}


int joy_num_keypad_dev ( void ) {
    for ( int d = 0; d < JOY_DEVID_COUNT; d++ ) {
        if ( g_joy.dev[d].type == JOY_TYPE_NUM_KEYPAD ) return d;
    };
    return -1;
}


/** @brief Zdroj portu typu JOYSTICK při joy_host_latch(true): stav naplněný replay. */
static uint8_t joy_host_read_latched ( en_JOY_DEVID joy_devid ) {
    return g_joy.dev[joy_devid].state;
}


void joy_host_latch ( bool latched ) {
    g_joy.host_read = latched ? joy_host_read_latched : joy_host_scan;
    g_joy.latched = latched;
}

static void joy_propagatecfg_type ( void *e, void *data ) {
    st_JOY_DEV *joydev = (st_JOY_DEV *) data;
    joydev->type = cfgelement_get_keyword_value ( (CFGELM *) e );
    if ( joydev->type == JOY_TYPE_JOYSTICK ) {
        if ( EXIT_SUCCESS != iface_joy_open_configured_joyid ( joydev->id ) ) {
            g_warning("Joystick device JOY%d is not connected!", joydev->id);
            joydev->type = JOY_TYPE_NONE;
        };
    };
}


static void joy_type_config ( CFGMOD *cmod, en_JOY_DEVID joy_devid ) {
    CFGELM *elm;
    char element_name[] = "joyX_type";
    element_name[3] = '1' + joy_devid;
    elm = cfgmodule_register_new_element ( cmod, element_name, CFGENTYPE_KEYWORD, JOY_TYPE_NONE,
                                           JOY_TYPE_NONE, "NONE",
                                           JOY_TYPE_NUM_KEYPAD, "NUM_KEYPAD",
                                           JOY_TYPE_JOYSTICK, "JOYSTICK",
                                           -1 );

    cfgelement_set_propagate_cb ( elm, joy_propagatecfg_type, (void*) &g_joy.dev[joy_devid] );
    cfgelement_set_handlers ( elm, NULL, (void*) &g_joy.dev[joy_devid].type );
}


void joy_init ( void ) {
    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, "JOY" );
    en_JOY_DEVID joy_devid;
    g_joy.host_scan = joy_host_scan_sdl;
    g_joy.host_read = joy_host_scan;
    for ( joy_devid = 0; joy_devid < JOY_DEVID_COUNT; joy_devid++ ) {
        g_joy.dev[joy_devid].id = joy_devid;
        joy_type_config ( cmod, joy_devid );
        joy_reset_dev_state ( joy_devid );
    };
    cfgmodule_parse ( cmod );
    cfgmodule_propagate ( cmod );
}


uint8_t joy_read_byte ( en_JOY_DEVID joy_devid ) {
    const st_JOY_DEV *dev = &g_joy.dev[joy_devid];
    uint8_t base;

    if ( dev->type == JOY_TYPE_NONE ) {
        /* Bez zařízení klid; při přehrání vstupů stav ze záznamu (zachycuje
         * i to, co do portu vstříklo MCP). */
        base = g_joy.latched ? dev->state : 0xff;
    } else if ( dev->type == JOY_TYPE_JOYSTICK ) {
        /* Živé SDL, nebo při záznamu / přehrání vstupů stav ze snímku. */
        base = g_joy.host_read ( joy_devid );
    } else {
        base = dev->state;
    };

    /* Stisk z MCP platí pro každý typ portu (ve výsledku aktivní = 0). */
    return (uint8_t) ( base & (uint8_t) ~dev->mcp_press );
}
