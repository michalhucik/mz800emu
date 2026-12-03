/*
 * File:   rom.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 22. února 2016, 18:30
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

#ifndef ROM_H
#define ROM_H

#include <stdbool.h>
#include <stdint.h>
#include "rom_config.h"

#define ROM_SIZE_0000 0x1000
#define ROM_SIZE_CGROM 0x1000
#define ROM_SIZE_E000 0x2000

#define ROM_SIZE_TOTAL ROM_SIZE_0000 + ROM_SIZE_CGROM + ROM_SIZE_E000

typedef enum en_ROM_BOOL
{
    ROM_BOOL_NO = 0,
    ROM_BOOL_YES = 1
} en_ROM_BOOL;

typedef enum en_ROM_CMTHACK
{
    ROM_CMTHACK_DISABLED = 0,
    ROM_CMTHACK_DEFAULT,
    ROM_CMTHACK_CUSTOM
} en_ROM_CMTHACK;

typedef struct st_ROM_AREA
{
    uint8_t mz700rom[ROM_SIZE_0000];
    uint8_t cgrom[ROM_SIZE_CGROM];
    uint8_t mz800rom[ROM_SIZE_E000];
} st_ROM_AREA;

/**
 * @brief Nainstalovaná ROM: řádek konfigurace, ukazatele na zdrojová data, nastavení a buffery uživatelské ROM.
 *
 * CG-ROM je v emulátoru dvakrát: kopie v `g_memory.ROM[ROM_SIZE_0000 ..]` (čte procesor,
 * debugger, otisk stroje) a ukazatel `cgrom` (čtou vykreslovače MZ-700 a MZ-1500 a karta
 * PCG-700). Úprava CG-ROM za běhu (rom_cgrom_write()) jde do bufferu `cgrom_edit`; zdrojová
 * data (vestavěná pole, buffery uživatelské ROM) se nikdy nemění.
 *
 * Invarianty CG-ROM (platí po instalaci ROM a po každém rom_cgrom_write() a rom_cgrom_revert()):
 * - **I1**: `memcmp(cgrom, &g_memory.ROM[ROM_SIZE_0000], ROM_SIZE_CGROM) == 0`;
 * - **I2**: `cgrom` je buď `cgrom_orig` (neupraveno), nebo `cgrom_edit` (upraveno); je-li
 *   `cgrom_edit`, liší se jeho obsah od `*cgrom_orig` aspoň v jednom bajtu;
 * - **I3**: obsah, na který míří `cgrom_orig`, zápis do CG-ROM nikdy nezmění.
 *
 * @par Vlákna
 * Mění se jen ve vlákně emulace pod device_state_lock() (instalace ROM, zápis CG-ROM)
 * nebo při inicializaci; jiná vlákna čtou jen pod device_state_lock().
 */
typedef struct st_ROM
{
    st_ROM_CONFIG_ROW *rom_cfg;
    uint8_t *mz700rom;
    uint8_t *cgrom;             /**< CG-ROM, kterou čtou vykreslovače a PCG-700: `cgrom_orig`, nebo `cgrom_edit` (I2) */
    uint8_t *cgrom_orig;        /**< CG-ROM, jak ji dala naposledy nainstalovaná ROM (vestavěné pole nebo buffer uživatelské ROM); nikdy `cgrom_edit`; nastavuje jen instalace ROM */
    uint8_t cgrom_edit[ROM_SIZE_CGROM]; /**< upravená CG-ROM; platná jen když `cgrom == cgrom_edit` */
    uint8_t *mz800rom;
    en_ROM_BOOL user_defined_allinone;
    char *user_defined_allinone_fp;
    char *user_defined_mz700_fp;
    char *user_defined_cgrom_fp;
    char *user_defined_mz800_fp;
    en_ROM_CMTHACK user_defined_cmthack_type;
    en_ROM_BOOL user_defined_cmthack_allinone;
    char *user_defined_cmthack_allinone_fp;
    char *user_defined_cmthack_mz700_fp;
    char *user_defined_cmthack_cgrom_fp;
    char *user_defined_cmthack_mz800_fp;
    st_ROM_AREA rom_user_defined;
    st_ROM_AREA rom_user_defined_cmthack;
    en_ROM_BOOL user_defined_rom_loaded;
} st_ROM;

extern st_ROM g_rom;

#define TEST_ROM_CMTHACK_INCOMP ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_CMTHACK_INCOMP)
#define TEST_ROM_USER_DEFINED ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_USER_DEFINED)

#define ROM_TEST_CURRENT(row_ptr) (g_rom.rom_cfg == (row_ptr))

#ifdef __cplusplus
extern "C"
{
#endif

    void rom_init(void);
    /**
     * @brief Nainstaluje ROM podle řádku konfigurace a znovu použije patch CMT hacku.
     *
     * Přepíše g_memory.ROM (včetně CG-ROM) a g_rom.rom_cfg; uživatelskou ROM
     * načte ze souborů, pokud ještě není načtená. Při chybě uživatelské ROM
     * nainstaluje výchozí ROM.
     *
     * Nakonec ohlásí změnu zařízením devbus (devbus_rom_changed(); bez
     * inicializovaného devbus nic).
     *
     * Vedlejší účinky na CMT hack: ROM bez podpory hacku (příznak
     * ROM_CONFIG_FLAG_CMTHACK_INCOMP, uživatelská ROM s Disabled CMT Hack
     * Patch) zapnutý hack vypne a zapomene jeho stav nad páskou
     * (cmthack_tape_state_clear()); vypnutí nad dřív vybranou uživatelskou
     * ROM s variantou Custom ji při tom ještě jednou přeinstaluje (vnořené
     * rom_reinstall() z cmthack_mzarch_load_rom_patch()). Se zapnutým hackem
     * a ROM, která ho podporuje, dá znovu patch (cmthack_reinstall_rom_patch();
     * u předdefinované ROM a uživatelské Default zapíše patch do paměti
     * a zastaví kazetu cmt_stop(); u Custom je hack už v nainstalované ROM
     * pro CMT hack).
     *
     * Instalace zahodí úpravu CG-ROM z rom_cgrom_write(): `g_rom.cgrom` a `g_rom.cgrom_orig`
     * pak míří na CG-ROM nové ROM a do `g_memory.ROM` se zkopíruje ona.
     *
     * @param row Řádek g_rom_config->roms; NULL = výchozí ROM.
     * @pre Emu vlákno (zásah z GUI přes rom_request.h) nebo inicializace.
     * @post Je-li nová ROM bez podpory hacku, !CMTHACK_TEST_IS_INSTALLED;
     *       jinak zůstane stav hacku i jeho stav nad páskou jako před voláním.
     *       Do paměti ROM jdou jen načtená data (soubor uživatelské ROM, u
     *       Custom se zapnutým hackem soubor ROM pro CMT hack).
     */
    void rom_reinstall(st_ROM_CONFIG_ROW *row);
    int rom_user_defined_check_filepath(char **filepath, en_ROM_BOOL clear);
    int rom_user_defined_check_size(char **filepath, uint32_t size, en_ROM_BOOL clear);
    void rom_set_user_defined_filepath(char **dst, char *src);
    int rom_user_defined_rom_area_load(st_ROM_AREA *dst, en_ROM_BOOL allinone, char *allinone_fp, char *mz700_fp, char *cgrom_fp, char *mz800_fp);

    /**
     * @brief Zapíše bajty do CG-ROM běžícího stroje: do obou kopií najednou (I1), zdrojová data nechá netknutá (I3).
     *
     * První změna zkopíruje současnou CG-ROM do `g_rom.cgrom_edit` a přepne na něj ukazatel
     * `g_rom.cgrom` (až po naplnění bufferu). Zápis, po kterém se obsah shoduje s původní
     * CG-ROM (`*g_rom.cgrom_orig`), ukazatel vrátí na `cgrom_orig` (I2). Tytéž bajty jdou do
     * `g_memory.ROM[ROM_SIZE_0000 + offset ..]`. Nakonec devbus_rom_changed() (PCG-700 si
     * přestaví efektivní generátor). Obraz nepřekresluje (věc volajícího).
     *
     * Bajty jsou v pořadí emulátoru (levý bod znaku v bitu 0), jako `g_memory.ROM`.
     *
     * @param offset Offset v CG-ROM (0 až ROM_SIZE_CGROM - 1).
     * @param data   Bajty; nesmí být NULL.
     * @param len    Počet bajtů; 1 až ROM_SIZE_CGROM - offset.
     * @return @p len; -1 = @p data NULL, @p len 0, nebo `offset + len > ROM_SIZE_CGROM`
     *         (nic se nezmění).
     * @pre Vlákno emulace mezi instrukcemi (příkaz debuggeru, načtení snapshotu), nebo test bez
     *      vlákna emulace. ROM je nainstalovaná (`g_rom.cgrom_orig` platí).
     * @post I1 a I2 platí. Zámek device_state_lock() si funkce vezme sama, když ho volající
     *       nedrží; držený zámek nechá držený.
     */
    int rom_cgrom_write(uint32_t offset, const uint8_t *data, uint32_t len);

    /**
     * @brief Zahodí úpravu CG-ROM: `g_rom.cgrom = g_rom.cgrom_orig`, kopie do `g_memory.ROM`, devbus_rom_changed().
     *
     * Neupravená CG-ROM (rom_cgrom_is_modified() == false) = nic se neděje (ani
     * devbus_rom_changed()), ani když `g_rom.cgrom` ukazuje jinam než na `cgrom_orig`.
     *
     * @pre Jako rom_cgrom_write().
     * @post `!rom_cgrom_is_modified()`, I1.
     */
    void rom_cgrom_revert(void);

    /**
     * @brief Je CG-ROM upravená (`g_rom.cgrom == g_rom.cgrom_edit`)?
     * @return true = upravená (podle I2 se liší od původní aspoň v jednom bajtu).
     * @pre Vlákno emulace, test, nebo jiné vlákno pod device_state_lock().
     */
    bool rom_cgrom_is_modified(void);

    /**
     * @brief Zkopíruje původní CG-ROM nainstalované ROM (`*g_rom.cgrom_orig`).
     * @param[out] out ROM_SIZE_CGROM bajtů v pořadí emulátoru.
     * @pre Vlákno emulace, test, nebo jiné vlákno pod device_state_lock(). ROM je nainstalovaná.
     */
    void rom_cgrom_original_copy(uint8_t out[ROM_SIZE_CGROM]);

    /**
     * @brief Zkopíruje zdroj dolní a horní ROM nainstalované ROM (bez patche CMT hacku).
     *
     * Dolní ROM z `g_rom.mz700rom` (patch CMT hacku je jen v `g_memory.ROM`), horní z
     * `g_rom.mz800rom`; ROM bez horní části (`mz800rom == NULL`) dá samé 0FFh, jako je
     * v `g_memory.ROM` po instalaci.
     *
     * @param[out] lower ROM_SIZE_0000 bajtů.
     * @param[out] upper ROM_SIZE_E000 bajtů.
     * @pre Jako rom_cgrom_original_copy().
     */
    void rom_monitor_copy(uint8_t lower[ROM_SIZE_0000], uint8_t upper[ROM_SIZE_E000]);

#ifdef __cplusplus
}
#endif

#endif /* ROM_H */
