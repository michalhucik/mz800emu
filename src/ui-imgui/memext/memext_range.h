/**
 * @file memext_range.h
 * @brief Meze rozsahů v dialozích Load MemExt a Save MemExt (čisté funkce bez ImGui)
 *
 * Dialogy pracují s rozsahem paměti MemExt (počátek From, velikost Size)
 * a dialog Load navíc s rozsahem vstupního souboru (posun Offset, tatáž
 * velikost Size). Funkce modulu hodnoty ořezávají tak, aby rozsah nikdy
 * nepřesáhl paměť ani soubor, a ověřují rozsah těsně před čtením nebo
 * zápisem nezávisle na tom, co udělalo UI.
 *
 * Modul nemá stav, nesahá na globální data a lze ho volat z libovolného
 * vlákna.
 */

#ifndef MEMEXT_RANGE_H
#define MEMEXT_RANGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Největší velikost rozsahu paměti, který začíná na @p from.
     * @param mem_size Velikost paměti v bajtech.
     * @param from     Počátek rozsahu.
     * @return mem_size - from; 0, když @p from leží za koncem paměti.
     */
    uint32_t memext_range_max_size(uint32_t mem_size, uint32_t from);

    /**
     * @brief Ořízne rozsah paměti dialogu Save MemExt.
     *
     * Počátek se ořízne na mem_size - 1 a velikost na zbytek paměti od
     * (oříznutého) počátku. Velikost se nikdy nezvětšuje.
     *
     * @param mem_size Velikost paměti v bajtech; při 0 vyjde počátek i velikost 0.
     * @param from     Počátek rozsahu (vstup i výstup); nesmí být NULL.
     * @param size     Velikost rozsahu (vstup i výstup); nesmí být NULL.
     * @post *from < mem_size (nebo 0 při mem_size 0) a *from + *size <= mem_size.
     */
    void memext_range_clamp_save(uint32_t mem_size, uint32_t *from, uint32_t *size);

    /**
     * @brief Ořízne posun v souboru a rozsah paměti dialogu Load MemExt.
     *
     * Posun se ořízne na file_size - 1 (bez souboru na 0), počátek na
     * mem_size - 1, velikost na zbytek paměti od počátku a u vybraného
     * souboru i na zbytek souboru od posunu. Velikost se nikdy nezvětšuje.
     *
     * @param mem_size  Velikost paměti v bajtech.
     * @param file_size Velikost vstupního souboru; 0 = soubor není vybraný (velikost souborem omezená není).
     * @param offset    Posun v souboru (vstup i výstup); nesmí být NULL.
     * @param from      Počátek rozsahu paměti (vstup i výstup); nesmí být NULL.
     * @param size      Velikost rozsahu (vstup i výstup); nesmí být NULL.
     * @post *from + *size <= mem_size; při file_size > 0 navíc *offset < file_size
     *       a *offset + *size <= file_size.
     */
    void memext_range_clamp_load(uint32_t mem_size, uint32_t file_size, uint32_t *offset, uint32_t *from, uint32_t *size);

    /**
     * @brief Leží rozsah celý uvnitř oblasti dané velikosti?
     *
     * Pro kontrolu těsně před čtením nebo zápisem (paměť i soubor).
     * Součet se nepočítá, přetečení tedy nehrozí.
     *
     * @param total Velikost oblasti v bajtech.
     * @param from  Počátek rozsahu.
     * @param size  Velikost rozsahu.
     * @return true = size > 0, from < total a from + size <= total.
     */
    bool memext_range_valid(uint32_t total, uint32_t from, uint32_t size);

    /**
     * @brief Smí být povolené tlačítko Save dialogu Save MemExt?
     * @param size Velikost rozsahu.
     * @return true = velikost je nenulová.
     */
    bool memext_range_can_save(uint32_t size);

    /**
     * @brief Smí být povolené tlačítko Load dialogu Load MemExt?
     * @param has_file  Je vybraný vstupní soubor (neprázdná cesta).
     * @param file_size Velikost vstupního souboru v bajtech.
     * @param size      Velikost rozsahu.
     * @return true = soubor je vybraný, není prázdný a velikost rozsahu je nenulová.
     */
    bool memext_range_can_load(bool has_file, uint32_t file_size, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif /* MEMEXT_RANGE_H */
