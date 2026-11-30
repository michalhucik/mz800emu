/*
 * File:   mz1500_memory.h
 * Author: chaky
 *
 * Created on 15. června 2015, 17:34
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

/**
 * @file mz1500_memory.h
 * @brief Mapa paměti MZ-1500: příznaky g_memory.map a testy stavu mapy.
 *
 * Bity mapy, překryv okna 0D000h až 0EFFFh rovinou PCG nebo CG-ROM
 * (porty 0E5h a 0E6h) a jeho vztah k horní oblasti (porty 0E1h, 0E3h, 0E4h)
 * popisuje skupina "Příznaky mapy paměti MZ-1500" níže. Makra čtou globální
 * g_memory.map; volají se z vlákna emulace (nebo z vlákna, které drží stav
 * stroje zastavený).
 */

#ifndef MZ1500_MEMORY_H
#define MZ1500_MEMORY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @name Příznaky mapy paměti MZ-1500 (g_memory.map)
     *
     * Rozložení bitů v g_memory.map:
     *
     * | Bity | Jméno     | Význam |
     * |------|-----------|--------|
     * | 0    | ROM_0000  | monitorová ROM na 0000h až 0FFFh (jinak RAM) |
     * | 1    | ROM_UPPER | horní oblast: VRAM 0D000h, porty 0E000h až 0E008h, ROM 0E800h až 0FFFFh (jinak RAM) |
     * | 2-4  | SPEC      | překryv okna 0D000h až 0EFFFh: 0 = žádný, 1 = CG-ROM, 2 až 4 = rovina PCG 1 až 3 |
     *
     * Překryv SPEC je nezávislý na ROM_UPPER (změřeno na stroji 2026-11-30,
     * program mz1500_meas3, test 2):
     *
     * | Zápis                   | Účinek |
     * |-------------------------|--------|
     * | OUT (0E5h), v           | SPEC = (v & 3) + 1; ROM_UPPER se nemění |
     * | OUT (0E6h)              | SPEC = 0; ROM_UPPER se nemění |
     * | OUT (0E4h)              | ROM_0000 = ROM_UPPER = 1 a SPEC = 0 |
     * | OUT (0E1h), (0E3h)      | jen ROM_UPPER (0 / 1), SPEC se nemění; po OUT (0E6h) platí poslední z nich |
     * | OUT (0E0h), (0E2h)      | jen ROM_0000, SPEC se nemění |
     *
     * Co je vidět na sběrnici:
     *
     * | Oblast            | SPEC != 0 | SPEC = 0 |
     * |-------------------|-----------|----------|
     * | 0D000h až 0EFFFh  | rovina nebo CG-ROM bez ohledu na ROM_UPPER | podle ROM_UPPER (VRAM, porty a ROM, nebo RAM) |
     * | 0F000h až 0FFFFh  | nic, s ROM_UPPER i bez: čte se poslední bajt datové sběrnice (regDBUS_latch), zápis se zahodí | podle ROM_UPPER (ROM, nebo RAM) |
     *
     * Zdroj: měření na stroji 2026-11-30 (program mz1500_meas3, test 2): po
     * OUT 0E1h, 0E5h, 0E6h je zpět RAM (BASIC MZ-5Z001 tam má zásobník),
     * 0E0h až 0E3h překryv neruší, 0E4h a 0E6h ano; při překryvu se na
     * 0F000h čte poslední bajt sběrnice (testy 1 a 2) a zápis se ztratí.
     * @{
     */
#define MEMORY_MZ1500_MAP_FLAG_ROM_0000  (1 << 0)  /**< Monitorová ROM na 0000h až 0FFFh. */
#define MEMORY_MZ1500_MAP_FLAG_ROM_UPPER (1 << 1)  /**< Horní oblast (VRAM, porty, horní ROM) na 0D000h až 0FFFFh. */

#define MEMORY_MZ1500_FLAG_SPEC_BITPOS    2                                         /**< Nejnižší bit pole SPEC. */
#define MEMORY_MZ1500_MAP_D000_MASK       (7 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Maska pole SPEC (překryv). */
#define MEMORY_MZ1500_MAP_D000_NONE       (0 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Žádný překryv. */
#define MEMORY_MZ1500_MAP_D000_CGROM      (1 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Překryv CG-ROM (OUT 0E5h, 0). */
#define MEMORY_MZ1500_MAP_D000_PCG1       (2 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Překryv roviny PCG 1 (OUT 0E5h, 1). */
#define MEMORY_MZ1500_MAP_D000_PCG2       (3 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Překryv roviny PCG 2 (OUT 0E5h, 2). */
#define MEMORY_MZ1500_MAP_D000_PCG3       (4 << MEMORY_MZ1500_FLAG_SPEC_BITPOS)     /**< Překryv roviny PCG 3 (OUT 0E5h, 3). */
    /** @} */

    /** Ukazatele na roviny PCG 1 až 3 v g_memory.PCG (každá MEMORY_SIZE_PCG_BANK bajtů). */
    extern uint8_t *g_memoryPCG1;
    extern uint8_t *g_memoryPCG2;
    extern uint8_t *g_memoryPCG3;

    /**
     * @name Testy stavu mapy paměti MZ-1500
     *
     * Makra čtou g_memory.map (bez vedlejších efektů). Platí:
     * D000_SPEC závisí jen na poli SPEC; D000_VRAM, E000_PORTS a E800_ROM
     * jsou pravdivé jen při ROM_UPPER a zároveň SPEC = 0.
     * @{
     */
    /** Nenulové, když je na 0000h až 0FFFh monitorová ROM. */
#define MEMORY_MZ1500_MAP_TEST_ROM_0000    (g_memory.map & MEMORY_MZ1500_MAP_FLAG_ROM_0000)
    /** Nenulové, když je zapnutý příznak horní oblasti (nezávisle na překryvu). */
#define MEMORY_MZ1500_MAP_TEST_ROM_UPPER   (g_memory.map & MEMORY_MZ1500_MAP_FLAG_ROM_UPPER)
    /** Pravdivé, když je příznak horní oblasti vypnutý (RAM na 0D000h až 0FFFFh je pak vidět jen bez překryvu). */
#define MEMORY_MZ1500_MAP_TEST_RAM_UPPER   (!MEMORY_MZ1500_MAP_TEST_ROM_UPPER)

    /** Číslo překryvu z pole SPEC: 0 = žádný, 1 = CG-ROM, 2 až 4 = rovina PCG 1 až 3 (5 až 7 se nenastavuje). */
#define MEMORY_MZ1500_SPEC_ID             ((g_memory.map & MEMORY_MZ1500_MAP_D000_MASK) >> MEMORY_MZ1500_FLAG_SPEC_BITPOS)

    /** Pravdivé, když je na 0D000h až 0DFFFh VRAM: horní oblast zapnutá a žádný překryv. */
#define MEMORY_MZ1500_MAP_TEST_D000_VRAM   (MEMORY_MZ1500_MAP_TEST_ROM_UPPER && !(g_memory.map & MEMORY_MZ1500_MAP_D000_MASK))
    /** Nenulové, když je v okně 0D000h až 0EFFFh překryv (CG-ROM nebo rovina PCG) - bez ohledu na horní oblast. */
#define MEMORY_MZ1500_MAP_TEST_D000_SPEC   (g_memory.map & MEMORY_MZ1500_MAP_D000_MASK)
    /** Pravdivé, když jsou na 0E000h až 0E008h mapované porty (totéž co D000_VRAM). */
#define MEMORY_MZ1500_MAP_TEST_E000_PORTS  (MEMORY_MZ1500_MAP_TEST_D000_VRAM)
    /** Pravdivé, když je na 0E800h až 0EFFFh horní ROM (totéž co D000_VRAM). */
#define MEMORY_MZ1500_MAP_TEST_E800_ROM    (MEMORY_MZ1500_MAP_TEST_D000_VRAM)
    /** @} */

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_MEMORY_H */
