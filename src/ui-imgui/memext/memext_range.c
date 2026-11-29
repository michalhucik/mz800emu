/**
 * @file memext_range.c
 * @brief Meze rozsahů v dialozích Load MemExt a Save MemExt (čisté funkce bez ImGui)
 */

#include "memext_range.h"


uint32_t memext_range_max_size(uint32_t mem_size, uint32_t from)
{
    return (from < mem_size) ? mem_size - from : 0;
}


void memext_range_clamp_save(uint32_t mem_size, uint32_t *from, uint32_t *size)
{
    if (*from >= mem_size) *from = (mem_size > 0) ? mem_size - 1 : 0;
    const uint32_t max_size = memext_range_max_size(mem_size, *from);
    if (*size > max_size) *size = max_size;
}


void memext_range_clamp_load(uint32_t mem_size, uint32_t file_size, uint32_t *offset, uint32_t *from, uint32_t *size)
{
    if (*offset >= file_size) *offset = (file_size > 0) ? file_size - 1 : 0;
    memext_range_clamp_save(mem_size, from, size);
    /* bez souboru velikost omezuje jen paměť (tlačítko Load je pak zakázané) */
    if (file_size > 0 && *size > file_size - *offset) *size = file_size - *offset;
}


bool memext_range_valid(uint32_t total, uint32_t from, uint32_t size)
{
    return size > 0 && from < total && size <= total - from;
}


bool memext_range_can_save(uint32_t size)
{
    return size > 0;
}


bool memext_range_can_load(bool has_file, uint32_t file_size, uint32_t size)
{
    return has_file && file_size > 0 && size > 0;
}
