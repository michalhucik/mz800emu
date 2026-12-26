/**
 * @file   fuzz_mzs.c
 * @brief  Fuzzovací cíl: načtení snapshotu stroje (.mzs).
 *
 * Snapshot je archiv ZIP s položkou `manifest.xml` a položkami komponent
 * (XML a binární bloky). Emulátor ho čte ze souboru zvoleného uživatelem,
 * z příkazové řádky a přes MCP funkcí snapshot_load_from_buffer(); stejnou
 * cestou jde i startovní snapshot uvnitř záznamu vstupů (.mzr).
 *
 * Vstup má dva tvary:
 *  1. **Surový archiv** (začíná `PK`): bajty jdou přímo do
 *     snapshot_load_from_buffer(). Pokrývá vrstvu ZIP a manifest; do korpusu
 *     jdou skutečné soubory .mzs.
 *  2. **Překrytí** (cokoli jiného): řada záznamů `index (1 B), délka (3 B,
 *     little-endian), data`. Index vybírá jméno položky z tabulky
 *     @ref g_fuzz_mzs_names (modulo její délka). Cíl vezme platný výchozí
 *     snapshot právě inicializovaného stroje, vyjmenované položky nahradí
 *     daty ze vstupu (nebo je přidá) a složí nový archiv bez kontrolního
 *     součtu v manifestu. Mutace tak míří přímo na handlery komponent a neztrácejí se
 *     na kompresi a CRC archivu ZIP.
 *
 * Po každém vstupu se načte zpět výchozí snapshot, aby se stav stroje mezi
 * vstupy nepřenášel.
 *
 * Cíl linkuje celé jádro jako testy TYPE EMU (mz_add_fuzz(mzs EMU ...)),
 * při prvním volání zavolá mztest_init() a nastaví pauzu emulace
 * (podmínka snapshot_load_from_buffer()).
 *
 * @par Omezení
 * - Cíl stroj po načtení nekrokuje. Hodnota, kterou handler uloží bez
 *   kontroly a která by vadila až při běhu emulace (index do pole použitý
 *   při přístupu na port), se tak neprojeví.
 * - Některé handlery sahají podle obsahu snapshotu na soubory hostitele
 *   (obrazy disků, páska, SD karta Unicardu, záloha RAM disku). Fuzzer proto
 *   pouštěj v odděleném pracovním adresáři bez cenných dat.
 * - Emulátor při chybách vypisuje hlášení na stderr a po úspěšném načtení
 *   jeden řádek; cíl sám nic nevypisuje. Hodí se `-close_fd_mask=3`.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "fuzz_emu.h"
#include "emulator/emulator.h"
#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_io.h"

/** @brief Největší zpracovaný vstup (výchozí snapshot MZ-800 má desítky KB, RAM 64 KB). */
#define FUZZ_MZS_MAX_INPUT ( 1024u * 1024u )

/** @brief Délka hlavičky záznamu překrytí: index položky a délka dat. */
#define FUZZ_MZS_REC_HEADER 4u

/**
 * @brief Jména položek archivu, která znají handlery komponent.
 *
 * Převzato z řetězců ve zdrojích `src/emulator/` (snapshot/handlers/,
 * devbus). Položka, kterou výchozí snapshot nemá, se do archivu dostane jen
 * tehdy, když ji dodá vstup. Index 0 je manifest.
 */
static const char *const g_fuzz_mzs_names[] = {
    "manifest.xml",
    "config.xml",
    "cpu/z80.xml",
    "memory/memory_state.xml",
    "memory/ram.bin",
    "memory/vram.bin",
    "memory/exvram.bin",
    "memory/cgrom_edit.bin",
    "memory/memext_ram.bin",
    "memory/memext_flash.bin",
    "hw/gdg.xml",
    "hw/vramctrl.xml",
    "hw/mzarch.xml",
    "hw/ctc8253.xml",
    "hw/pio8255.xml",
    "hw/pioz80.xml",
    "hw/psg.xml",
    "hw/audio.xml",
    "hw/framebuffer.bin",
    "hw/framebuffer_state.xml",
    "devices/memext.xml",
    "devices/cmt.xml",
    "devices/fdc.xml",
    "devices/fdc_buffer.bin",
    "devices/fdc_buffer_ext.bin",
    "devices/fdc1.xml",
    "devices/fdc1_buffer.bin",
    "devices/fdc1_buffer_ext.bin",
    "devices/qdisk.xml",
    "devices/ramdisk.xml",
    "devices/ramdisk_std.bin",
    "devices/ramdisk_ext.xml",
    "devices/ramdisk_ext.bin",
    "devices/ramdisk_ext_dirty.bin",
    "devices/ide8.xml",
    "devices/ide8_cache.bin",
    "devices/gide.xml",
    "devices/gide_buf.bin",
    "devices/unicard.xml",
    "devices/unicard_fw.bin",
    "devices/romdisk.xml",
    "devices/devbus.xml",
    "videorec/state.bin",
};

/** @brief Počet jmen v @ref g_fuzz_mzs_names. */
#define FUZZ_MZS_NAMES ( sizeof ( g_fuzz_mzs_names ) / sizeof ( g_fuzz_mzs_names[0] ) )

/**
 * @brief Jedna položka archivu: data a délka.
 *
 * `data == NULL` znamená, že položka chybí. Data výchozího snapshotu vlastní
 * tabulka @ref g_fuzz_mzs_base (do konce procesu); u překrytí ukazují do
 * vstupu fuzzeru.
 */
typedef struct st_FUZZ_MZS_ENTRY {
    const uint8_t *data; /**< bajty položky, NULL = chybí */
    size_t size;         /**< počet bajtů */
} st_FUZZ_MZS_ENTRY;

/** @brief Výchozí snapshot jako archiv (g_malloc, žije do konce procesu). */
static uint8_t *g_fuzz_mzs_zip = NULL;
/** @brief Délka @ref g_fuzz_mzs_zip. */
static size_t g_fuzz_mzs_zip_size = 0;
/** @brief Položky výchozího snapshotu podle indexu jména; manifest je bez kontrolního součtu. */
static st_FUZZ_MZS_ENTRY g_fuzz_mzs_base[FUZZ_MZS_NAMES];


/**
 * @brief Vyřízne z manifestu prvek `checksum`, aby načtení součet neověřovalo.
 *
 * @param xml  Text manifestu (nemusí končit nulou); nesmí být NULL. Upraví se na místě.
 * @param size Délka textu.
 * @return Nová délka textu (stejná, když manifest prvek nemá).
 */
static size_t fuzz_mzs_strip_checksum ( uint8_t *xml, size_t size ) {
    static const char end_tag[] = "</checksum>";
    char *b = g_strstr_len ( (const char*) xml, (gssize) size, "<checksum" );
    if ( !b ) return size;
    const size_t b_off = (size_t) ( b - (char*) xml );
    char *e = g_strstr_len ( b, (gssize) ( size - b_off ), end_tag );
    if ( !e ) return size;
    const size_t e_off = (size_t) ( e - (char*) xml ) + ( sizeof ( end_tag ) - 1 );
    memmove ( xml + b_off, xml + e_off, size - e_off );
    return size - ( e_off - b_off );
}


/**
 * @brief Jednorázová příprava: emulátor bez okna, pauza a výchozí snapshot.
 *
 * Uloží snapshot právě inicializovaného stroje a jeho položky rozebere do
 * @ref g_fuzz_mzs_base. Selhání je chyba prostředí, ne vstupu: proces skončí
 * přes abort(), aby fuzzer neběžel naprázdno.
 *
 * @post g_emulator.paused je true; @ref g_fuzz_mzs_zip a @ref g_fuzz_mzs_base jsou platné.
 */
static void fuzz_mzs_init_once ( void ) {
    static bool done = false;
    if ( done ) return;
    done = true;

    fuzz_emu_init ( );
    g_emulator.paused = true;

    if ( SNAPSHOT_OK != snapshot_save_to_buffer ( "fuzz", &g_fuzz_mzs_zip, &g_fuzz_mzs_zip_size ) || !g_fuzz_mzs_zip ) abort ( );

    snapshot_io_t *io = snapshot_io_open_read_buffer ( g_fuzz_mzs_zip, g_fuzz_mzs_zip_size );
    if ( !io ) abort ( );
    for ( size_t i = 0; i < FUZZ_MZS_NAMES; i++ ) {
        uint8_t *d = NULL;
        size_t n = 0;
        if ( !snapshot_io_entry_exists ( io, g_fuzz_mzs_names[i] ) ) continue;
        if ( SNAPSHOT_OK != snapshot_io_read_bin ( io, g_fuzz_mzs_names[i], &d, &n ) || !d ) continue;
        if ( i == 0 ) n = fuzz_mzs_strip_checksum ( d, n );
        g_fuzz_mzs_base[i].data = d;
        g_fuzz_mzs_base[i].size = n;
    }
    snapshot_io_close ( io );
    if ( !g_fuzz_mzs_base[0].data ) abort ( );
}


/**
 * @brief Složí archiv z výchozích položek překrytých záznamy ze vstupu a načte ho.
 *
 * @param data Záznamy překrytí; nesmí být NULL.
 * @param size Počet bajtů.
 * @pre fuzz_mzs_init_once() proběhla.
 */
static void fuzz_mzs_overlay ( const uint8_t *data, size_t size ) {
    static const uint8_t empty = 0; /* platný ukazatel pro položku délky 0 */
    st_FUZZ_MZS_ENTRY e[FUZZ_MZS_NAMES];
    memcpy ( e, g_fuzz_mzs_base, sizeof ( e ) );

    size_t pos = 0;
    while ( size - pos >= FUZZ_MZS_REC_HEADER ) {
        const size_t idx = data[pos] % FUZZ_MZS_NAMES;
        size_t len = (size_t) data[pos + 1] | ( (size_t) data[pos + 2] << 8 ) | ( (size_t) data[pos + 3] << 16 );
        pos += FUZZ_MZS_REC_HEADER;
        if ( len > size - pos ) len = size - pos;
        e[idx].data = len ? data + pos : &empty;
        e[idx].size = len;
        pos += len;
    }

    snapshot_io_t *io = snapshot_io_open_write_buffer ( 0 );
    if ( !io ) return;
    bool ok = true;
    for ( size_t i = 0; ok && i < FUZZ_MZS_NAMES; i++ ) {
        if ( !e[i].data ) continue;
        ok = ( SNAPSHOT_OK == snapshot_io_write_bin ( io, g_fuzz_mzs_names[i], e[i].data, e[i].size ) );
    }
    if ( !ok ) {
        snapshot_io_close ( io );
        return;
    }

    uint8_t *zip = NULL;
    size_t zip_size = 0;
    if ( SNAPSHOT_OK == snapshot_io_close_to_buffer ( io, &zip, &zip_size ) && zip ) {
        (void) snapshot_load_from_buffer ( zip, zip_size );
    }
    g_free ( zip );
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Surový archiv .mzs (začíná `PK`), nebo záznamy překrytí (viz popis souboru).
 * @param size Počet bajtů.
 * @return Vždy 0.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size == 0 || size > FUZZ_MZS_MAX_INPUT ) return 0;
    fuzz_mzs_init_once ( );

    if ( size >= 2 && data[0] == 'P' && data[1] == 'K' ) {
        (void) snapshot_load_from_buffer ( data, size );
    } else {
        fuzz_mzs_overlay ( data, size );
    }

    /* návrat do výchozího stavu, aby další vstup nezávisel na tomto */
    (void) snapshot_load_from_buffer ( g_fuzz_mzs_zip, g_fuzz_mzs_zip_size );
    return 0;
}
