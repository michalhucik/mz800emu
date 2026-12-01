/*
 * File:   joy.h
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

#ifndef JOY_H
#define JOY_H

#include "main.h"
#include <stdint.h>
#include <stdbool.h>

typedef enum en_JOY_STATEBIT
{
    JOY_STATEBIT_UP = 0,
    JOY_STATEBIT_DOWN = 1,
    JOY_STATEBIT_LEFT = 2,
    JOY_STATEBIT_RIGHT = 3,
    JOY_STATEBIT_TRIG1 = 4,
    JOY_STATEBIT_TRIG2 = 5,
} en_JOY_STATEBIT;

typedef enum en_JOY_DEVID
{
    JOY_DEVID_0 = 0,
    JOY_DEVID_1,
    JOY_DEVID_COUNT
} en_JOY_DEVID;

typedef enum en_JOY_TYPE
{
    JOY_TYPE_NONE = 0,
    JOY_TYPE_NUM_KEYPAD,
    JOY_TYPE_JOYSTICK,
} en_JOY_TYPE;

/**
 * @brief Jeden port joysticku.
 *
 * Co program na portu přečte, skládá joy_read_byte(): zdroj podle typu
 * (`state`, u typu JOYSTICK `g_joy.host_read`) s vynulovanými bity
 * `mcp_press`. Bity jsou en_JOY_STATEBIT; ve `state` 0 = aktivní a 0FFh =
 * klid, v `mcp_press` naopak 1 = stisknuto, takže nulová (nenastavená)
 * hodnota znamená klid z MCP.
 *
 * @invariant `mcp_press` je 0, pokud zrovna neběží sekvence MCP
 *            `input_send_joystick` (hid_keymap_joystick_set()).
 * @note Přístup jen z emu vlákna.
 */
typedef struct st_JOY_DEV
{
    en_JOY_DEVID id;     /**< Číslo portu. */
    en_JOY_TYPE type;    /**< Typ zařízení na portu (INI `JOY/joyN_type`). */
    uint8_t state;       /**< Stav z numerické klávesnice, ze záznamu vstupů (vzorek SDL u typu JOYSTICK) nebo z přehrávání. */
    uint8_t mcp_press;   /**< Bity stisknuté přes MCP (sekvence input_send_joystick, 1 = stisk); platí pro každý typ portu. */
} st_JOY_DEV;

/**
 * @brief Čtení hostitelského joysticku (typ JOY_TYPE_JOYSTICK).
 * @param joy_devid Port.
 * @return Stav portu (bity en_JOY_STATEBIT, 0 = aktivní, 0FFh = nic).
 */
typedef uint8_t (*joy_host_read_fn)(en_JOY_DEVID joy_devid);

/**
 * @brief Stav joysticků (globální g_joy).
 *
 * `host_read` určuje, odkud joy_read_byte() bere stav portu typu
 * JOY_TYPE_JOYSTICK: výchozí je živé čtení hostitele (`host_scan`) při
 * každém IN, po dobu záznamu a přehrání vstupů (joy_host_latch()) vrací
 * `dev[].state`, který replay jednou za snímek naplní. Přepnutím ukazatele
 * se čtení IN nevětví podle režimu. `host_scan` je živý zdroj (SDL); unit
 * testy ho mohou nahradit vlastní funkcí.
 *
 * Zadržení vstupu (joy_host_hold()): dokud ho UI drží (otevřené overlay
 * menu), vrací joy_host_scan() klid (0FFh) místo živého stavu, takže stroj
 * ani záznam vstupů hostitelský joystick nevidí. Joystick z numerické
 * klávesnice jde přes sken klávesnice a do klidu ho uvádí UI klidovým
 * skenem (replay_host_keyboard_submit() s číslem portu z
 * joy_num_keypad_dev()).
 *
 * @invariant `host_read` a `host_scan` nejsou NULL (nastaví je joy_init()).
 * @note Přístup z emu vlákna (IN, bod hranice snímku replay); UI vlákno
 *       nezapisuje nic: stav joysticku z numerické klávesnice předává přes
 *       replay_host_keyboard_submit() a zapíše ho emu vlákno.
 */
typedef struct st_JOY
{
    st_JOY_DEV dev[JOY_DEVID_COUNT];
    joy_host_read_fn host_read; /**< Zdroj stavu portu typu JOYSTICK pro joy_read_byte(). */
    joy_host_read_fn host_scan; /**< Živé čtení hostitele (výchozí iface_joy_scan, v testech náhrada). */
    bool latched;               /**< true = záznam nebo přehrání vstupů (joy_host_latch()): i port typu NONE vrací `state`. */
} st_JOY;

extern st_JOY g_joy;

/** @brief Uvede port do klidu (`state` = 0FFh, `mcp_press` = 0). */
#define joy_reset_dev_state(joy_devid)          \
    {                                           \
        g_joy.dev[joy_devid].state = 0xff;      \
        g_joy.dev[joy_devid].mcp_press = 0x00;  \
    }

#define JOY_STATEBIT_RESET(state, bit) \
    {                                  \
        state &= ~(1 << bit);          \
    }

#ifdef __cplusplus
extern "C"
{
#endif
    extern void joy_init(void);

    /**
     * @brief Stav portu joysticku, jak ho vidí program (bity 0 až 5).
     *
     * Zdroj podle typu portu: NONE = klid 0FFh (při záznamu nebo přehrání
     * vstupů `state`), NUM_KEYPAD = `state`, JOYSTICK = `g_joy.host_read`
     * (živé SDL nebo vzorek snímku). Bity stisknuté přes MCP (`mcp_press`)
     * se ve výsledku vynulují, takže `input_send_joystick` dojde k programu při každém
     * typu portu a s hostitelským joystickem se sčítá. Bity 6 a 7 doplňuje
     * volající podle sběrnice (MZ-800: mz800_iorq.c).
     *
     * @param joy_devid Port.
     * @return Stav (en_JOY_STATEBIT, 0 = aktivní, 0FFh = klid).
     * @note Emu vlákno. Bez vedlejších efektů.
     */
    extern uint8_t joy_read_byte(en_JOY_DEVID joy_devid);

    /**
     * @brief Živý stav hostitelského joysticku (`g_joy.host_scan`, výchozí
     *        SDL), bez ohledu na joy_host_latch().
     *
     * @param joy_devid Port.
     * @return Stav (0FFh = nic nebo build bez joysticku).
     * @note Volá emu vlákno (jako IN), stejně jako dřívější přímé čtení.
     */
    extern uint8_t joy_host_scan(en_JOY_DEVID joy_devid);

    /**
     * @brief Živý stav hostitelského joysticku bez ohledu na zadržení vstupu.
     *
     * Jako joy_host_scan(), ale joy_host_hold() ho neovlivní. Slouží UI ke
     * zjištění, zda je joystick po zavření overlay menu v klidu.
     *
     * @param joy_devid Port.
     * @return Stav (0FFh = nic nebo build bez joysticku).
     * @note Volá UI vlákno; výchozí zdroj iface_joy_scan() je pro obě vlákna
     *       bezpečný (zámek zařízení jen zkouší).
     */
    extern uint8_t joy_host_scan_raw(en_JOY_DEVID joy_devid);

    /**
     * @brief Zadrží nebo uvolní vstup hostitelského joysticku pro emulovaný stroj.
     *
     * Při zadržení vrací joy_host_scan() klid (0FFh): port typu JOYSTICK čte
     * klid při každém IN a záznam vstupů zapíše klid stejnou cestou jako
     * živý stav (vzorek na hranici snímku). Přehrávání vstupů hostitelský
     * joystick nečte vůbec, zadržení se ho netýká.
     *
     * @param hold true = zadržet, false = uvolnit.
     * @note Volá UI vlákno; příznak je atomický (emu vlákno ho čte bez
     *       zámku, jedno čtení na sken).
     */
    extern void joy_host_hold(bool hold);

    /**
     * @brief Je vstup hostitelského joysticku zadržený (joy_host_hold())?
     * @return true = joy_host_scan() vrací klid.
     * @note Libovolné vlákno.
     */
    extern bool joy_host_is_held(void);

    /**
     * @brief Port joysticku emulovaného na numerické klávesnici.
     *
     * Stejný výběr jako sken klávesnice (iface_keyboard_full_scan()): první
     * port typu JOY_TYPE_NUM_KEYPAD.
     *
     * @return Index portu, nebo -1, když žádný port typ NUM_KEYPAD nemá.
     * @note Čte jen typ portu (mění ho emu vlákno při zásahu z GUI); UI
     *       vlákno ho čte stejně jako sken klávesnice.
     */
    extern int joy_num_keypad_dev(void);

    /**
     * @brief Přepne zdroj stavu portů typu JOYSTICK.
     *
     * @param latched true = joy_read_byte() vrací `g_joy.dev[].state`
     *                (záznam a přehrání vstupů: stav plní replay jednou za
     *                snímek; platí i pro port typu NONE, `g_joy.latched`),
     *                false = živé čtení SDL při každém IN (výchozí).
     * @note Typ portu (INI) se nemění. Volá emu vlákno.
     */
    extern void joy_host_latch(bool latched);
#ifdef __cplusplus
}
#endif

#endif /* JOY_H */
